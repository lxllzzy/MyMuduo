#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <unistd.h>

#define BACKLOG     128
#define MAX_EVENTS  1024
#define BUF_SZ      4096
#define DEFAULT_PORT 7777

/* 工具：设非阻塞 */
static int set_nonblock(int fd) {
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl == -1) return -1;
    return fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

/* 封装：fatal 错误 */
static void die(const char *msg) {
    perror(msg);
    exit(EXIT_FAILURE);
}

/* 处理客户端数据：ET 模式要一次读完 */
static void handle_client(int fd) {
    char buf[BUF_SZ];
    while (1) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n > 0) {
            if (write(fd, buf, n) != n) { /* echo 回去 */
                if (errno != EAGAIN && errno != EWOULDBLOCK)
                    goto close_fd;
            }
            continue;
        }
        if (n == 0) { /* 对端 FIN */
            goto close_fd;
        }
        /* n < 0 */
        if (errno == EAGAIN || errno == EWOULDBLOCK)
            break;          /* ET 读完了 */
        if (errno == EINTR)
            continue;
        /* 其他错误 */
        goto close_fd;
    }
    return;

close_fd:
    close(fd);
}

/* 添加/更新 epoll */
static void epoll_add(int epfd, int fd, uint32_t ev) {
    struct epoll_event ev_struct = { .events = ev, .data.fd = fd };
    if (epoll_ctl(epfd, EPOLL_CTL_ADD, fd, &ev_struct) == -1)
        die("epoll_ctl ADD");
}

int main(int argc, char *argv[]) {
    int port = argc >= 2 ? atoi(argv[1]) : DEFAULT_PORT;

    /* 1. 监听 socket */
    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd == -1) die("socket");

    int opt = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    set_nonblock(listen_fd);

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port   = htons(port),
        .sin_addr.s_addr = INADDR_ANY,
    };
    if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) == -1)
        die("bind");
    if (listen(listen_fd, BACKLOG) == -1)
        die("listen");

    /* 2. 创建 epoll 实例 */
    int epfd = epoll_create1(EPOLL_CLOEXEC);
    if (epfd == -1) die("epoll_create1");

    /* 监听套接字加入 epoll，默认 LT 即可 */
    epoll_add(epfd, listen_fd, EPOLLIN);

    printf("epoll echo server listening on 0.0.0.0:%d\n", port);

    /* 3. 事件循环 */
    struct epoll_event events[MAX_EVENTS];
    for (;;) {
        int nfds = epoll_wait(epfd, events, MAX_EVENTS, -1);
        if (nfds == -1) {
            if (errno == EINTR) continue;
            die("epoll_wait");
        }

        for (int i = 0; i < nfds; ++i) {
            int fd = events[i].data.fd;
            uint32_t ev = events[i].events;

            /* 监听套接字可读 */
            if (fd == listen_fd) {
                while (1) {
                    int cfd = accept(listen_fd, NULL, NULL);
                    if (cfd == -1) {
                        if (errno == EAGAIN || errno == EWOULDBLOCK)
                            break; /* 本次 LT 事件处理完毕 */
                        if (errno == EINTR) continue;
                        die("accept");
                    }
                    set_nonblock(cfd);
                    /* 客户端用 ET 模式，一次读完 */
                    epoll_add(epfd, cfd,
                              EPOLLIN | EPOLLET | EPOLLRDHUP);
                }
                continue;
            }

            /* 客户端事件 */
            if (ev & (EPOLLRDHUP | EPOLLHUP | EPOLLERR)) {
                close(fd);
                continue;
            }
            if (ev & EPOLLIN) {
                handle_client(fd);
            }
        }
    }
    return 0;
}