# 最小支持的 CMake 版本
cmake_minimum_required(VERSION 3.16)

# 设置项目名称
project(GB28181Pusher)

# 设置 C++ 标准
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

############################### 以下所有库均基于Android 8（API 26）编译 ###############################

# 添加 eXosip2、osip2 和 osipparser2 的共享库
add_library(libexosip2 SHARED IMPORTED)
set_target_properties(libexosip2 PROPERTIES IMPORTED_LOCATION ${CMAKE_SOURCE_DIR}/../jniLibs/${ANDROID_ABI}/libeXosip2.so)

add_library(libosip2 SHARED IMPORTED)
set_target_properties(libosip2 PROPERTIES IMPORTED_LOCATION ${CMAKE_SOURCE_DIR}/../jniLibs/${ANDROID_ABI}/libosip2.so)

add_library(libosipparser2 SHARED IMPORTED)
set_target_properties(libosipparser2 PROPERTIES IMPORTED_LOCATION ${CMAKE_SOURCE_DIR}/../jniLibs/${ANDROID_ABI}/libosipparser2.so)

# JNI 桥接层：对外 API、Java 回调、Java 参数解析
set(JNI_SOURCES
        jni/GB28181Pusher.cpp
        jni/java_callback.cpp
        jni/parameter_parser.cpp
)

# 通用基础设施：日志、常量、线程基类、环形缓冲区
set(COMMON_SOURCES
        src/common/logger.cpp
        src/common/ring_buffer.cpp
        src/common/worker_thread.cpp
)

# 视频模块源文件
set(VIDEO_SOURCES
        src/video/frame_splitter.cpp
)

# 音频模块源文件
set(AUDIO_SOURCES
        src/audio/audio_processor.cpp
        src/audio/audio_receiver.cpp
)

# PS流模块源文件
set(MUXER_SOURCES
        src/muxer/header_builder.cpp
        src/muxer/ps_muxer.cpp
)

# RTP 传输模块源文件
set(TRANSPORT_SOURCES
        src/transport/rtp_sender.cpp
)

# SIP模块源文件
set(SIP_SOURCES
        src/sip/utils/response_sender.cpp
        src/sip/utils/sdp_parser.cpp
        src/sip/utils/state_code.cpp
        src/sip/utils/xml_builder.cpp
        src/sip/handlers/call_handler.cpp
        src/sip/handlers/default_handler.cpp
        src/sip/handlers/message_handler.cpp
        src/sip/handlers/registration_handler.cpp
        src/sip/event_dispatcher.cpp
        src/sip/heartbeat_manager.cpp
        src/sip/register_manager.cpp
        src/sip/sip_context.cpp
        src/sip/sip_manager.cpp
        src/sip/media_session_manager.cpp
)

# 第三方源码（vendored）
set(THIRD_PARTY_SOURCES
        third_party/pugixml/pugixml.cpp
)

# 合并所有源文件
set(ALL_SOURCES
        ${JNI_SOURCES}
        ${COMMON_SOURCES}
        ${VIDEO_SOURCES}
        ${AUDIO_SOURCES}
        ${MUXER_SOURCES}
        ${TRANSPORT_SOURCES}
        ${SIP_SOURCES}
        ${THIRD_PARTY_SOURCES}
)

# 创建单一的共享库目标
add_library(${CMAKE_PROJECT_NAME} SHARED ${ALL_SOURCES})

# 包含头文件路径：cpp 根目录（src/...、jni/...、third_party/...）+ third_party 根（eXosip2/...、osipparser2/...）
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party)

# 链接库
target_link_libraries(${CMAKE_PROJECT_NAME}
        # android基础库
        android
        log

        # sip信令
        libexosip2
        libosip2
        libosipparser2
)

# 设置链接器选项，确保页面大小为16KB，以支持大内存页
target_link_options(${CMAKE_PROJECT_NAME} PRIVATE
           "-Wl,-z,max-page-size=16384"
           "-Wl,-z,common-page-size=16384")