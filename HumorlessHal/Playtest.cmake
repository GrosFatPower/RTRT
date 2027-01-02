# Compile the map restrictions only into the standalone feedback build.
add_executable(HalPlaytest EXCLUDE_FROM_ALL ${HAL_MAIN_SOURCE} ${HAL_SOURCES})
target_link_libraries(HalPlaytest PRIVATE HalDependencies)
target_compile_definitions(HalPlaytest PRIVATE HAL_COLONNADE_PLAYTEST HAL_PROJECT_DIR=".")
set_target_properties(HalPlaytest PROPERTIES
  OUTPUT_NAME HumorlessHal
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/HalPlaytest/$<CONFIG>"
)

# Keep the MSVC runtime beside the executable so no installer is needed.
set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
include(InstallRequiredSystemLibraries)
set(halComponent COMPONENT HalPlaytest EXCLUDE_FROM_ALL)
install(TARGETS HalPlaytest RUNTIME DESTINATION . ${halComponent})
install(FILES ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} ${SLANG_RUNTIME_FILES}
  ${OIDN_RUNTIME_FILES} ${DLSS_RUNTIME_FILES}
  "${CMAKE_BINARY_DIR}/THIRD_PARTY_LICENSES.txt" DESTINATION . ${halComponent})
install(FILES README_PLAYTEST.txt DESTINATION . RENAME README.txt ${halComponent})
install(DIRECTORY "${CMAKE_SOURCE_DIR}/Shaders/Slang" DESTINATION Shaders ${halComponent})
install(DIRECTORY Config DESTINATION . ${halComponent})
install(DIRECTORY Assets/ DESTINATION Assets ${halComponent}
  PATTERN "Greybox" EXCLUDE PATTERN "Environments" EXCLUDE)
install(DIRECTORY Assets/Environments/ DESTINATION Assets/Environments ${halComponent}
  FILES_MATCHING PATTERN "Colonnade_Floor.glb" PATTERN "Colonnade_Walls.glb"
  PATTERN "Colonnade_Gates.glb" PATTERN "Temple_PharaohStatues.glb" PATTERN "Desert_Cliff.glb"
  PATTERN "Materials" EXCLUDE)
install(DIRECTORY Assets/Environments/Materials/PBR_DesertSand
  Assets/Environments/Materials/PBR_WeatheredSandstone_Slabs
  Assets/Environments/Materials/PBR_TarnishedBronze
  DESTINATION Assets/Environments/Materials ${halComponent})
