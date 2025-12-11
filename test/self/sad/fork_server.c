#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <signal.h>
#include <sys/wait.h>

#define PORT 8080

// 信号处理函数：回收僵尸进程
void wait_child(int signo) {
    // 使用 while + WNOHANG 是为了尽可能多地回收子进程
    // 防止多个子进程同时结束时，信号合并导致漏回收
    while (waitpid(-1, NULL, WNOHANG) > 0);
}

int main(int argc, char* argv) {
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) {
        perror("socket error");
        exit(0);
    }

    int opt = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));


    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(lfd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        perror("bind error");
        close(lfd);
        exit(0);
    }

    if (listen(lfd, 128) < 0) {
        perror("listen error");
        exit(0);
    }

    struct sigaction act;
    act.sa_handler = wait_child;
    sigemptyset(&act.sa_mask);
    act.sa_flags = 0;
    sigaction(SIGCHLD, &act, NULL);

    printf("Multi-process Server Listening on port %d...\n", PORT);

    struct sockaddr_in cli_addr;
    socklen_t cli_len = sizeof(cli_addr);

    while (1) {
        int cfd = accept(lfd, (struct sockaddr*)&cli_addr, &cli_len);
        if (cfd < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("accept error");
            continue;
        }

        char client_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &cli_addr.sin_addr, client_ip, sizeof(client_ip));
        printf("New Client connected: IP=%s, Port=%d\n", client_ip, ntohs(cli_addr.sin_port));
         
        pid_t pid = fork();
        if (pid < 0) {
            perror("fork error");
            close(cfd);
            continue;
        }
        else if (pid == 0) {
            close(lfd);
            char buf[1024] = {0};
            while (1) {
                memset(buf, 0, sizeof(buf) - 1);
                int n = read(cfd, buf, sizeof(buf) - 1);

                if (n < 0) {
                    perror("read error");
                    break;
                }
                else if (n == 0) {
                    printf("Client %s closed connection.\n", client_ip);
                    break;
                }
                printf("Recv from %s: %s\n", client_ip, buf);
                write(cfd, buf, n);
            }
            close(cfd);
            exit(0);
        } 
        else {
            close(cfd);

        }
    }
    close(lfd);
    return 0;
}