//
// 环形缓冲区测试（读写、回绕、peek、丢弃）。
//

#include "test_support.hpp"

#include "src/common/ring_buffer.hpp"

TEST_CASE(ring_buffer_write_read_fifo) {
    RingBuffer buffer(16);
    CHECK(buffer.empty());

    const std::vector<uint8_t> data = {1, 2, 3, 4, 5};
    CHECK_EQ_INT(buffer.write(data.data(), data.size()), 5);
    CHECK_EQ_INT(buffer.readable_size(), 5);
    CHECK(!buffer.empty());

    std::vector<uint8_t> out(5, 0);
    CHECK_EQ_INT(buffer.read(out.data(), out.size()), 5);
    CHECK_EQ_BYTES(out, data);
    CHECK(buffer.empty());
}

TEST_CASE(ring_buffer_wrap_around) {
    RingBuffer buffer(16);
    const std::vector<uint8_t> first = {1, 2, 3, 4, 5, 6, 7, 8};
    buffer.write(first.data(), first.size());

    std::vector<uint8_t> read_back(4, 0);
    buffer.read(read_back.data(), read_back.size());
    CHECK_EQ_BYTES(read_back, std::vector<uint8_t>({1, 2, 3, 4}));

    // 写入超过尾部触发回绕
    const std::vector<uint8_t> second = {9, 10, 11, 12, 13, 14, 15, 16};
    buffer.write(second.data(), second.size());

    std::vector<uint8_t> rest(12, 0);
    CHECK_EQ_INT(buffer.read(rest.data(), rest.size()), 12);
    const std::vector<uint8_t> expected = {5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    CHECK_EQ_BYTES(rest, expected);
}

TEST_CASE(ring_buffer_peek_with_offset) {
    RingBuffer buffer(16);
    const std::vector<uint8_t> data = {10, 20, 30, 40};
    buffer.write(data.data(), data.size());

    std::vector<uint8_t> head(2, 0);
    CHECK_EQ_INT(buffer.peek(head.data(), head.size(), 0), 2);
    CHECK_EQ_BYTES(head, std::vector<uint8_t>({10, 20}));

    std::vector<uint8_t> offset(2, 0);
    CHECK_EQ_INT(buffer.peek(offset.data(), offset.size(), 2), 2);
    CHECK_EQ_BYTES(offset, std::vector<uint8_t>({30, 40}));

    // 越界 peek 返回 0
    std::vector<uint8_t> overflow(2, 0);
    CHECK_EQ_INT(buffer.peek(overflow.data(), overflow.size(), 3), 0);
    // peek 不消费数据
    CHECK_EQ_INT(buffer.readable_size(), 4);
}

TEST_CASE(ring_buffer_discard_advances_read_pos) {
    RingBuffer buffer(16);
    const std::vector<uint8_t> data = {1, 2, 3, 4, 5, 6};
    buffer.write(data.data(), data.size());

    CHECK_EQ_INT(buffer.discard(2), 2);
    CHECK_EQ_INT(buffer.readable_size(), 4);

    std::vector<uint8_t> out(4, 0);
    buffer.read(out.data(), out.size());
    CHECK_EQ_BYTES(out, std::vector<uint8_t>({3, 4, 5, 6}));
}

TEST_CASE(ring_buffer_capacity_limit) {
    // 已知边界：当前实现用 read_pos == write_pos 同时表示“空”和“满”，
    // 因此允许写入 capacity 个字节；写满后 readable_size() 会回到 0（数据不可见），
    // 下一笔写入将覆盖未读数据。属于待修的满/空歧义问题，见 README「已知缺陷」。
    RingBuffer buffer(4);
    const std::vector<uint8_t> data = {1, 2, 3, 4, 5, 6};
    CHECK_EQ_INT(buffer.write(data.data(), data.size()), 4);
    CHECK_EQ_INT(buffer.readable_size(), 0);
}

TEST_CASE(ring_buffer_clear_resets_state) {
    RingBuffer buffer(16);
    const std::vector<uint8_t> data = {1, 2, 3};
    buffer.write(data.data(), data.size());
    buffer.clear();
    CHECK(buffer.empty());
    CHECK_EQ_INT(buffer.readable_size(), 0);
    CHECK_EQ_INT(buffer.writable_size(), 16);
}

TEST_CASE(ring_buffer_invalid_arguments) {
    RingBuffer buffer(16);
    CHECK_EQ_INT(buffer.write(nullptr, 4), 0);
    CHECK_EQ_INT(buffer.read(nullptr, 4), 0);
    CHECK_EQ_INT(buffer.discard(0), 0);
    std::vector<uint8_t> out(4, 0);
    CHECK_EQ_INT(buffer.peek(out.data(), 0, 0), 0);
}
