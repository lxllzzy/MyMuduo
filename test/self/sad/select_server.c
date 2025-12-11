#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <sys/select.h>

#define PORT 8080

int main() {
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    
    struct sockaddr_in srv_addr = {0};
    srv_addr.sin_family = AF_INET;
    srv_addr.sin_port = htons(PORT);
    srv_addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(lfd, (struct sockaddr*)&srv_addr, sizeof(srv_addr)) < 0) {
        perror("bind"); 
        return 1;
    }
    if (listen(lfd, 128) < 0) {
        perror("listen"); 
        return 1;
    }

    fd_set allset, rset;
    FD_ZERO(&allset);
    FD_SET(lfd, &allset);

    int maxfd = lfd;
    int client_fds[FD_SETSIZE]; 
    for (int i = 0; i < FD_SETSIZE; i++) client_fds[i] = -1;
    int max_index = -1; // 数组中当前最大的有效下标

    printf("Select Server listening on port %d...\n", PORT);

    while (1) {
        rset = allset;
        int nready = select(maxfd + 1, &rset, NULL, NULL, NULL);
        if (nready < 0) {
            if (errno == EINTR) continue;
            perror("select error");
            break;
        }

        if (FD_ISSET(lfd, &rset)) {
            struct sockaddr_in addr;
            socklen_t len = sizeof(addr);
            int cfd = accept(lfd, (struct sockaddr*)&addr, &len);
            if (cfd < 0) {
                perror("accept error");
            }
            else {
                char ip[INET_ADDRSTRLEN];
                inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof(ip));
                printf("New client: %s:%d (fd=%d)\n", ip, ntohs(addr.sin_port), cfd);

                int i;
                for (i = 0; i < FD_SETSIZE; ++i) {
                    if (client_fds[i] < 0) {
                        client_fds[i] = cfd;
                        break;
                    }
                }

                if (i == FD_SETSIZE) {
                    fprintf(stderr, "Error: Too many clients, reached FD_SETSIZE\n");
                    close(cfd);
                }
                else {
                    FD_SET(cfd, &allset);
                    if (cfd > maxfd) {
                        maxfd = cfd;
                    }
                    if (i > max_index) max_index = i;
                }
            }

            if (--nready == 0) continue;
        }

        for (int i = 0; i <= max_index; ++i) {
            int sockfd = client_fds[i];
            if (sockfd < 0) {
                continue;
            }

            if (FD_ISSET(sockfd, &rset)) {
                char buf[1024] = {0};
                int n = read(sockfd, buf, sizeof(buf) - 1);

                if (n == 0) {
                    printf("Client (fd=%d) closed connection.\n", sockfd);
                    close(sockfd);
                    FD_CLR(sockfd, &allset);
                    client_fds[i] = -1;
                }
                else if (n < 0) {
                    perror("read error");
                    close(sockfd);
                    FD_CLR(sockfd, &allset);
                    client_fds[i] = -1;
                }
                else {
                    printf("Recv from fd=%d: %s\n", sockfd, buf);
                    write(sockfd, buf, n);
                }
                if (--nready == 0) break;
            }
        }
    }
    close(lfd);
    return 0;
}