# Android 端 GB28181 推流与语音对讲技术详解

## 1、背景与目标

### 1.1 什么是GB28181？

GB/T 28181
是中国国家标准《公共安全视频监控联网系统信息传输、交换、控制技术要求》，由公安部主导制定，广泛应用于公安、交通、应急管理、智慧城市等关键领域。该标准的核心目标是实现不同厂商设备与平台之间的标准化互联互通，打破信息孤岛，构建统一、开放的视频监控联网体系。
在 GB/T 28181 标准框架下：

* 设备注册：所有前端设备（如 IPC、NVR、移动终端等）通过 SIP（Session Initiation Protocol）
  协议向中心管理平台进行注册与身份认证；
* 媒体传输：音视频流采用 RTP/RTCP 协议进行实时传输，并以 PS（Program Stream） 封装格式进行打包；
* 核心功能：标准支持包括实时视频预览、云台控制（PTZ）、语音对讲、报警信息上传、录像回放等在内的多种业务功能，满足多场景下的视频监控与联动需求。

### 1.2 为什么要在Android上实现？

随着移动执法、单兵作战、车载布控等应用场景的快速发展，Android 设备（如执法记录仪、手持终端、智能安全帽等）亟需作为前端设备接入
GB/T 28181 视频监控平台。
传统方案通常依赖厂商私有 SDK（如 EasyGBD）或专用嵌入式硬件，存在封闭性强、扩展性差、成本高等问题。为突破上述限制，我们致力于构建一套自主可控的
GB/T 28181 推流解决方案，目标如下：

* 完全自主可控：从协议栈到媒体处理链路实现全栈自研，摆脱对第三方 SDK 的依赖（基础库除外）；
* 广泛平台兼容：确保与主流 GB/T 28181 中心平台（如海康、大华、宇视等）无缝对接；
* 跨平台可移植：以 Android 为起点，逐步将核心能力迁移至 PC（Windows/Linux）及各类嵌入式主板（如 ARM
  架构开发板），实现一次开发、多端复用，显著降低自研产品的研发与部署成本。

### 1.3 本次分享目标

通过本次分享，您将能够：

* 理解 GB/T 28181 的核心协议流程，包括设备注册、媒体协商、信令交互等关键环节；
* 掌握 Android 端实现音视频推流与双向语音对讲的关键技术，涵盖采集、编码、封装、SIP 信令集成及实时传输等核心模块。

## 2、GB28181协议核心机制

### 2.1 整体通信模型

![整体通信模型](整体通信模型.jpg)

### 2.2 关键信令流程

2.2.1 设备注册（REGISTER）

* 设备向中心平台发送 `REGISTER` 请求，发起注册；
* 平台返回 `401 Unauthorized`，要求进行身份认证；
* 设备根据平台提供的认证参数（如 realm、nonce）计算 Digest 认证头，并重发 `REGISTER` 请求；
* 平台验证通过后，返回 `200 OK`，设备注册成功。

2.2.2 实时视频请求（INVITE - 音视频PS流）

* 中心平台向设备发送 `INVITE` 请求，其中携带 SDP 描述，指定媒体类型为 `video/PS` 及目标 RTP
  传输地址（IP:Port）；
* 设备解析 SDP，确认媒体格式（H.264 编码、PS 封装）和接收端地址；
* 设备回复 `200 OK`，并在响应 SDP 中声明自身支持的媒体参数，完成会话协商；
* 双方建立 RTP 通道，设备开始向指定地址推送 PS 封装的视频流。

2.2.3 语音对讲（INVITE - 音频数据）

* 平台发起音频 `INVITE` 请求，SDP 中指定音频编码格式（如 `audio/G711U` 或 `G711A`）及接收端口；
* 设备响应 `200 OK` 后，启动音频 RTP 接收线程，并连接平台指定端口；
* 接收到 G.711 音频流后，设备将其解码为 PCM 数据，并通过 `AudioTrack` 实时播放，实现下行语音播放。

2.2.4 会话终止（BYE）

* 平台主动发送 `BYE` 请求，终止当前媒体会话；
* 对端回复 `200 OK` 确认后，双方释放相关资源，包括停止视频推流、关闭音频播放/采集等。

### 2.3 SIP流程时序图

![流程时序图](流程时序图.jpg)

### 2.4 推流整体流程图

![整体流程图](整体流程图.jpg)

## 3、Android端整体架构

![整体架构](整体架构.jpg)

## 4、PS（MPEG-2）流数据结构

![流数据结构](流数据结构.jpg)

## 5、推流实现详解

推流是 GB/T 28181 前端设备的核心功能。其本质是在中心平台发起视频请求后，将本地摄像头采集的画面进行编码与封装，生成符合标准的
MPEG-TS/PS（Program Stream） 流，并通过 RTP/RTCP 协议实时发送至平台指定的网络地址。

整个推流过程涵盖五大关键环节：
**信令交互 → 媒体采集 → 音视频编码 → PS 封装 → RTP 网络传输。**

下文将分步骤详细说明各模块的实现逻辑。

### 5.1 SIP注册

SIP（Session Initiation Protocol）是 GB/T 28181 标准中用于会话控制的核心信令协议。所有前端设备必须首先向中心平台完成
SIP 注册，才能被平台识别、管理和调用。注册过程基于 Digest 认证机制，确保设备身份合法性。

#### 5.1.1 首次 REGISTER 请求

设备向平台的 SIP 服务器（默认监听 UDP 5060 端口）发送初始 REGISTER 请求，典型消息结构如下：

```text
REGISTER sip:34020000002000000001@3402000000 SIP/2.0 
Via: SIP/2.0/UDP 192.168.1.100:5060;... 
From: <sip:34020000001320000001@3402000000>;tag=12345 
To: <sip:34020000001320000001@3402000000> 
Call-ID: abcdef@192.168.1.100 
CSeq: 1 REGISTER 
Contact: <sip:34020000001320000001@192.168.1.100:5060> 
Expires: 3600
```

关键字段说明：

* Request-URI：平台域（如 3402000000），遵循国标编码规则；
* From/To：设备唯一标识（DeviceID），通常为 20 位数字，符合 GA/T 1400 或 GB/T 28181 编码规范；
* Contact：设备当前 IP 和端口，供平台后续发起 INVITE 使用；
* Expires：注册有效期（单位：秒），平台据此判断设备在线状态。

> ⚠️ 此阶段不携带认证头（Authorization），因此平台将返回 401 Unauthorized，触发 Digest 认证流程。

#### 5.1.2 平台返回 401 Unauthorized

平台收到首次 `REGISTER` 请求后，因未携带有效认证信息，将返回 `401 Unauthorized` 响应，并在响应头中包含
`WWW-Authenticate` 字段，提供 Digest 认证所需参数，典型响应如下：

```text
SIP/2.0 401 Unauthorized
Via: SIP/2.0/UDP 192.168.1.100:5060;branch=z9hG4bK123456
From: <sip:34020000001320000001@3402000000>;tag=abcdef123456
To: <sip:34020000001320000001@3402000000>;tag=xyz789
Call-ID: 1234567890abcdef@192.168.1.100
CSeq: 1 REGISTER
WWW-Authenticate: Digest realm="3402000000", nonce="d3f4a5b6c7e8", algorithm=MD5
Content-Length: 0
```

关键参数说明：

* realm：通常为平台域（如 3402000000），用于标识认证域；
* nonce：由平台生成的一次性随机字符串，防止重放攻击；
* algorithm：指定摘要算法，GB/T 28181 中通常为 MD5。

设备需根据以下信息计算 Digest 认证响应值（response）：

* 用户名（username）：设备 ID（如 34020000001320000001）；
* 密码（password）：预配置的 GB 平台接入密码（由平台分配或本地配置）；
* method：REGISTER；
* URI：请求行中的 Request-URI（如 sip:3402000000）。

平台验证 response 正确后，将返回 200 OK，完成注册。

#### 5.1.3 注册成功

平台验证 Digest 认证通过后，返回 `200 OK` 响应，设备正式进入 “已注册”状态，具备被平台发现和调用的资格。此时，设备可正常接收平台发起的
`INVITE` 请求（如实时视频、语音对讲等）。

在多数主流 GB/T 28181 平台（如海康、大华、宇视等）的实际部署中，注册成功后平台通常会立即下发两条关键信令，用于初始化设备状态并建立上下行通道：

```xml
<?xml version="1.0" encoding="GB2312"?>
<Query>
    <CmdType>DeviceInfo</CmdType>
    <SN>734831</SN>
    <DeviceID>11010800001300021220</DeviceID>
</Query>
```

```xml
<?xml version="1.0" encoding="GB2312"?>
<Query>
    <CmdType>Catalog</CmdType>
    <SN>580780</SN>
    <DeviceID>11010800001300021220</DeviceID>
</Query>
```

第一条信令为平台向客户端获取设备的详细信息，第二条信令是平台向客户端下发序列号（SN），该序列号与后续所有业务均有关联，需一一对应。

```xml
<?xml version="1.0" encoding="GB2312"?>
<Response>
    <CmdType>DeviceInfo</CmdType>
    <SN>563425</SN>
    <DeviceID>11010800001300021220</DeviceID>
    <DeviceName>M1300021220</DeviceName>
    <Manufacturer>CasicGBDevice</Manufacturer>
    <Model>AndroidPhone</Model>
    <Firmware>1.0.0</Firmware>
    <SerialNumber>c571fa07da3d5df708a4108dc3105565</SerialNumber>
    <Status>ON</Status>
</Response>
```

```xml
<?xml version="1.0" encoding="GB2312"?>
<Response>
    <CmdType>Catalog</CmdType>
    <SN>136164</SN>
    <DeviceID>11010800001300021220</DeviceID>
    <SumNum>1</SumNum>
    <DeviceList Num="1">
        <Item>
            <DeviceID>11010800001300020001</DeviceID>
            <Name>Channel01</Name>
            <Manufacturer>CasicGBDevice</Manufacturer>
            <Model>AndroidPhone</Model>
            <Owner>Pengxh</Owner>
            <CivilCode>1101080000</CivilCode>
            <Address></Address>
            <ParentID>11010800001300021220</ParentID>
            <Parental>1</Parental>
            <SafetyWay>0</SafetyWay>
            <RegisterWay>1</RegisterWay>
            <Secrecy>0</Secrecy>
            <Status>ON</Status>
            <Longitude>116.397500</Longitude>
            <Latitude>39.908500</Latitude>
            <Altitude>0</Altitude>
        </Item>
    </DeviceList>
</Response>
```

#### 5.1.4 心跳保活（Catalog 心跳）

注册成功后，设备必须定期向平台发送心跳消息，以维持在线状态。若平台在指定时间内未收到心跳，将判定设备离线并从目录中移除，导致无法被调用。

* 设备周期性（如每 60 秒）向平台发送 MESSAGE 请求，携带 XML 格式的设备状态信息（即“目录心跳”）；
* 消息体通常包含设备 ID、状态（ONLINE）、时间戳等，符合 GA/T 1400 或平台私有规范；
* 平台回复 200 OK 表示接收成功。

```xml
<?xml version="1.0" encoding="GB2312"?>
<Notify>
    <CmdType>Keepalive</CmdType>
    <SN>1</SN>
    <DeviceID>11010800001300021220</DeviceID>
    <Status>OK</Status>
</Notify>
```

### 5.2 视频采集与编码

在 Android 平台上，系统提供了三代相机 API：

* `android.hardware.Camera`（Legacy，自 Android 1.0 起支持）
* `android.hardware.camera2`（Modern，Android 5.0 引入）
* `androidx.camera.core.CameraX`（Jetpack 封装，稳定版于 Android 10 推出）

尽管 CameraX 提供了更简洁的高层抽象，Camera2 具备更强的控制能力，但考虑到 GB/T 28181
推流对兼容性、稳定性和底层控制精度的高要求，本项目选择采用 android.hardware.Camera 配合 MediaCodec
硬件编码器 实现视频采集与 H.264 编码。

该方案具有以下优势：

* 广泛兼容：支持 Android 4.4 及以上设备，覆盖绝大多数执法记录仪、工业手持终端等存量硬件；
* 低延迟、高效率：直接调用系统级 Camera 接口，结合 MediaCodec 硬编，显著降低 CPU 占用与编码延迟；
* 精细控制：可灵活配置分辨率、帧率、对焦模式、曝光参数等，便于适配不同光照与运动场景；
* 成熟稳定：经过长期工程验证，在嵌入式 Android 设备上表现可靠，减少因 API 抽象层带来的不确定性。

#### 5.2.1 视频采集

使用 `android.hardware.Camera` API 初始化摄像头，配置预览尺寸、帧率及对焦模式。关键步骤包括：

* 打开指定摄像头（通常为后置）；
* 设置 `Camera.Parameters`：分辨率（如 1280×720）、帧率（25+ fps）、对焦模式（continuous-video）；
* 通过 `setPreviewCallbackWithBuffer()` 注册回调，以高效获取原始 YUV420（NV21）图像数据；
  > ⚠️ `android.hardware.Camera` API 获取到的画面数据为NV21格式，但是 `MediaCodec` 硬编码需要输入
  NV12
  数据，所以此步骤需要手动将 NV21 -> NV12
* 复用缓冲区（ByteBuffer pool）减少内存分配开销，提升采集稳定性。

关于 YUV420
格式的博客地址：[YUV420格式初探——Android Camera NV21数据](https://blog.csdn.net/DoraemonCat520/article/details/148625554?spm=1011.2124.3001.6209)

#### 5.2.2 视频编码（硬编码）

采用 Android 系统级硬件编码器 `MediaCodec` 对采集的 YUV 帧进行 H.264 编码：

* 创建 `MediaCodec` 实例，指定 MIME 类型为 `video/avc`；
* 配置编码参数：Profile（Baseline）、Level、码率（如 1–2 Mbps）、帧率、关键帧间隔（IDR 周期，通常 1s）；
* 将 YUV 数据送入 `inputBuffers`，从 `outputBuffers` 读取 Annex-B 格式的 H.264 NAL 单元（含 SPS/PPS）；
* 缓存 SPS/PPS 信息，用于后续 PS 封装中的流描述。

### 5.3 音频采集

音频采集通过 `AudioRecord` 实现，满足 GB/T 28181 对 G.711 编码的输入要求：

* 采样率：8 kHz（G.711 标准）；
* 通道数：单声道（Mono）；
* 采样格式：PCM 16-bit；
* 缓冲区大小：根据帧长（通常 20ms → 160 samples）合理设置，兼顾延迟与 CPU 开销；
* 启动后台线程持续读取 PCM 数据。

### 5.4 PS流封装

GB/T 28181 标准明确规定：音视频媒体流必须以 MPEG-2 Program Stream（PS） 格式进行封装，再通过 RTP/UDP
协议传输至平台。PS 封装的核心目标是将 H.264 视频与 G.711 音频按标准格式复用，确保平台能正确解析与播放。

封装流程如下（⚠️很重要也有很多的坑！！！）：

1. PES 包封装
    * 视频 PES（流 ID: 0xE0）：
        * NALU 分割：从硬编码器（`MediaCodec`）输出的 Annex-B 格式码流中，按起始码 `0x00000001` 或
          `0x000001` 切分出单个 NALU；
        * 关键帧缓存：识别并缓存 SPS、PPS、SEI 等非 VCL NALU，确保每个 IDR 帧前可插入完整参数集
        * 起始码标准化：为每个 NALU 重新添加 4 字节起始码 `0x00000001`（GB/T 28181 推荐使用 4
          字节格式，提升兼容性）
        * 时间戳转换：将编码器返回的 PTS（通常基于微秒或系统时钟）统一转换为 90 kHz 时基（即
          `pts_90k = pts_us * 9 / 100`）；
        * PES 构建：以流 ID `0xE0` 构造视频 PES 包，包含 PTS、NALU 载荷及标准 PES 头部。
      > ⚠️ 若单个 NALU 长度超过 **1400 字节**（接近以太网 MTU），需切片，否则会造成画面花屏或卡顿
    * 音频 PES（流 ID: 0xC0）：
        * 音频编码：将 `AudioRecord` 采集的 PCM 数据（8 kHz, 16-bit, Mono）实时编码为 G.711（PCMU/μ-law
          或 PCMA/A-law），每帧 160 字节（对应 20ms）；
        * 时间戳处理：音频 PTS 同样需映射到 90 kHz 时基，并与视频 PTS 保持逻辑同步；
        * PES 构建：以流 ID `0xC0`（标准 MPEG 音频流 ID）封装 G.711 帧为音频 PES 包。
2. 将视频 PES 与音频 PES 按 **MPEG-2 Program Stream 标准（ISO/IEC 13818-1）** 复用为完整的 PS 流，包含：
    * PS 包头（Pack Header）：含系统时钟参考（SCR）、多路复用速率等；
    * 系统头（System Header，可选）：描述流类型与缓冲区需求；
    * PES 包序列：按时间顺序交织写入视频与音频 PES。
    * 最终生成的 PS 流将作为 RTP 载荷单元，再通过 RTP 包发送。

### 5.5 网络传输

完成 PS 流封装后，需将其通过 **RTP（Real-time Transport Protocol） over UDP或者TCP** 发送至平台在
`INVITE` SDP 中指定的目标地址（IP + 端口）。该过程是推流链路的最后环节，直接影响视频流畅性与平台兼容性。

#### 5.5.1. RTP 包构造

每个 RTP 包由 12 字节固定头部 + 载荷（PS 片段） 构成，

* 版本与标志位：首字节设为 0x80，表示 RTP 版本 2（V=2），无填充（P=0）、无扩展头（X=0）、无 CSRC 列表（CC=0）；
* 负载类型（PT）与 Marker 位：第二字节高 1 位为 Marker（M）标志，用于标识当前分片是否为同一媒体帧的最后一个
  RTP 包（如一帧 H.264 的末尾分片），低 7 位为动态分配的负载类型（通常为 96）；
* 序列号（Sequence Number）：每发送一个 RTP 包递增 1，用于接收端检测丢包与乱序；
* 时间戳（Timestamp）：采用 90 kHz 时基，同一视频帧的所有 RTP 分片必须使用相同的 timestamp，确保平台能正确同步与重组；
* 同步源标识（SSRC）：32 位随机生成的唯一标识符，用于区分不同设备的媒体流。

#### 5.5.2. 网络传输

GB/T 28181 标准支持两种 RTP 传输模式：RTP over UDP 和 RTP over TCP。两者底层均基于 Socket
通信，但在数据封装格式和连接管理上存在显著差异。

1. RTP over UDP（默认）
    * 使用无连接的 UDP Socket 发送 RTP 包；
    * 每个 RTP 包独立传输，头部为标准 12 字节 RTP 头；
    * 优点：低延迟、开销小，适合实时视频流；
    * 缺点：无重传机制，弱网环境下易丢包；
    * 适用场景：局域网、专网或网络质量稳定的环境，为当前主流平台（如海康、大华）的默认模式。

2. RTP over TCP（穿透 NAT/防火墙场景）
    * 使用面向连接的 TCP Socket，通常复用 SIP 信令通道（或单独建立数据连接）；
    * 关键区别：每个 RTP 包前需添加 4 字节固定报文头，格式如下：
    ```text
    [0x24][channel_id][length_high][length_low]
    ```
   > * 0x24：Magic 字节（ASCII ' $ '），标识 RTP over TCP 数据帧；
   > * channel_id：通道标识（通常视频为 0x00，音频为 0x01，由 SDP 中 interleaved 参数指定）；
   > * length：后续 RTP 包的字节长度（大端序），不含此 4 字节头。
    * 优点：可穿越严格防火墙/NAT，连接可靠；
    * 缺点：引入 TCP 拥塞控制与重传机制，可能增加延迟或突发卡顿；
    * 适用场景：公网部署、跨运营商网络、或设备位于对称 NAT 后无法建立 UDP 通道时。

## 6、扩展和延申

为提升 GB/T 28181 推流能力的复用性与适用范围，我正在将原本面向 Android
移动端的实现方案，系统性地移植至多种终端平台。目标是赋予各类不具备原生 GB/T 28181 能力的摄像头设备（如普通
USB 摄像头、工业相机、嵌入式模组等）标准化的推流接入能力。

该策略不仅显著增强了设备生态的兼容性与平台接入灵活性，大幅简化了视频监控系统的规模化部署与运维管理，同时也通过代码复用有效降低了自研产品的开发周期与集成成本。

### 6.1 抽离为独立 SDK

首先，将核心协议栈（SIP 注册、信令交互、PS 封装、RTP 传输）与媒体处理逻辑（采集、编码、打包）解耦，封装为跨平台、无
UI 依赖的 C++ 核心库。

该 SDK 提供清晰的 C/C++ API 接口，支持：

* 动态配置设备 ID、平台地址、认证密码；
* 注册/注销、启停推流、语音对讲控制；
* 自定义回调（如信令状态、网络异常、PCM裸流、G711压缩音频流）。

此设计为后续向 Linux、Windows、嵌入式系统等平台迁移奠定基础。

依赖库 SDK：[GB28181Pusher-library.aar](GB28181Pusher-library.aar)

### 6.2 Linux 平台移植

将 Android 平台的 GB28181 推流功能完整移植到 Linux 系统，需基于 Qt5 进行开发，并集成以下关键组件：

* OpenCV：用于视频画面采集；
* FFmpeg：用于将 OpenCV 采集到的画面数据（Mat）编码为 H.264（软编码）。
* Qt 信号/槽机制：替代 Android 的 JNI 回调，实现采集线程 → 编码模块 → 网络模块的事件驱动通信。

该版本适用于 NVR 边缘节点、PC 推流代理、开发调试等场景。

源码地址：[GB28181](https://github.com/AndroidCoderPeng/GB28181)

### 6.3 ARM 开发板

针对资源受限的 ARM 架构嵌入式平台（如 RK3568、Hi3516、树莓派等），采用 纯 C++14 实现，最大限度减少运行时依赖：

* OpenCV：用于视频画面采集；
* FFmpeg：用于将 OpenCV 采集到的画面数据（Mat）编码为 H.264（软编码）。
* 回调机制：通过 纯虚函数接口 + std::function 实现平台无关的事件通知，避免 Qt 或 JNI 依赖

该版本适用于低功耗、高稳定性的边缘推流需求。

源码地址：[GB28181Console](https://github.com/AndroidCoderPeng/GB28181Console)
