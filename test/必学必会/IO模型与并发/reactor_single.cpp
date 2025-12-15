// #include <arpa/inet.h>
// #include <sys/epoll.h>
// #include <sys/timerfd.h>
// #include <sys/socket.h>
// #include <unistd.h>
// #include <fcntl.h>
// #include <signal.h>
// #include <cstring>
// #include <vector>
// #include <memory>
// #include <functional>
// #include <unordered_map>
// #include <iostream>

// static bool g_running = true;
// static void sigint(int) { g_running = false; }
// int listen_fd = -1;

// /* ---------- 工具 ---------- */
// static void die(const char* msg) {
//     perror(msg); exit(EXIT_FAILURE);
// }
// static int setNonblock(int fd) {
//     int fl = fcntl(fd, F_GETFL, 0);
//     if (fl == -1) die("F_GETFL");
//     if (fcntl(fd, F_SETFL, fl | O_NONBLOCK) == -1) die("F_SETFL");
//     return fd;
// }
// static int createListen(int port) {
//     int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
//     int opt = 1;
//     setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
//     sockaddr_in addr{};
//     addr.sin_family = AF_INET;
//     addr.sin_port = htons(port);
//     addr.sin_addr.s_addr = INADDR_ANY;
//     if (bind(fd, (sockaddr*)&addr, sizeof(addr)) == -1) die("bind");
//     if (listen(fd, 128) == -1) die("listen");
//     return setNonblock(fd);
// }
// static int createTimer() {
//     int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
//     if (tfd == -1) die("timerfd_create");
//     itimerspec ts{};
//     ts.it_interval.tv_sec = 1;   // 1 s 周期
//     ts.it_value.tv_sec = 1;
//     if (timerfd_settime(tfd, 0, &ts, nullptr) == -1) die("timerfd_settime");
//     return tfd;
// }

// /* ---------- 前置声明 ---------- */
// class EventLoop;
// class Channel
// {
// public:
//     using EventCallback = std::function<void()>;
//     Channel(EventLoop* loop, int fd)
//         : loop_(loop), fd_(fd) {}
//     int fd() const { return fd_; }
//     void setRevents(uint32_t r) { revents_ = r; }
//     void enableReading() { events_ |= EPOLLIN; update(); }
//     void disableAll() { events_ = 0; update(); }
//     bool isNoneEvent() const { return events_ == 0; }
//     void handleEvent();
//     uint32_t events() const { return events_; }
//     /* 供外部设置回调 */
//     EventCallback readCallback;
//     EventCallback closeCallback;
// private:
//     void update();
//     EventLoop* loop_;
//     int fd_;
//     uint32_t events_ = 0;
//     uint32_t revents_ = 0;
// };

// /* ---------- Poller ：简单封装 epoll ---------- */
// class Poller
// {
// public:
//     Poller() : epfd_(epoll_create1(EPOLL_CLOEXEC)) {
//         if (epfd_ == -1) die("epoll_create1");
//     }
//     ~Poller() { close(epfd_); }
//     void poll(int timeoutMs, std::vector<Channel*>* active);
//     void updateChannel(Channel* ch) {
//         epoll_event ev{};
//         ev.events  = ch->events();
//         ev.data.ptr = ch;
//         /* 没有 index_：先尝试 MOD，若 ENOENT 就 ADD */
//         if (epoll_ctl(epfd_, EPOLL_CTL_MOD, ch->fd(), &ev) == -1) {
//             if (errno == ENOENT) {
//                 if (epoll_ctl(epfd_, EPOLL_CTL_ADD, ch->fd(), &ev) == -1)
//                     die("epoll_ctl ADD");
//             } else {
//                 die("epoll_ctl MOD");
//             }
//         }
//     }
// private:
//     int epfd_;
//     std::vector<epoll_event> events_{128};
// };

// void Poller::poll(int timeoutMs, std::vector<Channel*>* active) {
//     int nfds = epoll_wait(epfd_, events_.data(), events_.size(), timeoutMs);
//     if (nfds == -1 && errno != EINTR) die("epoll_wait");
//     // if (nfds == events_.size()) events_.resize(events_.size() * 2);
//     if (static_cast<size_t>(nfds) == events_.size()) events_.resize(events_.size() * 2);
//     for (int i = 0; i < nfds; ++i) {
//         Channel* ch = static_cast<Channel*>(events_[i].data.ptr);
//         ch->setRevents(events_[i].events);
//         active->push_back(ch);
//     }
// }

// /* ---------- EventLoop ---------- */
// class EventLoop
// {
// public:
//     void loop();
//     void update(Channel* ch) { poller_.updateChannel(ch); }
//     Poller& poller() { return poller_; }
// private:
//     Poller poller_;
// };

// void Channel::update() { loop_->update(this); }
// void Channel::handleEvent() {
//     if (revents_ & (EPOLLHUP | EPOLLERR)) {
//         if (closeCallback) closeCallback();
//         return;
//     }
//     if (revents_ & EPOLLIN) {
//         if (readCallback) readCallback();
//     }
// }

// /* ---------- 全局映射 fd->Channel，方便管理生命周期 ---------- */
// static std::unordered_map<int, std::unique_ptr<Channel>> g_channels;

// /* ---------- 连接管理 ---------- */
// static void onMessage(Channel* ch) {
//     char buf[4096];
//     int fd = ch->fd();
//     while (true) {
//         ssize_t n = read(fd, buf, sizeof(buf));
//         if (n > 0) {
//             if (write(fd, buf, n) != n) { /* echo */
//                 if (errno != EAGAIN && errno != EWOULDBLOCK) {
//                     close(fd); g_channels.erase(fd); return;
//                 }
//             }
//             continue;
//         }
//         if (n == 0) { /* FIN */
//             close(fd); g_channels.erase(fd); return;
//         }
//         /* n<0 */
//         if (errno == EAGAIN || errno == EWOULDBLOCK) break;
//         if (errno == EINTR) continue;
//         close(fd); g_channels.erase(fd); return;
//     }
// }

// /* ---------- 定时器：踢掉 10 s 无数据连接 ---------- */
// static void onTimer(EventLoop* loop) {
//     uint64_t one;
//     if (read(createTimer(), &one, sizeof(one)) < 0) { /* consume timerfd */
//         /* do nothing */
//     }
//     static time_t lastCheck = time(nullptr);
//     time_t now = time(nullptr);
//     if (now - lastCheck >= 10) { /* 每 10 s 扫描一次 */
//         for (auto& [fd, ch] : g_channels) {
//             if (fd != listen_fd) { /* 简单示例：直接踢，业务层可扩展 */
//                 close(fd);
//             }
//         }
//         g_channels.clear();
//         lastCheck = now;
//     }
// }

// /* ---------- main ---------- */

// int main(int argc, char* argv[]) {
//     signal(SIGINT, sigint);
//     int port = argc >= 2 ? atoi(argv[1]) : 7777;
//     listen_fd = createListen(port);

//     EventLoop loop;
//     Channel listenCh(&loop, listen_fd);
//     listenCh.enableReading();
//     listenCh.readCallback = [&loop]() {
//         while (true) {
//             int cfd = accept4(listen_fd, nullptr, nullptr, SOCK_CLOEXEC);
//             if (cfd == -1) {
//                 if (errno == EAGAIN || errno == EWOULDBLOCK) break;
//                 if (errno == EINTR) continue;
//                 die("accept4");
//             }
//             setNonblock(cfd);
//             auto ch = std::make_unique<Channel>(&loop, cfd);
//             ch->enableReading();
//             ch->readCallback = [ch_ptr = ch.get()]() { onMessage(ch_ptr); };
//             g_channels.emplace(cfd, std::move(ch));
//         }
//     };

//     int timer_fd = createTimer();
//     Channel timerCh(&loop, timer_fd);
//     timerCh.enableReading();
//     timerCh.readCallback = [&loop]() { onTimer(&loop); };

//     std::cout << "Reactor single-thread epoll server listening on :" << port << std::endl;
//     while (g_running) loop.loop();
//     std::cout << "SIGINT caught, exit gracefully." << std::endl;
//     close(listen_fd);
//     return 0;
// }

// reactor_day11.cpp
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

// ===== 简单日志（生产可以换成 spdlog / glog 等） =====
#define LOG_INFO(msg) std::cout << "[INFO] " << msg << std::endl
#define LOG_ERROR(msg) \
    std::cerr << "[ERROR] " << msg << " errno=" << errno \
              << " (" << strerror(errno) << ")" << std::endl

// 工具函数：设置非阻塞
int setNonBlocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1) return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1) return -1;
    return 0;
}

class EventLoop; // 前向声明

// ===== 11.2 Channel：fd + 关注事件 + 回调 =====
class Channel {
public:
    using Callback = std::function<void()>;

    Channel(EventLoop* loop, int fd)
        : loop_(loop), fd_(fd), events_(0), revents_(0), inEpoll_(false) {}

    int fd() const { return fd_; }
    uint32_t events() const { return events_; }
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

    // 由 EventLoop 调用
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

// ===== 11.2 Poller：epoll 封装（ET 模式） =====
class Poller {
public:
    Poller() : epfd_(::epoll_create1(EPOLL_CLOEXEC)), events_(kInitEventSize) {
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
            if (errno != EINTR) LOG_ERROR("epoll_wait failed");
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

// ===== 11.2 EventLoop：Reactor 主循环 =====
class EventLoop {
public:
    EventLoop() : quit_(false) {}

    void loop() {
        LOG_INFO("EventLoop start");
        while (!quit_) {
            std::vector<Channel*> activeChannels;
            poller_.poll(10000, activeChannels);  // 10s 超时
            for (Channel* ch : activeChannels) {
                ch->handleEvent();
            }
        }
        LOG_INFO("EventLoop exit");
    }

    void quit() { quit_ = true; }
    void updateChannel(Channel* ch) { poller_.updateChannel(ch); }
    void removeChannel(Channel* ch) { poller_.removeChannel(ch); }

private:
    bool quit_;
    Poller poller_;
};

// Channel 的 event 变更接口实现（依赖 EventLoop）
void Channel::enableReading() {
    events_ |= EPOLLIN | EPOLLPRI | EPOLLET;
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

// ===== 11.3 Heartbeat：timerfd + Channel + 1s 心跳 =====
class Heartbeat {
public:
    explicit Heartbeat(EventLoop* loop)
        : loop_(loop),
          tfd_(::timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC)),
          ch_(loop, tfd_) {
        if (tfd_ < 0) {
            LOG_ERROR("timerfd_create failed");
            std::exit(1);
        }

        struct itimerspec spec;
        memset(&spec, 0, sizeof(spec));
        spec.it_value.tv_sec = 1;      // 首次 1s 后
        spec.it_interval.tv_sec = 1;   // 每 1s 触发一次
        if (::timerfd_settime(tfd_, 0, &spec, nullptr) == -1) {
            LOG_ERROR("timerfd_settime failed");
            std::exit(1);
        }

        ch_.setReadCallback([this]() { handleRead(); });
        ch_.setErrorCallback([this]() { LOG_ERROR("heartbeat error"); });
        ch_.enableReading();
    }

    ~Heartbeat() { ::close(tfd_); }

private:
    void handleRead() {
        uint64_t exp = 0;
        ssize_t n = ::read(tfd_, &exp, sizeof(exp));
        if (n != sizeof(exp)) {
            LOG_ERROR("read timerfd failed");
            return;
        }
        LOG_INFO("heartbeat tick, exp=" << exp);
    }

    EventLoop* loop_;
    int tfd_;
    Channel ch_;
};

// ===== TcpConnection：accept 后的每个连接对象 =====
// 实现：accept -> read -> decode -> compute -> encode -> send
class TcpConnection : public std::enable_shared_from_this<TcpConnection> {
public:
    TcpConnection(EventLoop* loop, int fd)
        : loop_(loop), fd_(fd), ch_(loop, fd) {
        ch_.setReadCallback([this]() { handleRead(); });
        ch_.setCloseCallback([this]() { handleClose(); });
        ch_.setErrorCallback([this]() { handleError(); });
        ch_.enableReading();
    }

    ~TcpConnection() { ::close(fd_); }

private:
    // ET 模式读：一直读到 EAGAIN
    void handleRead() {
        char buf[4096];
        while (true) {
            ssize_t n = ::read(fd_, buf, sizeof(buf));
            if (n > 0) {
                // === decode ===
                std::string req(buf, buf + n);

                // === compute：简单业务 —— 小写转大写 ===
                for (char& c : req) {
                    if ('a' <= c && c <= 'z')
                        c = static_cast<char>(c - 'a' + 'A');
                }

                // === encode/send ===
                const char* data = req.data();
                size_t left = req.size();
                while (left > 0) {
                    ssize_t wn = ::write(fd_, data, left);
                    if (wn > 0) {
                        left -= wn;
                        data += wn;
                    } else if (wn == -1 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                        // 简化：这里直接丢弃剩余数据，生产中应该挂在输出缓冲区并关注 EPOLLOUT
                        LOG_ERROR("send buffer full, drop remaining");
                        left = 0;
                    } else if (wn == -1 && errno == EINTR) {
                        continue;
                    } else {
                        LOG_ERROR("write error");
                        handleClose();
                        return;
                    }
                }
            } else if (n == 0) {  // 对端关闭
                LOG_INFO("peer closed fd=" << fd_);
                handleClose();
                return;
            } else {              // n < 0
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    // ET + 非阻塞：数据读完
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
        LOG_INFO("connection closed fd=" << fd_);
    }

    void handleError() { LOG_ERROR("connection error fd=" << fd_); }

    EventLoop* loop_;
    int fd_;
    Channel ch_;
};

// ===== TcpServer：负责 listen/accept，创建 TcpConnection =====
class TcpServer {
public:
    TcpServer(EventLoop* loop, const std::string& ip, uint16_t port)
        : loop_(loop),
          listenfd_(::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0)),
          ch_(loop, listenfd_) {
        if (listenfd_ < 0) {
            LOG_ERROR("socket create failed");
            std::exit(1);
        }

        int opt = 1;
        ::setsockopt(listenfd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

        struct sockaddr_in addr;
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

        LOG_INFO("TcpServer listen on " << ip << ":" << port);
    }

    ~TcpServer() { ::close(listenfd_); }

private:
    void handleAccept() {
        while (true) {
            sockaddr_in peer;
            socklen_t len = sizeof(peer);
            int connfd = ::accept4(
                listenfd_, (sockaddr*)&peer, &len, SOCK_NONBLOCK | SOCK_CLOEXEC);
            if (connfd < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    // ET：accept 完成
                    break;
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

            // 建立连接对象（这里简单存在 map，不做回收）
            auto conn = std::make_shared<TcpConnection>(loop_, connfd);
            conns_[connfd] = conn;
        }
    }

    EventLoop* loop_;
    int listenfd_;
    Channel ch_;
    std::map<int, std::shared_ptr<TcpConnection>> conns_;
};

// ===== main：启动 EventLoop / Heartbeat / TcpServer =====
int main() {
    EventLoop loop;

    Heartbeat hb(&loop);                // 11.3 timerfd 心跳
    TcpServer server(&loop, "0.0.0.0", 8080);  // 11.1 + 11.2

    loop.loop();
    return 0;
}
