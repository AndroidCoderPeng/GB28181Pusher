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

# JNI入口以及回调
set(JNI_ENTRY_FUNCTION_SOURCE
        GB28181Pusher.cpp
        java_callback.cpp
)

# 基础源文件
set(BASE_SOURCES
        src/logger.cpp
        src/pugixml.cpp
        src/rtp_sender.cpp
)

# 视频模块源文件
set(VIDEO_SOURCES
        src/video/frame_splitter.cpp
)

# 音频模块源文件
set(AUDIO_SOURCES
        src/audio/audio_processor.cpp
        src/audio/audio_receiver.cpp
        src/audio/ring_buffer.cpp
)

# PS流模块源文件
set(MUXER_SOURCES
        src/muxer/header_builder.cpp
        src/muxer/ps_muxer.cpp
)

# SIP模块源文件
set(SIP_SOURCES
        src/sip/utils/response_sender.cpp
        src/sip/utils/sdp_parser.cpp
        src/sip/utils/state_code.cpp
        src/sip/utils/parameter_parser.cpp
        src/sip/utils/xml_builder.cpp
        src/sip/utils/worker_thread.cpp
        src/sip/handlers/call_handler.cpp
        src/sip/handlers/default_handler.cpp
        src/sip/handlers/message_handler.cpp
        src/sip/handlers/registration_handler.cpp
        src/sip/event_dispatcher.cpp
        src/sip/heartbeat_manager.cpp
        src/sip/register_manager.cpp
        src/sip/sip_context.cpp
        src/sip/sip_manager.cpp
        src/sip/stream_manager.cpp
)

# 合并所有源文件
set(ALL_SOURCES ${JNI_ENTRY_FUNCTION_SOURCE} ${BASE_SOURCES} ${VIDEO_SOURCES} ${AUDIO_SOURCES} ${MUXER_SOURCES} ${SIP_SOURCES})

# 创建单一的共享库目标
add_library(${CMAKE_PROJECT_NAME} SHARED ${ALL_SOURCES})

# 包含头文件路径
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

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