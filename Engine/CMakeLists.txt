file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS ./src/*.cpp)
file(GLOB_RECURSE ENGINE_HEADERS CONFIGURE_DEPENDS ./src/*.h ./src/*.hxx ./include/*.h ./include/*.hxx)
if(RTRT_BACKEND_METAL)
  list(FILTER ENGINE_SOURCES EXCLUDE REGEX "/src/Gpu/Vulkan/")
  list(FILTER ENGINE_HEADERS EXCLUDE REGEX "/src/Gpu/Vulkan/")
  file(GLOB_RECURSE ENGINE_METAL_OBJCXX CONFIGURE_DEPENDS ./src/Gpu/Metal/*.mm)
  list(APPEND ENGINE_SOURCES ${ENGINE_METAL_OBJCXX})
else()
  list(FILTER ENGINE_SOURCES EXCLUDE REGEX "/src/Gpu/Metal/")
  list(FILTER ENGINE_HEADERS EXCLUDE REGEX "/src/Gpu/Metal/")
endif()
file(GLOB_RECURSE EXT_SOURCE CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/Dependencies/RadeonRays/*.cpp)
file(GLOB_RECURSE EXT_HEADER CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/Dependencies/RadeonRays/*.h)

source_group("src" FILES ${ENGINE_SOURCES} ${EXT_SOURCE})
source_group("header" FILES ${ENGINE_HEADERS} ${EXT_HEADER})

add_library(RTRTCore STATIC
  ${ENGINE_SOURCES}
  ${ENGINE_HEADERS}
  ${EXT_SOURCE}
  ${EXT_HEADER}
)

target_include_directories(RTRTCore
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/Dependencies/glfw/include
    ${CMAKE_SOURCE_DIR}/Dependencies/glm
    ${CMAKE_SOURCE_DIR}/Dependencies/stb
    ${CMAKE_SOURCE_DIR}/Dependencies/tinyobjloader
    ${CMAKE_SOURCE_DIR}/Dependencies/tinydir
    ${CMAKE_SOURCE_DIR}/Dependencies/tinygltf
    ${CMAKE_SOURCE_DIR}/Dependencies/tinybvh
    ${CMAKE_SOURCE_DIR}/Dependencies/RadeonRays
)

target_compile_definitions(RTRTCore
  PUBLIC
    NOMINMAX
)

if(ARCH_ARM64)
  target_compile_definitions(RTRTCore PRIVATE SIMD_ARM_NEON)
elseif(ARCH_X64)
  target_compile_definitions(RTRTCore PRIVATE SIMD_AVX2)
endif()

target_compile_features(RTRTCore
  PUBLIC
    cxx_std_20
)

if(APPLE)
  target_compile_options(RTRTCore
    PUBLIC
      -fexperimental-library
      -Wno-deprecated-declarations
  )
  if(ARCH_ARM64)
    set_target_properties(RTRTCore PROPERTIES
      OSX_ARCHITECTURES "arm64"
    )
  endif()
  target_link_libraries(RTRTCore
    PUBLIC
      ${COCOA_LIBRARY}
      ${IOKIT_LIBRARY}
      ${COREVIDEO_LIBRARY}
  )
endif()

target_link_libraries(RTRTCore
  PRIVATE
    nlohmann_json::nlohmann_json
    Jolt
)

if(RTRT_HAS_OIDN)
  target_include_directories(RTRTCore BEFORE PUBLIC ${OIDN_INCLUDE_DIR})
  target_link_libraries(RTRTCore PUBLIC ${OIDN_LIBRARY})
  target_compile_definitions(RTRTCore PUBLIC RTRT_HAS_OIDN=1)
endif()

if(RTRT_HAS_DLSS)
  target_include_directories(RTRTCore PRIVATE ${DLSS_INCLUDE_DIR})
  target_compile_definitions(RTRTCore PRIVATE RTRT_HAS_DLSS=1)
endif()

if(RTRT_HAS_SLANG)
  target_include_directories(RTRTCore PRIVATE ${SLANG_INCLUDE_DIR})
  target_link_libraries(RTRTCore PRIVATE ${SLANG_LIBRARY})
  target_compile_definitions(RTRTCore PUBLIC RTRT_HAS_SLANG=1)
endif()

if(RTRT_BACKEND_VULKAN AND Vulkan_FOUND)
  target_link_libraries(RTRTCore
    PRIVATE
      volk
      GPUOpen::VulkanMemoryAllocator
      Vulkan::Headers
  )
  target_compile_definitions(RTRTCore
    PUBLIC
      RTRT_HAS_VULKAN=1
      RTRT_GPU_BACKEND_VULKAN=1
    PRIVATE
      VMA_STATIC_VULKAN_FUNCTIONS=0
      VMA_DYNAMIC_VULKAN_FUNCTIONS=1
  )
elseif(RTRT_BACKEND_METAL)
  target_link_libraries(RTRTCore
    PRIVATE
      metal_cpp
  )
  target_compile_definitions(RTRTCore
    PUBLIC
      RTRT_HAS_METAL=1
      RTRT_GPU_BACKEND_METAL=1
  )
endif()

set_target_properties(RTRTCore PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
  RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/Debug
  RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/Release
)
