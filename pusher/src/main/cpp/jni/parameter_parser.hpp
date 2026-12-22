//
// Created by Administrator on 2026/8/29.
//

#ifndef GB28181PUSHER_JNI_PARAMETER_PARSER_HPP
#define GB28181PUSHER_JNI_PARAMETER_PARSER_HPP

#include <jni.h>

#include "src/common/global_definition.hpp"

namespace parameter_parser {
    /**
     * 从 Java 侧 SipParameter 对象解析并校验参数。
     * @param env  JNI 环境
     * @param obj   Java 侧 SipParameter 实例
     * @param out   解析结果（仅在返回 true 时有效）
     * @return 解析且校验通过返回 true
     */
    bool parse(JNIEnv *env, jobject obj, SipParameter &out);
}

#endif // GB28181PUSHER_JNI_PARAMETER_PARSER_HPP
