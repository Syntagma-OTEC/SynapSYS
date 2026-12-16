#[=======================================================================[
Hardening.cmake

Compiler and linker hardening for GCC and Clang, on glibc and musl alike.
Included from the top-level CMakeLists.txt, before any target exists.

Every flag is tried against the toolchain first and used only if it is
accepted, so an older compiler, another architecture or another linker
builds with what it can do instead of failing on what it cannot.

  every config   -Wformat -Werror=format-security, PIE, and on ELF
                 targets an 8 MiB default thread stack and shared
                 libraries' data reached through the GOT (see below)
  optimized      stack protector, stack clash protection, control-flow
                 protection (CET on x86, BTI/PAC on AArch64),
                 _FORTIFY_SOURCE=3, libstdc++ / libc++ assertions,
                 full RELRO, non-executable stack; on Windows ASLR + DEP
  MSVC           Control Flow Guard and CET shadow stack in optimized
                 builds (/GS, ASLR and DEP are on by default)
#]=======================================================================]

# MSVC: buffer checks (/GS), ASLR with high entropy and DEP are its defaults; Control Flow Guard and
# CET shadow stacks are added, in optimized builds as with the others.
if(MSVC)
    set(_synapsys_optimized "$<CONFIG:Release,RelWithDebInfo,MinSizeRel>")
    add_compile_options("$<${_synapsys_optimized}:/guard:cf>")
    add_link_options("$<${_synapsys_optimized}:/guard:cf>" "$<${_synapsys_optimized}:/CETCOMPAT>")
    return()
endif()

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    return()
endif()

include(CheckCXXCompilerFlag)
include(CheckLinkerFlag)
include(CheckPIESupported)

set(_synapsys_optimized "$<CONFIG:Release,RelWithDebInfo,MinSizeRel>")

# Adds each compile flag the compiler takes, for optimized builds only.
function(_synapsys_optimized_compile_flags)
    foreach(flag IN LISTS ARGN)
        string(MAKE_C_IDENTIFIER "SYNAPSYS_CXX_HAS${flag}" var)
        check_cxx_compiler_flag("${flag}" ${var})
        if(${var})
            add_compile_options("$<${_synapsys_optimized}:${flag}>")
        endif()
    endforeach()
endfunction()

# Adds a link flag if the linker takes it; OPTIMIZED limits it to optimized builds.
function(_synapsys_link_flag flag)
    string(MAKE_C_IDENTIFIER "SYNAPSYS_LD_HAS${flag}" var)
    check_linker_flag(CXX "${flag}" ${var})
    if(NOT ${var})
        return()
    endif()
    if("OPTIMIZED" IN_LIST ARGN)
        add_link_options("$<${_synapsys_optimized}:${flag}>")
    else()
        add_link_options("${flag}")
    endif()
endfunction()

add_compile_options(-Wformat -Werror=format-security)

# Position-independent everywhere, so ASLR applies to the executable itself
# and not only to the libraries it loads. CheckPIESupported is what makes
# CMake pass -pie when linking executables; setting the property alone only
# changes how objects are compiled.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
check_pie_supported(OUTPUT_VARIABLE _synapsys_pie_output LANGUAGES CXX)
if(NOT CMAKE_CXX_LINK_PIE_SUPPORTED)
    message(STATUS "This linker cannot make PIE executables; building without")
endif()

# Data in the shared libraries (Qt's staticMetaObjects above all) reached
# through the GOT, never copied into the executable. A Qt built with
# no_direct_extern_access (Arch's, and any built so) marks its libraries
# GNU_PROPERTY_1_NEEDED_INDIRECT_EXTERN_ACCESS, and glibc then refuses an
# executable with copy relocations against them: a release built against
# Debian's Qt, which is not built so, would not start there. Qt passes these
# flags to whatever builds against such a Qt, never against one without, so
# they are set here for every config. Works against either kind of Qt.
if(NOT WIN32 AND NOT APPLE)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        set(_synapsys_extern_access_flag -mno-direct-extern-access)
    else()
        set(_synapsys_extern_access_flag -fno-direct-access-external-data)
    endif()
    string(MAKE_C_IDENTIFIER "SYNAPSYS_CXX_HAS${_synapsys_extern_access_flag}" _synapsys_var)
    check_cxx_compiler_flag("${_synapsys_extern_access_flag}" ${_synapsys_var})
    if(${_synapsys_var})
        add_compile_options("${_synapsys_extern_access_flag}")
    else()
        message(STATUS "${_synapsys_extern_access_flag} not taken: the executable may not start against "
                       "a Qt built with no_direct_extern_access")
    endif()
endif()

_synapsys_optimized_compile_flags(
    -fstack-protector-strong
    -fstack-clash-protection
    -fcf-protection=full          # x86: rejected elsewhere, and skipped
    -mbranch-protection=standard  # AArch64: rejected elsewhere, and skipped
)

# Undefined first: several distributions' compilers predefine their own level,
# and redefining it is a warning in every file. Level 3 falls back to 2 on a C
# library or compiler that does not have it.
add_compile_options(
    "$<${_synapsys_optimized}:-U_FORTIFY_SOURCE>"
    "$<${_synapsys_optimized}:-D_FORTIFY_SOURCE=3>"
)

# Bounds checks in the standard library; each one ignores the other's macro.
add_compile_definitions(
    "$<${_synapsys_optimized}:_GLIBCXX_ASSERTIONS>"
    "$<${_synapsys_optimized}:_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_FAST>"
)

if(WIN32)
    _synapsys_link_flag("-Wl,--dynamicbase" OPTIMIZED)
    _synapsys_link_flag("-Wl,--nxcompat" OPTIMIZED)
    _synapsys_link_flag("-Wl,--high-entropy-va" OPTIMIZED)
else()
    _synapsys_link_flag("-Wl,-z,relro,-z,now" OPTIMIZED)
    _synapsys_link_flag("-Wl,-z,noexecstack" OPTIMIZED)

    # musl gives every thread 128 KiB of stack unless the executable asks for
    # more, where glibc gives 8 MiB. Qt's thread pools, the reactor and the
    # libraries' own threads all take the default, and a 64 KiB read buffer
    # alone is half of musl's. This asks for glibc's size, which musl honours
    # (and caps at) and glibc ignores, so both behave the same. Every config:
    # a Debug build's frames are larger, not smaller.
    _synapsys_link_flag("-Wl,-z,stack-size=8388608")
endif()
