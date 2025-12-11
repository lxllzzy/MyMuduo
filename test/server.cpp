#include <iostream>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <cstring>
#include <unistd.h>


int main() {
    int listenfd = socket(AF_INET, SOCK_STREAM, 0);
    if (listenfd < 0) {
        perror("socker error");
        return -1;
    }

    int opt = 1;
    setsockopt(listenfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(int));

    struct sockaddr_in serveraddr;
    memset(&serveraddr, 0, sizeof(serveraddr));
    serveraddr.sin_family = AF_INET;
    serveraddr.sin_port = htons(8888);
    serveraddr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (-1 == bind(listenfd, (const sockaddr*)&serveraddr, sizeof(serveraddr))) {
        perror("socker error");
        close(listenfd);
        return -1;
    }

    if (-1 == listen(listenfd, 128)) {
        perror("listen error");
        close(listenfd);
        return -1;
    }

    std::cout << "Echo server listening on 0.0.0.0:8888...\n";

    while (true) {
        struct sockaddr_in clientaddr;
        socklen_t clientLen = sizeof(clientaddr);

        int connfd = accept(listenfd, (struct sockaddr*)&clientaddr, &clientLen);

        if (connfd < 0) {
            perror("accept error");
            continue;
        }

        char client_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &clientaddr.sin_addr, client_ip, sizeof(client_ip));
        std::cout << "New connection from " << client_ip << ":" 
                  << ntohs(clientaddr.sin_port) << "\n";
        
        char buf[1024] = {0};
        while (true) {
            ssize_t n = recv(connfd, buf, 1024, 0);
            if (n <= 0) {
                if (n == 0) {
                    std::cout << "Client closed connection\n";
                }
                else {
                    perror("read");
                }
                break;
            }

            std::string recvd(buf, static_cast<size_t>(n));
            std::cout << "Received (" << n << " bytes): " << recvd << std::endl;
            if (send(connfd, buf, n, 0) != n) {
                perror("write error");
                break;
            }
        }
        close(connfd);
        std::cout << "Connection closed\n";
    }
    close(listenfd);
    return 0;
}