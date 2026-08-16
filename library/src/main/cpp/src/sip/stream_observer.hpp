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

    virtual void onPcmDataReceived(int16_t *pcm, size_t samples) = 0;

    virtual void onG711DataReceived(uint8_t *g711, size_t len, int type) = 0;

    virtual void onStreamStateChanged(int code, const std::string &message) = 0;
};


#endif //GB28181PUSHER_STREAM_OBSERVER_HPP
