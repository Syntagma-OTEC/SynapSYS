#[=======================================================================[
Packaging.cmake

CPack configuration for producing distributable installers/archives.
Included from the top-level CMakeLists.txt.

  Windows -> NSIS installer (.exe) + a plain .zip
  Linux   -> a .tar.gz with install.sh / uninstall.sh, everywhere; and a
             .deb when built on Debian or Ubuntu

Build a package with:
  cpack --preset linux-release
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

# Packages carry stripped binaries; the build tree keeps its symbols.
set(CPACK_STRIP_FILES TRUE)

if(WIN32)
    set(CPACK_PACKAGE_NAME "SynapSYS")
    set(CPACK_PACKAGE_INSTALL_DIRECTORY "SynapSYS")
    set(CPACK_GENERATOR "NSIS;ZIP")
    set(CPACK_NSIS_MODIFY_PATH OFF)
    set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
    set(CPACK_NSIS_PACKAGE_NAME "SynapSYS")
    set(CPACK_NSIS_DISPLAY_NAME "SynapSYS")
    set(CPACK_NSIS_EXECUTABLES_DIRECTORY ".")
    set(CPACK_NSIS_CREATE_ICONS_EXTRA
            "CreateShortCut '$SMPROGRAMS\\\\$STARTMENU_FOLDER\\\\SynapSYS.lnk' '$INSTDIR\\\\SynapSYS.exe'"
    )

    # synapsys:// contact links open in the app (17b); the key goes with the app on uninstall.
    set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS "
        WriteRegStr SHCTX 'Software\\\\Classes\\\\synapsys' '' 'URL:SynapSYS contact link'
        WriteRegStr SHCTX 'Software\\\\Classes\\\\synapsys' 'URL Protocol' ''
        WriteRegStr SHCTX 'Software\\\\Classes\\\\synapsys\\\\DefaultIcon' '' '$INSTDIR\\\\SynapSYS.exe,0'
        WriteRegStr SHCTX 'Software\\\\Classes\\\\synapsys\\\\shell\\\\open\\\\command' '' '\\\"$INSTDIR\\\\SynapSYS.exe\\\" \\\"%1\\\"'
    ")
    set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS "
        DeleteRegKey SHCTX 'Software\\\\Classes\\\\synapsys'
    ")

    set(_synapsys_win_icon "${CMAKE_SOURCE_DIR}/packaging/windows/synapsys.ico")
    if (EXISTS "${_synapsys_win_icon}")
        set(CPACK_NSIS_MUI_ICON    "${_synapsys_win_icon}")
        set(CPACK_NSIS_MUI_UNIICON "${_synapsys_win_icon}")
    else()
        message(STATUS "No ${_synapsys_win_icon}: installer will use the default NSIS icon.")
    endif()
else()
    # The archive is named for what it runs on: a build against glibc does
    # not start on musl (Alpine), nor an x86_64 build on ARM.
    execute_process(COMMAND ${CMAKE_CXX_COMPILER} -dumpmachine
                    OUTPUT_VARIABLE _synapsys_triple OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    set(_synapsys_target "linux")
    if(_synapsys_triple MATCHES "musl")
        string(APPEND _synapsys_target "-musl")
    endif()
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _synapsys_cpu)
    set(CPACK_PACKAGE_FILE_NAME "${CPACK_PACKAGE_NAME}-${PROJECT_VERSION}-${_synapsys_target}-${_synapsys_cpu}")

    # A .deb's dependencies are read off the binary by dpkg-shlibdeps, from
    # Debian's own package database. Without one there is nothing to say what
    # the package needs, and a binary built against another distribution's
    # Qt would not start on Debian anyway. So: the .deb on Debian and Ubuntu,
    # and the archive everywhere.
    find_program(SYNAPSYS_DPKG_SHLIBDEPS dpkg-shlibdeps)
    if(SYNAPSYS_DPKG_SHLIBDEPS)
        set(CPACK_GENERATOR "DEB;TGZ")
        # Debian package names are lower case, digits, '+', '-' and '.';
        # "synapsys_client" would be refused by dpkg.
        set(CPACK_DEBIAN_PACKAGE_NAME "synapsys-client")
        set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
        set(CPACK_DEBIAN_PACKAGE_MAINTAINER "SynapSYS")
        set(CPACK_DEBIAN_PACKAGE_SECTION "net")
        set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
        # LiveKit's libraries are the app's own (lib/<project>, see LiveKitSdk.cmake):
        # dpkg-shlibdeps reads what they need without asking for a package of them.
        set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS_PRIVATE_DIRS "/usr/lib/${PROJECT_NAME}")
        # Plugins Qt loads at runtime, which dpkg-shlibdeps cannot see in the
        # binary: the X11 and Wayland platforms, and the WebP format images in
        # messages are sent in.
        set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "qt6-qpa-plugins, qt6-wayland, qt6-image-formats-plugins")
    else()
        set(CPACK_GENERATOR "TGZ")
        message(STATUS "dpkg-shlibdeps not found: packaging the .tar.gz only; build the .deb on Debian or Ubuntu")
    endif()

    configure_file(
            "${CMAKE_SOURCE_DIR}/cmake/CPackProjectConfig.cmake.in"
            "${CMAKE_BINARY_DIR}/CPackProjectConfig.cmake"
            @ONLY
    )
    set(CPACK_PROJECT_CONFIG_FILE "${CMAKE_BINARY_DIR}/CPackProjectConfig.cmake")
endif()

# A source package is what the repository holds, never what a working copy
# picked up beside it: an operator's .env, a build tree, a log, the invite
# codes and the console's secrets would otherwise go out with the sources.
# Escaped twice: cpack reads them back from a generated file.
set(CPACK_SOURCE_IGNORE_FILES
    "/\\\\.git/"
    "/\\\\.idea/"
    "/build/"
    "/cmake-build-[^/]*/"
    "/\\\\.env(\\\\..*)?$"
    "\\\\.log(\\\\.[0-9]+)?$"
    "/invite_codes\\\\.json$"
    "/console-secrets\\\\.txt$"
    "/synapsys_credentials\\\\.txt$"
)

# Every library in a package has a notice, or cpack stops (BundleNotices.cmake).
set(CPACK_SYNAPSYS_BUNDLED_TABLE "${CMAKE_SOURCE_DIR}/packaging/bundled.txt")
set(CPACK_PRE_BUILD_SCRIPTS "${CMAKE_SOURCE_DIR}/cmake/BundleNotices.cmake")

include(CPack)
