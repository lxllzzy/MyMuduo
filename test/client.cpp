#include <iostream>
#include <cstring>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>

int main(int argc, char *argv[]) {
    if (argc != 3) {
        std::cerr << "Usage: " << argv[0] << " <server_ip> <port>\n";
        return -1;
    }

    int sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd < 0) {
        perror("socket error");
        return -1;
    }

    struct sockaddr_in serveraddr;
    memset(&serveraddr, 0, sizeof(serveraddr));
    serveraddr.sin_family = AF_INET;
    serveraddr.sin_port = htons(atoi(argv[2]));

    if (inet_pton(AF_INET, argv[1], &serveraddr.sin_addr) <= 0) {
        perror("inet_pton");
        close(sockfd);
        return -1;
    }

    if (connect(sockfd, (struct sockaddr*)&serveraddr, sizeof(serveraddr)) < 0) {
        perror("connect");
        close(sockfd);
        return -1;
    }
    std::cout << "Connected to server\n";

    char send_line[1024] = {0};
    char recv_line[1024] = {0};
    while (fgets(send_line, 1024, stdin) != nullptr) {
        if (write(sockfd, send_line, strlen(send_line)) < 0) {
            perror("write error");
            break;
        }

        ssize_t n = read(sockfd, recv_line, sizeof(recv_line));
        if (n <= 0) {
            perror("read");
            break;
        }
        recv_line[n] = '\0';
        std::cout << "Echo: " << recv_line;
    }
    close(sockfd);
    return 0;
}