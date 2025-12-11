#include <stdio.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>
#include "wrap.h"

void free_process(int sig) {
    pid_t pid;
    while (1) {
        pid = waitpid(-1, NULL, WNOHANG);
        if (pid <= 0) {
            break;
        }
        else {
            printf("child pid =%d\n",pid);
        }
    }
}

int main(int argc, char *argv[]) {
    signal(SIGCHLD, free_process);
    int lfd = tcp4bind(8080, NULL);
    Listen(lfd, 128);
    struct sockaddr_in clientaddr;
    socklen_t len = sizeof(clientaddr);
    while (1) {
        char ip[16] = "";
        int cfd = Accept(lfd, (struct sockaddr*)&clientaddr, &len);
        printf("new client ip=%s port=%d\n",inet_ntop(AF_INET,&clientaddr.sin_addr.s_addr,ip,16),
				ntohs(clientaddr.sin_port));
        pid_t pid;
        pid = fork();
        if (pid < 0) {
            perror("");
            exit(0);
        }
        else if (pid == 0) {
            close(lfd);
            //不加while(1)，客户端关闭服务端循环
            while (1) {
                char buf[1024] = "";
                int n = read(cfd, buf, 1024);
                if (n < 0) {
                    perror("");
                    close(cfd);
                    // break;
                    _exit(1);
                }
                else if (n == 0) {
                    printf("client close\n");
                    close(cfd);
                    _exit(0);
                    // break;
                }
                else {
                    // printf("%s\n",buf);
                    // write(cfd,buf,n);
                    //安全打印收到的数据
                    fwrite(buf, 1, (size_t)n, stdout);
                    fflush(stdout);
                    // 完整发送循环
                    ssize_t sent = 0;
                    while (sent < n) {
                        ssize_t w = write(cfd, buf + sent, (size_t)(n - sent));
                        if (w < 0) { perror("write"); close(cfd); _exit(1); }
                        sent += w;
                    }
                }
            }
            for (;;) {
                fd_set rset;
                FD_ZERO(&rset);
                FD_SET(cfd, &rset);
                 FD_SET(STDIN_FILENO, &rset);
                 int maxfd = (cfd > STDIN_FILENO) ? cfd : STDIN_FILENO;
                 int nready = select(maxfd + 1, &rset, NULL, NULL, NULL);
                 if (nready < 0) {
                     if (errno == EINTR) continue;
                     perror("select");
                     close(cfd);
                     _exit(1);
                 }
                 // 来自客户端的数据
                 if (FD_ISSET(cfd, &rset)) {
                     char buf[1024];
                     ssize_t n = read(cfd, buf, sizeof(buf));
                     if (n < 0) { perror("read"); close(cfd); _exit(1); }
                     if (n == 0) { printf("client close\n"); close(cfd); _exit(0); }
                     fwrite(buf, 1, (size_t)n, stdout);
                     fflush(stdout);
                     // 回显给客户端
                     ssize_t sent = 0;
                     while (sent < n) {
                         ssize_t w = write(cfd, buf + sent, (size_t)(n - sent));
                         if (w < 0) { perror("write"); close(cfd); _exit(1); }
                         sent += w;
                     }
                 }
                 // 来自服务端 stdin 的数据，要发送给客户端
                 if (FD_ISSET(STDIN_FILENO, &rset)) {
                     char sbuf[1024];
                     if (fgets(sbuf, sizeof(sbuf), stdin) == NULL) {
                         // stdin EOF，关闭连接并退出子进程
                         close(cfd);
                         _exit(0);
                     }
                     size_t len = strlen(sbuf);
                     ssize_t sent = 0;
                     while (sent < (ssize_t)len) {
                         ssize_t w = write(cfd, sbuf + sent, (size_t)(len - sent));
                         if (w < 0) { perror("write"); close(cfd); _exit(1); }
                         sent += w;
                     }
                 }
             }
        }
        else {
            close(cfd);

        }
    }

    return 0;
}