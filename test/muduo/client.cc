#include <muduo/net/TcpClient.h>
#include <muduo/net/EventLoop.h>
#include <muduo/net/Buffer.h>
#include <iostream>
#include <functional>

using namespace muduo;
using namespace muduo::net;

std::function<void()> g_send;          // 用来把“发数据”注册进 loop

void onConnection(const TcpConnectionPtr& conn)
{
    if (conn->connected())
        std::cout << "Connected to server, you can type now.\n";
    else
        std::cout << "Disconnected.\n";
}

void onMessage(const TcpConnectionPtr&,
               Buffer* buf,
               Timestamp)
{
    std::cout << "Client received echo: " << buf->retrieveAllAsString();
}

// 每帧检查标准输入，非阻塞
void stdinCallback(int fd, void*)
{
    char buf[256];
    ssize_t n = ::read(fd, buf, sizeof buf);
    if (n > 0) {
        std::string line(buf, n);
        if (line == "q\n" || line == "Q\n") {
            g_send = nullptr;
            return;
        }
        if (g_send) g_send();        // 真正发数据
    }
}

int main()
{
    EventLoop loop;
    InetAddress addr("127.0.0.1", 2000);
    TcpClient client(&loop, addr, "EchoClient");

    client.setConnectionCallback(onConnection);
    client.setMessageCallback(onMessage);
    client.connect();

    // 把“发数据” lambda 绑到全局，同时注册 stdin 可读事件
    g_send = [&]{
        if (client.connection() && client.connection()->connected())
            client.connection()->send(line);
    };

    loop.runAfter(0, []{ std::cout << "Input> " << std::flush; });
    loop.runEvery(0.2, []{            // 200 ms 轮询一次键盘
        std::string line;
        if (std::getline(std::cin, line)) {
            if (line == "q") { loop.quit(); return; }
            if (client.connection())
                client.connection()->send(line + "\n");
            std::cout << "Input> " << std::flush;
        }
    });

    loop.loop();                 // 事件循环终于跑起来了
    return 0;
}