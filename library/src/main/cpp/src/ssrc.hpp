//
// Created by Administrator on 2026/8/16.
//

#ifndef GB28181PUSHER_SSRC_HPP
#define GB28181PUSHER_SSRC_HPP

#include <random>
#include <string>

class Ssrc {
public:
    explicit Ssrc();

    static Ssrc *get() {
        static Ssrc instance;
        return &instance;
    }

    Ssrc(const Ssrc &) = delete;

    Ssrc &operator=(const Ssrc &) = delete;

    std::string random_ssrc();

private:
    std::random_device _rd;
    std::mt19937 _gen{_rd()};
    std::uniform_int_distribution<> _dis{100000, 999999};
};

#endif //GB28181PUSHER_SSRC_HPP
