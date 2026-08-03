#[=======================================================================[
Packaging.cmake

CPack configuration for producing distributable installers/archives.
Included from the top-level CMakeLists.txt.

  Windows -> NSIS installer (.exe) + a plain .zip
  Linux   -> .deb package + a plain .tar.gz

Build a package with:
  cmake --build <builddir> --target package
#]=======================================================================]

set(CPACK_PACKAGE_NAME "${PROJECT_NAME}")
set(CPACK_PACKAGE_VENDOR "SynapSYS")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "SynapSYS chat client")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "${PROJECT_NAME}")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE" )
if(NOT EXISTS ${CPACK_RESOURCE_FILE_LICENSE})
    unset(CPACK_RESOURCE_FILE_LICENSE)
endif()

if(WIN32)
    set(CPACK_GENERATOR "NSIS;ZIP")
    set(CPACK_NSIS_MODIFY_PATH OFF)
    set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
    set(CPACK_NSIS_PACKAGE_NAME "${PROJECT_NAME}")
    set(CPACK_NSIS_DISPLAY_NAME "${PROJECT_NAME}")
    set(CPACK_NSIS_EXECUTABLES_DIRECTORY ".")
    set(CPACK_NSIS_CREATE_ICONS_EXTRA
            "CreateShortCut '$SMPROGRAMS\\\\$STARTMENU_FOLDER\\\\${PROJECT_NAME}.lnk' '$INSTDIR\\\\${PROJECT_NAME}.exe'"
    )
    set(CPACK_NSIS_MUI_ICON "${CMAKE_SOURCE_DIR}/assets/icon.png")
elseif(APPLE)
    set(CPACK_GENERATOR "DragNDrop")
else()
    set(CPACK_GENERATOR "DEB;TGZ")
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "SynapSYS")
    set(CPACK_DEBIAN_PACKAGE_SECTION "net")
    # Auto-detect runtime deps (Qt6, libsodium, ...) from the linked binary
    # instead of hardcoding versions that will drift.
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)

    configure_file(
            "${CMAKE_SOURCE_DIR}/cmake/CPackProjectConfig.cmake.in"
            "${CMAKE_BINARY_DIR}/CPackProjectConfig.cmake"
            @ONLY
    )
    set(CPACK_PROJECT_CONFIG_FILE "${CMAKE_BINARY_DIR}/CPackProjectConfig.cmake")
endif()

include(CPack)
