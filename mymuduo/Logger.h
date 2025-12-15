#pragma once

#include <iostream>
#include <string>

#include "noncopyable.h"


#define LOG_INFO(logmsgFormat, ...) \
    do { \
        Logger &logger = Logger::getInstance(); \
        logger.setLogLevel(INFO); \
        char buf[1024] = {0}; \
        snprintf(buf, 1024, logmsgFormat, ##__VA_ARGS__); \
        logger.log(buf); \
    } while (0)

#define LOG_ERROR(logmsgFormat, ...) \
    do { \
        Logger &logger = Logger::getInstance(); \
        logger.setLogLevel(ERROR); \
        char buf[1024] = {0}; \
        snprintf(buf, 1024, logmsgFormat, ##__VA_ARGS__); \
        logger.log(buf); \
    } while (0)

#define LOG_FATAL(logmsgFormat, ...) \
    do { \
        Logger &logger = Logger::getInstance(); \
        logger.setLogLevel(FATAL); \
        char buf[1024] = {0}; \
        snprintf(buf, 1024, logmsgFormat, ##__VA_ARGS__); \
        logger.log(buf); \
    } while (0)

#ifdef MUDEBUG
#define LOG_DEBUG(logmsgFormat, ...) \
    do { \
        Logger &logger = Logger::getInstance(); \
        logger.setLogLevel(DEBUG); \
        char buf[1024] = {0}; \
        snprintf(buf, 1024, logmsgFormat, ##__VA_ARGS__); \
        logger.log(buf); \
    } while (0)
#else 
    #define LOG_DEBUG(logmsgFormat, ...)
#endif

enum LogLevel {
        INFO,
        ERROR,
        FATAL,
        DEBUG,
};

class Logger : public noncopyable {
public:
    //单例模式只获取一个实例对象
    static Logger& getInstance();
    //设置日志级别
    void setLogLevel(int level);
    //写日志
    void log(std::string msg);

private:
    int logLevel_;
    Logger(){}
};