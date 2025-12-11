#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>

#define MAXCLIENTS  FD_SETSIZE
int main(int argc, char *argv[]) {
    int lfd;
    struct sockaddr_in serv;
    int opt = 1;

    lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) { perror("socket"); return 1; }

    if (setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        perror("setsockopt"); close(lfd); return 1;
    }

    memset(&serv, 0, sizeof(serv));
    serv.sin_family = AF_INET;
    serv.sin_addr.s_addr = htonl(INADDR_ANY);
    serv.sin_port = htons(8080);

    if (bind(lfd, (struct sockaddr*)&serv, sizeof(serv)) < 0) {
        perror("bind"); close(lfd); return 1;
    }
    if (listen(lfd, 128) < 0) { perror("listen"); close(lfd); return 1; }

    int clients[MAXCLIENTS];
    for (int i = 0; i < MAXCLIENTS; ++i) clients[i] = -1;

    fd_set allset, rset;
    FD_ZERO(&allset);
    FD_SET(lfd, &allset);
    FD_SET(STDIN_FILENO, &allset);
    int maxfd = (lfd > STDIN_FILENO) ? lfd : STDIN_FILENO;

    printf("server listening on 0.0.0.0:8080\n");

    while (1) {
        rset = allset;
        int nready = select(maxfd + 1, &rset, NULL, NULL, NULL);
        if (nready < 0) {
            if (errno == EINTR) continue;
            perror("select");
            break;
        }

        // new connection
        if (FD_ISSET(lfd, &rset)) {
            struct sockaddr_in cli;
            socklen_t len = sizeof(cli);
            int cfd = accept(lfd, (struct sockaddr*)&cli, &len);
            if (cfd < 0) { perror("accept"); }
            else {
                char ip[INET_ADDRSTRLEN];
                inet_ntop(AF_INET, &cli.sin_addr, ip, sizeof(ip));
                printf("new client ip=%s port=%d\n", ip, ntohs(cli.sin_port));
                // add to clients
                int i;
                for (i = 0; i < MAXCLIENTS; ++i) {
                    if (clients[i] < 0) { clients[i] = cfd; break; }
                }
                if (i == MAXCLIENTS) {
                    fprintf(stderr, "too many clients\n"); close(cfd);
                } else {
                    FD_SET(cfd, &allset);
                    if (cfd > maxfd) maxfd = cfd;
                }
            }
            if (--nready <= 0) continue;
        }

        // stdin -> broadcast to clients
        if (FD_ISSET(STDIN_FILENO, &rset)) {
            char line[1024];
            if (fgets(line, sizeof(line), stdin) == NULL) {
                // EOF on stdin: shutdown server
                printf("stdin closed, exiting\n");
                break;
            }
            size_t len = strlen(line);
            for (int i = 0; i < MAXCLIENTS; ++i) {
                if (clients[i] >= 0) {
                    ssize_t sent = 0;
                    while (sent < (ssize_t)len) {
                        ssize_t w = write(clients[i], line + sent, len - sent);
                        if (w <= 0) { perror("write to client"); close(clients[i]); FD_CLR(clients[i], &allset); clients[i] = -1; break; }
                        sent += w;
                    }
                }
            }
            if (--nready <= 0) continue;
        }

        // check client fds
        for (int i = 0; i < MAXCLIENTS && nready > 0; ++i) {
            int fd = clients[i];
            if (fd < 0) continue;
            if (FD_ISSET(fd, &rset)) {
                char buf[1024];
                ssize_t n = read(fd, buf, sizeof(buf));
                if (n < 0) {
                    perror("read from client"); close(fd); FD_CLR(fd, &allset); clients[i] = -1;
                } else if (n == 0) {
                    printf("client closed fd=%d\n", fd); close(fd); FD_CLR(fd, &allset); clients[i] = -1;
                } else {
                    // print and echo back to that client
                    fwrite(buf, 1, (size_t)n, stdout);
                    fflush(stdout);
                    ssize_t sent = 0;
                    while (sent < n) {
                        ssize_t w = write(fd, buf + sent, (size_t)(n - sent));
                        if (w < 0) { perror("write"); close(fd); FD_CLR(fd, &allset); clients[i] = -1; break; }
                        sent += w;
                    }
                }
                --nready;
            }
        }
    }

    // cleanup
    for (int i = 0; i < MAXCLIENTS; ++i) if (clients[i] >= 0) close(clients[i]);
    close(lfd);
    return 0;
}