# 编译器设置
CXX = g++
CXXFLAGS = -g -std=c++11 -Wall -Wextra -pthread

# 源文件列表（mymuduo库文件）
MUDUO_SRCS = Acceptor.cc Buffer.cc Channel.cc CurrentThread.cc DefaultPoller.cc \
              EPollPoller.cc EventLoop.cc EventLoopThread.cc EventLoopThreadPool.cc \
              InetAddress.cc Logger.cc Poller.cc Socket.cc TcpConnection.cc \
              TcpServer.cc Thread.cc Timestamp.cc
MUDUO_OBJS = $(MUDUO_SRCS:.cc=.o)

# 测试服务器源文件
TEST_SERVER_SRC = testServer.cc
TEST_SERVER_OBJ = $(TEST_SERVER_SRC:.cc=.o)

# 目标可执行文件
TARGET = testServer

# 默认目标
all: $(TARGET)

# 测试服务器
testServer: $(MUDUO_OBJS) $(TEST_SERVER_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $(MUDUO_OBJS) $(TEST_SERVER_OBJ) -pthread

# 编译所有源文件为对象文件
%.o: %.cc
	$(CXX) $(CXXFLAGS) -c $< -o $@

# 清理
clean:
	rm -f *.o $(TARGET)

# 伪目标
.PHONY: all clean