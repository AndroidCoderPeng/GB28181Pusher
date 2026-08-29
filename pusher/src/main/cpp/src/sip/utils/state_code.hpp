//
// Created by pengx on 2026/3/10.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_STATE_CODE_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_STATE_CODE_HPP_

#include <string>

namespace state_code {
    /**
     * 将状态码/错误码映射为可读描述。
     * 未登记的 code 返回 "未知错误 (code)"。
     */
    std::string to_string(int code);
}

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_STATE_CODE_HPP_