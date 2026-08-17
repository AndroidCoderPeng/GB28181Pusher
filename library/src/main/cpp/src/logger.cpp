//
// Created by pengx on 2026/3/6.
//

#include "logger.hpp"

void Logger::draw_border(const char *left,
                         const char *fill,
                         const char *right,
                         const LogLevel level) {
    std::string border;
    border += left;
    for (int i = 0; i < DEFAULT_WIDTH; ++i) {
        border += fill;
    }
    border += right;

    print_content(level, border);
}

void Logger::print_content(LogLevel level, const std::string &content) {
    __android_log_print(static_cast<int>(level), tag_ptr, "%s", content.c_str());
}

void Logger::format_log_line(LogLevel level, const std::string &line) {
    std::string s;
    s += V_LINE;
    s += " ";
    s += line;
    print_content(level, s);
}

void Logger::print_styled_log(LogLevel level, const std::string &content) {
    draw_border(TOP_LEFT, H_LINE, TOP_RIGHT, level);
    format_log_line(level, content);
    draw_border(BOTTOM_LEFT, H_LINE, BOTTOM_RIGHT, level);
}

// 简单单行边框
void Logger::d(const char *msg) {
    print_styled_log(LogLevel::DEBUG, msg);
}

void Logger::i(const char *msg) {
    print_styled_log(LogLevel::INFO, msg);
}

void Logger::w(const char *msg) {
    print_styled_log(LogLevel::WARN, msg);
}

void Logger::e(const char *msg) {
    print_styled_log(LogLevel::ERROR, msg);
}

Logger::BoxBuilder &Logger::BoxBuilder::add(const std::string &line) {
    lines.push_back(line);
    return *this;
}

Logger::BoxBuilder &Logger::BoxBuilder::add_block(const std::string &content) {
    std::istringstream stream(content);
    std::string line;
    while (std::getline(stream, line)) {
        lines.push_back(line);
    }
    return *this;
}

void Logger::BoxBuilder::print() const {
    if (lines.empty()) {
        return;
    }

    // 上边框
    const auto upper_border = build_border(TOP_LEFT, H_LINE, TOP_RIGHT);
    __android_log_print(static_cast<int>(level), tag_str, "%s", upper_border.c_str());

    // 内容行
    for (const auto &line : lines) {
        std::string s;
        s += V_LINE;
        s += " ";
        s += line;
        __android_log_print(static_cast<int>(level), tag_str, "%s", s.c_str());
    }

    // 下边框
    const auto lower_border = build_border(BOTTOM_LEFT, H_LINE, BOTTOM_RIGHT);
    __android_log_print(static_cast<int>(level), tag_str, "%s", lower_border.c_str());
}

Logger::BoxBuilder Logger::box(LogLevel level) {
    return {tag_ptr, level};
}
