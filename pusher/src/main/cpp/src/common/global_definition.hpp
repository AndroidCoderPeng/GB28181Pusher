//
// Created by Administrator on 2026/8/16.
//

#ifndef GB28181PUSHER_SRC_COMMON_GLOBAL_DEFINITION_HPP
#define GB28181PUSHER_SRC_COMMON_GLOBAL_DEFINITION_HPP

#include <cstdint>
#include <functional>
#include <map>
#include <string>

// 统一的上层事件/错误回调：code = 状态码或业务错误码
using SipEventCallback = std::function<void(int code)>;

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
    std::map<int, std::string> rtp_map; // a=rtpmap:96 PS/90000
    std::string transport = "tcp";      // "udp" or "tcp"
    std::string ssrc;                   // 流标识
    std::string setup;                  // 被动/主动
};

struct SipParameter {
    std::string localHost;
    std::string serverHost;
    int serverPort;
    std::string serverCode;
    std::string serverDomain;
    std::string deviceCode;
    std::string deviceName;
    std::string password;
    double longitude;
    double latitude;
};

/**
 * GB28181 设备标识信息，用于 DeviceInfo / Catalog 响应
 *
 * 约束：纯 ASCII、无首尾空白。DeviceInfo 响应中的 Manufacturer 在标准中为normalizedString 类型，且平台普遍按 GB2312 解码，填中文会乱码。
 * */
inline constexpr const char *kDeviceManufacturer = "MobileIPC";
inline constexpr const char *kDeviceModel = "MIPC-1000";
// 设备归属与厂商同名，对外呈现为一个自洽的厂商主体
inline constexpr const char *kDeviceOwner = kDeviceManufacturer;

// 注册状态
enum class RegisterState {
    IDLE,
    SENT_INITIAL,
    SENT_AUTH,
    SUCCESS,
    FAILED
};

#define LOCAL_PORT 25060 // SIP本地监听端口（TCP传输方式）

/**
 * G.711参数：每帧160字节 = 20ms @ 8kHz采样，8bit量化
 * */
#define G711_FRAME_SIZE 160
#define RING_BUFFER_SIZE (256 * 1024) // 256KB环形缓冲

#define REGISTER_EXPIRED_TIME 7200 // SIP注册有效期
#define HEARTBEAT_INTERVAL 30      // SIP心跳间隔

#define VIDEO_STREAM_TYPE_H264 0x1B // ITU-T H.264
#define VIDEO_STREAM_TYPE_H265 0x24 // ITU-T H.265 (HEVC)
#define AUDIO_STREAM_TYPE_G711A 0x90 // 音频Stream Type（PCMA，GB/T 28181 标准取值）
#define AUDIO_STREAM_TYPE_G711U 0x91 // 音频Stream Type（PCMU，行业扩展）
#define VIDEO_STREAM_ID 0xE0   // 视频Stream ID
#define AUDIO_STREAM_ID 0xC0   // 音频Stream ID

/**
 * GB28181 标准：每个 PS 包的最大大小（考虑 MTU 1500，减去 IP/UDP/RTP 头部）
 * PS包 = PS Header(14) + System Header(~18) + PSM(~24) + PES Header(~19) + Payload
 * 为了确保不超过 MTU，PES 负载应控制在 1300 字节以内
 * */
#define MAX_PES_PAYLOAD_PER_PACKET 1300
#define MAX_RTP_PAYLOAD 1400 // 单个 PS 包的最大尺寸
#define MAX_RTP_PACKET 1412  // 完整 RTP 包最大长度（1412）
#define TCP_POLL_TIMEOUT_MS 200 // TCP 发送等待可写的最长阻塞时间

#endif // GB28181PUSHER_SRC_COMMON_GLOBAL_DEFINITION_HPP
