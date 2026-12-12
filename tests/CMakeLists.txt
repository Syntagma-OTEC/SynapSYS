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

# Only the protocol test needs these: it starts a real server, creates the
# databases it runs against, and speaks to it over a socket.
find_package(Qt6 QUIET COMPONENTS Network Sql)

# Qt's test macros pass nothing to a variadic parameter, which Clang's
# -Wpedantic reports as a C++20 extension at every QTEST_MAIN and QVERIFY.
# Nothing to do about it in a test, so it is not reported in tests.
include(CheckCXXCompilerFlag)
check_cxx_compiler_flag(-Wno-variadic-macro-arguments-omitted SYNAPSYS_CXX_HAS_WNO_VARIADIC_OMITTED)

# Registers <name>.cpp as a test executable, linked against the client's core
# library, plus any test-only sources it needs. NO_CORE is for a test that
# stands in for a production class: it names the production sources it uses.
function(synapsys_add_test name)
    cmake_parse_arguments(ARG "NO_CORE" "" "" ${ARGN})
    add_executable(${name} ${name}.cpp ${ARG_UNPARSED_ARGUMENTS})
    target_include_directories(${name} PRIVATE
            ${CMAKE_SOURCE_DIR}                 # so tests include "src/..." like the app does
            ${CMAKE_CURRENT_SOURCE_DIR}         # for fixture .inc files
    )
    target_link_libraries(${name} PRIVATE
            Qt6::Test
            Qt6::Core
            Sodium::sodium
    )
    if(NOT ARG_NO_CORE)
        target_link_libraries(${name} PRIVATE synapsys_client_core)
    endif()
    if(SYNAPSYS_CXX_HAS_WNO_VARIADIC_OMITTED)
        target_compile_options(${name} PRIVATE -Wno-variadic-macro-arguments-omitted)
    endif()
    add_test(NAME ${name} COMMAND ${name})
endfunction()

# The files that must match the other repository byte for byte, checked against src/shared/SHA256SUMS.
add_test(NAME shared_manifest
         COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/src/shared/CheckManifest.cmake)

synapsys_add_test(tst_nccrypt)
synapsys_add_test(tst_bip39)
synapsys_add_test(tst_dmmessagecrypto)
synapsys_add_test(tst_dmhandshake)
# Linked devices (17d-1): the link exchange, its words and transfer, the signed device list,
# this device's id and the account keys, and the per-conversation history agreement.
synapsys_add_test(tst_cpace)
synapsys_add_test(tst_linkwords)
synapsys_add_test(tst_devicelist)
synapsys_add_test(tst_linktransfer)
# Review round 1: two devices setting up a session at once (C1), and what a removed device does (C2).
synapsys_add_test(tst_dmsessioncollision)
synapsys_add_test(tst_deviceremoval)
synapsys_add_test(tst_deviceidentity)
# Sync log (17d-2): seal and tag, entries and their clock, chains and gaps, snapshots, sibling catch-up.
synapsys_add_test(tst_synccrypto)
synapsys_add_test(tst_syncentry)
synapsys_add_test(tst_syncchain)
synapsys_add_test(tst_syncsnapshot)
synapsys_add_test(tst_syncpeer)
# The sync log controller's pure parts (17d-2): link hashes and stubs, the ledger, the writer; its frames; the stores' adapters.
synapsys_add_test(tst_syncitems)
synapsys_add_test(tst_syncwire)
synapsys_add_test(tst_syncadapters)
# Recovery on any device (17d-3): the codes' wraps of the code key, the keyring with the identity.
synapsys_add_test(tst_codewraps)
synapsys_add_test(tst_dmconversationstate)
synapsys_add_test(tst_dmratchet)
synapsys_add_test(tst_messagemarkup)
synapsys_add_test(tst_messagebounds)    # header-only
synapsys_add_test(tst_searchquery)
synapsys_add_test(tst_passwordpolicy)
synapsys_add_test(tst_apoptosiscode)
synapsys_add_test(tst_templateimport)
synapsys_add_test(tst_icsimport)
synapsys_add_test(tst_templatefetch)
target_link_libraries(tst_templatefetch PRIVATE Qt6::Network)
synapsys_add_test(tst_serveraddress)
target_link_libraries(tst_serveraddress PRIVATE Qt6::Network)
synapsys_add_test(tst_docstext)
synapsys_add_test(tst_docsexportui)
target_link_libraries(tst_docsexportui PRIVATE Qt6::Widgets)
synapsys_add_test(tst_docsexport NO_CORE ${CMAKE_SOURCE_DIR}/src/content/DocsExport.cpp
        ${CMAKE_SOURCE_DIR}/src/content/ExportDocument.cpp
        ${CMAKE_SOURCE_DIR}/src/content/DocsText.cpp ${CMAKE_SOURCE_DIR}/src/content/LineDiff.cpp
        ${CMAKE_SOURCE_DIR}/src/content/MessageMarkup.cpp
        ${CMAKE_SOURCE_DIR}/src/store/AttachmentImages.cpp
        ${CMAKE_SOURCE_DIR}/src/theme/DisplayPrefs.cpp
        ${CMAKE_SOURCE_DIR}/src/network/AttachmentTransfer.cpp
        ${CMAKE_SOURCE_DIR}/src/platform/AppPaths.cpp
        ${CMAKE_SOURCE_DIR}/src/crypto/AttachmentCrypto.cpp
        ${CMAKE_SOURCE_DIR}/src/store/AttachmentFiles.cpp
        ${CMAKE_SOURCE_DIR}/src/media/ImagePrep.cpp
        ${CMAKE_SOURCE_DIR}/src/crypto/FileCrypto.cpp)
target_link_libraries(tst_docsexport PRIVATE Qt6::Widgets Qt6::Network Qt6::Concurrent Qt6::Svg)
synapsys_add_test(tst_datetimeformat)
# Rich text needs a GUI context; the test runs it on the offscreen platform.
find_package(Qt6 REQUIRED COMPONENTS Gui)
synapsys_add_test(tst_messagedocument
        math.qrc)
target_link_libraries(tst_messagedocument PRIVATE Qt6::Gui Qt6::Svg microtex)
synapsys_add_test(tst_messagemodel
   # BlockedUsers keeps unanswered addresses' blocks sealed (17g-7)
        math.qrc)
target_link_libraries(tst_messagemodel PRIVATE Qt6::Gui Qt6::Svg microtex)
synapsys_add_test(tst_mathformula math.qrc)
target_link_libraries(tst_mathformula PRIVATE Qt6::Gui Qt6::Svg microtex)
synapsys_add_test(tst_dmtranscript
        math.qrc)
target_link_libraries(tst_dmtranscript PRIVATE Qt6::Gui Qt6::Svg microtex)
synapsys_add_test(tst_codehighlighter)
synapsys_add_test(tst_imageprep)
target_link_libraries(tst_imageprep PRIVATE Qt6::Gui)
synapsys_add_test(tst_gifencoder)
target_link_libraries(tst_gifencoder PRIVATE Qt6::Gui)
synapsys_add_test(tst_attachmentcrypto)
synapsys_add_test(tst_filecrypto)
# Stands in for the socket itself: AttachmentTransfer only ever calls
# SocketManager::sendRequest, which the test defines. The headers still need
# the modules SocketManager.h pulls in.
find_package(Qt6 REQUIRED COMPONENTS Network Widgets)
synapsys_add_test(tst_attachmenttransfer NO_CORE ${CMAKE_SOURCE_DIR}/src/network/AttachmentTransfer.cpp
        ${CMAKE_SOURCE_DIR}/src/network/AttachmentTransfer.h
        ${CMAKE_SOURCE_DIR}/src/platform/AppPaths.cpp)
target_link_libraries(tst_attachmenttransfer PRIVATE Qt6::Network Qt6::Widgets)
# SocketManager is stubbed here, so its vtable and typeinfo, which come with
# its moc output, are not built; UBSan's vptr check needs the typeinfo. Off
# for this test alone, and a no-op in a build without sanitizers.
if(CMAKE_CXX_FLAGS MATCHES "-fsanitize=[^ ]*undefined")
    target_compile_options(tst_attachmenttransfer PRIVATE -fno-sanitize=vptr)
endif()
synapsys_add_test(tst_linkpreview)
target_link_libraries(tst_linkpreview PRIVATE Qt6::Network)
synapsys_add_test(tst_wallpaper)
target_link_libraries(tst_wallpaper PRIVATE Qt6::Gui Qt6::Concurrent)
set_tests_properties(tst_wallpaper PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
synapsys_add_test(tst_pages ${CMAKE_SOURCE_DIR}/resources.qrc
        # Folded away in a narrow window, the servers open from a button, over a shade.
        # The recovery details as a step of making an account, in the login page.
        # Step 3: the Apoptosis Code, a generated one or the holder's own.
        # The recovery form checks account ids the way the vault does.
        # A voice channel's Voice tab, held until its settings are known.
)
target_link_libraries(tst_pages PRIVATE Qt6::Widgets Qt6::Concurrent Qt6::Svg)
set_tests_properties(tst_pages PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# The built translations, for the tests that read a sentence with a name in it.
add_dependencies(tst_pages SynapSYS_Client)
# The audit log section, read with the English strings.
synapsys_add_test(tst_auditlog
        # The filters wrap in a narrow window.
        # One settings card, names cut to fit, and an icon for the empty list.
)
target_link_libraries(tst_auditlog PRIVATE Qt6::Widgets Qt6::Svg)
set_tests_properties(tst_auditlog PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# The built translations, so the test reads the real strings.
add_dependencies(tst_auditlog SynapSYS_Client)

# The server settings' channel tree, put in order with its arrows, and what it sends.
synapsys_add_test(tst_channellayout)
target_link_libraries(tst_channellayout PRIVATE Qt6::Widgets Qt6::Svg)
set_tests_properties(tst_channellayout PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# A channel's or category's Permissions tab: the switches, the picker, moves, and what is sent.
synapsys_add_test(tst_channelpermissions)
target_link_libraries(tst_channelpermissions PRIVATE Qt6::Widgets Qt6::Svg)
set_tests_properties(tst_channelpermissions PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# The members list kept to who can see the open channel, groups and counts with it.
synapsys_add_test(tst_channelviewers
   # BlockedUsers keeps unanswered addresses' blocks sealed (17g-7)
)
target_link_libraries(tst_channelviewers PRIVATE Qt6::Gui)
synapsys_add_test(tst_markdownhighlighter)
target_link_libraries(tst_markdownhighlighter PRIVATE Qt6::Gui)
# AccountFiles::dataDir goes through AppPaths, so anything linking the vault
# needs it too.
synapsys_add_test(tst_dmhistorystore)
synapsys_add_test(tst_personalnotes)
# A note's source picture is checked by its PNG header (QImageReader).
target_link_libraries(tst_personalnotes PRIVATE Qt6::Gui)
synapsys_add_test(tst_localvault)
# Sealing every file again under a new master key (17c).
synapsys_add_test(tst_vaultrotation)
target_link_libraries(tst_vaultrotation PRIVATE Qt6::Concurrent)
synapsys_add_test(tst_giffavorites)
# Favourite channels: the sealed list, and the section above the channel list.
synapsys_add_test(tst_favouritechannels)
target_link_libraries(tst_favouritechannels PRIVATE Qt6::Widgets Qt6::Svg)
set_tests_properties(tst_favouritechannels PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
synapsys_add_test(tst_notifysettings)
synapsys_add_test(tst_savedmessages)
synapsys_add_test(tst_reminderclock)
synapsys_add_test(tst_calendarsources)
target_compile_definitions(tst_calendarsources PRIVATE SYNAPSYS_CLIENT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
synapsys_add_test(tst_blockedusers)
# The stores that keep a copy of the master key all get the rotated one (P01).
synapsys_add_test(tst_masterkeyholders)
synapsys_add_test(tst_storegolden)
synapsys_add_test(tst_sealedstores)
target_compile_definitions(tst_masterkeyholders PRIVATE SYNAPSYS_CLIENT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
# Every place that reads a user id takes the one written form ("007" is refused everywhere).
synapsys_add_test(tst_ids)
# Each DM policy gate is safe while unwired (P06).
synapsys_add_test(tst_dmgates)
# Place, where the session says the user is, and the channel type table (P08a).
synapsys_add_test(tst_place)
# The channel views' source follows the open channel; can() answers as the permissions do (P08c).
synapsys_add_test(tst_channelsources)
# A send shows as waiting once it is old enough, and the gate wakes its owner then (P10a).
synapsys_add_test(tst_sendwaitgate)
synapsys_add_test(tst_dmsessioncache)
synapsys_add_test(tst_dmunreadstore)
synapsys_add_test(tst_readstatestore)
# ---------------------------------------------------------------------------
# Integration tests
#
# Unlike everything above them, these need a built server and a database they
# are allowed to create. They skip themselves, rather than failing, when either
# is missing - see tests/support/ServerFixture.h. A server that starts and never
# answers fails them.
#
# The protocol cases come in parts, a group of magics each, every part with a
# server and databases of its own, so ctest runs them side by side. What they
# share is tests/support/ProtocolCase.h.
# ---------------------------------------------------------------------------
if(TARGET Qt6::Network AND TARGET Qt6::Sql)
    foreach(part apoptosis accounts channels calls chat roles dms media search sessions reflexes reflex_forms logins integrity sync plexus plexus_dm plexus_dm3 plexus_call plexus_hub plexus_hub2 plexus_hub3 plexus_hub4 plexus_hub5 friends members)
        set(name tst_protocol_${part})
        synapsys_add_test(${name} support/ProtocolCase.h)
        target_link_libraries(${name} PRIVATE Qt6::Network Qt6::Sql)
        target_compile_definitions(${name} PRIVATE
                SYNAPSYS_CLIENT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
        set_tests_properties(${name} PROPERTIES TIMEOUT 600 LABELS protocol)
    endforeach()


    # The client's own connection code against a real server, built as the application is.
    synapsys_add_test(tst_clientflows ${CMAKE_SOURCE_DIR}/resources.qrc)
    target_compile_definitions(tst_clientflows PRIVATE SYNAPSYS_CLIENT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    target_link_libraries(tst_clientflows PRIVATE Qt6::Sql)
    # Alone: its key derivations run out of time beside the protocol parts' servers.
    set_tests_properties(tst_clientflows PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)

    # The message list as the application draws it: what its delegate keeps
    # between layouts, and what lays a row out again. Offscreen, no server.
    synapsys_add_test(tst_messagelist ${CMAKE_SOURCE_DIR}/resources.qrc)
    target_compile_definitions(tst_messagelist PRIVATE SYNAPSYS_CLIENT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    set_tests_properties(tst_messagelist PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(SYNAPSYS_VOICE)
        livekit_deploy_runtime(tst_clientflows tst_messagelist)
    endif()
else()
    message(STATUS "Qt6 Network/Sql not found - skipping the protocol integration test")
endif()

synapsys_add_test(tst_dmpeeridentity)
# First contact (17b-1): contact links, fingerprints, safety words, the verified-only gate; the QR code.
synapsys_add_test(tst_contactlink)
target_link_libraries(tst_contactlink PRIVATE Qt6::Network)
synapsys_add_test(tst_qrcodegen)
# The key log (17b-2): the server's tree vectors, proofs in frames, signed heads, gossip, what the store keeps.
synapsys_add_test(tst_keylog
      # a list as a linked server's answer carries it (17g-2a)
)
target_link_libraries(tst_qrcodegen PRIVATE qrcodegen)
# Plexus DMs (17g-2a): the store key of a linked server's person, the stores keyed by peer, the linked servers.
synapsys_add_test(tst_plexusdm)
# Cross-server DM screens (17g-2b): the To field, found and not found alike, state lines, Requests cards, peer heads.
synapsys_add_test(tst_plexusui)
# Files, profiles, blocks and endings with linked servers' people (17g-3a): parked ids, markup rewrite, caps, stores.
synapsys_add_test(tst_plexuspeople)
# Plexus Hub on the client (17g-5): the shared signing vectors, card and post checks per D5, frames, the waiting store.
synapsys_add_test(tst_hub)
# What the avatar store keeps, how large, and who may read it.
synapsys_add_test(tst_avatarstore)
# Which received videos are handed to the player, and what it is told they are.
synapsys_add_test(tst_videosniff)       # header-only
# Which received sounds are handed to the player, what it is told they are, and that tags are cut off; fuzzed.
synapsys_add_test(tst_audiosniff)
# Names on one line: controls, separators and invisible characters, cut by code point.
synapsys_add_test(tst_textsanitize)     # header-only
target_link_libraries(tst_textsanitize PRIVATE Qt6::Gui)
# How theme files are read: no QSettings, no @Variant, nothing too large.
synapsys_add_test(tst_themefile)
target_link_libraries(tst_themefile PRIVATE Qt6::Widgets)
set_tests_properties(tst_themefile PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
synapsys_add_test(tst_secureprotocol)   # header-only
# Golden vectors for every signed transcript, byte-identical with the server repo.
synapsys_add_test(tst_transcripts NO_CORE)
synapsys_add_test(tst_logincredential)  # header-only
synapsys_add_test(tst_role)             # header-only
synapsys_add_test(tst_voicegate)        # header-only
synapsys_add_test(tst_screencrop)       # header-only
synapsys_add_test(tst_trackpermissions) # header-only
synapsys_add_test(tst_voicetunnel)
target_link_libraries(tst_voicetunnel PRIVATE Qt6::Network)
synapsys_add_test(tst_voicesettings)
target_link_libraries(tst_voicesettings PRIVATE Qt6::Multimedia)
synapsys_add_test(tst_cards)            # header-only
synapsys_add_test(tst_dmhistorymode)    # header-only
synapsys_add_test(tst_dmcontrol)        # header-only
synapsys_add_test(tst_friends   # 17h: markers, record, merge, limits, presence
)
target_link_libraries(tst_friends PRIVATE Qt6::Network)
synapsys_add_test(tst_dmwire   # the v54 DM frames (DmWire.h)
)
synapsys_add_test(tst_framedispatch)    # MessageController's frame table
synapsys_add_test(tst_datadownload)     # "Download my data": the files found and the archive written again
# What may be a reaction, a server emoji's name and token, and a message's reactions.
synapsys_add_test(tst_expressions)      # header-only
target_compile_definitions(tst_expressions PRIVATE SYNAPSYS_CLIENT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
synapsys_add_test(tst_presence)        # header-only
