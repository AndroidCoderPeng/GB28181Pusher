# GB28181Pusher

基于 Android（Kotlin / Java / C++）的 GB/T 28181-2016 国标推流与语音对讲 SDK，
支持设备注册、心跳保活、目录/信息/状态查询响应、实时视频推流（H.264 / H.265 + G.711 + PS +
RTP）与双向语音对讲（G.711 A/μ-law）。

## 目录

- [项目简介](#项目简介)
- [功能特性](#功能特性)
- [工程结构](#工程结构)
- [环境要求](#环境要求)
- [快速开始](#快速开始)
- [接口说明](#接口说明)
- [本地录制](#本地录制)
- [事件码说明](#事件码说明)
- [推流流程](#推流流程)
- [语音对讲流程](#语音对讲流程)
- [第三方依赖编译](#第三方依赖编译)
- [测试](#测试)

## 项目简介

本项目实现了一套自主可控的 GB/T 28181 推流与语音对讲方案，核心链路（协议栈 + 媒体封装）自研，
仅依赖开源基础库（osip2 / eXosip2 / pugixml），摆脱对第三方商业 SDK 的依赖。

工程由三个 Gradle 模块组成，职责清晰、可独立复用：

| 模块        | 语言           | 职责                                                                                           |
|-----------|--------------|----------------------------------------------------------------------------------------------|
| `app`     | Kotlin       | 示例应用：权限申请、本地/远程服务模式切换、参数配置、采集/编码/推流/对讲/本地录制调度                                                |
| `encoder` | Java         | 采集与编码库：Camera2 + OpenGL ES 渲染 + MediaCodec 硬编（H.264 / H.265）；AudioRecord + G.711 / AAC 双分支编码 |
| `pusher`  | Kotlin + C++ | 国标协议库：SIP 信令（eXosip2）、PS 封装（H.264 / H.265 + G.711）、RTP 收发、G.711 编解码、对讲播放                     |

核心链路：

- **SIP 信令**：基于 eXosip2 实现设备注册（Digest 认证）、心跳保活、实时视频协商、语音对讲协商、目录/信息/状态查询响应
- **视频链路**：Camera2 采集 → OpenGL ES 渲染（旋转 / 缩放 / 水印）→ MediaCodec 硬件编码（
  H.264 / H.265）→ AnnexB / AVCC 归一化 → MPEG-2 PS 封装（一帧一个 PES + 一个 PS 包）→ RTP 层按 MTU
  切片发送
- **音频上行链路**：AudioRecord 采集 48kHz PCM → 扇出两路：
    - G.711 分支（48k → 8k 重采样 → A/μ 律编码）→ PS 封装 → RTP 发送
    - AAC 分支（AAC-LC 48kHz / 96kbps）→ 本地 MP4 录制
- **对讲链路**：平台返回 SDP → 设备 TCP 主动连接平台 → 接收 G.711 数据 → 256KB 环形缓冲 → 按 160
  字节切帧 →
  解码为 PCM → `IntercomPlayer`（AudioTrack）播放
- **本地录制链路**：编码帧 + AAC 帧 → `MP4Wrapper`（MediaMuxer）→ MP4 文件

> 推流与录制是两条**互相独立**的会话：推流由 SIP 信令（2100 / 2101 / 注销 / 失败）控制，
> 录制由 UI 开关控制，编码与录音的生命周期 = 推流 ∪ 录制。详见下文[本地录制](#本地录制)。

## 功能特性

- 设备注册 / 注销（Digest MD5 认证，注册有效期 7200s，心跳间隔 30s）
- 心跳保活（`MANSCDP+xml` Keepalive 通知报文）
- 实时视频推流（H.264 / H.265 + MPEG-2 PS + RTP，支持 TCP / UDP，按 SDP 协商结果动态适配）
- 运行时切换 H.264 / H.265（`setVideoCodec()` + `VideoEncoder.setCodecType()`，未注册且未录制时生效）
- 运行时切换 PCMA（G.711A）/ PCMU（G.711U）（`setAudioCodec()` + `AudioEncoderConfig.setCodecType()`
  ，未注册且未录制时生效）
- 双向语音对讲（G.711 μ-law / A-law，下行编码按平台 SDP 的 payload 自动识别）
- 视频格式自动适配：自动探测 AnnexB / AVCC，AVCC 自动转换为 AnnexB；按编码类型分别解析
  SPS / PPS / VPS
- 参数集预注入（`setVideoParameterSets()`）：编码器先于推流启动时预热 SPS / PPS / VPS 缓存，
  避免平台侧永久丢 IDR
- 视频帧投递（`ByteBuffer` 直传 MediaCodec 输出缓冲，Java 侧零拷贝回调；JNI 入口拷贝一次到本地缓冲）
- 目录查询（Catalog）、设备信息（DeviceInfo）、设备状态（DeviceStatus）查询响应
- OpenGL ES 水印叠加（公司名称 / 位置 / 时间，支持运行时开关）
- 本地 MP4 录制（与推流解耦）：H.264 / H.265 + AAC-LC 封装为 MP4，可纯本地录制、也可边推边录
- 音频上行双分支：G.711 A/μ 律（给推流）+ AAC-LC（给本地录制），一次采集两条分支互不阻塞
- 下行音频双通道输出（解码后 PCM / 原始 G.711 裸流），可通过 `setAudioOutput()` 按需开关
- 网络变化自动重注册（VPN / Wi-Fi / 蜂窝切换）：监听 `ConnectivityManager` 的
  `onAvailable` / `onLost` / `onLinkPropertiesChanged` / `onCapabilitiesChanged`，以接口·地址·DNS·MTU·能力
  签名去重 + 1s 去抖，捕获 VPN 连接/断开/重连后重新解析本机地址、刷新 native 缓存参数并注册
- MTU 动态分片：RTP 层按当前网络 MTU 动态调整单个 RTP 包负载上限（`setNetworkMtu()`），
  适配 VPN / 私网较小 MTU，避免包超 MTU 被 IP 分片导致花屏/卡顿/对讲断续（详见「PES 包与 RTP 分片」）
- 本地 / 远程 GB 服务模式切换：两套 SIP 参数独立持久化，已注册或注册流程中禁止切换

## 工程结构

```
GB28181Pusher/
├── app/                                  # 示例应用（Kotlin）
│   └── src/main/
│       ├── java/com/pengxh/pusher/
│       │   ├── PusherApplication.kt             # 应用入口，初始化 KV 存储
│       │   └── MainActivity.kt                  # 权限申请 / 服务模式 / 参数配置 / 相机·编码·推流·对讲·录制调度
│       ├── res/layout/
│       │   ├── activity_main.xml                # 主界面（预览、状态胶囊、录制角标、编码/服务/推流控制）
│       │   └── dialog_gb_config.xml             # 国标参数配置弹窗
│       └── AndroidManifest.xml                  # 权限声明、入口 Activity
│
├── encoder/                              # 采集与编码库（Java）
│   └── src/
│       ├── main/java/com/pengxh/encoder/
│       │   ├── video/
│       │   │   ├── VideoEncoder.java            # Camera2 + GL + MediaCodec 硬编（H.264 / H.265）
│       │   │   ├── VideoEncoderConfig.java      # 编码参数（Builder，默认 720x1280@30/2Mbps/1s）
│       │   │   ├── VideoCodecType.java          # 编码格式枚举：H264 / H265
│       │   │   ├── SizeSelector.java            # 预览与编码尺寸选择
│       │   │   ├── FrameDataCallback.java       # 编码数据回调（ByteBuffer 零拷贝 + 输出格式 + 错误）
│       │   │   ├── EncoderState.java            # 编码器状态枚举
│       │   │   └── gl/                          # EGL 渲染管线
│       │   │       ├── EglCore.java / EglRenderLayer.java / FrameEglRenderer.java
│       │   │       ├── EglRenderFilter.java     # 帧处理滤镜接口（可插拔）
│       │   │       ├── ShaderProgram.java / PassThroughFilter.java / FloatArray.java
│       │   │       └── WatermarkFilter.java / WatermarkController.java
│       │   └── audio/
│       │       ├── AudioPipeline.java           # 音频管线门面：采集 → 扇出 → 双编码分支
│       │       ├── AudioCapture.java            # AudioRecord 采集（生产者-消费者 + 有界队列）
│       │       ├── AacEncoder.java              # AAC-LC 编码（独立线程，1024 样本/帧）
│       │       ├── G711Encoder.java             # G.711 A/μ 律编码（查表，无状态）
│       │       ├── PcmResampler.java            # 48k → 8k 重采样（FIR 低通 + 6:1 抽取）
│       │       ├── DropOldestQueue.java         # 队列满时丢弃最旧帧
│       │       ├── AudioEncoder.java            # 编码器接口
│       │       ├── EncodedAudioCallback.java    # 编码回调（csd-0 定义 + 帧数据 + 错误）
│       │       ├── AudioEncoderConfig.java      # 采集 48kHz / 单声道 / 16bit / 20ms 一帧
│       │       └── AudioCodecType.java          # G711A / G711U
│       ├── test/                                # Java 单元测试（G.711 / 重采样 / 队列 / 配置）
│       └── androidTest/                         # 仪表化测试（AacEncoder / AudioPipeline / VideoEncoder）
│
├── pusher/                               # 国标信令与媒体封装库（Kotlin + C++）
│   └── src/
│       ├── main/
│       │   ├── java/com/pengxh/media/
│       │   │   ├── GB28181Pusher.kt                 # 对外 JNI API（单例 object）
│       │   │   ├── sip/
│       │   │   │   ├── SipParameter.kt              # 注册参数
│       │   │   │   └── SipEventCallback.kt          # 事件回调接口
│       │   │   ├── session/
│       │   │   │   ├── SessionCoordinator.kt        # 纯 Kotlin 会话状态机（线程安全，产出 SessionEffect）
│       │   │   │   ├── SessionState.kt              # 不可变会话状态（isRegistered/isPushing/isRecording/isIntercomActive）
│       │   │   │   └── SessionEffect.kt             # 副作用指令（同步管线 / 注入参数集 / 录制 / 对讲 / 释放）
│       │   │   ├── audio/IntercomPlayer.kt          # 对讲下行 PCM 播放器（AudioTrack + 缓冲队列）
│       │   │   ├── muxer/MP4Wrapper.kt              # MediaMuxer 封装（H.264/H.265 + AAC → MP4）
│       │   │   └── utils/
│       │   │       └── NetworkHelper.kt             # 本机 IPv4 地址获取（UDP connect 路由探测 + 网卡回退）
│       │   ├── cpp/
│       │   │   ├── CMakeLists.txt                   # 唯一构建脚本，产物 libGB28181Pusher.so
│       │   │   ├── jni/                             # JNI 入口 / Java 回调桥 / 参数解析
│       │   │   │   ├── GB28181Pusher.cpp
│       │   │   │   ├── java_callback.cpp / .hpp
│       │   │   │   └── parameter_parser.cpp / .hpp
│       │   │   ├── third_party/                     # 第三方头文件与源码
│       │   │   │   ├── eXosip2/ osip2/ osipparser2/
│       │   │   │   └── pugixml/                     # pugixml.cpp / .hpp（MANSCDP 消息解析）
│       │   │   └── src/
│       │   │       ├── common/                      # global_definition.hpp / logger / ring_buffer / worker_thread
│       │   │       ├── video/frame_splitter.*       # 格式探测 / AVCC→AnnexB / H.264·H.265 NALU 拆分
│       │   │       ├── audio/                       # audio_processor.*（G.711 编解码）/ audio_receiver.* / 环形缓冲（256KB）
│       │   │       ├── muxer/                       # ps_muxer.*（PS 封装）/ header_builder.*（PES·系统头·PSM·PS 头）
│       │   │       ├── transport/rtp_sender.*       # RTP 封包、按 MTU 切片与 TCP/UDP 发送
│       │   │       └── sip/
│       │   │           ├── sip_manager.*            # 总控与事件循环
│       │   │           ├── register_manager.*       # 注册状态机（Digest 认证 / 注销）
│       │   │           ├── heartbeat_manager.*      # 心跳线程（30s）
│       │   │           ├── media_session_manager.*  # 视频推流与语音对讲会话管理
│       │   │           ├── event_dispatcher.*       # eXosip 事件分发
│       │   │           ├── sip_context.*            # eXosip 上下文（TCP 25060 监听、URI 构造）
│       │   │           ├── utils/                   # response_sender / sdp_parser / state_code / xml_builder
│       │   │           └── handlers/                # registration / message / call / default 事件处理器
│       │   └── jniLibs/<abi>/                       # 预编译 so（osipparser2 / osip2 / eXosip2）
│       ├── test/java/                               # SessionCoordinator 单元测试
│       ├── test/cpp/                                # Native 单元测试（PES 头 / 帧拆分 / SDP / 环形缓冲 / XML）
│       └── androidTest/                             # GB28181Pusher 仪表化测试
│
├── share/                                # 技术详解文档
├── SIP指令.md                             # SIP 信令交互示例
├── build_osip2.sh / build_exosip2.sh     # 第三方依赖交叉编译脚本
└── build_libyuv.sh / build_x264.sh
```

## 环境要求

| 项                         | 要求                                     |
|---------------------------|----------------------------------------|
| Gradle                    | 8.13                                   |
| Android Gradle Plugin     | 8.11.1                                 |
| Kotlin                    | 2.3.20                                 |
| JDK                       | 17                                     |
| NDK                       | 28.2.13676358                          |
| CMake                     | 3.22.1                                 |
| C++ 标准                    | C++17                                  |
| minSdk                    | 26（Android 8.0）                        |
| targetSdk / compileSdk    | 36                                     |
| 支持架构                      | armeabi-v7a / arm64-v8a / x86 / x86_64 |
| versionCode / versionName | 1001 / 1.0.0.1                         |

应用模块主要依赖：

| 依赖                                            | 版本     | 用途                       |
|-----------------------------------------------|--------|--------------------------|
| `com.github.AndroidCoderPeng:Kotlin-lite-lib` | 2.0.0  | 基础 Activity / KV 存储 / 扩展 |
| `androidx.core:core-ktx`                      | 1.17.0 | —                        |
| `androidx.appcompat:appcompat`                | 1.7.1  | —                        |
| `com.google.android.material:material`        | 1.13.0 | Material 组件              |
| `pub.devrel:easypermissions`                  | 3.0.0  | 动态权限申请                   |
| `com.google.code.gson:gson`                   | 2.14.0 | SIP 参数本地持久化              |

## 快速开始

### 1. 克隆并构建

```bash
git clone <仓库地址>
cd GB28181Pusher
./gradlew assembleDebug
```

APK 输出命名格式为 `GB28181Pusher_<yyyyMMdd>_<versionName>.apk`，Release 包位于
`app/build/outputs/apk/release/`。

### 2. 安装运行

安装到 Android 8.0 及以上设备后：

1. 首次启动 `MainActivity` 会通过 EasyPermissions 申请相机、麦克风权限（Android 10 以下额外申请写存储权限），
   授权后进入主界面并显示相机预览
2. 主界面控件：
    - **连接状态胶囊**：显示未注册 / 注册中 / 已注册（推流中）及当前服务模式
    - **录制角标**：录制中显示 REC 与计时
    - **音视频编码选择**：H.264 / H.265（默认 H.264）、PCMA / PCMU（默认 PCMA）；示例应用视频参数为
      720×1280、25fps、2.5Mbps、I 帧间隔 1s
    - **GB 服务**：本地服务 / 远程服务两张卡片，显示参数配置状态与目标地址
    - **推流控制**：本地录像、添加水印（默认勾选）、国标注册 / 注销流媒体、国标参数配置
3. 选择服务模式（本地 / 远程），点击「国标参数配置」填写平台参数（本地与远程参数独立保存，各自有内置默认值）：
    - 服务地址 / 服务端口（本地默认 `192.168.3.131:5060`，远程默认 `111.198.10.15:22175`）
    - 国标 ID（SIP 服务器 ID）
    - 国标域 ID（服务器域）
    - 国标设备 ID（国标设备编码）
    - 国标设备名、注册密码、经度、纬度
    - 本地服务模式下可点击「扫描」快速填入本地默认地址
4. 点击「国标注册」完成设备注册（未配置当前模式参数时会先弹出配置框，配置完成后自动注册）；
   已注册后按钮变为「注销流媒体」
5. 平台侧下发拉流 / 对讲信令后，自动开始推流 / 对讲
6. 「本地录像」开关可随时启停本地 MP4 录制：**不依赖注册与推流**，勾选即开录，取消即封口
7. 「添加水印」开关可实时启停 OpenGL 水印

> 注意：已注册不允许修改配置或切换服务模式；已注册或录制中不允许切换音视频编码格式，需先停止录制并注销当前推流。

### 3. SIP 参数说明

注册参数由 `SipParameter` 描述（`com.pengxh.media.sip.SipParameter`）：

| 字段                       | 说明                                                                                      |
|--------------------------|-----------------------------------------------------------------------------------------|
| `localHost`              | 本机 IP。`GB28181Pusher.init()` 内通过 `NetworkHelper` 自动解析（优先 UDP connect 路由探测，回退首个非回环 IPv4） |
| `serverHost`             | SIP 服务器 IP                                                                              |
| `serverPort`             | SIP 服务器端口                                                                               |
| `serverCode`             | SIP 服务器账号                                                                               |
| `serverDomain`           | SIP 服务器域                                                                                |
| `deviceCode`             | 设备国标编码（20 位）                                                                            |
| `deviceName`             | 设备名称（同时作为 User-Agent 与认证信息一部分）                                                          |
| `password`               | 认证密码                                                                                    |
| `longitude` / `latitude` | 经度 / 纬度                                                                                 |

参数经 Gson 序列化后保存在本地 KV：当前服务模式 key = `service_mode`（`local` / `remote`），
本地参数 key = `sip_parameter_local`，远程参数 key = `sip_parameter`，下次启动自动回显。

Native 侧 SIP 本地监听端口固定为 `LOCAL_PORT = 25060`（TCP），相关 URI 约定如下：

| 项             | 取值                                                                              |
|---------------|---------------------------------------------------------------------------------|
| From URI      | `sip:<deviceCode>@<serverDomain>`                                               |
| To URI        | `sip:<serverCode>@<serverDomain>`                                               |
| Proxy URI     | `sip:<serverHost>:<serverPort>`                                                 |
| Contact URI   | `<sip:<deviceCode>@<localHost>:25060;transport=TCP>`                            |
| REGISTER 路由   | Request-URI 使用 To URI，Route 使用 `<sip:serverHost:serverPort;lr>`                 |
| Via / Call-ID | Via host/port 固定为 `<localHost>:25060`，初始 REGISTER 的 Call-ID host 使用 `localHost` |

## 接口说明

### 国标库（`com.pengxh.media.GB28181Pusher`）

| 方法                                          | 说明                                                                                                                                                              |
|---------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `init(parameter, callback)`                 | 解析并缓存 `SipParameter`，自动解析 `localHost`，初始化 eXosip 上下文（TCP 25060 监听）并启动 SIP 事件循环；首次或参数/网络变化后调用（已创建实例时仅刷新回调与缓存参数）。参数校验失败回调 `3005`，初始化失败回调 `3000` / `3001` / `3003` |
| `register()`                                | 使用 `init()` 已缓存的参数发起注册；若已注册，内部先清理旧注册记录再重新注册                                                                                                                     |
| `unregister()`                              | 注销（仅已注册状态下发送 `expires=0` 的 REGISTER）                                                                                                                            |
| `setVideoCodec(codecType)`                  | 设置视频编码格式：`"H264"`（默认）/ `"H265"`，需在注册/起流前调用；切换会清空参数集缓存并重新等待首个 IDR                                                                                                |
| `setAudioCodec(codecType)`                  | 设置上行音频编码格式：`"G711A"`（默认，PCMA）/ `"G711U"`（PCMU），同步更新 PSM 音频 Stream Type 与 native PCM 编码分支                                                                        |
| `setVideoParameterSets(csd0, csd1)`         | 预注入视频参数集：H.264 传 `[SPS][PPS]`；H.265 传 `[VPS][SPS]` + `[PPS]`                                                                                                    |
| `pushVideoFrameBuffer(buffer, size, ptsUs)` | 推送视频帧，**推荐**：直传 MediaCodec 输出 `ByteBuffer`，比 `ByteArray` 版本少一次 Java→JNI 拷贝（JNI 内仍会拷贝一次到本地缓冲）                                                                    |
| `pushVideoFrameBytes(bytes, ptsUs)`         | 推送视频帧（`ByteArray`，**已废弃**，JNI 需整体拷贝）                                                                                                                            |
| `pushAudioOriginalFrame(pcm, ptsUs)`        | 推送原始 PCM（`ShortArray`），Native 侧按当前音频编码（`setAudioCodec`）编码为 G.711 A/μ 律                                                                                          |
| `pushAudioEncodedFrame(data, ptsUs)`        | 推送已编码的 G.711 数据（`ByteArray`），直接封装                                                                                                                               |
| `setAudioOutput(needG711)`                  | 是否回调下行**原始 G.711 裸流**（`onRawAudioReceived`）；解码后 PCM 始终回调，需在已注册状态下调用生效                                                                                           |
| `setNetworkMtu(mtu)`                        | 设置当前网络 MTU（字节），由 RTP 层动态调整单个 RTP 包负载上限；`≤0` 或过小值回退默认 1400（详见「PES 包与 RTP 分片」）                                                                                    |
| `releaseMuxer()`                            | 释放 PS 封装器（注销 / 注册失败时调用，清空参数集缓存与 PS 输出回调）                                                                                                                        |
| `shutdown()`                                | 销毁并回收所有资源（App 销毁时调用）                                                                                                                                            |

> `.so` 加载顺序不可调整：`osipparser2` → `osip2` → `eXosip2` → `GB28181Pusher`。

> `size` 必须传**本帧有效长度**（`MediaCodec.BufferInfo.size` 或 `buffer.remaining()`），
> 不可传 `buffer.capacity()`：capacity 是编码器申请的整块缓冲大小，
> 会把 padding / 旧帧数据当作有效帧写入，导致平台侧解析失败。

### 事件回调（`com.pengxh.media.sip.SipEventCallback`）

```kotlin
interface SipEventCallback {
    fun onEventReceived(code: Int, content: String?)          // SIP / 媒体事件，content 为事件码对应描述
    fun onAudioReceived(pcm: ShortArray)                      // 下行音频（已解码为 PCM，可直接 AudioTrack 播放）
    fun onRawAudioReceived(g711: ByteArray, type: Int)        // 下行音频原始裸流，type: 0=PCMU, 8=PCMA
}
```

> 两个音频回调均在 Native 接收线程触发，**必须先拷贝数据再投递到业务线程**，否则后续帧会覆盖缓冲区。

### 对讲播放器（`com.pengxh.media.audio.IntercomPlayer`）

内置的下行音频播放器（8kHz / 单声道 / 16bit，`MODE_STREAM`）：内部维护最多 50 帧（约 1s）的
缓冲队列，预缓冲 10 帧后开始播放，缓冲耗尽时补静音帧；队列满则丢弃最旧帧以保证实时性。

| 方法                   | 说明                                           |
|----------------------|----------------------------------------------|
| `onPcmReceived(pcm)` | 投入一帧 PCM（内部已 `copyOf()`，外部无需再拷贝）             |
| `start()`            | 启动播放协程（收到 `2200` 时调用）                        |
| `stop()`             | 停止播放、清空缓冲并释放 AudioTrack（收到 `2201` / 停止推流时调用） |

### 视频编码（`com.pengxh.encoder.video`）

```kotlin
val config = VideoEncoderConfig.Builder()
    .setCameraFacing(CameraCharacteristics.LENS_FACING_BACK)
    .setWidth(720).setHeight(1280)
    .setFrameRate(25).setBitrate(2_500_000)
    .setIFrameInterval(1)
    .build()

val watermark = WatermarkFilter().apply {
    setCompany("公司名称")
    setLocation("位置信息")
    setShowTime(true)
}

val encoder = VideoEncoder(
    activity, config, textureView, watermark, VideoCodecType.H264,
    object : FrameDataCallback {
        override fun onFrameEncoded(
            buffer: ByteBuffer,
            size: Int,
            ptsUs: Long,
            isKeyFrame: Boolean
        ) {
            // size 必须是本帧有效长度，不要用 buffer.capacity()
            if (isPushing) {
                GB28181Pusher.pushVideoFrameBuffer(buffer, size, ptsUs)
            }
            if (isRecording) {
                // 录制：拷贝出 ByteArray 交给 MP4Wrapper（见「本地录制」）
            }
        }

        override fun onVideoOutputFormatChanged(format: MediaFormat) {
            // 缓存 format：建 MP4 视频轨、以及 2100 时向 native 预注入参数集都需要它
        }

        override fun onEncoderError(e: Exception) = e.printStackTrace()
    })
encoder.start()
```

构造函数：`VideoEncoder(activity, config, textureView, filter, codecType, callback)`

- `config`：传 `null` 使用 `VideoEncoderConfig.createDefault()`（默认 720×1280@30fps、3Mbps、1s
  关键帧间隔、后置摄像头）
- `filter`：实现 `EglRenderFilter` 的帧处理滤镜，`WatermarkFilter` 为其实现；传 `null` 则直通
- `codecType`：`VideoCodecType.H264` / `VideoCodecType.H265`

主要方法：

| 方法                          | 说明                                                         |
|-----------------------------|------------------------------------------------------------|
| `start()`                   | 打开相机、建立预览会话（默认只预览不编码）                                      |
| `setEncodingEnable(enable)` | 开关编码推流（收到 2100/2101 时调用）                                   |
| `setCodecType(codecType)`   | 切换 H.264 / H.265，编码中调用会抛异常；下次 `setEncodingEnable(true)` 生效 |
| `getWatermarkController()`  | 获取水印控制器，用于运行时开关/更新水印                                       |
| `getEncoderState()`         | 查询当前编码器状态（`IDLE`/`STARTING`/`ENCODING`/`STOPPING`）         |
| `release()`                 | 释放相机、编码器与 GL 资源（幂等）                                        |

> `MediaCodec.BUFFER_FLAG_CODEC_CONFIG` 帧（SPS/PPS）不会通过 `onFrameEncoded` 回调，
> 参数集由 `onVideoOutputFormatChanged` 的 `csd-0` / `csd-1` 上报。

### 音频采集与编码（`com.pengxh.encoder.audio`）

音频侧采用**一次采集、两路扇出**的 `AudioPipeline`：

```
AudioCapture(48kHz/mono/16bit, 20ms=960 samples)
    ├── [G.711 分支] PcmResampler(48k→8k) → 160 样本对齐 → G711Encoder → 推流
    └── [AAC 分支]   AacEncoder(独立线程, 1024 样本/帧)      → 本地录制
```

注册了哪个回调就启用哪条分支；两条分支互不阻塞（G.711 同步算完立即返回，AAC 只入队），
运行期由 `AudioPipeline.applyBranches()` 按 `isPushing` / `isRecording` 独立启停，采集与编码器不重启。

```kotlin
val config = AudioEncoderConfig.Builder()
    .setCodecType(AudioCodecType.G711A)   // G.711 A 律 / μ 律；Builder 默认 G711U，示例应用默认 G711A
    .build()

val pipeline = AudioPipeline(activity, config).apply {
    // 分支一：G.711 → 推流
    setG711Callback(object : EncodedAudioCallback {
        override fun onFormatDefined(csd0: ByteArray) {}       // G.711 不触发
        override fun onEncodedFrame(data: ByteArray, ptsUs: Long) {
            if (isPushing) GB28181Pusher.pushAudioEncodedFrame(data, ptsUs)
        }
        override fun onError(e: Exception) = e.printStackTrace()
    })

    // 分支二：AAC → 本地录制
    setAacCallback(object : EncodedAudioCallback {
        override fun onFormatDefined(csd0: ByteArray) {
            mp4Wrapper?.setAudioFormat(MP4Wrapper.buildAacFormat(csd0, 48000, 1))
        }
        override fun onEncodedFrame(data: ByteArray, ptsUs: Long) {
            mp4Wrapper?.writeAudioFrame(data, ptsUs)
        }
        override fun onError(e: Exception) = e.printStackTrace()
    })
}
pipeline.start()   // isPushing || isRecording 时启动；两者都停时 stop()
```

关键参数：

| 项        | 取值                                                                                                     |
|----------|--------------------------------------------------------------------------------------------------------|
| 采集       | 48000 Hz / 单声道 / 16bit，每帧 960 样本（20ms）；AudioRecord 生产 + 调度双线程，5 帧有界队列（约 100ms，满则丢最旧）                   |
| G.711 分支 | 48 阶 Hamming 窗 FIR 低通 + 6:1 抽取重采样到 8000 Hz，每帧 160 样本 → 160 字节/20ms，与 Native `G711_FRAME_SIZE = 160` 对齐 |
| AAC 分支   | AAC-LC，48000 Hz / 单声道 / 96 kbps，每帧 1024 样本，独立编码线程，输入队列 5 帧（满则丢最旧）                                      |
| 时间戳      | `System.nanoTime() / 1000`，与视频 pts 同属 CLOCK_MONOTONIC 时间基                                              |

> ⚠️ 音频 pts **必须**与视频同基（`System.nanoTime()/1000`）。
> 若从 0 归零计数（如 `frameIndex × 20ms`），同一条 PS 流会混入两个纪元的时间戳，
> 接收端缓冲音频会导致延迟线性增长。

> ⚠️ 48k → 8k 重采样在滤波器预热期会少产出几个样本，`AudioPipeline` 内部用 `mG711Pending`
> 暂存残量并按 20ms 步进 pts（偏差超过 15ms 自动重锚），保证喂给 `G711Encoder` 的永远是整 160 样本。

下行（对讲）音频的输出通道按需声明：

```kotlin
GB28181Pusher.setAudioOutput(needG711 = true)   // 额外回调原始 G.711 裸流
```

## 本地录制

录制是一个**独立于推流**的会话：由 UI 开关控制，不依赖注册与推流状态。
视频编码与音频采集的生命周期 = `isPushing || isRecording`，G.711 / AAC 分支分别绑定 `isPushing` /
`isRecording`。

### 状态机

音频编码按用途拆成两条独立分支：**G.711（推流）** 与 **AAC（录像）**，生命周期互不耦合。

| 事件             | isPushing | isRecording | 视频编码   | G.711（推流） | AAC（录像） | MP4      | 推 native |
|----------------|-----------|-------------|--------|-----------|---------|----------|----------|
| 勾选录制（未推流）      | false     | → true      | **开启** | 关         | **开启**  | 建会话，等关键帧 | 不推       |
| 勾选录制（推流中）      | true      | → true      | 已开（幂等） | 已开        | **开启**  | 建会话，等关键帧 | 继续       |
| 2100 开始推流（录制中） | → true    | true        | 已开     | **开启**    | 已开      | **不动**   | **开始推**  |
| 2101 停止推流（录制中） | → false   | true        | **继续** | **停止**    | 继续      | **继续**   | 停推       |
| 2100 开始推流（未录制） | → true    | false       | 开启     | **开启**    | 关       | 不动       | **开始推**  |
| 2101 停止推流（未录制） | → false   | false       | **停止** | **停止**    | 关       | 不动       | 停推       |
| 取消勾选（推流中）      | true      | → false     | 继续     | 继续        | **停止**  | **封口**   | 继续       |
| 取消勾选（未推流）      | false     | → false     | **停止** | 关         | **停止**  | **封口**   | —        |

补充约束：

- 推流恢复（2100）时强制编码器出一个 IDR，避免平台从 P 帧开始解不出来
- MP4 会话延后到首个视频关键帧才 `MediaMuxer.start()`，此前不写任何样本
- 若会话已建但未收到任何关键帧就取消，封口时不生成 0 字节空文件

### 用法

```kotlin
// 开录
val file = File(getExternalFilesDir(Environment.DIRECTORY_MOVIES), "VID_$timeStamp.mp4")
mp4Wrapper = MP4Wrapper.create(file.absolutePath).setStartOnKeyFrame(true).apply {
    cachedVideoFormat?.let { setVideoFormat(it) }                       // 编码器输出格式
    cachedAacCsd0?.let { setAudioFormat(MP4Wrapper.buildAacFormat(it, 48000, 1)) }
}
isRecording = true
syncMediaPipeline()   // 拉起编码 + 录音（幂等）

// 停录（封口，独立线程执行，保证 moov 写入）
mp4Wrapper?.stopAndRelease()
mp4Wrapper = null
isRecording = false
syncMediaPipeline()
```

要点：

- **两轨齐备且收到首个视频 IDR 才 `start()`**：视频 `setVideoFormat()` + 音频 `setAudioFormat()` 都调用，
  并开启 `setStartOnKeyFrame(true)` 等首个关键帧写入时才启动 muxer；
  纯视频录制可通过 `setExpectAudioTrack(false)` 关闭等待
- **录制起点对齐关键帧**：示例应用在首个 IDR 写入后记录 `recordStartPtsUs`，之前的视频帧与音频帧均丢弃，
  避免文件开头"有声音没画面"
- **非单调 pts 直接丢弃**：`MediaMuxer` 硬性要求每轨 pts 严格递增
- **封口必须调用 `stopAndRelease()`**，否则不写 moov，文件无法播放
- 单帧上限 2MB；从未成功 `start()`（无有效数据）时自动删除 0 字节残留文件

### 输出规格

| 项   | 取值                                                    |
|-----|-------------------------------------------------------|
| 路径  | `getExternalFilesDir(Environment.DIRECTORY_MOVIES)`   |
| 命名  | `VID_yyyyMMdd_HHmmss.mp4`                             |
| 容器  | MPEG-4（`MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4`） |
| 视频轨 | `video/avc` 或 `video/hevc`，透传编码器输出格式（含 csd-0 / csd-1） |
| 音频轨 | `audio/mp4a-latm`（AAC-LC），48 kHz / 单声道 / 96 kbps      |

## 事件码说明

`onEventReceived` 回传的事件码（完整码表见 `pusher/src/main/cpp/src/sip/utils/state_code.cpp`），
`content` 为码表对应的中文描述。

示例应用把事件码交给纯 Kotlin 的 `SessionCoordinator.onSipEvent(code)`：它更新不可变 `SessionState`，
并返回一组 `SessionEffect`（`SyncMediaPipeline` / `InjectVideoParameterSets` / `StartRecording` /
`StopRecording` / `StartIntercom` / `StopIntercom` / `ReleaseMuxer`），由
`MainActivity.executeEffect()`
逐条执行。协调器内部加锁串行化状态迁移，读侧无锁，可从任意线程调用。

| 码值     | 含义             | SessionCoordinator 产出的 SessionEffect / 状态变更                                                            |
|--------|----------------|--------------------------------------------------------------------------------------------------------|
| `1000` | 注册成功           | `isRegistered = true`，无副作用；按钮切换为「注销流媒体」                                                                |
| `201`  | 注销成功           | 复位 `isRegistered / isPushing / isIntercomActive`；`SyncMediaPipeline` + `StopIntercom` + `ReleaseMuxer` |
| `2100` | 开始推流           | `isPushing = true`；`SyncMediaPipeline` → `InjectVideoParameterSets`（先同步管线，再预注入参数集）                     |
| `2101` | 停止推流           | `isPushing = false, isIntercomActive = false`；`SyncMediaPipeline` + `StopIntercom`                     |
| `2109` | RTP 端口分配/初始化失败 | 无状态变更；Native 同时回复 INVITE 500 响应                                                                        |
| `2200` | 开始接收音频         | `isIntercomActive = true`；`StopIntercom` → `StartIntercom`（先停旧播放器，再新建并启动）                              |
| `2201` | 停止接收音频         | `isIntercomActive = false`；`StopIntercom`                                                              |
| `2202` | 语音对讲 INVITE 失败 | 无状态变更                                                                                                  |
| `2203` | 语音对讲 SDP/连接失败  | 无状态变更                                                                                                  |
| `408`  | 请求超时           | 同 `201`（视为注册失败；注册响应状态码为 0 时映射为 408）                                                                    |
| `0`    | 未知 / 异常事件      | 同 `201`                                                                                                |
| `2001` | 发送注册请求失败       | 同 `201`                                                                                                |
| `2003` | 发送认证注册失败       | 同 `201`                                                                                                |
| `2007` | 注册已过期          | 同 `201`                                                                                                |
| `3005` | 配置参数无效         | 同 `201`（Native 解析/校验 `SipParameter` 失败时发出）                                                             |

> 所有"停止类"事件（2101 / 201 / 408 等）都只复位 `isPushing`，**不停止录制**：
> `SyncMediaPipeline` 按 `isPushing || isRecording` 决定是否真的停编码/录音。
>
> 收到平台 BYE 时，`CallHandler` → `MediaSessionManager::call_closed` → `stop_push_stream(true)` 直接回调
> `2101`；`state_code.cpp` 中的 `2107` 仅为码表预留，运行时不会发出。
>
> 网络变化（Wi-Fi / 蜂窝切换）时，`MainActivity` 通过 `ConnectivityManager.NetworkCallback`
> 监听网络变化，1s 去抖后若当前处于已注册状态且不在注册/注销流程中，则同步 MTU、重新
`init(parameter, callback)`
> 解析本机地址并 `register()`（`registering` / `unregistering` 防重入）。

其余区间：

- `1xx`–`6xx`：SIP 标准响应码
- `1000`：注册成功回调码；`1000`–`1099` 其余为 eXosip2 事件类型区间
- `1100`–`1199`：osip2 返回码
- `2000`–`2099`：注册相关错误
- `2100`–`2199`：媒体流相关
- `2200`–`2299`：语音对讲相关
- `2300`–`2399`：消息处理相关
- `2400`–`2499`：设备控制相关
- `3000`–`3099`：系统 / 网络错误

---

# Android 平台 GB/T 28181-2016 推流与语音对讲技术详解

## 推流流程

### 1. 初始化 SIP 参数并注册到国标平台

- **Kotlin 层**：组装 `SipParameter`（设备 ID、服务器地址、端口、经纬度等），调用
  `GB28181Pusher.init(parameter, callback)`
- **Native 层**：`SipManager` 解析并缓存参数，`SipContext` 初始化 eXosip 上下文并以 **TCP 25060** 监听；
  关闭初始外请求的 Route 剥离（`EXOSIP_OPT_REMOVE_PREROUTESET = 1`）以便手工指定 Route；
  `RegisterManager` 基于状态机（`IDLE → SENT_INITIAL → SENT_AUTH`）发起注册，支持 Digest MD5 认证
- **注册请求**：Request-URI 使用 To URI（`sip:serverCode@serverDomain`），Route 指向
  `<sip:serverHost:serverPort;lr>`，
  From/To/Contact/Via/Call-ID 按上文 SIP 参数约定构造，User-Agent 为`GB28181-Device/1.0 <deviceName>`
- **注册成功**：启动 `HeartbeatManager`（30s 间隔）并回调 `1000`
- **注销**：`unregister()` 发送 `expires=0` 的 REGISTER，成功后停止心跳、静默释放全部媒体资源并回调
  `201`
- **时间戳基准**：音视频帧的时间戳（微秒）由采集侧产生，Native 侧统一转换为 90kHz

### 2. 视频采集与预处理

- 采用 **Camera2** API 采集，输出送入 OpenGL ES 渲染管线（`EglCore` / `EglRenderLayer` /
  `FrameEglRenderer`）
- 渲染管线完成**画面旋转、缩放与水印叠加**，再通过 `MediaCodec` 输入 Surface 实现硬件编码
- 编码输出经 `FrameDataCallback` 以 `ByteBuffer` + `size` 零拷贝回调给业务层；`CODEC_CONFIG` 帧不回调，
  参数集由 `onVideoOutputFormatChanged` 的 `csd-0` / `csd-1` 上报

> ⚠️ 回调返回的 `ByteBuffer` 与 MediaCodec 输出缓冲区共享内存，**必须在回调返回前完成数据投递**。

### 3. 音频采集与编码

- 使用 `AudioRecord` 采集原始 PCM（**48kHz** / 单声道 / 16bit，每帧 960 样本 = 20ms）
- 选 48k 的原因：多数设备麦克风原生率即 48k（免设备侧二次重采样），且与 G.711 的 8kHz 成 6:1 整数比
- `AudioPipeline` 一次采集、两路扇出：
    - **G.711 分支**（给推流）：`PcmResampler` 48k → 8k（48 阶 FIR 抗混叠 + 6 倍抽取），
      凑满 160 样本后由 `G711Encoder` 编码为 μ-law / A-law，输出 160 字节/20ms，与 Native
      `G711_FRAME_SIZE = 160` 对齐
    - **AAC 分支**（给本地录制）：`AacEncoder` 独立线程攒满 1024 样本编码为 AAC-LC 48kHz / 96kbps
- 每帧时间戳取 `System.nanoTime() / 1000`（微秒），与视频帧共用同一 CLOCK_MONOTONIC 时间基

### 4. 拉流信令触发视频编码

**默认状态**：客户端仅进行本地预览，不执行编码和推流操作

**触发机制**：当国标平台下发拉流信令（INVITE + SDP）后，`MediaSessionManager` 完成 SDP 协商并回调 `2100`
，此时启动编码推流：

1. **SDP 协商**：解析平台下发的 SDP，获取收流 IP / 端口、传输协议（TCP / UDP）、`ssrc`、`setup`、媒体类型；
   若已有推流会话先释放旧会话
2. **RTP 通道**：按 Offer 的传输协议调用 `RtpSender` 初始化 TCP 连接（主动连接，2s 超时）或 UDP socket；
   失败时回调 `2109` 并回复 INVITE `500`；随后重置 `PsMuxer` 会话状态，强制从下一个 IDR 起流
3. **SDP Answer**：`build_upstream_sdp()` 构造 `m=video 25060 TCP/RTP/AVP 96`、`a=sendonly`、
   `a=rtpmap:96 PS/90000`、`a=connection:new`、`y=<ssrc>`，随 `200 OK` 返回平台
4. **视频编码**：`MediaCodec`（H.264 / H.265）输出完整帧数据，携带 `ptsUs` 与关键帧标记
5. **时间戳记录**：记录每帧编码完成时的时间戳（微秒）

### 5. 视频帧封装为 MPEG-2 PS 流（高复杂度环节）

#### 5.1 格式探测与归一化

Native 侧先探测视频帧数据格式：

- **AnnexB**（起始码 `00 00 00 01` / `00 00 01`）：直接使用
- **AVCC**（长度前缀）：调用 `frame_splitter::avcc_to_annexB()` 转为 AnnexB（长度非法或尾部截断返回失败丢帧）
- 其他：丢弃该帧

> ⚠️ 因此业务层**无需关心**编码器输出的是 AnnexB 还是 AVCC，Native 侧已统一处理。

#### 5.2 时间戳转换

```cpp
// GB28181Pusher.cpp: us_to_90k()，保留亚毫秒余量
uint64_t pts_90kHz = static_cast<uint64_t>(pts_us / 1000) * 90
                   + static_cast<uint64_t>(pts_us % 1000) * 90 / 1000;
```

> ⚠️ **强制要求**：GB/T 28181-2016 规定必须使用 90kHz 时间基准，否则收流端无法解码导致无画面。
> 先除法再乘法，避免大时间戳溢出。

#### 5.3 NALU 拆分与关键帧处理

- 按起始码将整帧拆分为 NALU（H.264 取 NAL 头低 5 位，H.265 取第 1 字节的 6 位类型）
- 提取并缓存参数集：H.264 缓存 SPS(7) / PPS(8)；H.265 额外缓存 VPS(32)（SPS 33 / PPS 34）
- 识别 IDR 帧：H.264 为 type 5；H.265 为 type 19（IDR_W_RADL）/ 20（IDR_N_LP）
- SEI（H.264 type 6 / H.265 type 39、40）及其他未列出的 NALU 类型当前直接丢弃
- 会话开始后**等待首个 IDR 帧**，此前所有视频帧丢弃；首个 IDR 发送前，所有音频帧也丢弃

#### 5.4 IDR 帧封装流程

- H.264：`[起始码] + [SPS] + [PPS] + [IDR 帧]` → 封装为 PES 包
- H.265：`[起始码] + [VPS] + [SPS] + [PPS] + [IDR 帧]` → 封装为 PES 包

> ⚠️ **传输顺序强制要求**：IDR 帧必须先于任何其他帧发送，参数集缺失会导致平台无法解析画面。
> 参数集优先取当前帧内嵌值，否则取缓存（可由 `setVideoParameterSets()` 预热）；
> H.265 下若 VPS / SPS / PPS 三者缺一，该 IDR 帧会被直接丢弃。

#### 5.5 非 IDR 帧封装流程

组帧顺序：`[起始码] + [P 帧]` → 封装为 PES 包

#### 5.6 PES 与 MPEG-2 PS 封装

**PES 包头**（`header_builder::build_pes_header()`，固定 14 字节）：

| 字段                     | 取值 / 说明                                              |
|------------------------|------------------------------------------------------|
| 起始码 + Stream ID        | `00 00 01` + 视频 `0xE0` / 音频 `0xC0`                   |
| PES_packet_length      | 头剩余长度（8）+ 负载长度；总长超过 `0xFFFF` 时按 MPEG-2 规范填 `0` 表示不定长 |
| 标志字节                   | `0x87`（MPEG-2、数据对齐、原始流）/ `0x80`（仅含 PTS）              |
| PES_header_data_length | `0x05`                                               |
| PTS                    | 33 位 PTS + 3 个 marker 位，`'0010'` 前缀                  |

**PS 包**（`PsMuxer::build_ps_packet()`），遵循「一帧视频 = 一个 PES 包 = 一个 PS 包」：

- **PS Pack Header**（14 字节）：起始码 `00 00 01 BA`，SCR 取帧 `pts_90k`（33 位，`scr_ext = 0`），
  `program_mux_rate = 0x6270`，保留位全 1（末字节 `0xF8`）
- **System Header**（18 字节）：起始码 `00 00 01 BB` + 长度 `0x000C`（12 字节内容），
  声明视频/音频流 ID 与 P-STD 缓冲界
- **PSM**（Program Stream Map）：起始码 `00 00 01 BC`，`0xE1 0xFF`，ES Map 含视频与音频两项；
  CRC32 使用 MPEG-2 标准算法（多项式 `0x04C11DB7`，初值 `0xFFFFFFFF`，无反射、无最终异或），
  校验范围从 `program_stream_map_version` 到 ES Map 结束，**不包含 PSM 长度字段**
- **关键帧（IDR）**：`[PS Pack Header][System Header][PSM][PES 包]`
- **非关键帧**：`[PS Pack Header][PES 包]`

视频 `Stream Type`：`0x1B`（H.264）/ `0x24`（H.265）；音频 `Stream Type`：`0x90`（PCMA/G.711A）/
`0x91`（PCMU/G.711U）。视频 `Stream ID = 0xE0`，音频 `Stream ID = 0xC0`。

> ⚠️ **字节级精度要求**：系统头与 PSM 的封装涉及复杂的字节与 Bit 位操作，每个字节的含义必须严格符合
> MPEG-2 PS 规范。

### 6. 音频帧编码与 MPEG-2 PS 流封装

#### 6.1 两种投递方式

| 方式     | 调用                                   | 编码位置                                                                                |
|--------|--------------------------------------|-------------------------------------------------------------------------------------|
| 已编码    | `pushAudioEncodedFrame(g711, ptsUs)` | Java 层 `G711Encoder`（推荐，A/μ 律可选）                                                    |
| 原始 PCM | `pushAudioOriginalFrame(pcm, ptsUs)` | Native 层 `audio_processor::pcm_to_alaw()` / `pcm_to_ulaw()`（由 `setAudioCodec()` 决定） |

#### 6.2 时间戳转换

```cpp
// GB28181Pusher.cpp: us_to_90k()，保留亚毫秒余量
uint64_t pts_90kHz = static_cast<uint64_t>(pts_us / 1000) * 90
                   + static_cast<uint64_t>(pts_us % 1000) * 90 / 1000;
```

> ⚠️ **同步关键**：90kHz 时间基准是保证音画同步的核心要求。

#### 6.3 PES 与 PS 封装

整帧 G.711 数据（160 字节/20ms）封装为音频 PES 包（`Stream ID = 0xC0`），再封装为独立的 PS 包：
`[PS Pack Header][音频 PES 包]`。

> ⚠️ **重要区分**：音频帧均为非关键帧，**不携带** System Header 与 PSM；首个视频 IDR 发送前音频帧会被丢弃。
> 当前实现中音频与视频各自独立成 PS 包，由 RTP 层按同一时间基分别切片发送。

### 7. PES 包与 RTP 分片处理

#### 7.1 PS 包完整交给 RTP 层

`PsMuxer` 不再按 MTU 切割 PES 包：一帧视频 / 一帧音频分别完整封装为一个 PS 包后，通过回调交给
`RtpSender::send_data_packet()`，由 RTP 层统一按当前 `max_rtp_payload` 切片。

#### 7.2 MTU 限制适配

`GB28181Pusher.setNetworkMtu(mtu)` → `RtpSender::set_network_mtu()`，动态计算单个 RTP 包负载上限：

```
effective_mtu = min(mtu, 1500)
available     = effective_mtu - 68
max_rtp_payload = min(available, 1400)
```

其中 `68` 为协议头开销预留：IP(20) + TCP(20) + RFC4571 长度头(4) + RTP(12) + 余量(12)。
`mtu ≤ 0`（含 API < 29 取不到 MTU）或 `available < 200` 时回退默认 `MAX_RTP_PAYLOAD = 1400`，
避免分片上限过小或为 0。该值用 `std::atomic<size_t>` 存储，写侧（网络变化）与读侧（发送线程）无锁同步。
示例应用在 `ConnectivityManager.NetworkCallback`（`onAvailable` / `onLinkPropertiesChanged`
）及注册前、网络重注册前同步 MTU。

#### 7.3 RTP 分片策略

常量定义见 `pusher/src/main/cpp/src/common/global_definition.hpp`：

| 常量                    | 值    | 说明                                  |
|-----------------------|------|-------------------------------------|
| `MAX_RTP_PAYLOAD`     | 1400 | 单个 RTP 包负载默认/最大长度                   |
| `MAX_RTP_PACKET`      | 1412 | 完整 RTP 包最大长度（12 字节 RTP 头 + 1400 负载） |
| `TCP_POLL_TIMEOUT_MS` | 200  | TCP 发送等待可写的最长阻塞时间（ms）               |

- RTP 头固定 12 字节，`V=2`，`PT=96`（PS 流），`SSRC`/初始 `seq` 来自 SDP `y=` 字段（缺失或非法时随机生成）
- 一个完整 PS 包按 `max_rtp_payload` 切片为多个 RTP 包：**同一帧所有 RTP 包时间戳相同，仅最后一个包置
  marker=1**，
  `seq` 逐包递增
- 同一帧的所有 RTP 包在同一把锁内连续发出，避免与音频包交错

#### 7.4 封装传输

> ⚠️ **协议一致性要求**：必须严格按照 SDP 协商的传输方式与端口发送，否则平台会丢弃数据包。

- **TCP 模式**：每包前加 4 字节前景长度头（`0x24 '$'` + channel `0x00` + 2 字节大端长度，RFC4571 风格），
  循环发送处理 `EINTR` / `EAGAIN`（`poll` 超时 200ms）；发送失败会关闭 socket
- **UDP 模式**：非阻塞 `sendto`，发送缓冲区 512KB；短写/发送失败仅记录日志

### 8. 网络传输

#### 8.1 传输模式

- **TCP 模式**：连接可靠、抗丢包，适合网络环境不稳定场景；设备侧主动连接平台
- **UDP 模式**：延迟更低，适合实时性要求高的场景；发送目标由 SDP 决定

#### 8.2 协议协商

传输协议由平台 SDP 协商确定，客户端通过 `MediaSessionManager` 动态适配，无需业务层干预。

---

## 语音对讲流程

### 1. 接收平台 Notify 语音对讲信令

- **信令监听**：`MessageHandler` 监听平台下发的 MESSAGE 请求（校验
  `Content-Type: Application/MANSCDP+xml` 与 XML 合法性）
- **先回复 200 OK**：避免平台重发，再进行业务处理
- **参数解析**：识别 `Notify` 下 `CmdType` 为 `Broadcast` 的信令，解析出 `SourceID`、`TargetID`
- **发起对讲**：调用 `MediaSessionManager::init_audio_receiver()`

### 2. 初始化本地 TCP 客户端并发送 INVITE

- **TCP 初始化**：`AudioReceiver` 创建 TCP socket，绑定任意本地端口（`0.0.0.0:0`）并获取系统分配的端口
- **SDP 构造**：`build_downstream_sdp()` 按当前实现构造 PCMU 下行 SDP：
  `m=audio <port> TCP/RTP/AVP 0 96`、`a=setup:active`、`a=rtpmap:0 PCMU/8000`、`a=rtpmap:96 PS/90000`、
  `a=recvonly`、`y=<随机 SSRC>`
- **INVITE 发送**：携带 SDP 向平台发起 INVITE，`Subject` 格式为 `<SourceID>:1,<TargetID>:1`

> ⚠️ **TCP 选择原因**：设备通常位于内网、平台位于公网，设备主动连接平台 TCP 端口可建立双向媒体链路；
> UDP 模式需自行实现 NAT 穿透或打洞，复杂度较高——暂未实现。

### 3. 等待平台回复 SDP 并建立连接

- 解析平台 200 OK 的 SDP，获取平台 TCP IP 与端口（`c=` / `m=`）
- 平台 SDP Answer 中 payload 8 识别为 PCMA、payload 0 识别为 PCMU，决定解码方式
- 发送 ACK 后，`AudioReceiver` 主动连接平台地址（非阻塞 connect，接收线程内最长等待 5s）
- 连接成功后回调 `2200`；连接失败/超时回调 `2203` 并释放音频会话

> ⚠️ **高性能接收要求**：采用【独立接收线程 + 256KB 环形缓冲区】架构，避免高频数据接收成为系统瓶颈。
> 环形缓冲使用率过高时按 160 字节帧边界丢弃约 25% 旧数据，避免帧错位。

### 4. 数据解码与播放

接收到的 G.711 数据 Android 端无法直接播放，Native 侧按帧（160 字节）切分并解码为 PCM 后回调：

| 回调                               | 数据类型         | 说明                                  |
|----------------------------------|--------------|-------------------------------------|
| `onAudioReceived(pcm)`           | `ShortArray` | 已解码 PCM，可直接 `AudioTrack.write()` 播放 |
| `onRawAudioReceived(g711, type)` | `ByteArray`  | 原始裸流，`type`：0 = PCMU，8 = PCMA，需自行解码 |

解码后 PCM 通道（`onAudioReceived`）始终回调；原始 G.711 裸流通道（`onRawAudioReceived`）由
`GB28181Pusher.setAudioOutput(needG711)` 控制（需已注册），不需要时可关闭以省去回调开销。

平台音频 TCP 帧结构：`[03 2c][RTP 头(12 字节)][音频数据(160 字节)]...`。
`AudioReceiver` 在 256KB 环形缓冲中搜索 `03 2c 80 88`（`$` 通道 0 + RTP 头）标记，
跳过 14 字节头后逐帧读取 160 字节 G.711；若头前残留字节不是 160 的整数倍则作为错位垃圾丢弃。

示例应用的播放链路：

```
onAudioReceived → IntercomPlayer.onPcmReceived() → 缓冲队列(≤50帧) → IO 协程
                                                → AudioTrack(8kHz/MONO/16bit, MODE_STREAM)
```

`IntercomPlayer` 内部已 `copyOf()`，外部无需再拷贝；缓冲耗尽时补静音帧，队列满则丢最旧帧保实时。

> ⚠️ **回调线程注意**：音频回调在 Native 接收线程触发，业务层必须**先 `copyOf()` 再投递**，否则数据会被后续帧覆盖。

---

## 第三方依赖编译

`pusher` 模块通过 `jniLibs` 引入预编译的 `libosipparser2.so`、`libosip2.so`、`libeXosip2.so`（三者均基于
Android 8 / API 26、NDK r28c 编译，已按 16 KB page size 对齐，适配 Android 15+ 16 KB 内存页设备；
`CMakeLists.txt` 也设置了 `-Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384`）。
如需重新编译，可使用仓库根目录的交叉编译脚本：

```bash
./build_osip2.sh      # osip2 + osipparser2
./build_exosip2.sh    # eXosip2（依赖 osip2）
./build_libyuv.sh     # libyuv（如果使用 camera1 则需要自己编译此库，然后用它处理画面旋转、水印等一系列逻辑，较复杂且性能不好，不建议）
./build_x264.sh       # x264（如果采用 ffmpeg 软编码，则需要自己编译此库，较复杂且性能不好，不建议）
```

产物需按 ABI 放入 `pusher/src/main/jniLibs/<abi>/`。

> 说明：当前视频链路已改为 Camera2 + OpenGL ES + MediaCodec 硬编，
> `libyuv` 与 `x264` 不再是主链路的必需依赖，脚本保留仅供扩展使用。

## 测试

| 测试套件                                                | 位置                                                                | 运行方式                                                                   |
|-----------------------------------------------------|-------------------------------------------------------------------|------------------------------------------------------------------------|
| 编码器 Java 单元测试（G.711 / 重采样 / 队列 / 配置）                | `encoder/src/test/java`                                           | `./gradlew :encoder:testDebugUnitTest`                                 |
| 会话协调器单元测试                                           | `pusher/src/test/java/com/pengxh/media/SessionCoordinatorTest.kt` | `./gradlew :pusher:testDebugUnitTest`                                  |
| Native 纯逻辑单测（PES/PS 头、帧拆分、SDP 解析与构造、环形缓冲、XML 构造）    | `pusher/src/test/cpp`                                             | `cd pusher/src/test/cpp && ./run_on_device.sh`（需连接真机/模拟器，详见该目录 README） |
| 编码器仪表化测试（AacEncoder / AudioPipeline / VideoEncoder） | `encoder/src/androidTest`                                         | `./gradlew :encoder:connectedDebugAndroidTest`                         |
| 国标库仪表化测试                                            | `pusher/src/androidTest`                                          | `./gradlew :pusher:connectedDebugAndroidTest`                          |

## 参考文档

- `SIP指令.md`：SIP 信令交互示例（Catalog、DeviceInfo、DeviceStatus、DeviceControl、Broadcast 等）
- `share/Android端GB28181推流与语音对讲技术详解.md`：完整技术详解
- `pusher/src/test/cpp/README.md`：Native 单元测试说明与覆盖范围
