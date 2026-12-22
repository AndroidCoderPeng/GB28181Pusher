//
// Created by pengx on 2026/3/10.
//

#ifndef GB28181PUSHER_SRC_SIP_UTILS_STATE_CODE_HPP
#define GB28181PUSHER_SRC_SIP_UTILS_STATE_CODE_HPP

#include <string>

namespace state_code {
    /**
     * 将状态码/错误码映射为可读描述。
     * 未登记的 code 返回 "未知错误 (code)"。
     */
    std::string to_string(int code);
}

#endif // GB28181PUSHER_SRC_SIP_UTILS_STATE_CODE_HPP
