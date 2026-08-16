//
// Created by Administrator on 2026/8/16.
//

#ifndef GB28181PUSHER_GLOBAL_DEFINITION_HPP
#define GB28181PUSHER_GLOBAL_DEFINITION_HPP

#include <map>
#include <string>

#define VIDEO_WIDTH     640     // 视频画面宽度
#define VIDEO_HEIGHT    360     // 视频画面高度
#define VIDEO_FPS       25      // 视频帧率
#define VIDEO_BIT_RATE  1500000 // 视频比特率 480P: 1-2 Mbps, 720P: 2-3 Mbps, 1080P: 3-6 Mbps

#define TIMESTAMP_BASE  90000   // 90kHz

/**
 * @brief NALU 结构体，用于存储单个 NALU 数据
 * 1: 非 IDR 图像的编码条带
 * 5: IDR 图像的编码条带
 * 7: SPS（序列参数集）
 * 8: PPS（图像参数集）
 * 6: SEI（补充增强信息）
 */
struct NALU {
    uint8_t *data; // NALU 净荷指针（不包含起始码）
    size_t size;   // NALU 净荷大小
    int type;      // NALU 类型
};

struct SdpStruct {
    std::string remote_host;
    int remote_port = 0;
    std::string media_type = "video";
    std::map<int, std::string> rtp_map; //a=rtpmap:96 PS/90000
    std::string transport = "tcp";      // "udp" or "tcp"
    std::string ssrc;                   // 流标识
    std::string setup;                  // 被动/主动
};

/**
     * SipParameter 数据结构
     */
struct SipParameter {
    std::string localHost;
    std::string serverHost;
    int serverPort;
    std::string serverCode;
    std::string serverDomain;
    std::string deviceCode;
    std::string serialNumber;
    std::string deviceName;
    std::string password;
    double longitude;
    double latitude;
};

// 注册状态
enum class RegisterState {
    IDLE,
    SENT_INITIAL,
    SENT_AUTH,
    SUCCESS,
    FAILED
};

#endif //GB28181PUSHER_GLOBAL_DEFINITION_HPP
