# The notices of every Rust crate linked into the LiveKit FFI library, made after cargo built it:
#
#   cmake -DSOURCE=<client-sdk-rust checkout> -DOUT=<dir> -DCARGO=<cargo> -DLICENSES=<client LICENSES/> -P CrateNotices.cmake
#
# OUT gets CRATES.txt (crate, version, licence, where its text is), crates/<crate>-<version>/ with the licence and
# notice files the crate carries, and source/<crate>-<version>/ for each crate under the MPL (its terms want the source
# beside the binary). A crate without its own files gets the standard text of its licence from LICENSES/; a crate
# whose licence has none there stops the build. Proc-macros and build-only crates are not in the library.
cmake_minimum_required(VERSION 3.21)

execute_process(COMMAND "${CARGO}" tree -p livekit-ffi -e normal --prefix none --locked --offline -f "{p}\t{l}"
                WORKING_DIRECTORY "${SOURCE}" OUTPUT_VARIABLE _tree RESULT_VARIABLE _rc ERROR_VARIABLE _err)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "cargo tree failed: ${_err}")
endif()

if(DEFINED ENV{CARGO_HOME})
    set(_registry "$ENV{CARGO_HOME}/registry/src")
elseif(WIN32)
    set(_registry "$ENV{USERPROFILE}/.cargo/registry/src")
else()
    set(_registry "$ENV{HOME}/.cargo/registry/src")
endif()
file(TO_CMAKE_PATH "${_registry}" _registry)

file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/crates")
string(REPLACE "\r" "" _tree "${_tree}")
string(REPLACE "\n" ";" _lines "${_tree}")
list(REMOVE_DUPLICATES _lines)
list(SORT _lines CASE INSENSITIVE)
set(_index "Rust crates linked into the LiveKit FFI library, each under its own licence:\n\n")
set(_count 0)

foreach(_line IN LISTS _lines)
    string(REPLACE " (*)" "" _line "${_line}")
    if(_line STREQUAL "" OR _line MATCHES "\\(proc-macro\\)")
        continue()
    endif()
    string(REPLACE "\t" ";" _parts "${_line}")
    list(GET _parts 0 _package)
    list(GET _parts 1 _licence)
    string(REGEX MATCH "^([^ ]+) v([^ ]+)( \\((.*)\\))?$" _ "${_package}")
    set(_name "${CMAKE_MATCH_1}")
    set(_version "${CMAKE_MATCH_2}")
    set(_crate "${_name}-${_version}")
    if(_crate IN_LIST _seen)
        continue()
    endif()
    list(APPEND _seen "${_crate}")

    # A path crate is LiveKit's own, in the checkout; every other one came from the registry.
    file(TO_CMAKE_PATH "${CMAKE_MATCH_4}" _dirs)
    if(_dirs)
        list(APPEND _dirs "${SOURCE}")
    else()
        file(GLOB _dirs LIST_DIRECTORIES true "${_registry}/*/${_crate}")
    endif()
    if(NOT _dirs)
        message(FATAL_ERROR "CrateNotices: no source of ${_crate} in ${_registry}")
    endif()

    set(_texts "")
    foreach(_dir IN LISTS _dirs)
        file(GLOB _texts LIST_DIRECTORIES false "${_dir}/LICENSE*" "${_dir}/LICENCE*" "${_dir}/COPYING*" "${_dir}/NOTICE*"
                                                 "${_dir}/COPYRIGHT*" "${_dir}/UNLICENSE*")
        if(_texts)
            break()
        endif()
    endforeach()
    if(_texts)
        file(COPY ${_texts} DESTINATION "${OUT}/crates/${_crate}")
        set(_where "crates/${_crate}/")
    else()
        # The first licence the expression names whose standard text LICENSES/ has.
        set(_where "")
        string(REGEX MATCHALL "[A-Za-z0-9.-]+" _ids "${_licence}")
        foreach(_id IN LISTS _ids)
            if(EXISTS "${LICENSES}/${_id}.txt")
                file(COPY "${LICENSES}/${_id}.txt" DESTINATION "${OUT}")
                set(_where "${_id}.txt (no licence file in the crate)")
                break()
            endif()
        endforeach()
        if(NOT _where)
            string(APPEND _missing "  ${_crate} (${_licence})\n")
        endif()
    endif()

    if(_licence MATCHES "MPL")
        list(GET _dirs 0 _dir)
        file(COPY "${_dir}/" DESTINATION "${OUT}/source/${_crate}" PATTERN "target" EXCLUDE PATTERN ".git" EXCLUDE)
        string(APPEND _where ", source in source/${_crate}/")
    endif()
    string(APPEND _index "  ${_name} ${_version}  (${_licence})  ${_where}\n")
    math(EXPR _count "${_count} + 1")
endforeach()

if(_missing)
    message(FATAL_ERROR "CrateNotices: no licence file in these crates, and LICENSES/ has no text of their licence:\n${_missing}")
endif()
file(WRITE "${OUT}/CRATES.txt" "${_index}\n${_count} crates. Texts are in crates/ beside this file, or the standard text named.\n")
