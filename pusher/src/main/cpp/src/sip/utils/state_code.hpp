//
// Created by pengx on 2026/3/10.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_STATE_CODE_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_STATE_CODE_HPP_

#include <string>

namespace state_code {
    inline std::string to_string(const int code) {
        switch (code) {
            // ==========================================
            // 1xx 临时响应 (Provisional)
            // ==========================================
            case 100:
                return "正在尝试";
            case 180:
                return "正在振铃";
            case 181:
                return "呼叫正在转发";
            case 182:
                return "已排队";
            case 183:
                return "会话进行中";

                // ==========================================
                // 2xx 成功响应 (Success)
                // ==========================================
            case 200:
                return "请求成功";
            case 201:
                return "注销成功";

                // ==========================================
                // 3xx 重定向响应 (Redirection)
                // ==========================================
            case 300:
                return "多重选择";
            case 301:
                return "永久移动";
            case 302:
                return "临时移动";
            case 305:
                return "使用代理";

                // ==========================================
                // 4xx 客户端错误 (Client Error)
                // ==========================================
            case 400:
                return "请求格式错误";
            case 401:
                return "未授权，需要认证";
            case 402:
                return "需要付费";
            case 403:
                return "服务器拒绝请求";
            case 404:
                return "用户/设备不存在";
            case 405:
                return "方法不允许";
            case 406:
                return "不可接受";
            case 407:
                return "需要代理认证";
            case 408:
                return "请求超时";
            case 410:
                return "资源已消失";
            case 413:
                return "请求实体过大";
            case 414:
                return "请求URI过长";
            case 415:
                return "不支持的媒体类型";
            case 416:
                return "不支持的URI方案";
            case 420:
                return "错误的扩展";
            case 421:
                return "需要扩展";
            case 423:
                return "注册间隔太短";
            case 480:
                return "服务暂时不可用";
            case 481:
                return "呼叫/事务不存在";
            case 482:
                return "检测到循环";
            case 483:
                return "跳数过多";
            case 484:
                return "地址不完整";
            case 485:
                return "地址歧义";
            case 486:
                return "此处忙";
            case 487:
                return "请求已终止";
            case 488:
                return "此处不可接受";
            case 491:
                return "请求挂起";
            case 493:
                return "无法解析，加密错误";

                // ==========================================
                // 5xx 服务器错误 (Server Error)
                // ==========================================
            case 500:
                return "服务器内部错误";
            case 501:
                return "功能未实现";
            case 502:
                return "网关错误";
            case 503:
                return "服务不可用";
            case 504:
                return "服务器超时";
            case 505:
                return "SIP版本不支持";
            case 513:
                return "消息过大";

                // ==========================================
                // 6xx 全局失败 (Global Failure)
                // ==========================================
            case 600:
                return "各处忙";
            case 603:
                return "拒绝";
            case 604:
                return "到处不存在";
            case 606:
                return "全局不可接受";

                // ==========================================
                // 1000-1099: exosip2 事件类型
                // ==========================================
            case 1000:
                return "注册成功";
            case 1001:
                return "注册失败";
            case 1002:
                return "注册已刷新";
            case 1003:
                return "注册已终止";

            case 1010:
                return "收到INVITE呼叫";
            case 1011:
                return "收到重协商请求";
            case 1012:
                return "呼叫无应答";
            case 1013:
                return "呼叫处理中";
            case 1014:
                return "正在振铃";
            case 1015:
                return "呼叫已应答";
            case 1016:
                return "呼叫被重定向";
            case 1017:
                return "请求失败";
            case 1018:
                return "服务器失败";
            case 1019:
                return "全局失败";
            case 1020:
                return "收到ACK";
            case 1021:
                return "呼叫已取消";
            case 1022:
                return "收到新的呼叫内消息";
            case 1023:
                return "消息处理中";
            case 1024:
                return "消息已应答";
            case 1025:
                return "消息被重定向";
            case 1026:
                return "消息请求失败";
            case 1027:
                return "消息服务器失败";
            case 1028:
                return "消息全局失败";
            case 1029:
                return "呼叫已关闭";
            case 1030:
                return "呼叫已释放";

            case 1040:
                return "收到新的MESSAGE请求";
            case 1041:
                return "消息处理中";
            case 1042:
                return "消息已应答";
            case 1043:
                return "消息被重定向";
            case 1044:
                return "消息请求失败";
            case 1045:
                return "消息服务器失败";
            case 1046:
                return "消息全局失败";

            case 1050:
                return "订阅无应答";
            case 1051:
                return "订阅处理中";
            case 1052:
                return "订阅已应答";
            case 1053:
                return "订阅被重定向";
            case 1054:
                return "订阅请求失败";
            case 1055:
                return "订阅服务器失败";
            case 1056:
                return "订阅全局失败";
            case 1057:
                return "收到NOTIFY通知";
            case 1058:
                return "订阅已释放";

            case 1060:
                return "通知无应答";
            case 1061:
                return "通知处理中";
            case 1062:
                return "通知已应答";
            case 1063:
                return "通知被重定向";
            case 1064:
                return "通知请求失败";
            case 1065:
                return "通知服务器失败";
            case 1066:
                return "通知全局失败";

            case 1070:
                return "收到新的订阅请求";

            case 1080:
                return "保活事件";

                // ==========================================
                // 1100-1199: osip2 返回码
                // ==========================================
            case 1100:
                return "操作成功";
            case 1101:
                return "未定义错误";
            case 1102:
                return "参数错误";
            case 1103:
                return "状态错误";
            case 1104:
                return "内存不足";
            case 1105:
                return "语法错误";
            case 1106:
                return "未找到";
            case 1107:
                return "API未初始化";
            case 1108:
                return "网络错误";
            case 1109:
                return "端口被占用";
            case 1110:
                return "未知主机";
            case 1111:
                return "磁盘已满";
            case 1112:
                return "无通用加密算法";
            case 1113:
                return "操作超时";
            case 1114:
                return "无错误";
            case 1115:
                return "操作已取消";
            case 1116:
                return "操作被拒绝";
            case 1117:
                return "操作已中止";
            case 1118:
                return "功能未实现";
            case 1119:
                return "内存分配失败";
            case 1120:
                return "连接被重置";
            case 1121:
                return "连接被拒绝";
            case 1122:
                return "连接超时";

                // ==========================================
                // 2000-2099: GB28181 注册相关错误码
                // ==========================================
            case 2000:
                return "构建注册请求失败";
            case 2001:
                return "发送注册请求失败";
            case 2002:
                return "构建认证注册请求失败";
            case 2003:
                return "发送认证注册请求失败";
            case 2004:
                return "构建注销请求失败";
            case 2005:
                return "发送注销请求失败";
            case 2006:
                return "添加认证信息失败";
            case 2007:
                return "注册已过期";
            case 2008:
                return "注册服务器不可达";

                // ==========================================
                // 2100-2199: GB28181 媒体流相关错误码
                // ==========================================
            case 2100:
                return "开始推流";
            case 2101:
                return "停止推流";
            case 2102:
                return "解析INVITE消息失败";
            case 2103:
                return "SDP协商失败";
            case 2104:
                return "RTP通道建立失败";
            case 2105:
                return "编码器初始化失败";
            case 2106:
                return "流传输网络错误";
            case 2107:
                return "收到BYE请求，停止推流";
            case 2108:
                return "推流超时";
            case 2109:
                return "RTP端口分配失败";

                // ==========================================
                // 2200-2299: GB28181 语音对讲相关错误码
                // ==========================================
            case 2200:
                return "开始接收音频";
            case 2201:
                return "停止接收音频";
            case 2202:
                return "语音对讲INVITE失败";
            case 2203:
                return "语音对讲SDP协商失败";
            case 2204:
                return "音频解码失败";
            case 2205:
                return "音频播放失败";
            case 2206:
                return "音频传输网络错误";

                // ==========================================
                // 2300-2399: GB28181 消息处理错误码
                // ==========================================
            case 2300:
                return "XML消息解析失败";
            case 2301:
                return "XML消息构建失败";
            case 2302:
                return "消息发送失败";
            case 2303:
                return "不支持的控制命令";
            case 2304:
                return "设备信息查询响应失败";
            case 2305:
                return "设备目录查询响应失败";
            case 2306:
                return "设备状态查询响应失败";
            case 2307:
                return "云台控制响应失败";
            case 2308:
                return "录像查询响应失败";
            case 2309:
                return "心跳消息发送失败";

                // ==========================================
                // 2400-2499: GB28181 设备控制错误码
                // ==========================================
            case 2400:
                return "云台控制参数无效";
            case 2401:
                return "设备不支持云台控制";
            case 2402:
                return "录像控制失败";
            case 2403:
                return "告警订阅失败";

                // ==========================================
                // 3000-3099: 系统/网络错误码
                // ==========================================
            case 3000:
                return "系统初始化失败";
            case 3001:
                return "SIP上下文创建失败";
            case 3002:
                return "监听端口失败";
            case 3003:
                return "线程创建失败";
            case 3004:
                return "互斥锁初始化失败";
            case 3005:
                return "配置参数无效";

            default:
                return "未知错误 (" + std::to_string(code) + ")";
        }
    }
}

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_STATE_CODE_HPP_