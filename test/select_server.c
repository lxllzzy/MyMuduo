#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define BACKLOG 128
#define BUF_SZ  4096
#define INITIAL_SIZE 16        // pollfd 数组初始长度

/* --------------- 工具 --------------- */
static int set_nonblock(int fd)
{
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl == -1) return -1;
    return fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

/* --------------- 全局 poll 池 --------------- */
static struct pollfd *poll_arr = NULL;
static int poll_max = 0;       // 当前数组长度
static int poll_used = 0;      // 已使用槽位（含 listen_fd）

/* 扩容：2 倍增长 */
static void poll_pool_ensure(void)
{
    if (poll_used < poll_max) return;
    poll_max = poll_max ? poll_max * 2 : INITIAL_SIZE;
    poll_arr = realloc(poll_arr, sizeof(struct pollfd) * poll_max);
    if (!poll_arr) { perror("realloc"); exit(1); }
}

/* 添加 fd（监听 fd 和普通客户端共用） */
static void poll_pool_add(int fd, short events)
{
    poll_pool_ensure();
    poll_arr[poll_used].fd = fd;
    poll_arr[poll_used].events = events;
    poll_arr[poll_used].revents = 0;
    ++poll_used;
}

/* 按下标删除（O(1) 尾部交换） */
static void poll_pool_del(int pos)
{
    if (pos < 0 || pos >= poll_used) return;
    close(poll_arr[pos].fd);                 // 关闭套接字
    poll_arr[pos] = poll_arr[poll_used - 1]; // 尾部搬过来
    --poll_used;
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
        .sin_family = AF_INET,
        .sin_port   = htons(7777),
        .sin_addr.s_addr = INADDR_ANY,
    };
    if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) == -1)
        { perror("bind"); exit(1); }
    if (listen(listen_fd, BACKLOG) == -1)
        { perror("listen"); exit(1); }

    /* 2. 把 listen_fd 放进 poll 池 */
    poll_pool_add(listen_fd, POLLIN);

    printf("poll echo server listening on 0.0.0.0:7777\n");

    /* 3. 主循环 */
    for (;;) {
        int ret = poll(poll_arr, poll_used, -1); // 永久阻塞
        if (ret < 0 && errno == EINTR) continue;
        if (ret < 0) { perror("poll"); exit(1); }

        /* 3.1 先处理监听套接字 */
        if (poll_arr[0].revents & POLLIN) {
            for (;;) {
                int cfd = accept(listen_fd, NULL, NULL);
                if (cfd == -1) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                    if (errno == EINTR) continue;
                    perror("accept"); exit(1);
                }
                set_nonblock(cfd);
                poll_pool_add(cfd, POLLIN);
                printf("accept %d, total clients %d\n", cfd, poll_used - 1);
            }
        }

        /* 3.2 处理客户端（从下标 1 开始） */
        for (int i = 1; i < poll_used; ) {
            int fd = poll_arr[i].fd;
            short revents = poll_arr[i].revents;
            if (revents & (POLLIN | POLLHUP | POLLERR)) {
                char buf[BUF_SZ];
                ssize_t n = read(fd, buf, sizeof(buf));
                if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
                    printf("client %d closed\n", fd);
                    poll_pool_del(i);
                    continue;               // 注意：这里没 ++i
                }
                if (n > 0) write(fd, buf, n); // echo 回去（忽略短写）
            }
            ++i;
        }
    }
    return 0;
}