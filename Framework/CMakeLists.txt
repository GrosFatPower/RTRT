file(GLOB_RECURSE FRAMEWORK_SOURCES CONFIGURE_DEPENDS ./src/*.cpp)
file(GLOB_RECURSE FRAMEWORK_HEADERS CONFIGURE_DEPENDS ./src/*.h ./include/*.h)
if(RTRT_BACKEND_METAL)
  file(GLOB_RECURSE FRAMEWORK_OBJCXX CONFIGURE_DEPENDS ./src/*.mm)
  list(APPEND FRAMEWORK_SOURCES ${FRAMEWORK_OBJCXX})
endif()

source_group("src" FILES ${FRAMEWORK_SOURCES})
source_group("header" FILES ${FRAMEWORK_HEADERS})

add_library(RTRTFramework STATIC
  ${FRAMEWORK_SOURCES}
  ${FRAMEWORK_HEADERS}
)

target_include_directories(RTRTFramework
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/Dependencies/imgui
    ${CMAKE_SOURCE_DIR}/Dependencies/imgui/backends
  PRIVATE
    ${CMAKE_SOURCE_DIR}/Dependencies/miniaudio
    ${CMAKE_SOURCE_DIR}/Dependencies/enet/include
)

target_compile_definitions(RTRTFramework
  PUBLIC
    NOMINMAX
)

target_compile_features(RTRTFramework
  PUBLIC
    cxx_std_20
)

target_link_libraries(RTRTFramework
  PUBLIC
    RTRTCore
    imgui
    imguizmo
    glfw
    nlohmann_json
  PRIVATE
    enet
    miniupnpc
)

if(NOT RTRT_SHIPPING)
  target_include_directories(RTRTFramework
    PRIVATE
      ${CMAKE_SOURCE_DIR}/Dependencies/nativefiledialog/src/include
  )
  target_link_libraries(RTRTFramework
    PRIVATE
      nativefiledialog
  )
endif()

if(RTRT_BACKEND_VULKAN AND Vulkan_FOUND)
  target_link_libraries(RTRTFramework
    PRIVATE
      volk
      Vulkan::Headers
  )
elseif(RTRT_BACKEND_METAL)
  target_link_libraries(RTRTFramework
    PRIVATE
      ${METAL_LIBRARY}
      ${QUARTZCORE_LIBRARY}
      ${COCOA_LIBRARY}
  )
endif()
