#include <muduo/net/TcpServer.h>
#include <muduo/net/EventLoop.h>
#include <muduo/base/Logging.h>
#include <iostream>

using namespace muduo;
using namespace muduo::net;

class EchoServer
{
public:
  EchoServer(EventLoop* loop, const InetAddress& listenAddr)
    : server_(loop, listenAddr, "EchoServer")
  {
    // 注册连接回调函数 (建立连接/断开连接时调用)
    server_.setConnectionCallback(
        std::bind(&EchoServer::onConnection, this, _1));
    
    // 注册消息回调函数 (收到数据时调用)
    server_.setMessageCallback(
        std::bind(&EchoServer::onMessage, this, _1, _2, _3));
  }

  void start()
  {
    server_.start();
  }

private:
  // 当有新连接或连接断开时，muduo 会调用这个函数
  void onConnection(const TcpConnectionPtr& conn)
  {
    LOG_INFO << "EchoServer - " << conn->peerAddress().toIpPort() << " -> "
             << conn->localAddress().toIpPort() << " is "
             << (conn->connected() ? "UP" : "DOWN");
  }

  // 当 Buffer 中有数据可读时，muduo 会调用这个函数
  void onMessage(const TcpConnectionPtr& conn,
                 Buffer* buf,
                 Timestamp time)
  {
    string msg(buf->retrieveAllAsString()); // 取出数据
    LOG_INFO << conn->name() << " echo " << msg.size() << " bytes, "
             << "data received at " << time.toString();
    conn->send(msg); // 回显数据
  }

  TcpServer server_;
};

int main()
{
  LOG_INFO << "pid = " << getpid();
  EventLoop loop;
  InetAddress listenAddr(8888);
  EchoServer server(&loop, listenAddr);
  
  server.start(); // 启动监听
  loop.loop();    // 开始事件循环 (epoll_wait)
  return 0;
}