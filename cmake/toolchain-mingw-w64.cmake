#[=======================================================================[
toolchain-mingw-w64.cmake

Cross-compilation toolchain for building the Windows (x86_64) target from
a Linux host using a MinGW-w64 compiler.

Required variables (set via -D on the command line, or via CMakePresets.json):
  MINGW_TOOLCHAIN_PREFIX  Path to the bin/ dir of the mingw compiler that
                           matches your target Qt kit, e.g.
                           $HOME/Qt/Tools/mingw1120_64/bin
                           (Do NOT mix this with your distro's mingw-w64
                           package -- it must be the exact compiler Qt was
                           built with, or you will get ABI/link errors.)
  QT_HOST_PATH             Path to a *native Linux* Qt6 install of the same
                            version as your target Qt (e.g. installed via
                            `aqt install-qt linux desktop 6.7.2 gcc_64`).
                            Qt6 needs this to run moc/uic/rcc on the host
                            while linking against the Windows target libs.

Usage:
  cmake -B build-win -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mingw-w64.cmake \
    -DMINGW_TOOLCHAIN_PREFIX=$HOME/Qt/Tools/mingw1120_64/bin \
    -DQT_HOST_PATH=$HOME/Qt/6.7.2/gcc_64 \
    -DCMAKE_PREFIX_PATH=$HOME/Qt/6.7.2/mingw_64 \
    -DSODIUM_ROOT_DIR=$HOME/sodium-win
#]=======================================================================]

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

if(NOT MINGW_TOOLCHAIN_PREFIX)
    if(DEFINED ENV{MINGW_TOOLCHAIN_PREFIX})
        set(MINGW_TOOLCHAIN_PREFIX "$ENV{MINGW_TOOLCHAIN_PREFIX}")
    else()
        message(FATAL_ERROR
                "MINGW_TOOLCHAIN_PREFIX is not set. Point it at the bin/ dir "
                "of the mingw compiler matching your Qt kit, e.g. "
                "$HOME/Qt/Tools/mingw1120_64/bin")
    endif()
endif()

set(TOOLCHAIN_TRIPLE x86_64-w64-mingw32)

set(CMAKE_C_COMPILER   "${MINGW_TOOLCHAIN_PREFIX}/${TOOLCHAIN_TRIPLE}-gcc")
set(CMAKE_CXX_COMPILER "${MINGW_TOOLCHAIN_PREFIX}/${TOOLCHAIN_TRIPLE}-g++")
set(CMAKE_RC_COMPILER  "${MINGW_TOOLCHAIN_PREFIX}/${TOOLCHAIN_TRIPLE}-windres")
set(CMAKE_AR           "${MINGW_TOOLCHAIN_PREFIX}/${TOOLCHAIN_TRIPLE}-ar" CACHE FILEPATH "")

# Where to look for target libraries/headers (Qt, sodium) - never pull
# host (Linux) libs in by mistake.
set(CMAKE_FIND_ROOT_PATH
        ${CMAKE_PREFIX_PATH}
        ${SODIUM_ROOT_DIR}
        $ENV{SODIUM_ROOT_DIR}
)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Qt6 needs a native host Qt install to run moc/uic/rcc during a cross build.
if(NOT QT_HOST_PATH)
    if(DEFINED ENV{QT_HOST_PATH})
        set(QT_HOST_PATH "$ENV{QT_HOST_PATH}")
    else()
        message(WARNING
                "QT_HOST_PATH is not set. Qt6's build tools (moc/uic/rcc) need "
                "a native Linux Qt6 install to run during the cross build. "
                "Set -DQT_HOST_PATH=/path/to/native/qt6 (e.g. installed via "
                "'aqt install-qt linux desktop <version> gcc_64').")
    endif()
endif()

# Static linking of the mingw runtime avoids having to ship
# libgcc/libstdc++/libwinpthread DLLs alongside the app.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static-libgcc -static-libstdc++")

set(CMAKE_RC_COMPILER_INIT "${TOOLCHAIN_TRIPLE}-windres")
