//
// Created by pengx on 2026/1/28.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_AUDIO_AUDIO_RECEIVER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_AUDIO_AUDIO_RECEIVER_HPP_

#include <atomic>
#include <functional>
#include <string>
#include <thread>

#include "src/audio/ring_buffer.hpp"

class AudioReceiver {
public:
    AudioReceiver() = default;

    ~AudioReceiver();

    using AudioDataCallback = std::function<void(uint8_t *buffer, size_t length)>;

    int initialize();

    bool connect_platform(const std::string &server_ip, uint16_t server_port) const;

    void start(AudioDataCallback callback);

    void stop();

private:
    int _receive_socket_fd = -1;
    std::atomic<bool> _is_thread_running{false};
    std::unique_ptr<std::thread> _receive_thread_ptr = nullptr;
    AudioDataCallback _audio_callback;

    // 环形缓冲区（256KB，可存储约1.6秒的PCMA数据@128kbps）
    RingBuffer _ring_buffer{256 * 1024};

    // G.711帧处理缓冲区（每帧160字节，20ms）
    std::vector<uint8_t> _frame_buffer;
    std::atomic<int> _frame_count{0};

    void data_receive_loop();

    // 处理音频帧
    void handle_audio_frames();
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_AUDIO_AUDIO_RECEIVER_HPP_
