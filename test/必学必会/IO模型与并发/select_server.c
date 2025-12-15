#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#define BACKLOG 128
#define BUF_SZ  4096
#define MAX_FD  1024          // select 硬上限

/* --------------- 池子管理 --------------- */
static int                client_arr[MAX_FD];  // 0 表示空位
static inline int  fd_is_used(int fd)          { return client_arr[fd] == 1; }
static inline void add_to_pool(int fd)         { client_arr[fd] = 1; }
static inline void del_from_pool(int fd)       { client_arr[fd] = 0; }

/* --------------- 工具 --------------- */
static int set_nonblock(int fd)
{
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl == -1) return -1;
    return fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

/* --------------- main --------------- */
int main()
{
    /* 1. 监听 socket */
    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd == -1) { perror("socket"); exit(1); }
    set_nonblock(listen_fd);
    int opt = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr = {
        .sin_family      = AF_INET,
        .sin_port        = htons(7777),
        .sin_addr.s_addr = INADDR_ANY,
    };
    if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) == -1)
        { perror("bind"); exit(1); }
    if (listen(listen_fd, BACKLOG) == -1)
        { perror("listen"); exit(1); }

    /* 2. 初始化池子 */
    for (int i = 0; i < MAX_FD; ++i) client_arr[i] = 0;
    client_arr[listen_fd] = 1;        // 监听 fd 占位

    fd_set readfds;
    int    max_fd = listen_fd;

    printf("select echo server listening on 0.0.0.0:7777\n");

    /* 3. 主循环 */
    for (;;) {
        FD_ZERO(&readfds);
        /* 把监听 fd 和全部客户端重新装进集合 */
        for (int fd = 0; fd <= max_fd; ++fd)
            if (fd_is_used(fd))
                FD_SET(fd, &readfds);

        struct timeval tv = {5, 0};
        int nr = select(max_fd + 1, &readfds, NULL, NULL, &tv);
        if (nr == -1 && errno == EINTR) continue;
        if (nr == -1) { perror("select"); exit(1); }
        if (nr == 0) { printf("select timeout, curr max_fd=%d\n", max_fd); continue; }

        /* 3.1 处理新连接 */
        if (FD_ISSET(listen_fd, &readfds)) {
            for (;;) {
                int cfd = accept(listen_fd, NULL, NULL);
                if (cfd == -1) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                    if (errno == EINTR) continue;
                    perror("accept"); exit(1);
                }
                if (cfd >= MAX_FD) { close(cfd); continue; } // 超限
                set_nonblock(cfd);
                add_to_pool(cfd);
                if (cfd > max_fd) max_fd = cfd;
                printf("accept %d, max_fd -> %d\n", cfd, max_fd);
            }
        }

        /* 3.2 处理客户端可读 */
        for (int fd = 0; fd <= max_fd; ++fd) {
            if (fd == listen_fd || !FD_ISSET(fd, &readfds)) continue;

            char buf[BUF_SZ];
            ssize_t n = read(fd, buf, sizeof(buf));
            if (n == 0) {                          // 对端 FIN
                close(fd); del_from_pool(fd);
                /* 更新 max_fd */
                if (fd == max_fd)
                    while (max_fd >= 0 && !fd_is_used(max_fd)) --max_fd;
                continue;
            }
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
                perror("read");
                close(fd); del_from_pool(fd);
                if (fd == max_fd)
                    while (max_fd >= 0 && !fd_is_used(max_fd)) --max_fd;
                continue;
            }
            /* echo 回去（忽略短写，demo 级别） */
            write(fd, buf, n);
        }
    }
    return 0;
}