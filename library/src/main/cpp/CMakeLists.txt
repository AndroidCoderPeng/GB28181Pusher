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

# 基础源文件
set(BASE_SOURCES
        GB28181Pusher.cpp
        pugixml.cpp
        xml_builder.cpp
        logger.cpp
        sdp_parser.cpp
        utils.cpp
        rtp_sender.cpp
)

# SIP模块源文件
set(SIP_SOURCES
        sip/sip_manager.cpp
        sip/sip_context.cpp
        sip/register_manager.cpp
        sip/heartbeat_manager.cpp
        sip/event_dispatcher.cpp
        sip/stream_manager.cpp
        sip/response_sender.cpp
        sip/jni_callback.cpp
)

# 视频模块源文件
set(VIDEO_SOURCES
        video/h264_splitter.cpp
        video/header_builder.cpp
        video/ps_muxer.cpp
)

# 音频模块源文件
set(AUDIO_SOURCES
        audio/audio_processor.cpp
        audio/audio_receiver.cpp
        audio/ring_buffer.cpp
)

# 合并所有源文件
set(ALL_SOURCES ${BASE_SOURCES} ${SIP_SOURCES} ${VIDEO_SOURCES} ${AUDIO_SOURCES})

# 创建单一的共享库目标
add_library(${CMAKE_PROJECT_NAME} SHARED ${ALL_SOURCES})

# 包含头文件路径
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/video
        ${CMAKE_CURRENT_SOURCE_DIR}/audio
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