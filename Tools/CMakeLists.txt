add_executable(RTRTPakBuilder
  RTRTPakBuilderMain.cpp
)
target_link_libraries(RTRTPakBuilder
  PRIVATE
    RTRTCore
)
set_target_properties(RTRTPakBuilder PROPERTIES
  FOLDER "Tools"
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
  RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/Debug
  RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/Release
)

add_executable(RTRTShaderPacker
  RTRTShaderPackerMain.cpp
)
target_link_libraries(RTRTShaderPacker
  PRIVATE
    RTRTCore
)
if(RTRT_HAS_SLANG AND SLANG_RUNTIME_FILES)
  add_custom_command(TARGET RTRTShaderPacker POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      ${SLANG_RUNTIME_FILES}
      $<TARGET_FILE_DIR:RTRTShaderPacker>
  )
endif()
set_target_properties(RTRTShaderPacker PROPERTIES
  FOLDER "Tools"
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
  RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/Debug
  RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/Release
)
