cmake_minimum_required(VERSION 3.10)
project(echo)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_FLAGS "-g -O0 -Wall")

# 头文件
include_directories(/usr/local/include)

# 可执行文件
add_executable(server server.cc)
add_executable(client client.cc)

# 链接库
target_link_libraries(server muduo_net muduo_base pthread)
target_link_libraries(client muduo_net muduo_base pthread)