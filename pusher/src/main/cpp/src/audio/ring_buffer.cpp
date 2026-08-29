//
// Created by pengx on 2026/2/5.
//

#include "ring_buffer.hpp"

#include <algorithm>

RingBuffer::RingBuffer(size_t capacity) : _buffer(capacity), _capacity(capacity) {
}

size_t RingBuffer::write(const uint8_t *data, size_t len) {
    if (!data || len == 0) {
        return 0;
    }

    size_t write_pos = _write_pos.load(std::memory_order_relaxed);
    size_t read_pos = _read_pos.load(std::memory_order_acquire);
    size_t writable = (read_pos > write_pos)
                      ? (read_pos - write_pos - 1) : (_capacity - write_pos + read_pos);

    size_t to_write = std::min(len, writable);
    if (to_write == 0) {
        return 0;
    }

    // 第一段：从write_pos到末尾
    size_t first_part = std::min(to_write, _capacity - write_pos);
    std::memcpy(_buffer.data() + write_pos, data, first_part);

    // 第二段：从开头
    if (first_part < to_write) {
        std::memcpy(_buffer.data(), data + first_part, to_write - first_part);
    }

    _write_pos.store((write_pos + to_write) % _capacity, std::memory_order_release);
    return to_write;
}

size_t RingBuffer::read(uint8_t *data, size_t len) {
    if (!data || len == 0) {
        return 0;
    }

    size_t read_pos = _read_pos.load(std::memory_order_relaxed);
    size_t write_pos = _write_pos.load(std::memory_order_acquire);
    size_t readable = (write_pos >= read_pos)
                      ? (write_pos - read_pos) : (_capacity - read_pos + write_pos);

    size_t to_read = std::min(len, readable);
    if (to_read == 0) {
        return 0;
    }

    // 第一段：从read_pos到末尾
    size_t first_part = std::min(to_read, _capacity - read_pos);
    std::memcpy(data, _buffer.data() + read_pos, first_part);

    // 第二段：从开头
    if (first_part < to_read) {
        std::memcpy(data + first_part, _buffer.data(), to_read - first_part);
    }

    _read_pos.store((read_pos + to_read) % _capacity, std::memory_order_release);
    return to_read;
}

size_t RingBuffer::discard(size_t len) {
    if (len == 0) {
        return 0;
    }
    size_t read_pos = _read_pos.load(std::memory_order_relaxed);
    size_t write_pos = _write_pos.load(std::memory_order_acquire);
    size_t readable = (write_pos >= read_pos)
                      ? (write_pos - read_pos) : (_capacity - read_pos + write_pos);

    size_t to_discard = std::min(len, readable);
    if (to_discard == 0) {
        return 0;
    }

    _read_pos.store((read_pos + to_discard) % _capacity, std::memory_order_release);
    return to_discard;
}

size_t RingBuffer::peek(void *data, size_t len, size_t offset) {
    if (!data || len == 0) {
        return 0;
    }

    size_t read_pos = _read_pos.load(std::memory_order_relaxed);
    size_t write_pos = _write_pos.load(std::memory_order_acquire);

    size_t readable = (write_pos >= read_pos)
                      ? (write_pos - read_pos) : (_capacity - read_pos + write_pos);

    if (readable < offset + len) {
        return 0;  // 数据不够
    }

    // 计算实际读取位置（考虑offset）
    size_t peek_pos = (read_pos + offset) % _capacity;

    // 计算第一段可读取的长度（到缓冲区末尾）
    size_t first_part = std::min(len, _capacity - peek_pos);
    std::memcpy(data, _buffer.data() + peek_pos, first_part);

    if (first_part < len) {
        std::memcpy(static_cast<uint8_t *>(data) + first_part, _buffer.data(), len - first_part);
    }
    return len;
}

size_t RingBuffer::find(const uint8_t *data, size_t len, size_t offset) {
    if (!data || len == 0) {
        return SIZE_MAX;
    }

    size_t read_pos = _read_pos.load(std::memory_order_relaxed);
    size_t write_pos = _write_pos.load(std::memory_order_acquire);
    size_t readable = (write_pos >= read_pos) ? (write_pos - read_pos)
                                              : (_capacity - read_pos + write_pos);

    // 数据不足，无法匹配
    if (readable < offset + len) {
        return SIZE_MAX;
    }

    size_t remaining = readable - offset;
    size_t cur = (read_pos + offset) % _capacity;

    while (remaining >= len) {
        // 第一段连续内存长度（到缓冲区末尾）
        size_t first_part = std::min(remaining, _capacity - cur);

        if (first_part >= len) {
            const uint8_t *base = _buffer.data() + cur;
            size_t scan_limit = first_part - len + 1;

            const uint8_t *ptr = static_cast<const uint8_t *>(std::memchr(base, data[0],
                                                                          scan_limit));
            while (ptr != nullptr) {
                if (std::memcmp(ptr, data, len) == 0) {
                    // 匹配位置相对 read_pos 的偏移
                    return (static_cast<size_t>(ptr - base) + cur) - read_pos;
                }
                ++ptr;
                if (static_cast<size_t>(ptr - base) >= scan_limit) {
                    break;
                }
                ptr = static_cast<const uint8_t *>(
                        std::memchr(ptr, data[0], scan_limit - static_cast<size_t>(ptr - base))
                );
            }
        }

        // 跳到回绕后的下一段
        remaining -= first_part;
        cur = 0;
    }
    return SIZE_MAX;
}

size_t RingBuffer::readable_size() const {
    size_t read_pos = _read_pos.load(std::memory_order_relaxed);
    size_t write_pos = _write_pos.load(std::memory_order_acquire);
    return (write_pos >= read_pos) ? (write_pos - read_pos) : (_capacity - read_pos + write_pos);
}

size_t RingBuffer::writable_size() const {
    size_t read_pos = _read_pos.load(std::memory_order_acquire);
    size_t write_pos = _write_pos.load(std::memory_order_relaxed);
    return (read_pos > write_pos) ? (read_pos - write_pos - 1) : (_capacity - write_pos + read_pos);
}

void RingBuffer::clear() {
    _read_pos.store(0, std::memory_order_release);
    _write_pos.store(0, std::memory_order_release);
}