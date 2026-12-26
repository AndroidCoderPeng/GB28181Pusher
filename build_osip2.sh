#!/bin/bash
# build_osip2.sh - 编译 libosip2 为 Android 全平台动态库
# 作者：Pengxh
# 在 WSL 中运行：./build_osip2.sh

# 设置路径
SOURCE_DIR="$(pwd)"
NDK_DIR="/home/pengxh/android-ndk-r28c"
BUILD_ROOT_DIR="$SOURCE_DIR/build-android"
INSTALL_ROOT_DIR="$SOURCE_DIR/install-android"

# 支持的架构列表
ARCHS=("armeabi-v7a" "arm64-v8a" "x86" "x86_64")

# Android API 版本
ANDROID_API=26

# 检查必要文件和目录是否存在
if [ ! -d "$SOURCE_DIR" ]; then
    echo "错误：源码目录不存在！$SOURCE_DIR"
    exit 1
fi

if [ ! -d "$NDK_DIR" ]; then
    echo "错误：NDK 目录不存在！$NDK_DIR"
    echo "请确认你安装的是 Linux 版 NDK，例如 android-ndk-r21d-linux-x86_64.zip"
    exit 1
fi

if [ ! -f "$SOURCE_DIR/configure" ]; then
    echo "错误：找不到 configure 脚本！请确认解压正确。"
    exit 1
fi

# 为每个架构编译
for ARCH in "${ARCHS[@]}"; do
    echo "========== 编译 $ARCH =========="

    # 设置架构专属的路径
    BUILD_DIR="$BUILD_ROOT_DIR/$ARCH"
    INSTALL_DIR="$INSTALL_ROOT_DIR/$ARCH"
    mkdir -p "$BUILD_DIR"
    mkdir -p "$INSTALL_DIR"

    # 配置编译器和工具链
    TOOLCHAIN_DIR="$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64"
    case $ARCH in
        "armeabi-v7a")
            TARGET="armv7a-linux-androideabi"
            CC="$TOOLCHAIN_DIR/bin/${TARGET}$ANDROID_API-clang"
            CXX="$TOOLCHAIN_DIR/bin/${TARGET}$ANDROID_API-clang++"
            ;;
        "arm64-v8a")
            TARGET="aarch64-linux-android"
            CC="$TOOLCHAIN_DIR/bin/${TARGET}$ANDROID_API-clang"
            CXX="$TOOLCHAIN_DIR/bin/${TARGET}$ANDROID_API-clang++"
            ;;
        "x86")
            TARGET="i686-linux-android"
            CC="$TOOLCHAIN_DIR/bin/${TARGET}$ANDROID_API-clang"
            CXX="$TOOLCHAIN_DIR/bin/${TARGET}$ANDROID_API-clang++"
            ;;
        "x86_64")
            TARGET="x86_64-linux-android"
            CC="$TOOLCHAIN_DIR/bin/${TARGET}$ANDROID_API-clang"
            CXX="$TOOLCHAIN_DIR/bin/${TARGET}$ANDROID_API-clang++"
            ;;
        *)
            echo "❌ 未支持的架构：$ARCH"
            exit 1
            ;;
    esac

    # 检查编译器是否存在
    if [ ! -f "$CC" ]; then
        echo "❌ 编译器不存在：$CC"
        echo "请检查 NDK 路径和版本是否正确"
        exit 1
    fi

    # 设置编译参数，兼容16KB页面大小
    CFLAGS="-fPIC -DANDROID -D__ANDROID_API__=$ANDROID_API"
    CXXFLAGS="$CFLAGS"
    LDFLAGS="-llog -Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384"

    # 进入构建目录并运行 configure
    echo "进入构建目录 $BUILD_DIR..."
    cd "$BUILD_DIR" || exit 1

    "$SOURCE_DIR/configure" \
        --host=$TARGET \
        --build=x86_64-pc-linux-gnu \
        --target=$TARGET \
        --prefix="$INSTALL_DIR" \
        --enable-shared \
        --disable-static \
        --disable-dependency-tracking \
        CC="$CC" \
        CXX="$CXX" \
        CFLAGS="$CFLAGS" \
        CXXFLAGS="$CXXFLAGS" \
        LDFLAGS="$LDFLAGS" \
        PKG_CONFIG_PATH=""

    if [ $? -ne 0 ]; then
        echo "❌ configure 失败 (架构：$ARCH)"
        exit 1
    fi

    # 编译和安装
    echo "正在编译 libosip2..."
    make -j$(nproc)

    if [ $? -ne 0 ]; then
        echo "❌ 编译失败 (架构：$ARCH)"
        exit 1
    fi

    echo "正在安装到 $INSTALL_DIR ..."
    make install

done

echo "🎉 全部架构的编译成功！"
echo "输出目录：$INSTALL_ROOT_DIR"