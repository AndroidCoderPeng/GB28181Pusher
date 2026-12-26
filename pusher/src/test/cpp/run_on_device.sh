#!/usr/bin/env bash
#
# 用 NDK 把 native 单测编成 Android 可执行文件，推到已连接设备上运行。
#
# 用法：
#   ./run_on_device.sh                 # 自动探测 NDK / 设备 ABI
#   NDK_VERSION=25.1.8937393 ./run_on_device.sh
#   ADB=/path/to/adb ./run_on_device.sh
#
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CPP_DIR="$(cd "${SCRIPT_DIR}/../../main/cpp" && pwd)"
ADB="${ADB:-adb}"
NDK_VERSION="${NDK_VERSION:-28.2.13676358}"
DEVICE_PATH="/data/local/tmp/pusher_native_tests"

# Git Bash 需要 Windows 形式路径给编译器；adb 的远端路径则不能做路径转换
win_path() {
    if command -v cygpath >/dev/null 2>&1; then
        cygpath -w "$1"
    else
        echo "$1"
    fi
}
SCRIPT_DIR_WIN="$(win_path "${SCRIPT_DIR}")"
CPP_DIR_WIN="$(win_path "${CPP_DIR}")"

# 从 adb 路径反推 SDK 根目录（platform-tools 的上一级）
adb_bin="$(command -v "${ADB}" || true)"
if [[ -z "${adb_bin}" ]]; then
    echo "找不到 adb，请设置 ADB 环境变量" >&2
    exit 1
fi
sdk_root="$(cd "$(dirname "${adb_bin}")/.." && pwd)"
ndk_root="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-${sdk_root}/ndk/${NDK_VERSION}}}"

if [[ ! -d "${ndk_root}" ]]; then
    echo "找不到 NDK: ${ndk_root}" >&2
    exit 1
fi

clangxx="${ndk_root}/toolchains/llvm/prebuilt/windows-x86_64/bin/clang++.exe"
if [[ ! -x "${clangxx}" ]]; then
    clangxx="${ndk_root}/toolchains/llvm/prebuilt/linux-x86_64/bin/clang++"
fi
if [[ ! -x "${clangxx}" ]]; then
    clangxx="${ndk_root}/toolchains/llvm/prebuilt/darwin-x86_64/bin/clang++"
fi
if [[ ! -x "${clangxx}" ]]; then
    echo "找不到 clang++: ${ndk_root}" >&2
    exit 1
fi

abi="$(MSYS_NO_PATHCONV=1 ${ADB} shell getprop ro.product.cpu.abi | tr -d '\r')"
case "${abi}" in
    arm64-v8a) target="aarch64-linux-android26" ;;
    armeabi-v7a) target="armv7a-linux-androideabi26" ;;
    x86_64) target="x86_64-linux-android26" ;;
    x86) target="i686-linux-android26" ;;
    *) echo "暂不支持的设备 ABI: ${abi}" >&2; exit 1 ;;
esac

out_binary="${SCRIPT_DIR}/build/pusher_native_tests"
out_binary_win="$(win_path "${out_binary}")"
mkdir -p "$(dirname "${out_binary}")"

echo "==> NDK: ${ndk_root}"
echo "==> 目标 ABI: ${abi} (${target})"
echo "==> 编译单测"

"${clangxx}" \
    --target="${target}" \
    -std=c++17 \
    -O1 \
    -static-libstdc++ \
    -I "$(win_path "${CPP_DIR}")" \
    "${SCRIPT_DIR_WIN}/main.cpp" \
    "${SCRIPT_DIR_WIN}/test_pes_header.cpp" \
    "${SCRIPT_DIR_WIN}/test_frame_splitter.cpp" \
    "${SCRIPT_DIR_WIN}/test_sdp_parser.cpp" \
    "${SCRIPT_DIR_WIN}/test_ring_buffer.cpp" \
    "${SCRIPT_DIR_WIN}/test_xml_builder.cpp" \
    "${CPP_DIR_WIN}/src/muxer/header_builder.cpp" \
    "${CPP_DIR_WIN}/src/video/frame_splitter.cpp" \
    "${CPP_DIR_WIN}/src/sip/utils/sdp_parser.cpp" \
    "${CPP_DIR_WIN}/src/sip/utils/xml_builder.cpp" \
    "${CPP_DIR_WIN}/src/common/ring_buffer.cpp" \
    "${CPP_DIR_WIN}/src/common/logger.cpp" \
    "${CPP_DIR_WIN}/third_party/pugixml/pugixml.cpp" \
    -llog \
    -o "${out_binary_win}"

echo "==> 推送到设备并执行"
MSYS_NO_PATHCONV=1 ${ADB} push "${out_binary_win}" "${DEVICE_PATH}" >/dev/null
MSYS_NO_PATHCONV=1 ${ADB} shell chmod 755 "${DEVICE_PATH}"
MSYS_NO_PATHCONV=1 ${ADB} shell "${DEVICE_PATH}"
