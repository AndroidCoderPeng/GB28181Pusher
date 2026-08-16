#!/bin/bash
# build_libyuv.sh - 编译 libyuv 为 Android 全平台动态库
# 作者：Pengxh
# 在 WSL 中运行：./build_libyuv.sh

set -e  # 遇到错误立即退出

# --- 配置变量 ---
SOURCE_DIR="$(pwd)"
NDK_DIR="/home/vm/android-ndk-r21e"
BUILD_ROOT_DIR="$SOURCE_DIR/build-android"
INSTALL_ROOT_DIR="$SOURCE_DIR/install-android"

# 支持的架构列表
ARCHS=("armeabi-v7a" "arm64-v8a" "x86" "x86_64")

# Android API 版本
ANDROID_API=26

# 颜色输出
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m' # No Color

# --- 函数定义 ---

# 打印带颜色的信息
print_info() {
    echo -e "${GREEN}[INFO]${NC} $1"
}

print_warn() {
    echo -e "${YELLOW}[WARN]${NC} $1"
}

print_error() {
    echo -e "${RED}[ERROR]${NC} $1"
}

# 检查 NDK 是否存在
check_ndk() {
    if [ ! -d "$NDK_DIR" ]; then
        print_error "NDK 目录不存在: $NDK_DIR"
        print_info "请修改脚本中的 NDK_DIR 变量指向正确的 NDK 路径"
        exit 1
    fi
    print_info "找到 NDK: $NDK_DIR"
}

# 检查 CMake 是否可用
check_cmake() {
    if ! command -v cmake &> /dev/null; then
        print_error "未找到 CMake，请先安装 CMake"
        exit 1
    fi
    print_info "CMake 版本: $(cmake --version | head -n1)"
}

# 获取架构对应的 Android ABI
get_android_abi() {
    local arch=$1
    echo "$arch"
}

# 获取架构对应的工具链前缀
get_toolchain_prefix() {
    local arch=$1
    case $arch in
        armeabi-v7a)
            echo "armv7a-linux-androideabi"
            ;;
        arm64-v8a)
            echo "aarch64-linux-android"
            ;;
        x86)
            echo "i686-linux-android"
            ;;
        x86_64)
            echo "x86_64-linux-android"
            ;;
        *)
            print_error "未知架构: $arch"
            exit 1
            ;;
    esac
}

# 编译单个架构
build_arch() {
    local arch=$1
    local android_abi=$(get_android_abi "$arch")
    local toolchain_prefix=$(get_toolchain_prefix "$arch")

    local build_dir="$BUILD_ROOT_DIR/$arch"
    local install_dir="$INSTALL_ROOT_DIR/$arch"

    print_info "========================================="
    print_info "开始编译架构: $arch"
    print_info "========================================="

    # 创建构建目录
    rm -rf "$build_dir"
    mkdir -p "$build_dir"
    mkdir -p "$install_dir"

    # 进入构建目录
    cd "$build_dir"

    # 配置 CMake
    print_info "配置 CMake..."
    cmake "$SOURCE_DIR" \
        -DCMAKE_TOOLCHAIN_FILE="$NDK_DIR/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="$android_abi" \
        -DANDROID_PLATFORM=android-${ANDROID_API} \
        -DANDROID_NDK="$NDK_DIR" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$install_dir" \
        -DBUILD_SHARED_LIBS=ON \
        -DANDROID_STL=c++_shared \
        -DCMAKE_CXX_FLAGS="-std=c++11" \
        -DCMAKE_C_FLAGS="-O3" \
        -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG"

    if [ $? -ne 0 ]; then
        print_error "CMake 配置失败: $arch"
        exit 1
    fi

    # 编译
    print_info "开始编译..."
    cmake --build . --config Release -- -j$(nproc)

    if [ $? -ne 0 ]; then
        print_error "编译失败: $arch"
        exit 1
    fi

    # 安装
    print_info "安装到: $install_dir"
    cmake --install .

    if [ $? -ne 0 ]; then
        print_error "安装失败: $arch"
        exit 1
    fi

    print_info "✓ $arch 编译完成"

    # 返回源码目录
    cd "$SOURCE_DIR"
}

# 复制库文件到统一的 jniLibs 目录
organize_libs() {
    print_info "========================================="
    print_info "整理库文件..."
    print_info "========================================="

    local jni_libs_dir="$SOURCE_DIR/jniLibs"
    rm -rf "$jni_libs_dir"
    mkdir -p "$jni_libs_dir"

    for arch in "${ARCHS[@]}"; do
        local install_dir="$INSTALL_ROOT_DIR/$arch"
        local target_dir="$jni_libs_dir/$arch"

        mkdir -p "$target_dir"

        # 复制 .so 文件
        if [ -d "$install_dir/lib" ]; then
            find "$install_dir/lib" -name "*.so" -exec cp {} "$target_dir/" \;
            print_info "✓ 复制 $arch 库文件到 $target_dir"
        else
            print_warn "$install_dir/lib 不存在，跳过"
        fi
    done

    # 复制头文件
    local include_src="$INSTALL_ROOT_DIR/${ARCHS[0]}/include"
    local include_dst="$SOURCE_DIR/include"

    if [ -d "$include_src" ]; then
        rm -rf "$include_dst"
        cp -r "$include_src" "$include_dst"
        print_info "✓ 复制头文件到 $include_dst"
    fi

    print_info "库文件整理完成: $jni_libs_dir"
}

# 显示构建摘要
show_summary() {
    print_info "========================================="
    print_info "构建摘要"
    print_info "========================================="

    local jni_libs_dir="$SOURCE_DIR/jniLibs"

    for arch in "${ARCHS[@]}"; do
        local arch_dir="$jni_libs_dir/$arch"
        if [ -d "$arch_dir" ]; then
            print_info "$arch:"
            ls -lh "$arch_dir"/*.so 2>/dev/null || print_warn "  未找到 .so 文件"
        fi
    done

    print_info "========================================="
    print_info "✓ 所有架构编译完成！"
    print_info "库文件位置: $jni_libs_dir"
    print_info "头文件位置: $SOURCE_DIR/include"
    print_info "========================================="
}

# 清理函数
clean_all() {
    print_info "清理构建目录..."
    rm -rf "$BUILD_ROOT_DIR"
    rm -rf "$INSTALL_ROOT_DIR"
    rm -rf "$SOURCE_DIR/jniLibs"
    rm -rf "$SOURCE_DIR/include"
    print_info "清理完成"
}

# --- 主程序 ---

main() {
    print_info "========================================="
    print_info "libyuv Android 构建脚本"
    print_info "========================================="

    # 检查命令行参数
    if [ "$1" == "clean" ]; then
        clean_all
        exit 0
    fi

    # 检查环境
    check_ndk
    check_cmake

    # 检查源码目录
    if [ ! -f "$SOURCE_DIR/CMakeLists.txt" ]; then
        print_error "未找到 CMakeLists.txt，请确保在 libyuv 源码根目录运行此脚本"
        exit 1
    fi

    # 记录开始时间
    START_TIME=$(date +%s)

    # 编译所有架构
    for arch in "${ARCHS[@]}"; do
        build_arch "$arch"
    done

    # 整理库文件
    organize_libs

    # 计算耗时
    END_TIME=$(date +%s)
    ELAPSED=$((END_TIME - START_TIME))

    # 显示摘要
    show_summary

    print_info "总耗时: ${ELAPSED} 秒"
}

# 运行主程序
main "$@"