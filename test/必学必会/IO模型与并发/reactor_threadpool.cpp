// reactor_threadpool.cpp
#include "ThreadPool.h"  // 你的线程池头文件

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <vector>

// =================== 简单日志宏（生产可替换为 spdlog 等） ===================
#define LOG_INFO(msg) std::cout << "[INFO] " << msg << std::endl
#define LOG_ERROR(msg) \
    std::cerr << "[ERROR] " << msg << " errno=" << errno \
              << " (" << strerror(errno) << ")" << std::endl

// =================== 工具函数：设置非阻塞 ===================
int setNonBlocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1) return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1) return -1;
    return 0;
}

class EventLoop;
class TcpConnection;  // 前向声明，后面用到 weak_ptr<TcpConnection>

// =================== Channel：fd + 感兴趣事件 + 回调 ===================
class Channel {
public:
    using Callback = std::function<void()>;

    Channel(EventLoop* loop, int fd)
        : loop_(loop), fd_(fd), events_(0), revents_(0), inEpoll_(false) {}

    int fd() const { return fd_; }
    uint32_t events() const { return events_; }
    uint32_t revents() const { return revents_; }
    void setRevents(uint32_t rev) { revents_ = rev; }

    bool inEpoll() const { return inEpoll_; }
    void setInEpoll(bool in) { inEpoll_ = in; }

    void setReadCallback(Callback cb) { readCallback_ = std::move(cb); }
    void setWriteCallback(Callback cb) { writeCallback_ = std::move(cb); }
    void setErrorCallback(Callback cb) { errorCallback_ = std::move(cb); }
    void setCloseCallback(Callback cb) { closeCallback_ = std::move(cb); }

    void enableReading();
    void enableWriting();
    void disableWriting();
    void disableAll();

    void handleEvent() {
        if (revents_ & (EPOLLHUP | EPOLLRDHUP)) {
            if (closeCallback_) closeCallback_();
            return;
        }
        if (revents_ & EPOLLERR) {
            if (errorCallback_) errorCallback_();
            return;
        }
        if (revents_ & (EPOLLIN | EPOLLPRI)) {
            if (readCallback_) readCallback_();
        }
        if (revents_ & EPOLLOUT) {
            if (writeCallback_) writeCallback_();
        }
    }

private:
    EventLoop* loop_;
    int fd_;
    uint32_t events_;
    uint32_t revents_;
    bool inEpoll_;

    Callback readCallback_;
    Callback writeCallback_;
    Callback errorCallback_;
    Callback closeCallback_;
};

// =================== Poller：epoll 封装 ===================
class Poller {
public:
    Poller()
        : epfd_(::epoll_create1(EPOLL_CLOEXEC)), events_(kInitEventSize) {
        if (epfd_ < 0) {
            LOG_ERROR("epoll_create1 failed");
            std::exit(1);
        }
    }

    ~Poller() { ::close(epfd_); }

    void poll(int timeoutMs, std::vector<Channel*>& active) {
        int n = ::epoll_wait(epfd_, events_.data(),
                             static_cast<int>(events_.size()), timeoutMs);
        if (n < 0) {
            if (errno != EINTR) {
                LOG_ERROR("epoll_wait failed");
            }
            return;
        }

        for (int i = 0; i < n; ++i) {
            auto* ch = static_cast<Channel*>(events_[i].data.ptr);
            ch->setRevents(events_[i].events);
            active.push_back(ch);
        }

        if (n == static_cast<int>(events_.size())) {
            events_.resize(events_.size() * 2);
        }
    }

    void updateChannel(Channel* ch) {
        struct epoll_event ev;
        memset(&ev, 0, sizeof(ev));
        ev.events = ch->events();
        ev.data.ptr = ch;

        int op = ch->inEpoll() ? EPOLL_CTL_MOD : EPOLL_CTL_ADD;
        if (::epoll_ctl(epfd_, op, ch->fd(), &ev) == -1) {
            LOG_ERROR("epoll_ctl add/mod failed");
        } else {
            ch->setInEpoll(true);
        }
    }

    void removeChannel(Channel* ch) {
        if (!ch->inEpoll()) return;
        if (::epoll_ctl(epfd_, EPOLL_CTL_DEL, ch->fd(), nullptr) == -1) {
            LOG_ERROR("epoll_ctl del failed");
        }
        ch->setInEpoll(false);
    }

private:
    static constexpr int kInitEventSize = 16;
    int epfd_;
    std::vector<struct epoll_event> events_;
};

// =================== EventLoop：Reactor 主循环 ===================
class EventLoop {
public:
    EventLoop() : quit_(false) {}

    void loop() {
        LOG_INFO("EventLoop started");
        while (!quit_) {
            std::vector<Channel*> active;
            poller_.poll(10000, active);  // 10s 超时
            for (Channel* ch : active) {
                ch->handleEvent();
            }
        }
        LOG_INFO("EventLoop stopped");
    }

    void quit() { quit_ = true; }

    void updateChannel(Channel* ch) { poller_.updateChannel(ch); }
    void removeChannel(Channel* ch) { poller_.removeChannel(ch); }

private:
    bool quit_;
    Poller poller_;
};

// Channel 依赖 EventLoop 的方法，在这里实现
void Channel::enableReading() {
    events_ |= EPOLLIN | EPOLLPRI | EPOLLET;  // ET 模式
    loop_->updateChannel(this);
}
void Channel::enableWriting() {
    events_ |= EPOLLOUT | EPOLLET;
    loop_->updateChannel(this);
}
void Channel::disableWriting() {
    events_ &= ~EPOLLOUT;
    loop_->updateChannel(this);
}
void Channel::disableAll() {
    events_ = 0;
    loop_->updateChannel(this);
}

// =================== 完成队列：线程池 -> Reactor ===================
struct CompletedTask {
    std::weak_ptr<TcpConnection> conn;
    std::string response;
};

class CompletionQueue {
public:
    void push(CompletedTask t) {
        std::lock_guard<std::mutex> lock(mtx_);
        q_.push(std::move(t));
    }

    bool pop(CompletedTask& out) {
        std::lock_guard<std::mutex> lock(mtx_);
        if (q_.empty()) return false;
        out = std::move(q_.front());
        q_.pop();
        return true;
    }

private:
    std::mutex mtx_;
    std::queue<CompletedTask> q_;
};

// =================== eventfd 通知器：唤醒 Reactor ===================
class EventfdNotifier {
public:
    explicit EventfdNotifier(EventLoop* loop)
        : loop_(loop),
          evfd_(::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)),
          ch_(loop, evfd_) {
        if (evfd_ < 0) {
            LOG_ERROR("eventfd_create failed");
            std::exit(1);
        }
        ch_.setReadCallback([this]() { handleRead(); });
        ch_.setErrorCallback([this]() { LOG_ERROR("eventfd error"); });
        ch_.enableReading();
    }

    ~EventfdNotifier() { ::close(evfd_); }

    // 线程池 worker 调用
    void notify() {
        uint64_t one = 1;
        ssize_t n = ::write(evfd_, &one, sizeof(one));
        (void)n;  // 简化：忽略 EAGAIN
    }

    void setOnWakeup(std::function<void()> cb) {
        onWakeup_ = std::move(cb);
    }

private:
    void handleRead() {
        uint64_t cnt = 0;
        ssize_t n = ::read(evfd_, &cnt, sizeof(cnt));
        if (n != sizeof(cnt)) {
            LOG_ERROR("eventfd read failed");
            return;
        }
        if (onWakeup_) onWakeup_();
    }

    EventLoop* loop_;
    int evfd_;
    Channel ch_;
    std::function<void()> onWakeup_;
};

// =================== TcpConnection：单个连接 ===================
class TcpConnection : public std::enable_shared_from_this<TcpConnection> {
public:
    // onClose 用于回调给 TcpServer 做清理
    using CloseCallback = std::function<void(int)>;

    TcpConnection(EventLoop* loop,
                  ThreadPool* pool,
                  CompletionQueue* cq,
                  EventfdNotifier* notifier,
                  int fd)
        : loop_(loop),
          pool_(pool),
          cq_(cq),
          notifier_(notifier),
          fd_(fd),
          ch_(loop, fd) {
        ch_.setReadCallback([this]() { handleRead(); });
        ch_.setErrorCallback([this]() { handleError(); });
        ch_.setCloseCallback([this]() { handleClose(); });
        ch_.enableReading();
    }

    ~TcpConnection() {
        if (fd_ >= 0) {
            ::close(fd_);
        }
    }

    void setOnClose(CloseCallback cb) { onClose_ = std::move(cb); }

    // 在 Reactor 线程中发送数据
    void send(const std::string& data) {
        ssize_t n = ::write(fd_, data.data(), data.size());
        if (n == -1) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                // 生产环境：这里建议有发送缓冲区 + 关注 EPOLLOUT
                LOG_ERROR("send buffer full, data dropped");
            } else if (errno == EINTR) {
                // 简化：忽略，真实生产可重试
                LOG_ERROR("send interrupted");
            } else {
                LOG_ERROR("send error");
                handleClose();
            }
        }
    }

private:
    // 核心：读取请求，丢到线程池
    void handleRead() {
        char buf[4096];
        while (true) {
            ssize_t n = ::read(fd_, buf, sizeof(buf));
            if (n > 0) {
                std::string req(buf, buf + n);

                // 将 compute 阶段丢到线程池
                auto self = shared_from_this();

                // 自定义 Task：兼容你的 ThreadPool
                class ComputeTask : public Task {
                public:
                    ComputeTask(std::weak_ptr<TcpConnection> conn,
                                std::string req,
                                CompletionQueue* cq,
                                EventfdNotifier* notifier)
                        : conn_(std::move(conn)),
                          req_(std::move(req)),
                          cq_(cq),
                          notifier_(notifier) {}

                    Any run() override {
                        // 👇 这里已经在线程池 worker 中 👇

                        // 模拟 decode + compute + encode：
                        // 这里简单做：小写转大写 + 原样 echo
                        std::string resp = req_;
                        for (char& c : resp) {
                            if ('a' <= c && c <= 'z') {
                                c = static_cast<char>(c - 'a' + 'A');
                            }
                        }

                        // 把结果推入完成队列
                        CompletedTask t;
                        t.conn = conn_;
                        t.response = std::move(resp);
                        cq_->push(std::move(t));

                        // 写 eventfd，唤醒 Reactor 主循环
                        notifier_->notify();

                        // 返回值不再被使用，给个空 Any 即可
                        return Any();
                    }

                private:
                    std::weak_ptr<TcpConnection> conn_;
                    std::string req_;
                    CompletionQueue* cq_;
                    EventfdNotifier* notifier_;
                };

                auto task = std::make_shared<ComputeTask>(
                    std::weak_ptr<TcpConnection>(self),
                    std::move(req),
                    cq_,
                    notifier_);

                // 不再使用 Result.get()，只 fire-and-forget
                pool_->submitTask(task);

            } else if (n == 0) {
                // 对端关闭
                LOG_INFO("peer closed fd=" << fd_);
                handleClose();
                return;
            } else {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    // ET + 非阻塞：读完了
                    break;
                } else if (errno == EINTR) {
                    continue;
                } else {
                    LOG_ERROR("read error");
                    handleClose();
                    return;
                }
            }
        }
    }

    void handleClose() {
        loop_->removeChannel(&ch_);
        if (onClose_) {
            onClose_(fd_);
        }
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

    void handleError() {
        LOG_ERROR("connection error fd=" << fd_);
        handleClose();
    }

    EventLoop* loop_;
    ThreadPool* pool_;
    CompletionQueue* cq_;
    EventfdNotifier* notifier_;
    int fd_;
    Channel ch_;
    CloseCallback onClose_;
};

// =================== TcpServer：负责 accept 新连接 ===================
class TcpServer {
public:
    TcpServer(EventLoop* loop,
              ThreadPool* pool,
              CompletionQueue* cq,
              EventfdNotifier* notifier,
              const std::string& ip,
              uint16_t port)
        : loop_(loop),
          pool_(pool),
          cq_(cq),
          notifier_(notifier),
          listenfd_(::socket(AF_INET,
                             SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
                             0)),
          ch_(loop, listenfd_) {
        if (listenfd_ < 0) {
            LOG_ERROR("socket create failed");
            std::exit(1);
        }

        int opt = 1;
        ::setsockopt(listenfd_, SOL_SOCKET, SO_REUSEADDR,
                     &opt, sizeof(opt));

        sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        if (::inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) <= 0) {
            LOG_ERROR("inet_pton failed");
            std::exit(1);
        }

        if (::bind(listenfd_, (sockaddr*)&addr, sizeof(addr)) == -1) {
            LOG_ERROR("bind failed");
            std::exit(1);
        }

        if (::listen(listenfd_, SOMAXCONN) == -1) {
            LOG_ERROR("listen failed");
            std::exit(1);
        }

        ch_.setReadCallback([this]() { handleAccept(); });
        ch_.setErrorCallback([this]() { LOG_ERROR("listen socket error"); });
        ch_.enableReading();

        LOG_INFO("TcpServer listening on " << ip << ":" << port);
    }

    ~TcpServer() {
        ::close(listenfd_);
    }

private:
    void handleAccept() {
        while (true) {
            sockaddr_in peer;
            socklen_t len = sizeof(peer);
            int connfd = ::accept4(
                listenfd_, (sockaddr*)&peer, &len,
                SOCK_NONBLOCK | SOCK_CLOEXEC);
            if (connfd < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;  // ET：accept 完成
                }
                if (errno == EINTR) continue;
                LOG_ERROR("accept4 failed");
                break;
            }

            char ip[64] = {0};
            ::inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip));
            uint16_t port = ntohs(peer.sin_port);
            LOG_INFO("new connection from " << ip << ":" << port
                                            << " fd=" << connfd);

            auto conn = std::make_shared<TcpConnection>(
                loop_, pool_, cq_, notifier_, connfd);

            // 连接关闭时，从 map 中移除
            conn->setOnClose([this](int fd) {
                connections_.erase(fd);
            });

            connections_[connfd] = conn;
        }
    }

    EventLoop* loop_;
    ThreadPool* pool_;
    CompletionQueue* cq_;
    EventfdNotifier* notifier_;
    int listenfd_;
    Channel ch_;
    std::map<int, std::shared_ptr<TcpConnection>> connections_;
};

// =================== main：组装单 Reactor + 线程池 ===================
int main() {
    EventLoop loop;

    ThreadPool pool;
    pool.setMode(PoolMode::MODE_CACHED);
    pool.startPool(4);  // 可以根据 CPU 核心数调整

    CompletionQueue completionQueue;
    EventfdNotifier notifier(&loop);

    // 当 eventfd 被写时，说明有 compute 完成，需要回写给客户端
    notifier.setOnWakeup([&]() {
        CompletedTask t;
        while (completionQueue.pop(t)) {
            if (auto conn = t.conn.lock()) {
                conn->send(t.response);
            }
            // 如果连接已经关闭（weak_ptr lock 失败），自动丢弃
        }
    });

    TcpServer server(&loop, &pool, &completionQueue, &notifier,
                     "0.0.0.0", 8080);

    loop.loop();
    return 0;
}
