cmake_minimum_required(VERSION 3.20)

project(RTRT
  LANGUAGES C CXX
  VERSION 1.0
)

include(CTest)
option(RTRT_BUILD_RENDER_REGRESSION_TESTS "Build local render regression tests" ON)
option(RTRT_SHIPPING "Build end-user shipping configuration" OFF)
if(RTRT_SHIPPING)
  add_compile_definitions(RTRT_SHIPPING=1)
  message(STATUS "Build configuration: RTRT_SHIPPING=ON (editor, debug draw, and NFD stripped)")
endif()

SET_PROPERTY(GLOBAL PROPERTY USE_FOLDERS ON)

# Detection of the system architecture
message(STATUS "CMAKE_SYSTEM_PROCESSOR=${CMAKE_SYSTEM_PROCESSOR}")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64|ARM64")
  set(ARCH_ARM64 TRUE)
  message(STATUS "Detected ARM64 architecture, using arm64-osx triplet")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  set(ARCH_X64 TRUE)
  message(STATUS "Detected x64 architecture, using x64-osx triplet")
endif()

# C++ configuration
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Configuration for compilers
if(MSVC)
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /W3")
  set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} /O2 /Oi /GL /MD")
  set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} /Od /Zi")

  # Support AVX2 on x64 Windows
  if(ARCH_X64)
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /arch:AVX2")
  endif()
    
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -Wno-unused-parameter")
  if(APPLE AND ARCH_ARM64)
    set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -O3 -DNDEBUG")
  else()
    set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -O3 -flto -march=native -mtune=native -fstack-protector-strong -DNDEBUG")
  endif()
  set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -O0 -g -g3")

  # SIMD Support based on architecture
  if(ARCH_ARM64)
    # Support ARM NEON (AppleClang arm64 enables NEON by default)
    if(NOT APPLE)
      set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -march=armv8-a")
    endif()
    add_compile_definitions(SIMD_ARM_NEON)
    message(STATUS "Enabling ARM NEON support")

    # Check if the compiler supports NEON intrinsics
    include(CheckCXXSourceCompiles)
    check_cxx_source_compiles("
        #include <arm_neon.h>
        int main() {
            float32x4_t v = vdupq_n_f32(1.0f);
            return 0;
        }" HAVE_NEON)

    if(NOT HAVE_NEON)
        message(WARNING "ARM NEON intrinsics not supported by compiler")
    endif()

  elseif(ARCH_X64)
      # Support AVX2 on x64
      set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -mavx2 -mfma")
      add_compile_definitions(SIMD_AVX2)
      message(STATUS "Enabling AVX2 support")

  endif()
endif()

set(CMAKE_CONFIGURATION_TYPES "Debug;Release;RelWithDebInfo" CACHE STRING "Configuration types" FORCE)

# Native File Dialog (dev/editor builds only)
if(NOT RTRT_SHIPPING)
  set(NFD_SOURCE_DIR ${CMAKE_SOURCE_DIR}/Dependencies/nativefiledialog/src)
  if(WIN32)
    set(NFD_PLATFORM_SOURCE ${NFD_SOURCE_DIR}/nfd_win.cpp)
  elseif(APPLE)
    enable_language(OBJC)
    set(NFD_PLATFORM_SOURCE ${NFD_SOURCE_DIR}/nfd_cocoa.m)
  else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GTK3 REQUIRED gtk+-3.0)
    set(NFD_PLATFORM_SOURCE ${NFD_SOURCE_DIR}/nfd_gtk.c)
  endif()
  add_library(nativefiledialog STATIC ${NFD_SOURCE_DIR}/nfd_common.c ${NFD_PLATFORM_SOURCE})
  target_include_directories(nativefiledialog PUBLIC ${NFD_SOURCE_DIR}/include PRIVATE ${NFD_SOURCE_DIR})
  if(WIN32)
    target_link_libraries(nativefiledialog PUBLIC comctl32)
  elseif(APPLE)
    find_library(APPKIT_LIBRARY AppKit REQUIRED)
    target_link_libraries(nativefiledialog PUBLIC ${APPKIT_LIBRARY})
    target_compile_options(nativefiledialog PRIVATE -Wno-deprecated-declarations)
  else()
    target_include_directories(nativefiledialog PRIVATE ${GTK3_INCLUDE_DIRS})
    target_link_libraries(nativefiledialog PUBLIC ${GTK3_LIBRARIES})
    target_compile_options(nativefiledialog PRIVATE ${GTK3_CFLAGS_OTHER})
  endif()
endif()

# GPU Backend selection (VULKAN on all platforms; METAL on Apple Silicon macOS)
set(RTRT_GPU_BACKEND "VULKAN" CACHE STRING "GPU backend to build (VULKAN or METAL)")
set_property(CACHE RTRT_GPU_BACKEND PROPERTY STRINGS "VULKAN" "METAL")
string(TOUPPER "${RTRT_GPU_BACKEND}" RTRT_GPU_BACKEND)

set(RTRT_BACKEND_VULKAN FALSE)
set(RTRT_BACKEND_METAL  FALSE)

if(RTRT_GPU_BACKEND STREQUAL "METAL")
  if(NOT APPLE)
    message(FATAL_ERROR "RTRT_GPU_BACKEND=METAL is only supported on macOS (Apple Silicon).")
  endif()
  enable_language(OBJCXX)
  find_library(METAL_LIBRARY Metal REQUIRED)
  find_library(QUARTZCORE_LIBRARY QuartzCore REQUIRED)
  find_library(FOUNDATION_LIBRARY Foundation REQUIRED)
  set(RTRT_BACKEND_METAL TRUE)
  message(STATUS "GPU Backend: Metal 3.2+ (native Apple Silicon)")
elseif(RTRT_GPU_BACKEND STREQUAL "VULKAN")
  find_package(Vulkan REQUIRED)
  set(RTRT_BACKEND_VULKAN TRUE)
  message(STATUS "GPU Backend: Vulkan 1.3 (SDK: ${Vulkan_INCLUDE_DIRS})")
else()
  message(FATAL_ERROR "Unsupported RTRT_GPU_BACKEND='${RTRT_GPU_BACKEND}'. Expected VULKAN or METAL.")
endif()

# APPLE specific
if(APPLE)
  find_library(COCOA_LIBRARY Cocoa)
  find_library(IOKIT_LIBRARY IOKit)
  find_library(COREVIDEO_LIBRARY CoreVideo)
endif()

# IMGUI options
option(RTRT_IMGUI_IMGUI_SHARED "Use imgui as a shared library" OFF)
option(RTRT_BUILD_IMGUI "Build imgui using sources provided in external/imgui" ON)
set(RTRT_IMGUI_SOURCE_DIR ${CMAKE_SOURCE_DIR}/Dependencies/imgui CACHE STRING "Source dir of imgui")

# GLM SIMD options
if(ARCH_ARM64)
  message("GLM_ENABLE_SIMD_NEON ON")
  set(GLM_ENABLE_SIMD_NEON ON)
elseif(ARCH_X64)
  message("GLM_ENABLE_SIMD_AVX2 ON")
  set(GLM_ENABLE_SIMD_AVX2 ON)
endif()

# Intel Open Image Denoise (OIDN)
option(RTRT_ENABLE_OIDN "Enable Intel Open Image Denoise (OIDN)" ON)
set(RTRT_HAS_OIDN FALSE)
if(RTRT_ENABLE_OIDN)
  include(FetchContent)
  set(OIDN_VERSION "2.5.1")
  set(OIDN_URL "")
  if(WIN32 AND ARCH_X64)
    set(OIDN_URL "https://github.com/RenderKit/oidn/releases/download/v${OIDN_VERSION}/oidn-${OIDN_VERSION}.x64.windows.zip")
  elseif(APPLE AND ARCH_ARM64)
    set(OIDN_URL "https://github.com/RenderKit/oidn/releases/download/v${OIDN_VERSION}/oidn-${OIDN_VERSION}.arm64.macos.tar.gz")
  elseif(APPLE AND ARCH_X64)
    set(OIDN_URL "https://github.com/RenderKit/oidn/releases/download/v${OIDN_VERSION}/oidn-${OIDN_VERSION}.x86_64.macos.tar.gz")
  elseif(UNIX AND NOT APPLE AND ARCH_X64)
    set(OIDN_URL "https://github.com/RenderKit/oidn/releases/download/v${OIDN_VERSION}/oidn-${OIDN_VERSION}.x86_64.linux.tar.gz")
  elseif(UNIX AND NOT APPLE AND ARCH_ARM64)
    set(OIDN_URL "https://github.com/RenderKit/oidn/releases/download/v${OIDN_VERSION}/oidn-${OIDN_VERSION}.aarch64.linux.tar.gz")
  endif()

  if(NOT OIDN_URL STREQUAL "")
    FetchContent_Declare(
      oidn_sdk
      URL ${OIDN_URL}
      DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(oidn_sdk)
    if(EXISTS "${oidn_sdk_SOURCE_DIR}/include/OpenImageDenoise/oidn.hpp")
      set(RTRT_HAS_OIDN TRUE)
      set(OIDN_INCLUDE_DIR "${oidn_sdk_SOURCE_DIR}/include")
      if(WIN32)
        set(OIDN_LIBRARY "${oidn_sdk_SOURCE_DIR}/lib/OpenImageDenoise.lib")
        file(GLOB OIDN_RUNTIME_FILES "${oidn_sdk_SOURCE_DIR}/bin/*.dll")
      elseif(APPLE)
        set(OIDN_LIBRARY "${oidn_sdk_SOURCE_DIR}/lib/libOpenImageDenoise.dylib")
        file(GLOB OIDN_RUNTIME_FILES "${oidn_sdk_SOURCE_DIR}/lib/*.dylib")
      else()
        set(OIDN_LIBRARY "${oidn_sdk_SOURCE_DIR}/lib/libOpenImageDenoise.so")
        file(GLOB OIDN_RUNTIME_FILES "${oidn_sdk_SOURCE_DIR}/lib/*.so*")
      endif()
      message(STATUS "Intel Open Image Denoise (OIDN ${OIDN_VERSION}) enabled: ${oidn_sdk_SOURCE_DIR}")
    endif()
  endif()
endif()

# NVIDIA Streamline SDK (DLSS Super Resolution + DLSS Ray Reconstruction)
option(RTRT_ENABLE_DLSS "Enable NVIDIA DLSS via Streamline SDK (Windows x64)" ON)
set(RTRT_STREAMLINE_DIR "" CACHE PATH "Optional pre-downloaded NVIDIA Streamline SDK directory")
set(RTRT_HAS_DLSS FALSE)
set(DLSS_RUNTIME_FILES "")
if(RTRT_ENABLE_DLSS AND WIN32 AND ARCH_X64)
  set(STREAMLINE_SDK_DIR "")
  if(RTRT_STREAMLINE_DIR AND EXISTS "${RTRT_STREAMLINE_DIR}/include/sl.h")
    set(STREAMLINE_SDK_DIR "${RTRT_STREAMLINE_DIR}")
  else()
    include(FetchContent)
    set(STREAMLINE_VERSION "2.14.16")
    FetchContent_Declare(
      streamline_sdk
      URL "https://github.com/NVIDIA-RTX/Streamline/releases/download/v${STREAMLINE_VERSION}/streamline-sdk-v${STREAMLINE_VERSION}.zip"
      DOWNLOAD_EXTRACT_TIMESTAMP TRUE
      SOURCE_SUBDIR include
    )
    FetchContent_MakeAvailable(streamline_sdk)
    if(EXISTS "${streamline_sdk_SOURCE_DIR}/include/sl.h")
      set(STREAMLINE_SDK_DIR "${streamline_sdk_SOURCE_DIR}")
    endif()
  endif()

  if(STREAMLINE_SDK_DIR AND EXISTS "${STREAMLINE_SDK_DIR}/include/sl.h")
    set(RTRT_HAS_DLSS TRUE)
    set(DLSS_INCLUDE_DIR "${STREAMLINE_SDK_DIR}/include")
    set(_DLSS_BIN_DIR "${STREAMLINE_SDK_DIR}/bin/x64")
    foreach(_dlss_bin
      "sl.interposer.dll"
      "sl.common.dll"
      "sl.dlss.dll"
      "sl.dlss_d.dll"
      "nvngx_dlss.dll"
      "nvngx_dlssd.dll"
      "sl.interposer.json"
    )
      if(EXISTS "${_DLSS_BIN_DIR}/${_dlss_bin}")
        list(APPEND DLSS_RUNTIME_FILES "${_DLSS_BIN_DIR}/${_dlss_bin}")
      endif()
    endforeach()
    message(STATUS "NVIDIA Streamline SDK (DLSS-SR + DLSS-RR) enabled: ${STREAMLINE_SDK_DIR}")
  endif()
endif()

# Slang Shader Compiler (bundled in Vulkan SDK or custom SLANG_SDK_DIR)
option(RTRT_ENABLE_SLANG "Enable Slang shader compiler" ON)
set(RTRT_HAS_SLANG FALSE)
if(RTRT_ENABLE_SLANG)
  set(_SLANG_HINTS "")
  if(DEFINED SLANG_SDK_DIR AND NOT SLANG_SDK_DIR STREQUAL "")
    list(APPEND _SLANG_HINTS "${SLANG_SDK_DIR}")
  endif()
  if(DEFINED ENV{VULKAN_SDK} AND NOT "$ENV{VULKAN_SDK}" STREQUAL "")
    list(APPEND _SLANG_HINTS "$ENV{VULKAN_SDK}")
  endif()

  find_path(SLANG_INCLUDE_DIR
    NAMES slang.h
    HINTS ${_SLANG_HINTS}
    PATH_SUFFIXES include include/slang Include Include/slang
  )
  find_library(SLANG_LIBRARY
    NAMES slang
    HINTS ${_SLANG_HINTS}
    PATH_SUFFIXES lib Lib lib64
  )
  find_program(SLANGC_EXECUTABLE
    NAMES slangc
    HINTS ${_SLANG_HINTS}
    PATH_SUFFIXES bin Bin
  )

  if(SLANG_INCLUDE_DIR AND SLANG_LIBRARY)
    set(RTRT_HAS_SLANG TRUE)
    set(SLANG_RUNTIME_FILES "")
    get_filename_component(_SLANG_LIB_DIR "${SLANG_LIBRARY}" DIRECTORY)
    get_filename_component(_SLANG_ROOT_DIR "${_SLANG_LIB_DIR}" DIRECTORY)
    if(WIN32)
      file(GLOB SLANG_RUNTIME_FILES
        "${_SLANG_ROOT_DIR}/Bin/slang*.dll"
        "${_SLANG_ROOT_DIR}/bin/slang*.dll"
      )
    elseif(APPLE)
      file(GLOB SLANG_RUNTIME_FILES "${_SLANG_LIB_DIR}/libslang*.dylib")
    else()
      file(GLOB SLANG_RUNTIME_FILES "${_SLANG_LIB_DIR}/libslang*.so*")
    endif()
    message(STATUS "Slang shader compiler enabled: ${SLANG_LIBRARY}")
  else()
    message(WARNING "Slang shader compiler not found (set VULKAN_SDK or SLANG_SDK_DIR).")
  endif()
endif()

# Dependencies (glfw, glm, nlohmann_json, imgui, imguizmo)
add_subdirectory(Dependencies)

# Shaders
add_subdirectory(Shaders)

# Modular Architecture Subdirectories
add_subdirectory(Engine)
add_subdirectory(Framework)
add_subdirectory(Tools)
add_subdirectory(Games/FpsGame)
add_subdirectory(Games/TetrisGame)
add_subdirectory(Apps/RenderLab)
add_subdirectory(HumorlessHal)

if(RTRT_BUILD_RENDER_REGRESSION_TESTS)
  add_subdirectory(Tests)
endif()

# -----------------------------------------------------------------------------
# Third-Party License Notice Generator
# -----------------------------------------------------------------------------
function(rtrt_generate_third_party_notices OUTPUT_PATH)
  set(_notices "RTRT Engine & Applications - Third-Party Software Notices\n")
  string(APPEND _notices "========================================================\n\n")
  string(APPEND _notices "Configuration:\n")
  string(APPEND _notices "  RTRT_SHIPPING    = ${RTRT_SHIPPING}\n")
  string(APPEND _notices "  RTRT_GPU_BACKEND = ${RTRT_GPU_BACKEND}\n")
  string(APPEND _notices "  RTRT_ENABLE_OIDN = ${RTRT_ENABLE_OIDN} (Active: ${RTRT_HAS_OIDN})\n")
  string(APPEND _notices "  RTRT_ENABLE_DLSS = ${RTRT_ENABLE_DLSS} (Active: ${RTRT_HAS_DLSS})\n\n")

  macro(_add_notice _name _license _url _notes)
    string(APPEND _notices "--------------------------------------------------------\n")
    string(APPEND _notices "${_name}\n")
    string(APPEND _notices "  License: ${_license}\n")
    string(APPEND _notices "  Source:  ${_url}\n")
    if(NOT "${_notes}" STREQUAL "")
      string(APPEND _notices "  Notes:   ${_notes}\n")
    endif()
    string(APPEND _notices "\n")
  endmacro()

  _add_notice("GLFW" "zlib/libpng License" "https://www.glfw.org/" "Windowing, context, and input abstraction.")
  _add_notice("GLM (OpenGL Mathematics)" "MIT / Happy Bunny License" "https://github.com/g-truc/glm" "Header-only math library.")
  _add_notice("Dear ImGui" "MIT License" "https://github.com/ocornut/imgui" "Immediate-mode GUI library.")
  _add_notice("ImGuizmo" "MIT License" "https://github.com/CedricGuillemet/ImGuizmo" "3D transform gizmo overlay.")
  _add_notice("nlohmann/json" "MIT License" "https://github.com/nlohmann/json" "JSON serialization library.")
  _add_notice("stb (stb_image, stb_image_resize, stb_image_write)" "MIT / Public Domain (Unlicense)" "https://github.com/nothings/stb" "Image loading, resizing, and encoding.")
  _add_notice("tinygltf" "MIT License" "https://github.com/syoyo/tinygltf" "glTF 2.0 loader.")
  _add_notice("tinyobjloader" "MIT License" "https://github.com/tinyobjloader/tinyobjloader" "Wavefront OBJ loader.")
  _add_notice("tinybvh" "MIT License" "https://github.com/jbikker/tinybvh" "CPU/GPU BVH construction.")
  _add_notice("tinydir" "Simplified BSD (2-Clause) License" "https://github.com/cxong/tinydir" "Portable directory listing helper.")
  _add_notice("RadeonRays" "MIT License" "https://github.com/GPUOpen-LibrariesAndSDKs/RadeonRays_SDK" "Legacy ray tracing acceleration helpers.")
  _add_notice("volk" "MIT License" "https://github.com/zeux/volk" "Meta-loader for Vulkan.")
  _add_notice("VulkanMemoryAllocator (VMA)" "MIT License" "https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator" "Vulkan memory allocation library.")
  _add_notice("Jolt Physics" "MIT License" "https://github.com/jrouwe/JoltPhysics" "Rigid body physics and character controller.")
  _add_notice("miniaudio" "MIT-0 / Public Domain (Unlicense)" "https://github.com/mackron/miniaudio" "Cross-platform audio playback and decoding.")
  _add_notice("ENet" "MIT License" "https://github.com/lsalzman/enet" "Reliable UDP networking layer.")
  _add_notice("miniupnpc" "BSD-3-Clause License" "https://github.com/miniupnp/miniupnp" "UPnP IGD NAT traversal client.")

  if(NOT RTRT_SHIPPING)
    _add_notice("nativefiledialog (NFD)" "zlib License" "https://github.com/mlabbe/nativefiledialog" "Dev/editor builds only; stripped in RTRT_SHIPPING.")
  endif()

  if(RTRT_HAS_SLANG AND NOT RTRT_SHIPPING)
    _add_notice("Slang Shading Language" "Apache-2.0 License with LLVM Exception" "https://github.com/shader-slang/slang" "Used for live shader compilation in dev/editor builds and RTRTShaderPacker.")
  endif()

  if(RTRT_HAS_OIDN)
    _add_notice("Intel Open Image Denoise (OIDN)" "Apache-2.0 License" "https://github.com/RenderKit/oidn" "CPU/GPU path-tracing denoiser.")
  endif()

  if(RTRT_HAS_DLSS)
    _add_notice("NVIDIA Streamline SDK / DLSS" "NVIDIA Proprietary SDK License" "https://github.com/NVIDIA-RTX/Streamline" "Optional upscaling & ray reconstruction (redistribution subject to NVIDIA terms).")
  endif()

  file(WRITE "${OUTPUT_PATH}" "${_notices}")
  message(STATUS "Generated third-party license notices: ${OUTPUT_PATH}")
endfunction()

rtrt_generate_third_party_notices("${CMAKE_BINARY_DIR}/THIRD_PARTY_LICENSES.txt")

# Display build configuration
message(STATUS "Build type: ${CMAKE_BUILD_TYPE}")
message(STATUS "CXX Compiler: ${CMAKE_CXX_COMPILER_ID}")
message(STATUS "CXX Flags: ${CMAKE_CXX_FLAGS}")
if(ARCH_ARM64)
  message(STATUS "SIMD Support: ARM NEON")
  message(STATUS "vcpkg Triplet: arm64-osx")
elseif(ARCH_X64)
  message(STATUS "SIMD Support: AVX2")
  message(STATUS "vcpkg Triplet: x64-osx")
else()
  message(STATUS "SIMD Support: Scalar fallback")
endif()

# -----------------------------------------------------------------------------
# CPack Packaging Configuration
# -----------------------------------------------------------------------------
set(CPACK_PACKAGE_NAME "TetrisGame")
set(CPACK_PACKAGE_VENDOR "RTRT Project")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Real-Time Path-Traced Multiplayer Tetris")
set(CPACK_PACKAGE_VERSION_MAJOR "1")
set(CPACK_PACKAGE_VERSION_MINOR "0")
set(CPACK_PACKAGE_VERSION_PATCH "0")
set(CPACK_PACKAGE_VERSION "${CPACK_PACKAGE_VERSION_MAJOR}.${CPACK_PACKAGE_VERSION_MINOR}.${CPACK_PACKAGE_VERSION_PATCH}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "TetrisGame")
set(CPACK_STRIP_FILES TRUE)
set(CPACK_RESOURCE_FILE_README "${CMAKE_CURRENT_SOURCE_DIR}/Games/TetrisGame/README_DIST.txt")

# Package only the TetrisGame component
set(CPACK_COMPONENTS_ALL TetrisGame)
set(CPACK_ARCHIVE_COMPONENT_INSTALL OFF)

# Default archive generators
set(CPACK_GENERATOR "ZIP;7Z")
set(CPACK_PACKAGE_FILE_NAME "${CPACK_PACKAGE_NAME}-v${CPACK_PACKAGE_VERSION}-win64")

# Optional NSIS installer support if makensis is available
find_program(MAKENSIS_EXECUTABLE makensis)
if(MAKENSIS_EXECUTABLE)
  list(APPEND CPACK_GENERATOR "NSIS")
  set(CPACK_NSIS_DISPLAY_NAME "Tetris Game (Path-Traced)")
  set(CPACK_NSIS_PACKAGE_NAME "TetrisGame")
  set(CPACK_NSIS_MODIFY_PATH OFF)
  set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
  set(CPACK_NSIS_MENU_LINKS "TetrisGame.exe" "Tetris Game" "README.txt" "How to Play")
endif()

include(CPack)
