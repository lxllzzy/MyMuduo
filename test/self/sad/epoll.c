#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <sys/epoll.h>
#include <signal.h>

#define PORT 8080
#define MAX_EVENTS 1024  // 单次 epoll_wait 返回的最大事件数
#define BUF_SIZE 2

void setNoblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1) {
        perror("fcntl F_GETFL error");
        return;
    }
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1) {
        perror("fcntl F_SETFL error");
    }
}

int main() {
    signal(SIGPIPE, SIG_IGN);

    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) {
        perror("socket error");
        return 1;
    }

    int opt = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_port = htons(PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(lfd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        perror("bind error");
        close(lfd);
        return 1;
    }

    if (listen(lfd, 128) < 0) {
        perror("listen error");
        close(lfd);
        return 1;
    } 

    int epfd = epoll_create1(0);
    if (epfd < 0) {
        perror("epoll_create1 error");
        close(lfd);
        return 1;
    }
    struct epoll_event ev;
    ev.events = EPOLLIN;
    ev.data.fd = lfd;

    if (epoll_ctl(epfd, EPOLL_CTL_ADD, lfd, &ev) < 0) {
        perror("epoll_ctl:listen_sock error");
        close(lfd);
        close(epfd);
        return 1;
    }

    struct epoll_event events[MAX_EVENTS];

    printf("Epoll Server running on port %d...\n", PORT);
    
    while (1) {
        int nready = epoll_wait(epfd, events, MAX_EVENTS, -1);

        if (nready < 0) {
            perror("epoll_wait error");
            break;
        }

        for (int i = 0; i < nready; ++i) {
            int active_id = events[i].data.fd;
            if (active_id == lfd) {
                struct sockaddr_in cliaddr;
                socklen_t len = sizeof(cliaddr);
                int cfd = accept(lfd, (struct sockaddr*)&cliaddr, &len);

                if (cfd < 0) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        continue;
                    }
                    perror("accept error");
                    continue;
                }

                char ip[INET_ADDRSTRLEN];
                inet_ntop(AF_INET, &cliaddr.sin_addr, ip, sizeof(ip));
                printf("New Client: %s:%d (fd=%d)\n", ip, ntohs(cliaddr.sin_port), cfd);
                setNoblock(cfd);

                struct epoll_event event;
                // event.events = EPOLLIN;
                event.events = EPOLLIN | EPOLLET;
                event.data.fd = cfd;
                if (epoll_ctl(epfd, EPOLL_CTL_ADD, cfd, &event) < 0) {
                    perror("epoll_ctl: add client error");
                    close(cfd);
                }
            }
            else if (events[i].events & EPOLLIN) {
                // char buf[BUF_SIZE] = {0};
                // ssize_t n = read(active_id, buf, sizeof(buf) - 1);

                // if (n < 0) {
                //     if (errno != EAGAIN && errno != EWOULDBLOCK) {
                //         perror("read error");
                //         epoll_ctl(epfd, EPOLL_CTL_DEL, active_id, NULL);
                //         close(active_id);
                //     }
                // }
                // else if (n == 0) {
                //     printf("Client fd=%d disconnected\n", active_id);
                //     epoll_ctl(epfd, EPOLL_CTL_DEL, active_id, NULL);
                //     close(active_id);
                // }
                // else {
                //     printf("Recv from fd=%d: %s\n", active_id, buf);
                //     write(active_id, buf, n);
                // }
                while (1) {
                    char buf[BUF_SIZE] = {0};
                    ssize_t n = read(active_id, buf, sizeof(buf) - 1);

                    if (n > 0) {
                        // 读到了数据
                        printf("  -> Read %ld bytes: %s\n", n, buf);
                        write(active_id, buf, n);
                    }
                    else if (n == 0) {
                        // 客户端断开
                        printf("Client fd=%d disconnected\n", active_id);
                        epoll_ctl(epfd, EPOLL_CTL_DEL, active_id, NULL);
                        close(active_id);
                        break; // 退出 while
                    }
                    else { // n < 0
                        // ---------------------------------------------------------
                        // 【修改点 3】 判断 EAGAIN，这是缓冲区读空的标志
                        // ---------------------------------------------------------
                        if (errno == EAGAIN || errno == EWOULDBLOCK) {
                            printf("  -> Buffer drained (EAGAIN). Stop reading.\n");
                            break; // 数据读完了，跳出 while，等待下次通知
                        }
                        else if (errno == EINTR) {
                            continue; // 被打断，继续读
                        }
                        else {
                            perror("read error");
                            epoll_ctl(epfd, EPOLL_CTL_DEL, active_id, NULL);
                            close(active_id);
                            break;
                        }
                    }
                }
            }
        }
    }
    close(lfd);
    close(epfd);
    return 0;
}