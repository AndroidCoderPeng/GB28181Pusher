//
// Created by Administrator on 2026/8/16.
//

#ifndef GB28181PUSHER_STREAM_OBSERVER_HPP
#define GB28181PUSHER_STREAM_OBSERVER_HPP

#include <cstdint>
#include <string>

class StreamObserver {
public:
    virtual ~StreamObserver() = default;

    virtual void on_pcm_data_received(int16_t *pcm, size_t samples) = 0;

    virtual void on_g711_data_received(uint8_t *g711, size_t len, int type) = 0;

    virtual void on_stream_state_changed(int code, const std::string &message) = 0;
};


#endif //GB28181PUSHER_STREAM_OBSERVER_HPP
