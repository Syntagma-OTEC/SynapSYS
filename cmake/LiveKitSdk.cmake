# Locates the prebuilt LiveKit C++ SDK, downloading the official release
# archive when LIVEKIT_SDK_DIR is not given, and builds the SDK's FFI library
# from source with constant-bitrate voice (see below). Nothing here builds WebRTC.
#
# Provides:
#   LiveKit::livekit            imported target
#   livekit_deploy_runtime(tgt...) copies the SDK's shared libraries next to tgt
#   livekit_install_runtime()   installs them alongside the app
#   livekit_install_notices(tgt dest) shows the FFI's crate list under About and installs its crate notices in dest

set(LIVEKIT_SDK_VERSION "1.12.2" CACHE STRING "LiveKit C++ SDK release to download")
set(LIVEKIT_SDK_DIR "" CACHE PATH "Unpacked LiveKit C++ SDK release (empty = download)")
# Release flavour to download, e.g. "ubuntu-22.04-x64" for an AppImage that
# must run on older glibc. Empty = pick from the host.
set(LIVEKIT_SDK_PLATFORM "" CACHE STRING "LiveKit SDK release flavour (empty = host)")
# What is downloaded runs inside the client: an archive without a known SHA-256 is refused unless this is on.
option(LIVEKIT_ALLOW_UNVERIFIED "Accept LiveKit downloads that have no known SHA-256 (builds that are not for release)" OFF)

if(NOT LIVEKIT_SDK_DIR)
    set(_lk_hash "")
    if(WIN32)
        set(_lk_platform "windows-x64")
        set(_lk_ext "zip")
        if(LIVEKIT_SDK_VERSION STREQUAL "1.12.2")
            set(_lk_hash "196f1e86b306c427baed71eeea8c1ea1f8f40a10f087e646447719e3c647bdbb")
        endif()
    elseif(APPLE)
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
            set(_lk_platform "macos-arm64")
            if(LIVEKIT_SDK_VERSION STREQUAL "1.12.2")
                set(_lk_hash "e3ae4a320dae037bf62eafa01148ef30a26c781e9c0cf1920cbbbbc9ce8545b5")
            endif()
        else()
            set(_lk_platform "macos-x64")
            if(LIVEKIT_SDK_VERSION STREQUAL "1.12.2")
                set(_lk_hash "0b8ff2d2f1af59136f8076fb6707c094cacc8fbc0a78bcbefd56959f35499955")
            endif()
        endif()
        set(_lk_ext "tar.gz")
    else()
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
            set(_lk_platform "linux-arm64")
            if(LIVEKIT_SDK_VERSION STREQUAL "1.12.2")
                set(_lk_hash "16b4492d13964e6b54788af9879c9c56b3b2ea60319766d1eee18f732599b140")
            endif()
        else()
            set(_lk_platform "linux-x64")
            if(LIVEKIT_SDK_VERSION STREQUAL "1.12.2")
                set(_lk_hash "a8fee121eba4acba1032ed2ff41d18adbba4e9c707962f48712eaa82f0cc0785")
            endif()
        endif()
        set(_lk_ext "tar.gz")
    endif()

    if(LIVEKIT_SDK_PLATFORM)
        set(_lk_platform "${LIVEKIT_SDK_PLATFORM}")
        set(_lk_hash "")
        if(_lk_platform MATCHES "^windows")
            set(_lk_ext "zip")
        else()
            set(_lk_ext "tar.gz")
        endif()
        if(LIVEKIT_SDK_VERSION STREQUAL "1.12.2" AND _lk_platform STREQUAL "ubuntu-22.04-x64")
            set(_lk_hash "a262e98006f95bd24f75c44068eeeaeb91d4830c75f6c20fee032c8fefd1b034")
        endif()
    endif()

    set(_lk_url "https://github.com/livekit/client-sdk-cpp/releases/download/v${LIVEKIT_SDK_VERSION}/livekit-sdk-${_lk_platform}-${LIVEKIT_SDK_VERSION}.${_lk_ext}")
    message(STATUS "LiveKit SDK: ${_lk_url}")
    if(NOT _lk_hash)
        if(NOT LIVEKIT_ALLOW_UNVERIFIED)
            message(FATAL_ERROR "No known SHA-256 for ${_lk_url}. Add it to cmake/LiveKitSdk.cmake after checking the "
                                "archive, or pass -DLIVEKIT_ALLOW_UNVERIFIED=ON for a build that is not for release.")
        endif()
        message(WARNING "LiveKit SDK: ${_lk_url} is not checked against a hash (LIVEKIT_ALLOW_UNVERIFIED)")
    endif()

    include(FetchContent)
    if(_lk_hash)
        FetchContent_Declare(livekit_sdk URL "${_lk_url}" URL_HASH "SHA256=${_lk_hash}"
                             DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    else()
        FetchContent_Declare(livekit_sdk URL "${_lk_url}" DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    endif()
    FetchContent_MakeAvailable(livekit_sdk)
    set(LIVEKIT_SDK_DIR "${livekit_sdk_SOURCE_DIR}" CACHE PATH "" FORCE)
endif()

find_package(LiveKit 1.12 CONFIG REQUIRED
    PATHS "${LIVEKIT_SDK_DIR}/lib/cmake/LiveKit"
    NO_DEFAULT_PATH)

# The SDK ships Release binaries only. On MSVC a Debug app would mix debug and
# release STL layouts across the SDK boundary, so every config uses Release.
set_target_properties(LiveKit::livekit PROPERTIES
    MAP_IMPORTED_CONFIG_DEBUG Release
    MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release
    MAP_IMPORTED_CONFIG_MINSIZEREL Release)

if(WIN32)
    file(GLOB LIVEKIT_RUNTIME_LIBS "${LIVEKIT_SDK_DIR}/bin/*.dll")
else()
    file(GLOB LIVEKIT_RUNTIME_LIBS "${LIVEKIT_SDK_DIR}/lib/*.so*" "${LIVEKIT_SDK_DIR}/lib/*.dylib")
endif()

# Constant bitrate. The release's FFI library lets Opus follow speech (small
# packets in pauses, large ones while someone talks), which shows anyone on the
# way who speaks when. Ours is built from the same source, the client-sdk-rust
# commit the release was built from, with one change (livekit-ffi-cbr.patch):
# it asks for cbr=1, so every voice packet has the same size. It takes the
# release library's place wherever that one would be copied. The engine checks
# at run time that cbr=1 was agreed and sends silence until it was.
set(LIVEKIT_FFI_LIB "" CACHE FILEPATH "LiveKit FFI library built with livekit-ffi-cbr.patch (empty = build it here with cargo)")
set(LIVEKIT_FFI_NOTICES "" CACHE PATH "Crate notices of LIVEKIT_FFI_LIB, made by cmake/CrateNotices.cmake from its source")
option(LIVEKIT_FFI_VAAPI "The FFI library given in LIVEKIT_FFI_LIB was built with VA-API (libva's headers found)" OFF)
option(LIVEKIT_FFI_NVENC "The FFI library given in LIVEKIT_FFI_LIB was built with NVENC (CUDA_HOME set)" OFF)
set(_lk_ffi_name "${CMAKE_SHARED_LIBRARY_PREFIX}livekit_ffi${CMAKE_SHARED_LIBRARY_SUFFIX}")
set(LIVEKIT_FFI_TARGET "")

if(LIVEKIT_FFI_LIB)
    set(_lk_ffi "${LIVEKIT_FFI_LIB}")
else()
    if(NOT LIVEKIT_SDK_VERSION STREQUAL "1.12.2")
        message(FATAL_ERROR "No client-sdk-rust commit is known for LiveKit SDK ${LIVEKIT_SDK_VERSION}; "
                            "build the FFI library with livekit-ffi-cbr.patch and pass LIVEKIT_FFI_LIB")
    endif()
    set(_lk_rust_commit "a6f93a16fa71fe811d040de175e070e233d9b1fe")
    set(_lk_webrtc_tag "webrtc-89d790b")

    find_program(CARGO_EXECUTABLE cargo HINTS "$ENV{HOME}/.cargo/bin")
    find_package(Git REQUIRED)
    if(NOT CARGO_EXECUTABLE)
        message(FATAL_ERROR "Voice needs Rust's cargo (https://rustup.rs) to build the LiveKit FFI library with "
                            "constant bitrate; or pass LIVEKIT_FFI_LIB, or set SYNAPSYS_VOICE=OFF")
    endif()

    # libwebrtc as the SDK's build would download it, but checked against a
    # known hash; cargo is pointed at it through LK_CUSTOM_WEBRTC.
    if(WIN32)
        set(_lk_webrtc_os "win")
    elseif(APPLE)
        set(_lk_webrtc_os "mac")
    else()
        set(_lk_webrtc_os "linux")
    endif()
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
        set(_lk_webrtc_arch "arm64")
    else()
        set(_lk_webrtc_arch "x64")
    endif()
    set(_lk_webrtc_triple "${_lk_webrtc_os}-${_lk_webrtc_arch}-release")
    set(_lk_webrtc_url "https://github.com/livekit/rust-sdks/releases/download/${_lk_webrtc_tag}/webrtc-${_lk_webrtc_triple}.zip")
    set(_lk_webrtc_hash "")
    if(_lk_webrtc_triple STREQUAL "linux-x64-release")
        set(_lk_webrtc_hash "b167adad5291cea0e4d66a0454d9d52d2ad714e6b0ed70f4410317d3ebde70c5")
    elseif(_lk_webrtc_triple STREQUAL "win-x64-release")
        set(_lk_webrtc_hash "5c2349c960bae4f06f71c102f58552d0d09c912a142811acfcadfb7c883cbf58")
    endif()
    message(STATUS "libwebrtc for the LiveKit FFI: ${_lk_webrtc_url}")
    if(NOT _lk_webrtc_hash)
        if(NOT LIVEKIT_ALLOW_UNVERIFIED)
            message(FATAL_ERROR "No known SHA-256 for ${_lk_webrtc_url}. Add it to cmake/LiveKitSdk.cmake after checking "
                                "the archive, or pass -DLIVEKIT_ALLOW_UNVERIFIED=ON for a build that is not for release.")
        endif()
        message(WARNING "libwebrtc: ${_lk_webrtc_url} is not checked against a hash (LIVEKIT_ALLOW_UNVERIFIED)")
    endif()
    include(FetchContent)
    if(_lk_webrtc_hash)
        FetchContent_Declare(livekit_webrtc URL "${_lk_webrtc_url}" URL_HASH "SHA256=${_lk_webrtc_hash}"
                             DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    else()
        FetchContent_Declare(livekit_webrtc URL "${_lk_webrtc_url}" DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    endif()
    FetchContent_MakeAvailable(livekit_webrtc)

    # The graphics card's H.264 encoders go into the library only if their headers are there as it is built,
    # on Linux only: VA-API with libva's (x86_64), NVENC with CUDA's. Their drivers are loaded at run time,
    # so the library runs without them. The client is told which went in (HardwareEncoder.cpp).
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|i686")
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(_lk_libva QUIET libva)
            if(_lk_libva_FOUND)
                set(LIVEKIT_FFI_VAAPI ON)
                message(STATUS "LiveKit FFI with VA-API")
            endif()
        endif()
    endif()

    set(LIVEKIT_CUDA_HOME "$ENV{CUDA_HOME}" CACHE PATH "CUDA toolkit for NVENC in the LiveKit FFI library (empty = /opt/cuda or /usr/local/cuda)")
    set(_lk_cuda "${LIVEKIT_CUDA_HOME}")
    if(NOT _lk_cuda)
        foreach(_dir /opt/cuda /usr/local/cuda)
            if(EXISTS "${_dir}/include/cuda.h")
                set(_lk_cuda "${_dir}")
                break()
            endif()
        endforeach()
    endif()
    set(_lk_cuda_env "")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND _lk_cuda AND EXISTS "${_lk_cuda}/include/cuda.h")
        set(_lk_cuda_env "CUDA_HOME=${_lk_cuda}")
        set(LIVEKIT_FFI_NVENC ON)
        message(STATUS "LiveKit FFI with NVENC: ${_lk_cuda}")
    endif()

    # The commit pins the sources and its submodules; Cargo.lock (--locked) pins every crate.
    include(ExternalProject)
    set(_lk_ffi_prefix "${CMAKE_BINARY_DIR}/livekit-ffi")
    set(_lk_ffi "${_lk_ffi_prefix}/target/release/${_lk_ffi_name}")
    ExternalProject_Add(livekit_ffi_cbr
        PREFIX "${_lk_ffi_prefix}"
        GIT_REPOSITORY "https://github.com/livekit/client-sdk-rust.git"
        GIT_TAG "${_lk_rust_commit}"
        GIT_SUBMODULES "livekit-protocol/protocol" "yuv-sys/libyuv"
        # Git for Windows would check the sources out with CRLF, and the patch would no longer apply.
        GIT_CONFIG core.autocrlf=false
        UPDATE_DISCONNECTED ON
        PATCH_COMMAND "${GIT_EXECUTABLE}" checkout -q -- .
              COMMAND "${GIT_EXECUTABLE}" apply "${CMAKE_CURRENT_LIST_DIR}/livekit-ffi-cbr.patch"
        CONFIGURE_COMMAND ""
        # Upstream's lints and build-script warnings, capped; a cfg flag joins the SDK's per-target flags, RUSTFLAGS would not.
        BUILD_COMMAND "${CMAKE_COMMAND}" -E env "LK_CUSTOM_WEBRTC=${livekit_webrtc_SOURCE_DIR}"
                      "CARGO_TARGET_DIR=${_lk_ffi_prefix}/target" ${_lk_cuda_env} "CFLAGS=-w" "CXXFLAGS=-w"
                      "${CARGO_EXECUTABLE}" build --release --locked -p livekit-ffi
                      --config "target.'cfg(all())'.rustflags=['--cap-lints=allow']"
        BUILD_IN_SOURCE ON
        INSTALL_COMMAND ""
        BUILD_BYPRODUCTS "${_lk_ffi}"
        USES_TERMINAL_BUILD ON)
    set(LIVEKIT_FFI_TARGET livekit_ffi_cbr)

    # Every crate linked into it, with its licence texts.
    set(LIVEKIT_FFI_NOTICES "${_lk_ffi_prefix}/notices")
    ExternalProject_Add_Step(livekit_ffi_cbr notices
        COMMAND "${CMAKE_COMMAND}" "-DSOURCE=<SOURCE_DIR>" "-DOUT=${LIVEKIT_FFI_NOTICES}" "-DCARGO=${CARGO_EXECUTABLE}"
                "-DLICENSES=${CMAKE_SOURCE_DIR}/LICENSES" -P "${CMAKE_CURRENT_LIST_DIR}/CrateNotices.cmake"
        DEPENDEES build
        DEPENDS "${CMAKE_CURRENT_LIST_DIR}/CrateNotices.cmake"
        BYPRODUCTS "${LIVEKIT_FFI_NOTICES}/CRATES.txt")
endif()

list(FILTER LIVEKIT_RUNTIME_LIBS EXCLUDE REGEX "livekit_ffi")
list(APPEND LIVEKIT_RUNTIME_LIBS "${_lk_ffi}")

# One copy per build folder, which every target built there depends on: a
# POST_BUILD copy per target would have several write the same file at once.
# The targets find the copies through the $ORIGIN entry of their RUNPATH, and
# liblivekit.so finds liblivekit_ffi.so through its own.
function(livekit_deploy_runtime)
    file(RELATIVE_PATH _here "${CMAKE_BINARY_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
    string(MAKE_C_IDENTIFIER "livekit_runtime_${_here}" _copier)
    if(NOT TARGET ${_copier})
        set(_copies "")
        foreach(_lib IN LISTS LIVEKIT_RUNTIME_LIBS)
            get_filename_component(_name "${_lib}" NAME)
            add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${_name}"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_lib}" "${CMAKE_CURRENT_BINARY_DIR}/${_name}"
                DEPENDS "${_lib}" ${LIVEKIT_FFI_TARGET}
                VERBATIM)
            list(APPEND _copies "${CMAKE_CURRENT_BINARY_DIR}/${_name}")
        endforeach()
        add_custom_target(${_copier} DEPENDS ${_copies})
    endif()
    foreach(_target IN LISTS ARGN)
        add_dependencies(${_target} ${_copier})
    endforeach()
endfunction()

# Windows: beside the exe, where the loader looks. Elsewhere: in a directory
# of the app's own (lib/<project>), as a distribution keeps a program's
# private libraries, never among the system's; the app finds them through
# its RUNPATH, liblivekit.so its FFI library through its own ($ORIGIN).
function(livekit_install_runtime)
    if(WIN32)
        install(FILES ${LIVEKIT_RUNTIME_LIBS} DESTINATION .)
    else()
        install(FILES ${LIVEKIT_RUNTIME_LIBS} DESTINATION lib/${PROJECT_NAME})
    endif()
endfunction()

# A package without the crate notices of the FFI library it carries is refused when it is installed.
function(livekit_install_notices target destination)
    if(NOT LIVEKIT_FFI_NOTICES)
        install(CODE "message(FATAL_ERROR \"No crate notices for LIVEKIT_FFI_LIB: make them with cmake/CrateNotices.cmake and pass LIVEKIT_FFI_NOTICES\")")
        return()
    endif()
    set_source_files_properties("${LIVEKIT_FFI_NOTICES}/CRATES.txt" PROPERTIES GENERATED TRUE)
    qt_add_resources(${target} livekit_crates PREFIX "/licenses/livekit-ffi" BASE "${LIVEKIT_FFI_NOTICES}"
                     FILES "${LIVEKIT_FFI_NOTICES}/CRATES.txt")
    install(DIRECTORY "${LIVEKIT_FFI_NOTICES}/" DESTINATION "${destination}")
endfunction()
