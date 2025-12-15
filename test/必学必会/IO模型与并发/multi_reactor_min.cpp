// multi_reactor_min.cpp
#include <sys/epoll.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>

#include <functional>
#include <thread>
#include <vector>
#include <map>
#include <memory>
#include <iostream>

int setNonBlock(int fd) {
    int f = fcntl(fd, F_GETFL, 0);
    return fcntl(fd, F_SETFL, f | O_NONBLOCK);
}

class EventLoop;
class Channel;
class TcpConnection;
class TcpServer;

// ======= Channel =======
class Channel {
public:
    using Callback = std::function<void()>;

    Channel(EventLoop* loop, int fd) : loop_(loop), fd_(fd), events_(0), revents_(0) {}

    int fd() const { return fd_; }
    uint32_t events() const { return events_; }
    void setRevents(uint32_t ev) { revents_ = ev; }

    void setReadCallback(Callback cb) { readCb_ = std::move(cb); }

    void enableReading();

    void handleEvent() {
        if (revents_ & EPOLLIN) {
            if (readCb_) readCb_();
        }
    }

private:
    EventLoop* loop_;
    int fd_;
    uint32_t events_;
    uint32_t revents_;
    Callback readCb_;
};

// ======= Poller (epoll) =======
class Poller {
public:
    Poller() : epfd_(::epoll_create1(0)), events_(16) {}

    void updateChannel(Channel* ch) {
        epoll_event ev;
        ev.events = EPOLLIN | EPOLLET;
        ev.data.ptr = ch;
        ::epoll_ctl(epfd_, EPOLL_CTL_ADD, ch->fd(), &ev);
    }

    void poll(std::vector<Channel*>& active) {
        int n = ::epoll_wait(epfd_, events_.data(),
                             (int)events_.size(), 10000);
        for (int i = 0; i < n; ++i) {
            auto* ch = static_cast<Channel*>(events_[i].data.ptr);
            ch->setRevents(events_[i].events);
            active.push_back(ch);
        }
    }

private:
    int epfd_;
    std::vector<epoll_event> events_;
};

// ======= EventLoop：属于某一个线程（包括主线程） =======
class EventLoop {
public:
    EventLoop() : quit_(false) {}

    void loop() {
        while (!quit_) {
            std::vector<Channel*> active;
            poller_.poll(active);
            for (auto* ch : active) {
                ch->handleEvent();
            }
            // 这里可以处理 pending functor（runInLoop/queueInLoop）
        }
    }

    void updateChannel(Channel* ch) { poller_.updateChannel(ch); }

private:
    bool quit_;
    Poller poller_;
};

void Channel::enableReading() {
    events_ |= EPOLLIN | EPOLLET;
    loop_->updateChannel(this);
}

// ======= TcpConnection：子 Reactor 中的连接 =======
class TcpConnection : public std::enable_shared_from_this<TcpConnection> {
public:
    TcpConnection(EventLoop* loop, int fd)
        : loop_(loop), fd_(fd), ch_(loop, fd) {
        ch_.setReadCallback([this]() { handleRead(); });
        ch_.enableReading();
    }

    ~TcpConnection() { ::close(fd_); }

private:
    void handleRead() {
        char buf[4096];
        while (true) {
            ssize_t n = ::read(fd_, buf, sizeof(buf));
            if (n > 0) {
                // 简单 echo
                ::write(fd_, buf, n);
            } else if (n == 0) {
                ::close(fd_);
                fd_ = -1;
                break;
            } else {
                if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                ::close(fd_);
                fd_ = -1;
                break;
            }
        }
    }

    EventLoop* loop_;
    int fd_;
    Channel ch_;
};

// ======= EventLoopThread：一个线程一个 EventLoop =======
class EventLoopThread {
public:
    EventLoopThread() : loop_(nullptr) {}

    EventLoop* startLoop() {
        std::thread t([this]() {
            EventLoop loop;
            loop_ = &loop;
            loop.loop();
        });
        t.detach();
        // ❗ 真正实现里要用条件变量等等待 loop_ 初始化好
        while (loop_ == nullptr) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return loop_;
    }

private:
    EventLoop* loop_;
};

// ======= EventLoopThreadPool：子 Reactor 池 =======
class EventLoopThreadPool {
public:
    EventLoopThreadPool(EventLoop* base, int numThreads)
        : baseLoop_(base), next_(0) {
        threads_.resize(numThreads);
        loops_.resize(numThreads);
    }

    void start() {
        for (size_t i = 0; i < threads_.size(); ++i) {
            loops_[i] = threads_[i].startLoop();
        }
    }

    EventLoop* getNextLoop() {
        EventLoop* loop = loops_[next_];
        next_ = (next_ + 1) % loops_.size();
        return loop;
    }

private:
    EventLoop* baseLoop_; // 主 Reactor，不一定用
    std::vector<EventLoopThread> threads_;
    std::vector<EventLoop*> loops_;
    size_t next_;
};

// ======= TcpServer：主 Reactor，只负责 accept + 分发 fd =======
class TcpServer {
public:
    TcpServer(EventLoop* loop, const char* ip, uint16_t port, int ioThreadNum)
        : loop_(loop),
          acceptFd_(::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0)),
          acceptChannel_(loop, acceptFd_),
          threadPool_(loop, ioThreadNum) {
        sockaddr_in addr;
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        ::inet_pton(AF_INET, ip, &addr.sin_addr);
        ::bind(acceptFd_, (sockaddr*)&addr, sizeof(addr));
        ::listen(acceptFd_, SOMAXCONN);

        acceptChannel_.setReadCallback([this]() { handleAccept(); });
        acceptChannel_.enableReading();

        threadPool_.start(); // 启动子 Reactor 线程
    }

private:
    void handleAccept() {
        while (true) {
            int connfd = ::accept4(acceptFd_, nullptr, nullptr,
                                   SOCK_NONBLOCK);
            if (connfd < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                break;
            }
            // Round-Robin 选择一个子 EventLoop
            EventLoop* ioLoop = threadPool_.getNextLoop();
            // 简化：直接在这个线程里 new TcpConnection（不严谨）
            auto conn = std::make_shared<TcpConnection>(ioLoop, connfd);
            conns_[connfd] = conn;
        }
    }

    EventLoop* loop_;
    int acceptFd_;
    Channel acceptChannel_;
    EventLoopThreadPool threadPool_;
    std::map<int, std::shared_ptr<TcpConnection>> conns_;
};

// ======= main：主 Reactor + 子 Reactor 池 =======
int main() {
    EventLoop mainLoop;
    TcpServer server(&mainLoop, "0.0.0.0", 8080, 4); // 4 个子 Reactor
    mainLoop.loop();
    return 0;
}
