# pusher native 单测

对 `pusher` 模块里的**纯逻辑**代码做单元测试（PES/PTS 打包、帧格式识别、SDP 解析与构造、环形缓冲、XML 构造），
不依赖 SIP 平台，可在真机上直接运行。

## 覆盖范围

| 文件 | 覆盖点 |
|---|---|
| `test_pes_header.cpp` | `header_builder::build_pes_header` 的 5 字节 PTS 编码（向量 + 14 组随机值往返解码）、marker 位位置、PS 头/系统头/PSM 结构 |
| `test_frame_splitter.cpp` | `detect_format`（AnnexB/AVCC/未知）、`split_frame`（H.264 与 H.265 的 NALU 类型）、`avcc_to_annexB`（正常转换、尾部截断必须失败、长度越界必须失败） |
| `test_sdp_parser.cpp` | `sdp_parser::parse`（video/audio、tcp/udp、setup、ssrc、rtpmap）、`build_upstream_sdp`、`build_downstream_sdp`（PCMA/PCMU）、`random_ssrc` |
| `test_ring_buffer.cpp` | 环形缓冲区读写、回绕、peek（含 offset）、discard、clear、非法参数 |
| `test_xml_builder.cpp` | `xml_builder` 各响应的关键字段与 XML 声明（`encoding="UTF-8"`） |

其中 PTS 编码用例覆盖了 P1-1 修复（`pts=0` 必须是 `21 00 01 00 01`），
AVCC 尾部截断用例覆盖了 P3-6 修复（尾部不足 4 字节必须返回失败）。

## 运行方式（真机）

```bash
cd pusher/src/test/cpp
./run_on_device.sh
```

脚本会自动完成：用 NDK 把单测编成 Android 可执行文件 → `adb push` 到 `/data/local/tmp` → 执行并打印结果。
可用环境变量覆盖：`NDK_VERSION`（默认 `21.4.7075529`）、`ADB`、`ANDROID_NDK_HOME`。

输出示例：

```
pusher native tests: 35 cases
[PASS] pes_header_pts_zero
...
result: 35 passed, 0 failed
```

退出码非 0 表示有用例失败，可直接用于 CI 判定。

## 已知缺陷（用例中已标注）

- **`RingBuffer` 满/空歧义**：`read_pos == write_pos` 同时表示“空”和“满”，当前实现允许写入 `capacity` 个字节；
  写满后 `readable_size()` 会回到 0（数据不可见），下一笔写入将覆盖未读数据。
  用例 `ring_buffer_capacity_limit` 记录了现状，修复方式是把可用容量收敛为 `capacity - 1`（保留一个空位）。
  256KB 缓冲、8KB 写入粒度下需要恰好写满才会触发，属低概率边界问题。

## 目录

```
src/test/cpp/
├── main.cpp                  # 用例入口
├── test_support.hpp          # 极简断言/注册框架（不引入 gtest，避免外部依赖）
├── test_pes_header.cpp
├── test_frame_splitter.cpp
├── test_sdp_parser.cpp
├── test_ring_buffer.cpp
├── test_xml_builder.cpp
├── run_on_device.sh          # 编译 + 推送 + 执行
└── build/                    # 编译产物（已 gitignore）
```
