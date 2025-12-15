cmake_minimum_required(VERSION 3.0)
project(mymuduo)

set(LIBRARY_OUTPUT_DIRECTORY ${PROJECT_SOURCE_DIR}/bin)

set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -g -std=c++11")

aux_source_directory(. SRC_LIST)

add_library(mymuduo SHARED ${SRC_LIST})

# 添加测试服务器可执行文件
add_executable(testServer testServer.cc)
target_link_libraries(testServer mymuduo pthread)

# 添加example目录中的测试服务器
add_executable(example_testServe testServer.cc)
target_link_libraries(example_testServer mymuduo pthread)