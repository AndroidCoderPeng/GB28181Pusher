# 最小支持的 CMake 版本
cmake_minimum_required(VERSION 3.16)

# 设置项目名称
project(GB28181Pusher)

# 设置 C++ 标准
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

############################### 以下所有库均基于Android 8（API 26）编译 ###############################

# 添加 eXosip2、osip2 和 osipparser2 的共享库
add_library(libexosip2 SHARED IMPORTED)
set_target_properties(libexosip2 PROPERTIES IMPORTED_LOCATION ${CMAKE_SOURCE_DIR}/../jniLibs/${ANDROID_ABI}/libeXosip2.so)

add_library(libosip2 SHARED IMPORTED)
set_target_properties(libosip2 PROPERTIES IMPORTED_LOCATION ${CMAKE_SOURCE_DIR}/../jniLibs/${ANDROID_ABI}/libosip2.so)

add_library(libosipparser2 SHARED IMPORTED)
set_target_properties(libosipparser2 PROPERTIES IMPORTED_LOCATION ${CMAKE_SOURCE_DIR}/../jniLibs/${ANDROID_ABI}/libosipparser2.so)

# 添加 libyuv 共享库
add_library(libyuv SHARED IMPORTED)
set_target_properties(libyuv PROPERTIES IMPORTED_LOCATION ${CMAKE_SOURCE_DIR}/../jniLibs/${ANDROID_ABI}/libyuv.so)

# JNI入口以及回调
set(JNI_ENTRY_FUNCTION_SOURCE
        GB28181Pusher.cpp
        java_callback.cpp
)

# 基础源文件
set(BASE_SOURCES
        src/logger.cpp
        src/pugixml.cpp
)

# 视频模块源文件
set(VIDEO_SOURCES
        src/video/h264_splitter.cpp
)

# 音频模块源文件
set(AUDIO_SOURCES
        src/audio/audio_processor.cpp
        src/audio/audio_receiver.cpp
        src/audio/ring_buffer.cpp
)

# PS流模块源文件
set(STREAM_SOURCES
        src/stream/header_builder.cpp
        src/stream/ps_muxer.cpp
        src/stream/rtp_sender.cpp
)

# SIP模块源文件
set(SIP_SOURCES
        src/sip/core/transport.cpp
        src/sip/core/transaction_manager.cpp
        src/sip/core/message_wrapper.cpp
        src/sip/core/event_scheduler.cpp
        src/sip/core/authenticator.cpp
        src/sip/core/sip_core.cpp
        src/sip/utils/sdp_parser.cpp
        src/sip/utils/xml_builder.cpp
        src/sip/event_dispatcher.cpp
        src/sip/heartbeat_manager.cpp
        src/sip/register_manager.cpp
        src/sip/response_sender.cpp
        src/sip/sip_context.cpp
        src/sip/sip_manager.cpp
        src/sip/stream_manager.cpp
)

# 合并所有源文件
set(ALL_SOURCES ${JNI_ENTRY_FUNCTION_SOURCE} ${BASE_SOURCES} ${VIDEO_SOURCES} ${AUDIO_SOURCES} ${STREAM_SOURCES} ${SIP_SOURCES})

# 创建单一的共享库目标
add_library(${CMAKE_PROJECT_NAME} SHARED ${ALL_SOURCES})

# 包含头文件路径
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src/sip
        ${CMAKE_CURRENT_SOURCE_DIR}/src/video
        ${CMAKE_CURRENT_SOURCE_DIR}/src/audio
        ${CMAKE_CURRENT_SOURCE_DIR}/src/stream
)

# 链接库
target_link_libraries(${CMAKE_PROJECT_NAME}
        # android基础库
        android
        log
        jnigraphics

        # sip信令
        libexosip2
        libosip2
        libosipparser2

        # Google高性能yuv处理库
        libyuv
)