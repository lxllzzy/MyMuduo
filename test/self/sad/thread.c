#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <arpa/inet.h>

#define DEFAUL_PORT 8080
#define BUF_SIZE 1024
#define INET_ADDRSTRLEN 16

typedef struct {
    int cfd;
    struct sockaddr_in addr;
} client_info_t;

void* client_worker(void* arg);

int main(int argc, char* argv[]) {
    signal(SIGPIPE, SIG_IGN);

    int port = (argc > 1) ? atoi(argv[1]) : DEFAUL_PORT;
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) {
        perror("socket error");
        exit(1);
    }

    int opt = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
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

    printf("Multi-threaded Server running on port %d...\n", port);
    
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);

    struct sockaddr_in cliaddr;
    socklen_t len = sizeof(cliaddr);

    while (1) {
        socklen_t len = sizeof(cliaddr);
        int cfd = accept(lfd, (struct sockaddr*)&cliaddr, &len);
        if (cfd < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("accept error");
            continue;
        }

        client_info_t *info = (client_info_t*)malloc(sizeof(client_info_t));
        if (info == NULL) {
            perror("malloc error");
            close(cfd);
            continue;
        }
        info->cfd = cfd;
        info->addr = cliaddr;

        pthread_t tid;
        int err = pthread_create(&tid, &attr, client_worker, info);
        if (err != 0) {
            perror("pthread_create error");
            close(cfd);
            free(info);
            continue;
        }
    }
    pthread_attr_destroy(&attr);
    close(lfd);
    return 0;

}

void* client_worker(void *arg) {
    client_info_t *info = (client_info_t*)arg;
    int cfd = info->cfd;

    char ip[INET_ADDRSTRLEN] = "";
    inet_ntop(AF_INET, &info->addr.sin_addr, ip, sizeof(ip));
    int port = ntohs(info->addr.sin_port);
    printf("Thread 0x%lx handling client: %s:%d\n", pthread_self(), ip, port);
    free(info);

    char buf[BUF_SIZE];
    while (1) {
        memset(buf, 0, sizeof(buf));

        ssize_t n = read(cfd, buf, sizeof(buf) - 1);
        if (n < 0) {
            perror("read error");
            break;
        }
        else if (n == 0) {
            printf("Client %s:%d disconnected.\n", ip, port);
            break;
        }

        buf[n] = '\0';
        printf("[%s:%d]: %s\n", ip, port, buf);

        ssize_t ret = write(cfd, buf, n);
        if (ret < 0) {
            perror("write error");
            break;
        }
    }
    close(cfd);
    return NULL;
}
