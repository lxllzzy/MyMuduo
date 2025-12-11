#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <signal.h>

// 定义默认端口和缓冲区大小
#define DEFAULT_PORT 8080
#define BUF_SIZE 1024
#define INET_ADDRSTRLEN 16 

// 定义传递给子线程的结构体
typedef struct {
    int cfd;                 // 客户端 socket fd
    struct sockaddr_in cliaddr; // 客户端地址信息
} client_info_t;

// 线程处理函数声明
void* client_worker(void *arg);

int main(int argc, char *argv[]) {
    // 1. 忽略 SIGPIPE 信号 (生产环境必须！)
    // 防止客户端突然断开时，服务器写入导致整个进程崩溃
    signal(SIGPIPE, SIG_IGN);

    int port = (argc > 1) ? atoi(argv[1]) : DEFAULT_PORT;
    
    // 2. 创建监听 Socket
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) { perror("socket error"); return 1; }

    // 3. 设置端口复用
    int opt = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    // 4. 绑定地址
    struct sockaddr_in srv_addr = {0};
    srv_addr.sin_family = AF_INET;
    srv_addr.sin_port = htons(port);
    srv_addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(lfd, (struct sockaddr*)&srv_addr, sizeof(srv_addr)) < 0) {
        perror("bind error"); close(lfd); return 1;
    }

    // 5. 监听
    if (listen(lfd, 128) < 0) {
        perror("listen error"); close(lfd); return 1;
    }

    printf("Multi-threaded Server running on port %d...\n", port);

    // 6. 初始化线程属性：设置线程分离 (Detached)
    // 这样线程结束后会自动回收资源，无需主线程 join
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);

    struct sockaddr_in cli_addr;
    socklen_t cli_len = sizeof(cli_addr);

    while (1) {
        // 7. 接受连接
        int cfd = accept(lfd, (struct sockaddr*)&cli_addr, &cli_len);
        if (cfd < 0) {
            if (errno == EINTR) continue; // 被信号中断，继续
            perror("accept error");
            continue;
        }

        // 8. 准备线程参数
        // 必须使用 malloc 分配堆内存，不能使用栈变量
        // 否则主线程进入下一次循环会修改栈变量，导致子线程拿到的数据错乱
        client_info_t *info = (client_info_t *)malloc(sizeof(client_info_t));
        if (info == NULL) {
            perror("malloc error");
            close(cfd);
            continue;
        }
        info->cfd = cfd;
        info->cliaddr = cli_addr;

        // 9. 创建子线程
        pthread_t tid;
        int err = pthread_create(&tid, &attr, client_worker, info);
        if (err != 0) {
            fprintf(stderr, "pthread_create error: %s\n", strerror(err));
            close(cfd);
            free(info); // 创建失败要记得释放内存
            continue;
        }
        // 线程创建成功，info 的内存管理权移交给子线程
    }

    // 销毁属性锁
    pthread_attr_destroy(&attr);
    close(lfd);
    return 0;
}

// 子线程工作函数
void* client_worker(void *arg) {
    // 接管参数的所有权
    client_info_t *info = (client_info_t *)arg;
    int cfd = info->cfd;
    
    // 获取 IP 字符串
    char ip[INET_ADDRSTRLEN] = "";
    inet_ntop(AF_INET, &info->cliaddr.sin_addr, ip, sizeof(ip));
    int port = ntohs(info->cliaddr.sin_port);
    
    printf("Thread 0x%lx handling client: %s:%d\n", pthread_self(), ip, port);

    // 此时结构体里的数据已经取出来了，info 可以释放了
    // 也可以最后释放，看具体需求
    free(info); 

    char buf[BUF_SIZE];
    while (1) {
        // 每次读取前清空缓冲区，防止残留
        // memset(buf, 0, sizeof(buf)); 
        
        // 读取数据
        ssize_t n = read(cfd, buf, sizeof(buf) - 1); // 预留一个位置给 \0

        if (n < 0) {
            perror("read error");
            break;
        } else if (n == 0) {
            printf("Client %s:%d disconnected.\n", ip, port);
            break;
        }

        // 安全处理：添加字符串结束符
        buf[n] = '\0';
        printf("[%s:%d]: %s\n", ip, port, buf);

        // 回射数据
        ssize_t ret = write(cfd, buf, n);
        if (ret < 0) {
            perror("write error"); // 可能是对方已经断开了
            break;
        }
    }

    // 资源回收
    close(cfd);
    // pthread_exit(NULL); // 函数返回隐含了 pthread_exit
    return NULL;
}