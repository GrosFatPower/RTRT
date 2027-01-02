file(GLOB_RECURSE HAL_SOURCES CONFIGURE_DEPENDS ./Source/*.cpp)
file(GLOB_RECURSE HAL_HEADERS CONFIGURE_DEPENDS ./Source/*.h)

set(HAL_MAIN_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/Source/App/main.cpp)
list(FILTER HAL_SOURCES EXCLUDE REGEX "main\\.cpp$")

source_group("src" FILES ${HAL_SOURCES})
source_group("header" FILES ${HAL_HEADERS})

add_library(HumorlessHalCore STATIC
  ${HAL_SOURCES}
  ${HAL_HEADERS}
)

add_library(HalDependencies INTERFACE)
target_include_directories(HalDependencies
  INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

if(NOT RTRT_SHIPPING)
  target_include_directories(HalDependencies
    INTERFACE
      ${CMAKE_SOURCE_DIR}/Dependencies/imguizmo
  )
endif()

target_compile_definitions(HalDependencies
  INTERFACE
    NOMINMAX
)

target_compile_features(HalDependencies
  INTERFACE
    cxx_std_20
)

target_link_libraries(HalDependencies
  INTERFACE
    RTRTFramework
    RTRTCore
    nlohmann_json::nlohmann_json
    imgui
    glfw
)

if(NOT RTRT_SHIPPING)
  target_link_libraries(HalDependencies
    INTERFACE
      imguizmo
  )
endif()

target_link_libraries(HumorlessHalCore PUBLIC HalDependencies)
target_compile_definitions(HumorlessHalCore PUBLIC HAL_PROJECT_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

if(WIN32 AND MSVC AND NOT RTRT_SHIPPING AND RTRT_HAS_SLANG)
  include(Playtest.cmake)
endif()

# Standalone Executable
add_executable(HumorlessHal
  ${HAL_MAIN_SOURCE}
)

target_include_directories(HumorlessHal
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_compile_definitions(HumorlessHal
  PRIVATE
    NOMINMAX
)

target_compile_features(HumorlessHal
  PRIVATE
    cxx_std_20
)

target_link_libraries(HumorlessHal
  PRIVATE
    HumorlessHalCore
)

set_target_properties(HumorlessHal PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
  RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/Debug
  RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/Release
)

if(WIN32)
  set_target_properties(HumorlessHal PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "$(Project)$(Configuration)"
  )
endif()

if(APPLE)
  set_target_properties(HumorlessHal PROPERTIES
    BUILD_WITH_INSTALL_RPATH TRUE
    INSTALL_RPATH "@executable_path"
  )
endif()

if(RTRT_HAS_OIDN AND OIDN_RUNTIME_FILES)
  add_custom_command(TARGET HumorlessHal POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      ${OIDN_RUNTIME_FILES}
      $<TARGET_FILE_DIR:HumorlessHal>
    COMMENT "Copying Intel OIDN runtime libraries to $<TARGET_FILE_DIR:HumorlessHal>"
  )
endif()

if(RTRT_HAS_DLSS AND DLSS_RUNTIME_FILES)
  add_custom_command(TARGET HumorlessHal POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      ${DLSS_RUNTIME_FILES}
      $<TARGET_FILE_DIR:HumorlessHal>
    COMMENT "Copying NVIDIA Streamline/DLSS runtime libraries to $<TARGET_FILE_DIR:HumorlessHal>"
  )
endif()

if(NOT RTRT_SHIPPING AND RTRT_HAS_SLANG AND SLANG_RUNTIME_FILES)
  add_custom_command(TARGET HumorlessHal POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      ${SLANG_RUNTIME_FILES}
      $<TARGET_FILE_DIR:HumorlessHal>
    COMMENT "Copying Slang runtime libraries to $<TARGET_FILE_DIR:HumorlessHal>"
  )
endif()

# Headless Unit Tests
if(BUILD_TESTING)
  add_executable(HalUnitTests
    Tests/HalUnitMain.cpp
  )

  target_include_directories(HalUnitTests
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/Source
  )

  target_compile_definitions(HalUnitTests
    PRIVATE
      NOMINMAX
  )

  target_compile_features(HalUnitTests
    PRIVATE
      cxx_std_20
  )

  target_link_libraries(HalUnitTests
    PRIVATE
      HumorlessHalCore
  )

  set_target_properties(HalUnitTests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
    RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/Debug
    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/Release
  )

  add_test(NAME UnitHumorlessHal COMMAND HalUnitTests)
  set_tests_properties(UnitHumorlessHal PROPERTIES
    LABELS "hal;unit"
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
  )
endif()
