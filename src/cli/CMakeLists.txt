if(APPLE)
  set(INSTALLER_IMPL_FILE Installer_mac.mm)
  set(INSTALLER_IMPL_LIBS "-framework Security")
elseif(UNIX)
  set(INSTALLER_IMPL_FILE Installer_linux.cpp)
endif()

add_library(cli Installer.cpp ${INSTALLER_IMPL_FILE})

target_link_libraries(cli Qt6::Core ${INSTALLER_IMPL_LIBS})

add_executable(git-manager-commit-job CommitJob.cpp)
target_link_libraries(git-manager-commit-job git Qt6::Core)
target_compile_definitions(git-manager-commit-job PRIVATE GITTYUP_VERSION="${GITTYUP_VERSION}")
if(APPLE)
  set_target_properties(git-manager-commit-job PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY $<TARGET_FILE_DIR:gittyup>
    INSTALL_RPATH "@loader_path/../Frameworks")
else()
  set_target_properties(git-manager-commit-job PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR} INSTALL_RPATH "$ORIGIN")
  install(TARGETS git-manager-commit-job RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT ${GITTYUP_NAME})
endif()
