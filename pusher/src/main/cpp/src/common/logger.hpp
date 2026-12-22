//
// Created by pengx on 2026/3/6.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_LOGGER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_LOGGER_HPP_

#include <android/log.h>
#include <cstdarg>
#include <sstream>
#include <string>
#include <vector>

enum class LogLevel {
    DEBUG = ANDROID_LOG_DEBUG,
    INFO = ANDROID_LOG_INFO,
    WARN = ANDROID_LOG_WARN,
    ERROR = ANDROID_LOG_ERROR
};

class Logger {
public:
    static Logger tag(const char *str) {
        return Logger(str);
    }

    // ========== 简单单行边框日志 ==========
    void d(const char *msg);

    void i(const char *msg);

    void w(const char *msg);

    void e(const char *msg);

    // ========== 带格式的边框日志 ==========
    template<typename... Args>
    void d_fmt(const char *fmt, Args &&... args) {
        format(LogLevel::DEBUG, fmt, args...);
    }

    template<typename... Args>
    void i_fmt(const char *fmt, Args &&... args) {
        format(LogLevel::INFO, fmt, args...);
    }

    template<typename... Args>
    void w_fmt(const char *fmt, Args &&... args) {
        format(LogLevel::WARN, fmt, args...);
    }

    template<typename... Args>
    void e_fmt(const char *fmt, Args &&... args) {
        format(LogLevel::ERROR, fmt, args...);
    }

    // ========== 多行内容边框日志（流式API） ==========
    // 使用方式: d_box().add("行1").add_fmt("行2: %d", value).print();
    class BoxBuilder {
    public:
        BoxBuilder(const char *tag, LogLevel level) : tag_str(tag), level(level) { }

        // 添加一行内容
        BoxBuilder &add(const std::string &line);

        // 添加多行内容（针对sdp或者xml这种带有换行的内容块）
        BoxBuilder &add_block(const std::string &content);

        // 添加格式化行
        __attribute__((format(printf, 2, 3)))
        BoxBuilder &add_fmt(const char *fmt, ...) {
            va_list args;
            va_start(args, fmt);

            // 先探测所需长度，再按需分配，避免固定缓冲截断
            va_list args_copy;
            va_copy(args_copy, args);
            const int length = vsnprintf(nullptr, 0, fmt, args_copy);
            va_end(args_copy);
            if (length > 0) {
                std::vector<char> buffer(static_cast<size_t>(length) + 1);
                vsnprintf(buffer.data(), buffer.size(), fmt, args);
                add(buffer.data());
            }

            va_end(args);
            return *this;
        }

        // 打印到logcat
        void print() const;

    private:
        const char *tag_str;
        LogLevel level;
        std::vector<std::string> lines;

        std::string build_border(const char *left, const char *fill, const char *right) const {
            std::string border;
            border += left;
            for (int i = 0; i < DEFAULT_WIDTH; ++i) {
                border += fill;
            }
            border += right;
            return border;
        }
    };

    // 构建多行边框
    BoxBuilder box(LogLevel level = LogLevel::INFO);

    BoxBuilder d_box() {
        return box(LogLevel::DEBUG);
    }

    BoxBuilder i_box() {
        return box(LogLevel::INFO);
    }

    BoxBuilder w_box() {
        return box(LogLevel::WARN);
    }

    BoxBuilder e_box() {
        return box(LogLevel::ERROR);
    }

private:
    const char *tag_ptr;
    static constexpr auto DEFAULT_WIDTH = 48;
    static constexpr auto H_LINE = "─";
    static constexpr auto V_LINE = "│";
    static constexpr auto TOP_LEFT = "┌";
    static constexpr auto TOP_RIGHT = "┐";
    static constexpr auto BOTTOM_LEFT = "└";
    static constexpr auto BOTTOM_RIGHT = "┘";

    explicit Logger(const char *str) {
        tag_ptr = str;
    }

    /**
     * 绘制边框
     * @param left 左边框
     * @param fill 填充
     * @param right 右边框
     * @param level 日志级别
     */
    void draw_border(const char *left, const char *fill, const char *right, LogLevel level);

    /**
     * 打印内容
     * @param level 日志级别
     * @param content 内容
     */
    void print_content(LogLevel level, const std::string &content);

    /**
    * 格式化日志行
    * @param level 日志级别
    * @param line 日志内容
    */
    void format_log_line(LogLevel level, const std::string &line);

    /**
     * 打印带边框的日志
     * @param level 日志级别
     * @param content 日志内容
     */
    void print_styled_log(LogLevel level, const std::string &content);

    /**
     * 格式化日志行（按实际长度分配缓冲区，避免长内容被截断）
     * @param level 日志级别
     * @param fmt printf风格格式串
     * @param args 可变参数
     */
    template<typename... Args>
    void format(const LogLevel level, const char *fmt, Args &&... args) {
        // 先探测所需长度，再按需分配，避免固定缓冲截断
        const int length = snprintf(nullptr, 0, fmt, args...);
        if (length <= 0) {
            return;
        }
        std::vector<char> buffer(static_cast<size_t>(length) + 1);
        snprintf(buffer.data(), buffer.size(), fmt, args...);
        print_styled_log(level, buffer.data());
    }
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_LOGGER_HPP_