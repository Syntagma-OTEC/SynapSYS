# ---------------------------------------------------------------------------
# Unit tests
#
# Each test is its own executable, for two reasons: a crash in one cannot take
# the rest of the suite down with it, and each one compiles only the
# translation units it actually exercises. That second point is why this does
# not require the application to be refactored into a library first - the
# crypto and protocol code under test has no dependency on the UI.
#
# Run with:  ctest --test-dir <builddir> --output-on-failure
# ---------------------------------------------------------------------------

find_package(Qt6 REQUIRED COMPONENTS Test)

# Registers <name>.cpp as a test executable, plus any production .cpp files it
# needs linked in.
function(synapsys_add_test name)
    add_executable(${name} ${name}.cpp ${ARGN})
    target_include_directories(${name} PRIVATE
            ${CMAKE_SOURCE_DIR}                 # so tests include "src/..." like the app does
            ${CMAKE_CURRENT_SOURCE_DIR}         # for fixture .inc files
    )
    target_link_libraries(${name} PRIVATE
            Qt6::Test
            Qt6::Core
            Sodium::sodium
    )
    add_test(NAME ${name} COMMAND ${name})
endfunction()

synapsys_add_test(tst_nccrypt          ${CMAKE_SOURCE_DIR}/src/utils/NCCrypt.cpp)
synapsys_add_test(tst_bip39            ${CMAKE_SOURCE_DIR}/src/utils/Bip39.cpp)
synapsys_add_test(tst_dmmessagecrypto  ${CMAKE_SOURCE_DIR}/src/utils/DmMessageCrypto.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp)
synapsys_add_test(tst_dmhandshake      ${CMAKE_SOURCE_DIR}/src/network/DmHandshakeService.cpp)
synapsys_add_test(tst_dmratchet        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp)
# LocalVault::dataDir goes through AppPaths, so anything linking the vault
# needs it too.
synapsys_add_test(tst_localvault       ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmSessionStore.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
synapsys_add_test(tst_dmpeeridentity   ${CMAKE_SOURCE_DIR}/src/network/DmPeerIdentityStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
synapsys_add_test(tst_secureprotocol)   # header-only
synapsys_add_test(tst_role)             # header-only
