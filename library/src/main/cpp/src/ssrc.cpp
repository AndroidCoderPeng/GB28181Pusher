//
// Created by Administrator on 2026/8/16.
//

#include "ssrc.hpp"

Ssrc::Ssrc() = default;

/**
 * SSRC = 设备类型代码(2位) + 厂商代码(2位) + 设备序列号(6位)
 * */
std::string Ssrc::random_ssrc() {
    return "0108" + std::to_string(_dis(_gen));
}

