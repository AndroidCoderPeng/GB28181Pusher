#!/bin/bash
# build_exosip2.sh - 编译 libexosip2 为 Android 全平台动态库
# 作者：Pengxh
# 在 WSL 中运行：./build_exosip2.sh

# 设置路径（请根据实际情况修改）
SOURCE_DIR="$(pwd)"
NDK_DIR="/home/pengxh/android-ndk-r28c"
OSIP2_INSTALL_DIR="/home/pengxh/libosip2-5.3.0/install-android"
INSTALL_PREFIX="$SOURCE_DIR/install-android"

# 支持的架构列表
ARCHS=("armeabi-v7a" "arm64-v8a" "x86" "x86_64")

# Android API 版本
ANDROID_API=26

# 检查源码目录
if [ ! -d "$SOURCE_DIR" ]; then
    echo "❌ 错误：源码目录不存在！$SOURCE_DIR"
    exit 1
fi

# 检查 NDK 目录
if [ ! -d "$NDK_DIR" ]; then
    echo "❌ 错误：NDK 目录不存在！$NDK_DIR"
    exit 1
fi

# 创建安装根目录
mkdir -p "$INSTALL_PREFIX"

for ARCH in "${ARCHS[@]}"; do
    echo "==================== 编译 $ARCH ===================="

    OSIP2_INSTALL="${OSIP2_INSTALL_DIR}/${ARCH}"
    if [ ! -d "$OSIP2_INSTALL" ]; then
        echo "错误: libosip2 未为 $ARCH 编译，缺少目录: $OSIP2_INSTALL"
        exit 1
    fi

    # 设置架构专属的路径
    BUILD_DIR="$SOURCE_DIR/build-$ARCH"
    INSTALL_DIR="$INSTALL_PREFIX/$ARCH"
    mkdir -p "$BUILD_DIR"
    mkdir -p "$INSTALL_DIR"

    # 设置工具链和 sysroot
    case "$ARCH" in
        armeabi-v7a)
            HOST="arm-linux-androideabi"
            TOOLCHAIN="$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64"
            CC="$TOOLCHAIN/bin/armv7a-linux-androideabi$ANDROID_API-clang"
            CXX="$TOOLCHAIN/bin/armv7a-linux-androideabi$ANDROID_API-clang++"
            ;;
        arm64-v8a)
            HOST="aarch64-linux-android"
            TOOLCHAIN="$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64"
            CC="$TOOLCHAIN/bin/aarch64-linux-android$ANDROID_API-clang"
            CXX="$TOOLCHAIN/bin/aarch64-linux-android$ANDROID_API-clang++"
            ;;
        x86)
            HOST="i686-linux-android"
            TOOLCHAIN="$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64"
            CC="$TOOLCHAIN/bin/i686-linux-android$ANDROID_API-clang"
            CXX="$TOOLCHAIN/bin/i686-linux-android$ANDROID_API-clang++"
            ;;
        x86_64)
            HOST="x86_64-linux-android"
            TOOLCHAIN="$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64"
            CC="$TOOLCHAIN/bin/x86_64-linux-android$ANDROID_API-clang"
            CXX="$TOOLCHAIN/bin/x86_64-linux-android$ANDROID_API-clang++"
            ;;
        *)
            echo "不支持的架构: $ARCH"
            exit 1
            ;;
    esac

    # 设置编译参数，兼容16KB页面大小
    SYSROOT="$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64/sysroot"
    CFLAGS="-fPIC --sysroot=$SYSROOT -D__ANDROID_API__=$ANDROID_API"
    CPPFLAGS="-I${OSIP2_INSTALL}/include"
    LDFLAGS="-L${OSIP2_INSTALL}/lib -llog -Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384"

    echo "✅ CC = $CC"
    echo "✅ CFLAGS = $CFLAGS"
    echo "✅ CPPFLAGS = $CPPFLAGS"
    echo "✅ LDFLAGS = $LDFLAGS"

    # 进入构建目录并运行 configure
    echo "进入构建目录 $BUILD_DIR..."
    cd "$BUILD_DIR" || exit 1

    # 配置
    if ! "$SOURCE_DIR/configure" \
        --host="$HOST" \
        --with-openssl=no \
        --with-libressl=no \
        --disable-openssl \
        --disable-static \
        --enable-shared \
        --prefix="$INSTALL_DIR" \
        CC="$CC" \
        CXX="$CXX" \
        CFLAGS="$CFLAGS" \
        CPPFLAGS="$CPPFLAGS" \
        LDFLAGS="$LDFLAGS" \
        LIBS="-losip2 -losipparser2"; then
        echo "❌ 配置失败: $ARCH"
        exit 1
    fi

    # 编译 & 安装
    if ! make -j$(nproc); then
        echo "❌ 编译失败: $ARCH"
        exit 1
    fi

    if ! make install; then
        echo "❌ 安装失败: $ARCH"
        exit 1
    fi

    echo "✅ $ARCH 编译完成，输出在: $INSTALL_DIR"
done

echo "🎉 所有架构编译完成！"