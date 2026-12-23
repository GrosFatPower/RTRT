#!/bin/bash

echo "=== Build Script for RTRT on macOS (Apple Silicon) ==="

ARCH=$(uname -m)
echo "Architecture : $ARCH"

if [[ "$ARCH" != "arm64" ]]; then
    echo "Warning: This script is optimised for Apple Silicon (M1/M2/M3/M4)"
    echo "Current architecture ($ARCH) will use optimisations for x64"
fi

echo "Checking prerequisites..."

if ! command -v cmake &> /dev/null; then
    echo "❌ CMake not detected. Please install it: brew install cmake"
    exit 1
fi

if ! command -v git &> /dev/null; then
    echo "❌ Git no detected. Please install it: brew install git"
    exit 1
fi

echo "✅ All prerequistes are installed"

if [ ! -d "build" ]; then
    mkdir build
fi

cd build

echo ""
echo "=== Project configuration ==="
if [ -z "${RTRT_GPU_BACKEND}" ]; then
    SDK_PATH=$(xcrun --show-sdk-path 2>/dev/null)
    MACOS_MAJOR=$(sw_vers -productVersion 2>/dev/null | cut -d. -f1)
    if [ -n "${SDK_PATH}" ] && [ -d "${SDK_PATH}/System/Library/Frameworks/Metal.framework" ] && [ "${MACOS_MAJOR:-0}" -ge 14 ]; then
        RTRT_GPU_BACKEND="METAL"
    else
        RTRT_GPU_BACKEND="VULKAN"
    fi
fi
echo "GPU Backend : ${RTRT_GPU_BACKEND}"

cmake .. \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_VERBOSE_MAKEFILE=OFF \
    -DCMAKE_OSX_ARCHITECTURES=arm64 \
    -DRTRT_GPU_BACKEND="${RTRT_GPU_BACKEND}"

if [ $? -ne 0 ]; then
    echo "❌ Error while configurating CMake"
    exit 1
fi

echo ""
echo "=== Compilation ==="
NPROC=$(sysctl -n hw.ncpu 2>/dev/null || echo 4)
cmake --build . --config Release -j${NPROC}

if [ $? -ne 0 ]; then
    echo "❌ Compilation failed"
    exit 1
fi

echo ""
echo "✅ Compilation succeeded!"
echo ""

EXECUTABLE_PATH="Release/RenderLab"

if [ -f "${EXECUTABLE_PATH}" ]; then
    echo "✅ Executable found: ${EXECUTABLE_PATH}"
    
    echo ""
    echo "=== Informations sur l'exécutable ==="
    file "${EXECUTABLE_PATH}"
    
    echo ""
    echo "=== Dynamic dependencies ==="
    otool -L "${EXECUTABLE_PATH}"
else
    echo "❌ Executable not found in Release"
    exit 1
fi

echo "=== Build success ! ==="
