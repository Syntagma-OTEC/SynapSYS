#[=======================================================================[
FindSodium.cmake

Locates libsodium and exposes it as the imported target `Sodium::sodium`.

Resolution order:
  1. pkg-config (native Linux, and MSYS2's MinGW environments, which set up
     pkg-config correctly out of the box)
  2. Manual search using SODIUM_ROOT_DIR (cache var or env var) - for
     hand-built toolchains where pkg-config isn't available.

Result variables:
  Sodium_FOUND
  Sodium_INCLUDE_DIRS
  Sodium_LIBRARIES

Imported target:
  Sodium::sodium
#]=======================================================================]

# --- 1. pkg-config --------------------------------------------------------
find_package(PkgConfig QUIET)
if(PKG_CONFIG_FOUND)
    pkg_check_modules(PC_SODIUM QUIET libsodium)
endif()

# --- 2. Manual search -------------------------------------------------
set(_sodium_hints
        ${SODIUM_ROOT_DIR}
        $ENV{SODIUM_ROOT_DIR}
        ${PC_SODIUM_PREFIX}
)

find_path(Sodium_INCLUDE_DIR
        NAMES sodium.h
        HINTS ${_sodium_hints}
        PATH_SUFFIXES include
)

find_library(Sodium_LIBRARY
        NAMES sodium libsodium sodium.dll libsodium.dll.a
        HINTS ${_sodium_hints}
        # The last two: libsodium's own MSVC release (libsodium-*-msvc.zip), unpacked into SODIUM_ROOT_DIR.
        PATH_SUFFIXES lib bin x64/Release/v143/dynamic x64/Release/v142/dynamic
)

# On Windows, Sodium_LIBRARY above resolves to the *import* library
# (libsodium.dll.a) - the actual runtime DLL lives alongside it (typically
# in a sibling bin/ dir) under a version-suffixed name like
# libsodium-26.dll, and the version number isn't predictable, so this globs
# for it rather than guessing exact names. Nothing else (windeployqt
# included) knows to bundle this DLL, since it isn't a Qt library, so it's
# tracked separately here for CMakeLists to copy explicitly.
if(WIN32)
    set(_sodium_dll_search_dirs ${_sodium_hints} ${PC_SODIUM_LIBRARY_DIRS})
    if(Sodium_LIBRARY)
        get_filename_component(_sodium_lib_dir "${Sodium_LIBRARY}" DIRECTORY)
        get_filename_component(_sodium_prefix_dir "${_sodium_lib_dir}" DIRECTORY)
        list(APPEND _sodium_dll_search_dirs "${_sodium_lib_dir}" "${_sodium_prefix_dir}/bin")
    endif()

    set(Sodium_RUNTIME_LIBRARY "Sodium_RUNTIME_LIBRARY-NOTFOUND")
    foreach(_dir ${_sodium_dll_search_dirs})
        if(NOT Sodium_RUNTIME_LIBRARY AND EXISTS "${_dir}")
            file(GLOB _sodium_dll_candidates "${_dir}/libsodium*.dll")
            list(LENGTH _sodium_dll_candidates _n)
            if(_n GREATER 0)
                list(GET _sodium_dll_candidates 0 Sodium_RUNTIME_LIBRARY)
            endif()
        endif()
    endforeach()
    mark_as_advanced(Sodium_RUNTIME_LIBRARY)
endif()

# The version its header states, for find_package(Sodium <version>).
if(Sodium_INCLUDE_DIR AND EXISTS "${Sodium_INCLUDE_DIR}/sodium/version.h")
    file(STRINGS "${Sodium_INCLUDE_DIR}/sodium/version.h" _sodium_version REGEX "define SODIUM_VERSION_STRING ")
    string(REGEX REPLACE ".*\"([0-9.]+)\".*" "\\1" Sodium_VERSION "${_sodium_version}")
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(Sodium
        REQUIRED_VARS Sodium_LIBRARY Sodium_INCLUDE_DIR
        VERSION_VAR Sodium_VERSION
)

if(Sodium_FOUND AND NOT TARGET Sodium::sodium)
    add_library(Sodium::sodium UNKNOWN IMPORTED)
    set_target_properties(Sodium::sodium PROPERTIES
            IMPORTED_LOCATION "${Sodium_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${Sodium_INCLUDE_DIR}"
    )
endif()

mark_as_advanced(Sodium_INCLUDE_DIR Sodium_LIBRARY)