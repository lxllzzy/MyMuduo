// #include <stdio.h>
// #include <stdlib.h>
// #include <string.h>
// #include <unistd.h>
// #include <arpa/inet.h>
// #include <sys/socket.h>

// int main() {
//     int s = socket(AF_INET, SOCK_STREAM, 0);
//     struct sockaddr_in srv = {0};
//     srv.sin_family = AF_INET;
//     srv.sin_port = htons(8080);
//     inet_pton(AF_INET, "127.0.0.1", &srv.sin_addr);

//     if (connect(s, (struct sockaddr*)&srv, sizeof(srv)) < 0) { perror("connect"); return 1; }
//     char buf[1024];
//     while (fgets(buf, sizeof(buf), stdin)) {
//         write(s, buf, strlen(buf));
//         ssize_t n = read(s, buf, sizeof(buf));
//         if (n <= 0) break;
//         puts(buf);
//         write(STDOUT_FILENO, buf, n);
//     }
//     close(s);
//     return 0;
// }

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>

int main() {
    // 1. 创建 Socket
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) { perror("socket"); return 1; }

    struct sockaddr_in srv = {0};
    srv.sin_family = AF_INET;
    srv.sin_port = htons(8080);
    if (inet_pton(AF_INET, "127.0.0.1", &srv.sin_addr) <= 0) {
        perror("inet_pton");
        return 1;
    }

    // 2. 连接服务端
    printf("Connecting to 127.0.0.1:8080...\n");
    if (connect(s, (struct sockaddr*)&srv, sizeof(srv)) < 0) { 
        perror("connect failed"); 
        return 1; 
    }
    printf("Connected! Type a message and hit Enter:\n");

    char buf[1024];
    // 3. 循环交互
    while (fgets(buf, sizeof(buf), stdin)) {
        // 发送数据 (注意：fgets 会包含末尾的 \n)
        ssize_t sent = write(s, buf, strlen(buf));
        if (sent < 0) { perror("write error"); break; }

        // 清空缓冲区，防止打印上一次的残留数据
        memset(buf, 0, sizeof(buf)); 

        // 阻塞等待服务端回复
        ssize_t n = read(s, buf, sizeof(buf) - 1); // 预留一个字节给 \0
        
        if (n < 0) {
            perror("read error");
            break;
        } else if (n == 0) {
            printf("Server closed connection.\n");
            break;
        }

        // 关键修复：添加字符串结束符
        buf[n] = '\0'; 
        
        // 打印收到内容
        printf("Received (%zd bytes): %s\n", n, buf);
        // 如果服务端回复不带换行，为了美观可以手动加一个：
        // if (buf[n-1] != '\n') printf("\n");
    }

    close(s);
    return 0;
}