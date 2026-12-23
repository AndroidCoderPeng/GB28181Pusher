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

```mermaid
flowchart LR
    subgraph Device["Android 前端设备（本 SDK）"]
        A1["SIP 信令<br/>eXosip2 · TCP 5060"]
        A2["媒体处理<br/>Camera2 + GL + MediaCodec<br/>AudioRecord → G.711<br/>AudioTrack ← G.711 解码"]
        A3["PS 封装 + RTP 发送"]
    end

    subgraph Platform["GB/T 28181 中心平台"]
        B1["SIP 服务器<br/>注册 / 目录 / 信令"]
        B2["媒体流服务器<br/>RTP 收流（SDP 指定 IP:Port）"]
    end

    subgraph Client["平台客户端"]
        C1["实时预览 / 语音对讲 / 云台控制"]
    end

    A1 <-->|" REGISTER / 401 / 200 OK<br/>INVITE / MESSAGE / NOTIFY / BYE "| B1
    A2 --> A3
    A3 -->|" RTP over UDP / TCP<br/>PS 封装（视频 + 音频） "| B2
    B1 --- B2
    B1 <-->|" 点播 / 对讲 / 查询指令 "| C1
    B2 -->|" 转发媒体流 "| C1
```

### 2.2 关键信令流程

2.2.1 设备注册（REGISTER）

* 设备向中心平台发送 `REGISTER` 请求，发起注册；
* 平台返回 `401 Unauthorized`，要求进行身份认证；
* 设备根据平台提供的认证参数（如 realm、nonce）计算 Digest 认证头，并重发 `REGISTER` 请求；
* 平台验证通过后，返回 `200 OK`，设备注册成功。

2.2.2 实时视频请求（INVITE - 音视频PS流）

* 中心平台向设备发送 `INVITE` 请求，其中携带 SDP 描述，指定媒体类型为 `video/PS` 及目标 RTP
  传输地址（IP:Port）；
* `StreamManager` 解析 SDP（`sdp_parser::parse()`），取出收流 IP / 端口、传输协议（TCP / UDP）、
  SSRC；IP 或端口无效则回复 `488`；
* 按 SDP 的 `transport` 初始化 `RtpSender`（UDP / TCP），失败则回调 `2109` 并回复 `500`；
* 设备回复 `200 OK`，并在响应 SDP 中声明自身支持的媒体参数，完成会话协商；
* `PsMuxer::reset_session()` 复位"等待首个 IDR"标志，保证新会话从关键帧起流；
* 双方建立 RTP 通道，回调事件码 `2100`，设备开始向指定地址推送 PS 封装的视频流（H.264 / H.265）。

2.2.3 语音对讲（Broadcast → INVITE 音频数据）

语音对讲的下行采用 **TCP 回传**（`StreamManager` + `AudioReceiver`）方案：

* 平台先下发 `Notify`（`CmdType=Broadcast`），携带 `SourceID` / `TargetID`；`MessageHandler` 解析后回复
  200 OK；
* 设备 `AudioReceiver` 初始化本地 TCP 监听端口，构造下行 SDP（`PCMA/8000` 或 `PCMU/8000`，
  `setup:active`）并发起音频 `INVITE`；
* 平台回复 SDP（含平台 TCP 地址端口）后，设备连接该地址，开始接收 G.711 音频流（事件码 `2200`）；
* 接收到 G.711 数据后，Native 层通过**独立接收线程 + 256KB 环形缓冲**接收，解码为 PCM；
* 通过 `SipEventCallback` 回调到 Java/Kotlin 层：
    * `onAudioReceived(pcm: ShortArray)`：已解码 PCM，可直接 `AudioTrack` 播放；
  * `onRawAudioReceived(g711, type)`：原始裸流（`type`：0 = PCMU，8 = PCMA），
    由 `setAudioOutput(needG711)` 决定是否需要；
* 示例应用收到 `2200` 后创建 `IntercomPlayer` 播放：内部已 `copyOf()`，最多缓冲 50 帧（约 1s），
  预缓冲 10 帧后起播，缓冲耗尽补静音帧，队列满丢最旧帧保实时；`AudioTrack` 为
  8kHz / 单声道 / 16bit / `MODE_STREAM`。

2.2.4 会话终止（BYE）

* 平台主动发送 `BYE` 请求，终止当前媒体会话；
* 对端回复 `200 OK` 确认后，双方释放相关资源，包括停止视频推流、关闭音频播放/采集等。

### 2.3 SIP流程时序图

```mermaid
sequenceDiagram
    autonumber
    participant D as Android 设备
    participant S as SIP 服务器
    participant M as 媒体流服务器
    Note over D, S: 一、设备注册（Digest 认证）
    D ->> S: REGISTER（无认证头）
    S -->> D: 401 Unauthorized（WWW-Authenticate: realm / nonce）
    D ->> S: REGISTER（Authorization: Digest response）
    S -->> D: 200 OK（Expires: 7200）

    loop 每 30 秒
        D ->> S: MESSAGE（MANSCDP+xml Keepalive）
        S -->> D: 200 OK
    end

    Note over D, S: 二、目录 / 设备信息查询
    S ->> D: MESSAGE（CmdType: Catalog / DeviceInfo）
    D -->> S: 200 OK
    D ->> S: MESSAGE（Catalog / DeviceInfo 响应）
    S -->> D: 200 OK
    Note over D, M: 三、实时视频点播
    S ->> D: INVITE + SDP（video / PS / 90000，收流 IP:Port）
    D -->> S: 200 OK + SDP
    S ->> D: ACK
    D ->> M: RTP（PS 封装的视频 + 音频）
    Note right of D: 事件码 2100，开始编码推流
    Note over D, S: 四、语音对讲（Broadcast）
    S ->> D: NOTIFY（CmdType: Broadcast）
    D -->> S: 200 OK
    D ->> S: INVITE + SDP（PCMU/8000 或 PCMA/8000，setup:active）
    S -->> D: 200 OK + SDP（平台 TCP IP:Port）
    D ->> S: ACK，并连接平台 TCP 地址
    S ->> D: G.711 音频流（TCP 回传）
    Note right of D: 事件码 2200，解码为 PCM 播放
    Note over D, S: 五、会话终止
    S ->> D: BYE
    D -->> S: 200 OK
    Note right of D: 事件码 2101 / 2107，停止推流并释放资源
```

### 2.4 推流整体流程图

```mermaid
flowchart TD
    subgraph Cap["采集与编码（encoder 模块 · Java）"]
        V1["Camera2 采集"] --> V2["OpenGL ES 渲染<br/>旋转 / 缩放 / 水印叠加"]
        V2 --> V3["MediaCodec 硬编<br/>H.264 / H.265"]
        A1["AudioRecord 采集 PCM<br/>48kHz / Mono / 16bit<br/>960 样本 = 20ms"]
        A1 --> A2["PcmResampler 48k → 8k<br/>凑满 160 样本对齐"]
        A2 --> A3["G.711 A 律 / μ 律编码<br/>160 字节 / 20ms"]
    end

    subgraph Mux["PS 封装与发送（pusher 模块 · C++）"]
        N1["格式归一化<br/>AnnexB 直通 / AVCC 转 AnnexB"]
        N2["时间戳转换<br/>pts_us / 1000 * 90 → 90kHz"]
        N3["NALU 拆分 + 参数集缓存<br/>SPS / PPS（H.265 另含 VPS）"]
        N4{"是否 IDR 帧？"}
        N5["组帧：VPS + SPS + PPS + IDR<br/>附加 System Header + PSM"]
        N6["组帧：P 帧<br/>首个 IDR 到达前丢弃"]
        N7["PES 封装"]
        N8["PS 包封装<br/>Pack Header + PES"]
        N9{"PES 载荷 > 1300 字节？"}
        N10["RTP 分片发送<br/>同帧同 pts，末片置 marker"]
        N11["单包发送"]
        NA{"首个视频 IDR<br/>是否已发出？"}
    end

    V3 -->|" ByteBuffer + size + ptsUs<br/>JNI 零拷贝 "| N1
    N1 --> N2 --> N3 --> N4
    N4 -->|" 是 "| N5 --> N7
    N4 -->|" 否 "| N6 --> N7
    A3 -->|" pushAudioEncodedFrame "| NA
    NA -->|" 否（先出画面再出声） "| AD["丢弃"]
    NA -->|" 是 "| N7
    N7 --> N8 --> N9
    N9 -->|" 是 "| N10
    N9 -->|" 否 "| N11
    N10 --> T["RTP 发送（按 SDP 协商选择传输方式）"]
    N11 --> T
    T -->|" UDP "| U["sendto 发送"]
    T -->|" TCP "| W["4 字节头 $ + channel + len，再发 RTP 包"]
    U --> P["平台媒体流服务器"]
    W --> P
```

## 3、Android端整体架构

本项目由三个 Gradle 模块构成，职责清晰、可独立复用：

| 模块        | 语言           | 职责                                                                             |
|-----------|--------------|--------------------------------------------------------------------------------|
| `app`     | Kotlin       | 示例应用：权限申请、参数配置、预览/推流/对讲的业务调度                                                   |
| `encoder` | Java         | 采集与编码：Camera2 + OpenGL ES 渲染 + MediaCodec 硬编 H.264 / H.265；AudioRecord + G.711 |
| `pusher`  | Kotlin + C++ | 国标协议：SIP 信令（eXosip2）、PS 封装、RTP 收发、G.711 编解码                                    |

核心链路：

* **视频**：Camera2 采集 → OpenGL ES 渲染（旋转 / 水印）→ MediaCodec 硬件编码（H.264 / H.265）→ PS
  封装 → RTP 分片发送
* **音频上行**：AudioRecord 采集 48kHz PCM → `PcmResampler` 48k→8k → G.711 μ/A 律编码 → PS 封装 →
  RTP 发送
* **对讲下行**：接收平台 G.711 → 环形缓冲 → Native 解码 PCM → `IntercomPlayer`（AudioTrack）播放

```mermaid
flowchart TD
    subgraph L1["① 应用层（app 模块 · Kotlin）"]
        A1["PermissionActivity / MainActivity / ParameterConfigDialog"]
        A2["NetworkHelper / PusherApplication"]
    end

    subgraph L2["② 采集与编码层（encoder 模块 · Java）"]
        B1["VideoEncoder<br/>Camera2 + GL + MediaCodec（H.264 / H.265）"]
        B2["AudioPipeline<br/>AudioRecord 48k → 重采样 8k → G.711"]
    end

    subgraph L3["③ 国标协议与媒体封装层（pusher 模块 · Kotlin + C++）"]
        C1["Kotlin API<br/>GB28181Pusher / SipParameter / SipEventCallback / IntercomPlayer"]
        C2["JNI 入口<br/>GB28181Pusher.cpp / java_callback.cpp"]
        C3["SIP 子系统<br/>sip_manager / register_manager / heartbeat_manager / stream_manager"]
        C4["媒体子系统<br/>ps_muxer / header_builder / frame_splitter / rtp_sender / audio"]
    end

    subgraph L4["④ 第三方 Native 依赖（jniLibs）"]
        D1["libosipparser2.so → libosip2.so → libeXosip2.so"]
    end

    A1 -->|" 编码器 / 相机控制 "| B1
    A1 -->|" 编码器 / 录音控制 "| B2
    B1 -->|" ByteBuffer 视频帧 + size + ptsUs<br/>（pushVideoFrameBuffer） "| C2
    B2 -->|" G.711 音频帧（pushAudioEncodedFrame）<br/>或 ShortArray PCM（pushAudioOriginalFrame） "| C2
    C1 --> C2
    C2 --> C3
    C2 --> C4
    C3 -->|" SIP 信令 "| D1
    C4 -->|" RTP 媒体流 "| P["GB/T 28181 中心平台"]
    C4 -->|" 下行 G.711 → PCM "| A1
```

## 4、PS（MPEG-2）流数据结构

一个完整的发送单元是「RTP 包」，其载荷为 PS 包，PS 包的载荷为 PES 包：

```mermaid
flowchart TD
    subgraph RTPLayer["RTP 层（rtp_sender.cpp）"]
        R2["TCP 模式附加头（4 字节）<br/>0x24（$）+ channel_id + length（大端）"]
        R1["RTP Header（12 字节）<br/>V=2 · M（marker）· PT · Seq · Timestamp（90kHz）· SSRC"]
    end

    subgraph PSPacket["MPEG-2 PS 包（单个 RTP 载荷 ≤ 1400 字节）"]
        P1["Pack Header（14 字节）<br/>起始码 00 00 01 BA + SCR + MuxRate"]
        P2["System Header（仅 IDR 帧）<br/>起始码 00 00 01 BB"]
        P3["PSM（仅 IDR 帧）<br/>起始码 00 00 01 BC<br/>视频 Stream Type 0x1B（H.264）/ 0x24（H.265），音频 0x91"]
        P4["PES 包（可分片，Payload ≤ 1300 字节）"]
    end

    subgraph PESPacket["PES 包结构"]
        E1["起始码 00 00 01 + Stream ID<br/>视频 0xE0 · 音频 0xBD（私有流）"]
        E2["PES Header<br/>包长度 + 标志位 + PTS（90kHz）"]
        E3["载荷<br/>视频：VPS / SPS / PPS + NALU（AnnexB）<br/>音频：G.711 帧"]
    end

    R2 --> R1 --> P1
    P1 --> P2 --> P3 --> P4
    P4 --> E1 --> E2 --> E3
```

## 5、推流实现详解

推流是 GB/T 28181 前端设备的核心功能。其本质是在中心平台发起视频请求后，将本地摄像头采集的画面进行编码与封装，生成符合标准的
MPEG-TS/PS（Program Stream） 流，并通过 RTP/RTCP 协议实时发送至平台指定的网络地址。

整个推流过程涵盖五大关键环节：
**信令交互 → 媒体采集 → 音视频编码 → PS 封装 → RTP 网络传输。**

下文将分步骤详细说明各模块的实现逻辑。

### 5.1 SIP注册

SIP（Session Initiation Protocol）是 GB/T 28181 标准中用于会话控制的核心信令协议。所有前端设备必须首先向中心平台完成
SIP 注册，才能被平台识别、管理和调用。注册过程基于 Digest 认证机制，确保设备身份合法性。

本项目在 Native 层通过 `SipContext` 初始化 eXosip 上下文，并以 **TCP 5060** 端口建立监听（
`sip_context.cpp`），
由 `RegisterManager` 基于状态机（`IDLE → SENT_INITIAL → SENT_AUTH`）完成注册。注册有效期（
`REGISTER_EXPIRED_TIME`）
为 7200 秒，心跳间隔（`HEARTBEAT_INTERVAL`）为 30 秒。

#### 5.1.1 首次 REGISTER 请求

设备向平台的 SIP 服务器发送初始 REGISTER 请求，典型消息结构如下：

```text
REGISTER sip:34020000002000000001@3402000000 SIP/2.0 
Via: SIP/2.0/TCP 192.168.1.100:5060;branch=z9hG4bK123456 
From: <sip:34020000001320000001@3402000000>;tag=12345 
To: <sip:34020000001320000001@3402000000> 
Call-ID: abcdef@192.168.1.100 
CSeq: 1 REGISTER 
Contact: <sip:34020000001320000001@192.168.1.100:5060> 
Expires: 7200
```

关键字段说明：

* Request-URI：平台域（如 3402000000），遵循国标编码规则；
* From/To：设备唯一标识（DeviceID），通常为 20 位数字，符合 GA/T 1400 或 GB/T 28181 编码规范；
* Contact：设备当前 IP 和端口，供平台后续发起 INVITE 使用；
* Expires：注册有效期（单位：秒），本项目取 `REGISTER_EXPIRED_TIME = 7200`；
* Via：本项目 `eXosip_listen_addr(..., IPPROTO_TCP, ..., 5060)` 以 **TCP 5060** 监听，
  该端口仅用于**信令**，与媒体流的传输方式（TCP / UDP）无关。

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

平台验证 Digest 认证通过后，返回 `200 OK` 响应，设备正式进入 "已注册"状态，具备被平台发现和调用的资格。此时，设备可正常接收平台发起的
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
    <Manufacturer>MobileIPC</Manufacturer>
    <Model>MIPC-1000</Model>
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
            <Manufacturer>MobileIPC</Manufacturer>
            <Model>MIPC-1000</Model>
            <Owner>MobileIPC</Owner>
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

#### 5.1.4 心跳保活（Keepalive）

注册成功后，设备必须定期向平台发送心跳消息，以维持在线状态。若平台在指定时间内未收到心跳，将判定设备离线并从目录中移除，导致无法被调用。

本项目由 `HeartbeatManager`（继承自 `WorkerThread`）每 **30 秒**发送一次心跳：

* 通过 `response_sender::send_heartbeat()` 发送 MESSAGE 请求，`Content-Type` 为
  `Application/MANSCDP+xml`；
* 消息体由 `xml_builder::build_heartbeat()` 生成，包含设备 ID、SN 与心跳状态；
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

> 平台在注册后通常还会下发 `DeviceInfo` / `Catalog` 等查询。`MessageHandler` 解析 `CmdType` 后，
> 通过 `xml_builder::build_device_info()` / `build_catalog()` 构造响应并回传平台。

### 5.2 视频采集与编码

本项目视频链路统一收敛到 `encoder` 模块的 `VideoEncoder`（`com.pengxh.encoder.video`），
采用 **Camera2 + OpenGL ES 渲染 + MediaCodec 硬编码** 的方案，全程不经过 CPU 的 YUV 拷贝：

* **Camera2**（`android.hardware.camera2`）负责打开摄像头并建立预览 / 编码会话；
* **OpenGL ES 渲染管线**（`gl/` 包：`EglCore` / `EglRenderLayer` / `FrameEglRenderer` /
  `WatermarkFilter`）将画面送显到 `TextureView`，同时完成**旋转、缩放与水印叠加**；
* **MediaCodec** 硬件编码器通过**输入 Surface** 直接消费渲染后的画面，输出 H.264 码流。

该方案的优势：

* 零拷贝：Camera → GL 渲染 → MediaCodec 全程基于 GPU Surface 流转，避免 YUV420 数据的 CPU 拷贝与格式转换；
* 低 CPU 占用、低延迟：GL 渲染与硬编均由硬件加速；
* 水印灵活：水印在 GL 阶段实时叠加，支持运行时开关（`WatermarkController`）；
* 统一封装：预览与编码共用同一渲染管线，天然支持编码时才开启（`setEncodingEnable()`）。

#### 5.2.1 视频采集与渲染

`VideoEncoder` 关键步骤：

* 通过 `CameraManager` 打开摄像头（默认后置，`LENS_FACING_BACK`）；
* 配置渲染会话，将 `TextureView` 绑定到 OpenGL 上下文；
* 创建 `WatermarkFilter` 并设置公司名称 / 位置 / 时间，叠加到画面（示例见 `MainActivity`）；
* 预览会话构建完成后，即可在 UI 上看到相机画面（此时默认**不编码**）。

> 编码参数由 `VideoEncoderConfig.Builder` 配置（默认 720×1280@30fps / 2Mbps / 1s 关键帧；
> 示例应用取 25fps / 2.5Mbps）。色彩参数固定为 BT.709 / SDR / Limited range，并禁用 B 帧
> （`KEY_MAX_B_FRAMES = 0`），避免解码端重排序带来的额外延迟。

#### 5.2.2 视频编码（硬编码）

`MediaCodec` 编码器通过输入 Surface 消费 GL 渲染后的画面，输出 H.264（`video/avc`）或
H.265（`video/hevc`）码流：

* 创建 `MediaCodec`，MIME 类型由 `VideoCodecType` 决定（H264 / H265）；
* 配置编码参数：分辨率、码率、帧率、关键帧间隔（IDR 周期，默认 1s）、CBR 码率模式；
* 编码输出通过 `FrameDataCallback` 回调给业务层：
    * `onFrameEncoded(buffer, size, ptsUs, isKeyFrame)`：**`ByteBuffer` + `size` + `ptsUs` +
      `isKeyFrame`** 零拷贝回调；
    * `onVideoOutputFormatChanged(format)`：输出格式（含 `csd-0` / `csd-1` 参数集），
      需缓存起来，用于向 Native 预注入参数集；
    * `onEncoderError(e)`：编码异常。
  > ⚠️ 该 `ByteBuffer` 与 MediaCodec 输出缓冲区共享内存，**必须在回调返回前完成投递**，
  > 否则后续帧可能覆盖数据。
  > ⚠️ `size` 必须是**本帧有效长度**（`BufferInfo.size`），不可用 `buffer.capacity()`：
  > capacity 是编码器申请的整块缓冲大小，会把 padding / 旧帧数据当作有效帧写入，
  > 导致平台侧解析失败。
* 业务层（`MainActivity`）在推流时把 `buffer` 直接传给
  `GB28181Pusher.pushVideoFrameBuffer(buffer, size, ptsUs)`。

#### 5.2.3 参数集预注入（起流必做）

**问题场景**：编码器先于推流启动，或设备编码器不在每个 IDR 帧内嵌参数集时，
`PsMuxer` 的参数集缓存为空 → IDR 被永久丢弃 → 平台一直黑屏。

**处理**：收到 `2100` 时，把 `onVideoOutputFormatChanged` 缓存的 `MediaFormat` 中
`csd-0` / `csd-1` 通过 `GB28181Pusher.setVideoParameterSets(csd0, csd1)` 推给 Native，
由 `PsMuxer::cache_parameter_sets()` 在 NALU 解析阶段写入缓存（**早于 IDR 等待判断**），
后续 IDR 即可正常组包。

* H.264：`csd-0` = `[SPS][PPS]`，`csd-1` 一般为 `null`
* H.265：`csd-0` = `[VPS][SPS]`，`csd-1` = `[PPS]`

### 5.3 音频采集与编码

音频上行统一收敛到 `encoder` 模块的 `AudioPipeline`（`com.pengxh.encoder.audio`），
采用「**一次采集 → 扇出编码**」结构：

```text
AudioCapture（AudioRecord）
  48kHz / Mono / 16bit，每帧 960 样本（20ms）
  生产者线程阻塞读 → 1 秒有界队列（满则丢帧）→ 调度线程打 pts
        │
        └── G.711 分支：PcmResampler(48k→8k) → 160 样本对齐 → G711Encoder
              → EncodedAudioCallback.onEncodedFrame(g711, ptsUs)
              → GB28181Pusher.pushAudioEncodedFrame(g711, ptsUs)
```

关键参数：

| 项        | 取值                                                          |
|----------|-------------------------------------------------------------|
| 采集       | 48000 Hz / 单声道 / 16bit，每帧 960 样本（20ms）                      |
| 重采样      | `PcmResampler` 48k → 8k（48000 : 8000 = 6:1 整数比，可走简单可靠的整数抽取） |
| G.711 帧长 | 160 样本 = 160 字节/20ms，与 Native `G711_FRAME_SIZE = 160` 对齐    |
| 编码格式     | `AudioCodecType.G711A`（A 律）/ `G711U`（μ 律），纯查表无状态，同步算完立即返回   |
| 选 48k 采集 | 多数设备麦克风原生率即 48k（免设备侧二次重采样），且与 8k 成整数比                       |

> ⚠️ 重采样滤波器**预热期**会少产出几个样本（首帧约 153 个），
> `AudioPipeline` 用 `mG711Pending` 暂存残量，保证喂给 `G711Encoder` 的永远是整 160 样本，
> 否则 PS 音频帧长度不对齐会让平台侧解析异常。

> ⚠️ **pts 必须与视频同基**：音频 pts 取 `System.nanoTime() / 1000`（CLOCK_MONOTONIC，
> 与 SurfaceTexture / MediaCodec 的视频 pts 同一纪元）。
> 若音频从 0 归零计数（如 `frameIndex × 20ms`），同一条 PS 流会混入两个纪元的时间戳，
> 接收端缓冲音频会导致**延迟线性增长**（实测 150s 内从 900ms 涨到 3000ms）。

> 另一条路径：Native 侧还提供 `pushAudioOriginalFrame(pcm, ptsUs)`，将原始 PCM 传入 Native 层，
> 由 `audio_processor::pcm_to_ulaw()` 在 C++ 侧完成 G.711 编码。两条路径二选一。

### 5.4 PS流封装

GB/T 28181 标准明确规定：音视频媒体流必须以 MPEG-2 Program Stream（PS） 格式进行封装，再通过 RTP
协议传输至平台。PS 封装的核心目标是将 H.264 视频与 G.711 音频按标准格式复用，确保平台能正确解析与播放。

PS 封装全部在 **Native 层**（`muxer/ps_muxer.cpp` + `header_builder.cpp`）完成。JNI 入口
`pushVideoFrameBuffer` / `pushVideoFrameBytes` 负责格式归一化，`PsMuxer`（单例）负责封包。

封装流程如下（⚠️很重要也有很多的坑！！！）：

0. 参数集预缓存（可选但强烈建议）
    * 由 Java 侧在 `2100` 时调用 `setVideoParameterSets()` →
      `PsMuxer::cache_parameter_sets()` 写入 `_vps_cache` / `_sps_cache` / `_pps_cache`；
    * 也可由码流中的 NALU 自动填充（见第 3 步）；
    * 每次收到新的点播 `INVITE` 时 `StreamManager` 会调用 `PsMuxer::reset_session()`，
      复位"等待首个 IDR"标志，但**保留**参数集缓存，保证新会话从关键帧起流。

1. 格式归一化（`frame_splitter`，同时支持 H.264 / H.265）
    * 调用 `detect_format()` 探测帧格式：
        * **AnnexB**（起始码 `00 00 00 01` / `00 00 01`）：直接使用；
        * **AVCC**（4 字节大端长度前缀）：调用 `avcc_to_annex_b()` 转为 AnnexB；
        * 其他：丢弃该帧。
    * 因此**业务层无需关心**编码器输出的是 AnnexB 还是 AVCC，Native 侧已统一处理。

2. 时间戳转换（90 kHz）
    ```cpp
    uint64_t pts_90kHz = static_cast<uint64_t>(pts_us / 1000) * 90;
    ```
   > ⚠️ **强制要求**：GB/T 28181 规定必须使用 90 kHz 时间基准，否则收流端无法解码。
   > 先除法再乘法，避免大时间戳溢出。

3. NALU 拆分与关键帧处理（`ps_muxer.cpp`）
    * 按起始码拆分 NALU：H.264 取 NAL 头低 5 位，H.265 取第 1 字节的 6 位类型；
    * 缓存参数集：H.264 缓存 SPS(7) / PPS(8)；H.265 额外缓存 VPS(32)；
    * 识别 IDR：H.264 为 type 5；H.265 为 type 19（IDR_W_RADL）/ 20（IDR_N_LP）；
    * 未收到首个 IDR 帧前（`_is_waiting_for_idr`）丢弃一切视频帧；
    * 收到 IDR 帧后组帧顺序：H.264 `[SPS] + [PPS] + [IDR]`；H.265 `[VPS] + [SPS] + [PPS] + [IDR]`。
   > ⚠️ **传输顺序强制要求**：IDR 帧必须先于任何其他帧发送，参数集缺失会导致平台无法解析画面。
   > H.265 下 VPS / SPS / PPS 三者缺一，该 IDR 帧会被直接丢弃。

4. PES 包封装
    * 视频 PES（流 ID `0xE0`，`VIDEO_STREAM_ID`）：以 NALU 载荷构造 PES 包；
   * 音频 PES（流 ID `0xBD`，`AUDIO_STREAM_ID`，**私有流**）：以 G.711 帧为载荷构造 PES 包；
    * 时间戳统一使用 90 kHz；同一视频帧的所有分片使用相同 PTS。
   * 若载荷超过 `MAX_PES_PAYLOAD_PER_PACKET`（1300）阈值，会拆分为多个 PES 包分片，
     **每片携带相同的 PTS**，仅最后一片 `is_last = true`。

5. MPEG-2 PS 流复用（ISO/IEC 13818-1）
    * 视频关键帧（IDR）时：额外添加**系统头（System Header）** 与 **PSM（Program Stream Map）**；
   * PSM 中视频 `Stream Type` 为 `0x1B`（H.264）/ `0x24`（H.265），音频为 `0x91`（PCMU）；
    * 音频 / 非 IDR 视频帧：直接封装，**不添加**系统头与 PSM；
   * 关键帧被分片时，`is_key_frame` 贯穿每一片（每片都带 System Header + PSM）；
    * 封装完成后通过 `PsMuxerCallback` 回调给 `RtpSender` 发送。

6. 音频门控（`_is_idr_sent`）
    * 在**首个视频 IDR 发出之前**，所有音频帧一律丢弃；
    * 目的：防止平台侧"先听到声音、后看到画面"。

   > ⚠️ 该门控在 `release()` / `reset_session()` 时复位，因此每次新会话都必须重新等到视频 IDR
   > 才会有音频；推流刚起的瞬间没有声音属于预期行为。

> ⚠️ **字节级精度要求**：系统头与 PSM 的封装涉及复杂的字节与 Bit 位操作，每个字节必须严格符合
> MPEG-2 PS 规范，任何偏差都会导致封装失败。

### 5.5 网络传输

完成 PS 流封装后，`RtpSender`（`rtp_sender.cpp`）将其通过 **RTP over UDP 或 TCP** 发送至平台在
`INVITE` SDP 中指定的目标地址（IP + 端口）。传输协议由 SDP 协商结果动态决定（`sdp.transport`）。

#### 5.5.1. RTP 包构造

每个 RTP 包由 12 字节固定头部 + 载荷（PS 片段） 构成，在 `send_data_packet()` 中填充：

* 首字节 `0x80`：RTP 版本 2（V=2），无填充（P=0）、无扩展头（X=0）、无 CSRC 列表（CC=0）；
* 第二字节：高 1 位为 Marker（M）标志（`is_end` 时为 1，标识该媒体帧最后一个分片），低 7 位为动态负载类型
  （`_payload_type`，PS 流取值 `96`）；
* 序列号（Sequence Number）：每成功发送一个 RTP 包后 `_seq` 原子自增 1（初值为随机），用于接收端检测丢包与乱序；
* 时间戳（Timestamp）：采用 90 kHz 时基，同一视频帧的所有分片使用相同 timestamp；
* 同步源标识（SSRC）：优先解析 SDP 中的 `ssrc`（**十进制** 32 位，GB28181 常见写法），
  解析失败或为空则随机生成；以原子变量读写，保证线程安全。

> ⚠️ 载荷保护：`pkt_len > MAX_RTP_PAYLOAD`（1400）的包会被直接丢弃，
> 因此 PS 侧必须保证单包不超过该阈值（PES 载荷按 1300 分片即为此预留余量）。

#### 5.5.2. 网络传输

GB/T 28181 标准支持两种 RTP 传输模式：RTP over UDP 和 RTP over TCP。两者底层均基于 Socket
通信，但在数据封装格式和连接管理上存在显著差异。

1. RTP over UDP（`init_udp_socket()`）
    * 创建无连接 UDP Socket（`SOCK_DGRAM`）并设为非阻塞，发送缓冲区设为 512KB；
    * 每个 RTP 包独立传输，头部为标准 12 字节 RTP 头；
    * 通过 `sendto()` 发送至平台地址；
    * 优点：低延迟、开销小；缺点：无重传机制，弱网易丢包；
    * 适用场景：局域网、专网或网络质量稳定的环境。

2. RTP over TCP（`init_tcp_socket()`）
    * 创建面向连接的 TCP Socket，非阻塞 + `select` 5 秒超时连接平台；
    * 关键区别：每个 RTP 包前需添加 4 字节固定报文头：
    ```text
    [0x24][channel_id][length_high][length_low]
    ```
   > * `0x24`：Magic 字节（ASCII `$`），标识 RTP over TCP 数据帧；
   > * `channel_id`：通道标识（本实现视频为 `0x00`）；
   > * `length`：后续 RTP 包的字节长度（大端序），不含此 4 字节头。
    * 发送时使用 `send_all()` 处理 EINTR / EAGAIN（poll 等待可写）等场景，保证整包发送完整；
    * 优点：可穿越严格防火墙/NAT，连接可靠；缺点：引入拥塞控制与重传，可能增加延迟；
    * 适用场景：公网部署、跨运营商网络或设备位于对称 NAT 后无法建立 UDP 通道时。

## 6、对外 API

### 6.1 国标库（`com.pengxh.media.GB28181Pusher`）

Kotlin 单例对象，通过 JNI 调用 Native 层：

| 方法                                          | 说明                                            |
|---------------------------------------------|-----------------------------------------------|
| `register(parameter, callback)`             | 注册到国标平台（若已注册，内部先注销再注册）                        |
| `unregister()`                              | 注销                                            |
| `setVideoCodec(codecType)`                  | 设置视频编码格式：`"H264"` / `"H265"`，需在注册 / 起流前调用     |
| `setVideoParameterSets(csd0, csd1)`         | 预注入视频参数集（见 5.2.3），收到 `2100` 时调用               |
| `pushVideoFrameBuffer(buffer, size, ptsUs)` | 推送视频帧（推荐，直传 MediaCodec 输出 `ByteBuffer`，少一次拷贝） |
| `pushVideoFrameBytes(bytes, ptsUs)`         | 推送视频帧（`ByteArray`，已废弃，JNI 需整体拷贝）              |
| `pushAudioOriginalFrame(pcm, ptsUs)`        | 推送原始 PCM，Native 侧编码为 G.711μ                   |
| `pushAudioEncodedFrame(data, ptsUs)`        | 推送已编码 G.711 数据，直接封装                           |
| `setAudioOutput(needG711)`                  | 是否额外回调下行**原始 G.711 裸流**；解码后 PCM 始终回调          |
| `releaseMuxer()`                            | 释放 PS 封装器：清空参数集缓存与 PS 输出回调（注销 / 注册失败时调用）      |
| `shutdown()`                                | 销毁并回收所有资源（App 销毁时调用）                          |

> `.so` 加载顺序不可调整：`osipparser2` → `osip2` → `eXosip2` → `GB28181Pusher`。

### 6.2 事件回调（`com.pengxh.media.SipEventCallback`）

```kotlin
interface SipEventCallback {
    fun onEventReceived(code: Int, content: String?)   // SIP / 媒体事件
    fun onAudioReceived(pcm: ShortArray)               // 下行音频（已解码 PCM，可 AudioTrack 播放）
    fun onRawAudioReceived(g711: ByteArray, type: Int) // 下行音频原始裸流，type: 0=PCMU, 8=PCMA
}
```

主要事件码（完整码表见 `pusher/src/main/cpp/src/sip/utils/state_code.cpp`）：

| 码值                         | 含义                        |
|----------------------------|---------------------------|
| `1000`                     | 注册成功                      |
| `201`                      | 注销成功                      |
| `2100`                     | 开始推流                      |
| `2101`                     | 停止推流                      |
| `2107`                     | 收到 BYE，停止推流               |
| `2109`                     | RTP 端口 / 通道建立失败           |
| `2200`                     | 开始接收音频（对讲）                |
| `2201`                     | 停止接收音频                    |
| `408 / 2001 / 2003 / 2007` | 注册超时 / 发送失败 / 认证失败 / 注册过期 |

其余区间：`1xx`–`6xx` SIP 标准响应码；`1000`–`1099` eXosip2 事件；`1100`–`1199` osip2 返回码；
`2000`–`2099` 注册相关；`2100`–`2199` 媒体流相关；`2200`–`2299` 语音对讲相关；
`2300`–`2399` 消息处理；`2400`–`2499` 设备控制；`3000`–`3099` 系统 / 网络错误。

### 6.3 视频编码（`com.pengxh.encoder.video`）

```kotlin
val config = VideoEncoderConfig.Builder()
    .setCameraFacing(CameraCharacteristics.LENS_FACING_BACK)
    .setWidth(720).setHeight(1280)
    .setFrameRate(25).setBitrate(2_500_000).setIFrameInterval(1)
    .build()
val watermark = WatermarkFilter().apply {
    setCompany("公司名称"); setLocation("位置信息"); setShowTime(true)
}
val encoder = VideoEncoder(
    activity, config, textureView, watermark, VideoCodecType.H264,
    object : FrameDataCallback {
        override fun onFrameEncoded(
            buffer: ByteBuffer, size: Int, ptsUs: Long, isKeyFrame: Boolean
        ) {
            // size 必须是本帧有效长度，不要用 buffer.capacity()
            if (isPushing) GB28181Pusher.pushVideoFrameBuffer(buffer, size, ptsUs)
        }

        override fun onVideoOutputFormatChanged(format: MediaFormat) {
            cachedVideoFormat = format   // 2100 时用于预注入参数集
        }

        override fun onEncoderError(e: Exception) = e.printStackTrace()
    })
encoder.start() // 默认只预览不编码；收到 2100 后 setEncodingEnable(true)
```

### 6.4 音频采集与编码（`com.pengxh.encoder.audio`）

```kotlin
val config = AudioEncoderConfig.Builder()
    .setCodecType(AudioCodecType.G711U)   // G.711 A 律 / μ 律
    .build()

val pipeline = AudioPipeline(activity, config).apply {
    setG711Callback(object : EncodedAudioCallback {
        override fun onFormatDefined(csd0: ByteArray) {}   // G.711 不会触发
        override fun onEncodedFrame(data: ByteArray, ptsUs: Long) {
            if (isPushing) GB28181Pusher.pushAudioEncodedFrame(data, ptsUs)
        }
        override fun onError(e: Exception) = e.printStackTrace()
    })
}
pipeline.start()                  // 收到 2100 启动
// ...
pipeline.stop()                   // 收到 2101 停止
```

音频 pts 由 `AudioCapture` 在采集线程取 `System.nanoTime() / 1000`，与视频同一时间基准。

## 7、扩展和延申

为提升 GB/T 28181 推流能力的复用性与适用范围，我正在将原本面向 Android
移动端的实现方案，系统性地移植至多种终端平台。目标是赋予各类不具备原生 GB/T 28181 能力的摄像头设备（如普通
USB 摄像头、工业相机、嵌入式模组等）标准化的推流接入能力。

该策略不仅显著增强了设备生态的兼容性与平台接入灵活性，大幅简化了视频监控系统的规模化部署与运维管理，同时也通过代码复用有效降低了自研产品的开发周期与集成成本。

### 7.1 抽离为独立 SDK

首先，将核心协议栈（SIP 注册、信令交互、PS 封装、RTP 传输）与媒体处理逻辑（采集、编码、打包）解耦，封装为跨平台、无
UI 依赖的 C++ 核心库。

该 SDK 提供清晰的 C/C++ API 接口，支持：

* 动态配置设备 ID、平台地址、认证密码；
* 注册/注销、启停推流、语音对讲控制；
* 自定义回调（如信令状态、网络异常、PCM裸流、G711压缩音频流）。

此设计为后续向 Linux/Windows、嵌入式系统等平台迁移奠定基础。

### 7.2 Linux/Windows 平台移植

将 Android 平台的 GB28181 推流功能完整移植到 Linux/Windows 系统，需基于 Qt5 进行开发，并集成以下关键组件：

* OpenCV：用于视频画面采集；
* FFmpeg：用于将 OpenCV 采集到的画面数据（Mat）编码为 H.264（软编码）。
* Qt 信号/槽机制：替代 Android 的 JNI 回调，实现采集线程 → 编码模块 → 网络模块的事件驱动通信。

源码地址：[GB28181Client](https://gitee.com/AndroidCoderPeng/GB28181Client)
