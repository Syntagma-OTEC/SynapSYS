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
    if(SYNAPSYS_CXX_HAS_WNO_VARIADIC_OMITTED)
        target_compile_options(${name} PRIVATE -Wno-variadic-macro-arguments-omitted)
    endif()
    add_test(NAME ${name} COMMAND ${name})
endfunction()

synapsys_add_test(tst_nccrypt          ${CMAKE_SOURCE_DIR}/src/utils/NCCrypt.cpp)
synapsys_add_test(tst_bip39            ${CMAKE_SOURCE_DIR}/src/utils/Bip39.cpp)
synapsys_add_test(tst_dmmessagecrypto  ${CMAKE_SOURCE_DIR}/src/utils/DmMessageCrypto.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp)
synapsys_add_test(tst_dmhandshake      ${CMAKE_SOURCE_DIR}/src/network/DmHandshakeService.cpp
        ${CMAKE_SOURCE_DIR}/src/network/PrekeyService.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DeviceList.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmPeerIdentityStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
# Linked devices (17d-1): the link exchange, its words and transfer, the signed device list,
# this device's id and the account keys, and the per-conversation history agreement.
synapsys_add_test(tst_cpace            ${CMAKE_SOURCE_DIR}/src/utils/CPace.cpp)
synapsys_add_test(tst_linkwords        ${CMAKE_SOURCE_DIR}/src/utils/LinkWords.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/Bip39.cpp)
synapsys_add_test(tst_devicelist       ${CMAKE_SOURCE_DIR}/src/network/DeviceList.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmPeerIdentityStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
synapsys_add_test(tst_linktransfer     ${CMAKE_SOURCE_DIR}/src/network/LinkTransfer.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DeviceIdentity.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncItems.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncChain.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncEntry.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncCrypto.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
# Review round 1: two devices setting up a session at once (C1), and what a removed device does (C2).
synapsys_add_test(tst_dmsessioncollision ${CMAKE_SOURCE_DIR}/src/network/DmSessionStore.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
synapsys_add_test(tst_deviceremoval    ${CMAKE_SOURCE_DIR}/src/network/DeviceList.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmPeerIdentityStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
synapsys_add_test(tst_deviceidentity   ${CMAKE_SOURCE_DIR}/src/network/DeviceIdentity.cpp
        ${CMAKE_SOURCE_DIR}/src/network/AccountKeys.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LinkTransfer.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncItems.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncChain.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncEntry.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncCrypto.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
# Sync log (17d-2): seal and tag, entries and their clock, chains and gaps, snapshots, sibling catch-up.
synapsys_add_test(tst_synccrypto       ${CMAKE_SOURCE_DIR}/src/network/SyncCrypto.cpp)
synapsys_add_test(tst_syncentry        ${CMAKE_SOURCE_DIR}/src/network/SyncEntry.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncCrypto.cpp)
synapsys_add_test(tst_syncchain        ${CMAKE_SOURCE_DIR}/src/network/SyncChain.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncEntry.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncCrypto.cpp)
synapsys_add_test(tst_syncsnapshot     ${CMAKE_SOURCE_DIR}/src/network/SyncSnapshot.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncChain.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncEntry.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncCrypto.cpp)
synapsys_add_test(tst_syncpeer         ${CMAKE_SOURCE_DIR}/src/network/SyncPeer.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncChain.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncEntry.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncCrypto.cpp)
# The sync log controller's pure parts (17d-2): link hashes and stubs, the ledger, the writer; its frames; the stores' adapters.
synapsys_add_test(tst_syncitems        ${CMAKE_SOURCE_DIR}/src/network/SyncItems.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncChain.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncEntry.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncCrypto.cpp)
synapsys_add_test(tst_syncwire         ${CMAKE_SOURCE_DIR}/src/network/SyncCrypto.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DeviceList.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmPeerIdentityStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
synapsys_add_test(tst_syncadapters     ${CMAKE_SOURCE_DIR}/src/network/SyncAdapters.cpp
        ${CMAKE_SOURCE_DIR}/src/network/FirstContactStore.cpp ${CMAKE_SOURCE_DIR}/src/network/FirstContactStore.h
        ${CMAKE_SOURCE_DIR}/src/network/DmIdentityService.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmUnreadStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncItems.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncEntry.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncCrypto.cpp
        ${CMAKE_SOURCE_DIR}/src/network/MemberNotes.cpp ${CMAKE_SOURCE_DIR}/src/network/MemberNotes.h
        ${CMAKE_SOURCE_DIR}/src/network/FavouriteChannels.cpp ${CMAKE_SOURCE_DIR}/src/network/FavouriteChannels.h
        ${CMAKE_SOURCE_DIR}/src/network/NotifySettings.cpp ${CMAKE_SOURCE_DIR}/src/network/NotifySettings.h
        ${CMAKE_SOURCE_DIR}/src/network/SavedMessages.cpp ${CMAKE_SOURCE_DIR}/src/network/SavedMessages.h
        ${CMAKE_SOURCE_DIR}/src/network/DeviceNames.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DeviceIdentity.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmConversationState.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmSessionStore.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmPeerIdentityStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
# Recovery on any device (17d-3): the codes' wraps of the code key, the keyring with the identity.
synapsys_add_test(tst_codewraps        ${CMAKE_SOURCE_DIR}/src/network/CodeWraps.cpp
        ${CMAKE_SOURCE_DIR}/src/network/AccountKeys.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmIdentityService.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
synapsys_add_test(tst_dmconversationstate ${CMAKE_SOURCE_DIR}/src/network/DmConversationState.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmSessionStore.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
synapsys_add_test(tst_dmratchet        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp)
synapsys_add_test(tst_messagemarkup    ${CMAKE_SOURCE_DIR}/src/utils/MessageMarkup.cpp)
synapsys_add_test(tst_messagebounds)    # header-only
synapsys_add_test(tst_searchquery     ${CMAKE_SOURCE_DIR}/src/utils/SearchQuery.cpp)
synapsys_add_test(tst_passwordpolicy  ${CMAKE_SOURCE_DIR}/src/utils/PasswordPolicy.cpp)
synapsys_add_test(tst_apoptosiscode   ${CMAKE_SOURCE_DIR}/src/utils/ApoptosisCode.cpp ${CMAKE_SOURCE_DIR}/src/utils/PasswordPolicy.cpp)
synapsys_add_test(tst_templateimport  ${CMAKE_SOURCE_DIR}/src/utils/TemplateImport.cpp)
synapsys_add_test(tst_icsimport       ${CMAKE_SOURCE_DIR}/src/utils/IcsImport.cpp ${CMAKE_SOURCE_DIR}/src/utils/IcsExport.cpp)
synapsys_add_test(tst_templatefetch   ${CMAKE_SOURCE_DIR}/src/network/TemplateFetcher.cpp)
target_link_libraries(tst_templatefetch PRIVATE Qt6::Network)
synapsys_add_test(tst_serveraddress   ${CMAKE_SOURCE_DIR}/src/network/ServerAddress.cpp
                                       ${CMAKE_SOURCE_DIR}/src/network/EndpointResolver.cpp)
target_link_libraries(tst_serveraddress PRIVATE Qt6::Network)
synapsys_add_test(tst_docstext        ${CMAKE_SOURCE_DIR}/src/utils/DocsText.cpp ${CMAKE_SOURCE_DIR}/src/utils/LineDiff.cpp
                                       ${CMAKE_SOURCE_DIR}/src/utils/MessageMarkup.cpp)
synapsys_add_test(tst_docsexportui     ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Docs/ExportDocument.cpp
                                       ${CMAKE_SOURCE_DIR}/src/ui/pages/server/reflexes/FieldGrid.cpp)
target_link_libraries(tst_docsexportui PRIVATE Qt6::Widgets)
synapsys_add_test(tst_docsexport       ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Docs/DocsExport.cpp
                                       ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Docs/ExportDocument.cpp
                                       ${CMAKE_SOURCE_DIR}/src/utils/DocsText.cpp ${CMAKE_SOURCE_DIR}/src/utils/LineDiff.cpp
                                       ${CMAKE_SOURCE_DIR}/src/utils/MessageMarkup.cpp
                                       ${CMAKE_SOURCE_DIR}/src/utils/AttachmentImages.cpp
                                       ${CMAKE_SOURCE_DIR}/src/theme/DisplayPrefs.cpp
                                       ${CMAKE_SOURCE_DIR}/src/network/AttachmentTransfer.cpp
                                       ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp
                                       ${CMAKE_SOURCE_DIR}/src/utils/AttachmentCrypto.cpp
                                       ${CMAKE_SOURCE_DIR}/src/utils/AttachmentFiles.cpp
                                       ${CMAKE_SOURCE_DIR}/src/utils/ImagePrep.cpp
                                       ${CMAKE_SOURCE_DIR}/src/utils/FileCrypto.cpp)
target_link_libraries(tst_docsexport PRIVATE Qt6::Widgets Qt6::Network Qt6::Concurrent Qt6::Svg)
synapsys_add_test(tst_datetimeformat   ${CMAKE_SOURCE_DIR}/src/utils/DateTimeFormat.cpp)
# Rich text needs a GUI context; the test runs it on the offscreen platform.
find_package(Qt6 REQUIRED COMPONENTS Gui)
synapsys_add_test(tst_messagedocument  ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Markdown/MessageDocument.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Markdown/MathFormula.cpp
        math.qrc
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Markdown/CodeHighlighter.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/MessageMarkup.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/EmojiPicker/EmojiTextUtils.cpp)
target_link_libraries(tst_messagedocument PRIVATE Qt6::Gui Qt6::Svg microtex)
synapsys_add_test(tst_messagemodel     ${CMAKE_SOURCE_DIR}/src/ui/components/models/UiMessageModel.cpp
        ${CMAKE_SOURCE_DIR}/src/network/BlockedUsers.cpp ${CMAKE_SOURCE_DIR}/src/network/BlockedUsers.h
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp   # BlockedUsers keeps unanswered addresses' blocks sealed (17g-7)
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AvatarStore.cpp
        ${CMAKE_SOURCE_DIR}/src/theme/ThemeColors.cpp ${CMAKE_SOURCE_DIR}/src/theme/ThemeColors.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Markdown/MessageDocument.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Markdown/MathFormula.cpp
        math.qrc
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Markdown/CodeHighlighter.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/EmojiPicker/EmojiTextUtils.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/MessageMarkup.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DateTimeFormat.cpp)
target_link_libraries(tst_messagemodel PRIVATE Qt6::Gui Qt6::Svg microtex)
synapsys_add_test(tst_mathformula      ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Markdown/MathFormula.cpp math.qrc)
target_link_libraries(tst_mathformula PRIVATE Qt6::Gui Qt6::Svg microtex)
synapsys_add_test(tst_dmtranscript     ${CMAKE_SOURCE_DIR}/src/utils/DmTranscript.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Markdown/MessageDocument.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Markdown/MathFormula.cpp
        math.qrc
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Markdown/CodeHighlighter.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/EmojiPicker/EmojiTextUtils.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/MessageMarkup.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DateTimeFormat.cpp)
target_link_libraries(tst_dmtranscript PRIVATE Qt6::Gui Qt6::Svg microtex)
synapsys_add_test(tst_codehighlighter  ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Markdown/CodeHighlighter.cpp)
synapsys_add_test(tst_imageprep        ${CMAKE_SOURCE_DIR}/src/utils/ImagePrep.cpp)
target_link_libraries(tst_imageprep PRIVATE Qt6::Gui)
synapsys_add_test(tst_gifencoder       ${CMAKE_SOURCE_DIR}/src/utils/GifEncoder.cpp)
target_link_libraries(tst_gifencoder PRIVATE Qt6::Gui)
synapsys_add_test(tst_attachmentcrypto ${CMAKE_SOURCE_DIR}/src/utils/AttachmentCrypto.cpp)
synapsys_add_test(tst_filecrypto ${CMAKE_SOURCE_DIR}/src/utils/FileCrypto.cpp)
# Stands in for the socket itself: AttachmentTransfer only ever calls
# SocketManager::sendRequest, which the test defines. The headers still need
# the modules SocketManager.h pulls in.
find_package(Qt6 REQUIRED COMPONENTS Network Widgets)
synapsys_add_test(tst_attachmenttransfer ${CMAKE_SOURCE_DIR}/src/network/AttachmentTransfer.cpp
        ${CMAKE_SOURCE_DIR}/src/network/AttachmentTransfer.h
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
target_link_libraries(tst_attachmenttransfer PRIVATE Qt6::Network Qt6::Widgets)
# SocketManager is stubbed here, so its vtable and typeinfo, which come with
# its moc output, are not built; UBSan's vptr check needs the typeinfo. Off
# for this test alone, and a no-op in a build without sanitizers.
if(CMAKE_CXX_FLAGS MATCHES "-fsanitize=[^ ]*undefined")
    target_compile_options(tst_attachmenttransfer PRIVATE -fno-sanitize=vptr)
endif()
synapsys_add_test(tst_linkpreview ${CMAKE_SOURCE_DIR}/src/network/LinkPreviewFetcher.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LinkPreviewFetcher.h
        ${CMAKE_SOURCE_DIR}/src/utils/MessageMarkup.cpp)
target_link_libraries(tst_linkpreview PRIVATE Qt6::Network)
synapsys_add_test(tst_wallpaper ${CMAKE_SOURCE_DIR}/src/theme/Wallpaper.cpp ${CMAKE_SOURCE_DIR}/src/theme/Wallpaper.h
        ${CMAKE_SOURCE_DIR}/src/theme/ThemeColors.cpp ${CMAKE_SOURCE_DIR}/src/theme/ThemeColors.h
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
target_link_libraries(tst_wallpaper PRIVATE Qt6::Gui Qt6::Concurrent)
set_tests_properties(tst_wallpaper PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
synapsys_add_test(tst_pages
        ${CMAKE_SOURCE_DIR}/src/ui/pages/SettingsCard.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/SettingsCard.h ${CMAKE_SOURCE_DIR}/src/theme/DisplayPrefs.cpp ${CMAKE_SOURCE_DIR}/src/theme/Typography.cpp ${CMAKE_SOURCE_DIR}/src/theme/DisplayPrefs.h ${CMAKE_SOURCE_DIR}/src/ui/pages/Page.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/Page.h
        ${CMAKE_SOURCE_DIR}/src/ui/Icons.cpp ${CMAKE_SOURCE_DIR}/src/ui/Icons.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/PageStack.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/PageStack.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/Overlay.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/Overlay.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/OverlayMessages.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/OverlayMessages.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/SettingsPage.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/SettingsPage.h
        ${CMAKE_SOURCE_DIR}/src/ui/prompts/QtUserPrompts.cpp ${CMAKE_SOURCE_DIR}/src/ui/prompts/QtUserPrompts.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/LoginPage.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/LoginPage.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/loginPage.ui
        # Folded away in a narrow window, the servers open from a button, over a shade.
        ${CMAKE_SOURCE_DIR}/src/ui/PageShade.cpp ${CMAKE_SOURCE_DIR}/src/ui/PageShade.h
        ${CMAKE_SOURCE_DIR}/src/ui/CurrentPageStack.cpp ${CMAKE_SOURCE_DIR}/src/ui/CurrentPageStack.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Sidebar/PanelButton.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Sidebar/PanelButton.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/login/RegisterForm.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/login/RegisterForm.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/login/RecoveryForm.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/login/RecoveryForm.h
        # The recovery details as a step of making an account, in the login page.
        ${CMAKE_SOURCE_DIR}/src/ui/pages/login/RecoveryStep.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/login/RecoveryStep.h
        # Step 3: the Apoptosis Code, a generated one or the holder's own.
        ${CMAKE_SOURCE_DIR}/src/ui/pages/login/ApoptosisStep.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/login/ApoptosisStep.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/dialogs/OwnCodeDialog.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/dialogs/OwnCodeDialog.h
        ${CMAKE_SOURCE_DIR}/src/utils/ApoptosisCode.cpp ${CMAKE_SOURCE_DIR}/src/utils/ApoptosisCode.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/PasswordChecklist/PasswordChecklist.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/PasswordChecklist/PasswordChecklist.h
        ${CMAKE_SOURCE_DIR}/src/utils/PasswordPolicy.cpp ${CMAKE_SOURCE_DIR}/src/utils/PasswordPolicy.h
        ${CMAKE_SOURCE_DIR}/src/utils/Bip39.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/pages/RecoveryDetailsPage.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/RecoveryDetailsPage.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/InvitesSection.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/InvitesSection.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/MembersSection.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/MembersSection.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/TimeoutDialog.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/TimeoutDialog.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/delegates/MemberItemDelegate.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/delegates/MemberItemDelegate.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/FlowLayout/FlowLayout.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/FlowLayout/FlowRow.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/RolePill.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/RolePill.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/RolePicker.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/RolePicker.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/MemberCard.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/MemberCard.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/MemberCardView.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/MemberCardView.h
        ${CMAKE_SOURCE_DIR}/src/network/BlockedUsers.cpp ${CMAKE_SOURCE_DIR}/src/network/BlockedUsers.h
        ${CMAKE_SOURCE_DIR}/src/network/MemberNotes.cpp ${CMAKE_SOURCE_DIR}/src/network/MemberNotes.h
        ${CMAKE_SOURCE_DIR}/src/ui/Menu.cpp ${CMAKE_SOURCE_DIR}/src/ui/Menu.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Sidebar/PresenceMenu.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AvatarStore.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/models/AdminUserModel.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/models/AdminUserModel.h
        ${CMAKE_SOURCE_DIR}/src/utils/AvatarCache.cpp ${CMAKE_SOURCE_DIR}/src/ui/Avatars.cpp ${CMAKE_SOURCE_DIR}/src/utils/AvatarCache.h
        ${CMAKE_SOURCE_DIR}/src/utils/PictureMovie.cpp ${CMAKE_SOURCE_DIR}/src/utils/PictureMovie.h
        ${CMAKE_SOURCE_DIR}/src/utils/ImagePrep.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/Transitions.cpp
        ${CMAKE_SOURCE_DIR}/src/session/ClientSession.cpp ${CMAKE_SOURCE_DIR}/src/session/ClientSession.h
        # The recovery form checks account ids the way the vault does.
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmSessionStore.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DateTimeFormat.cpp
        ${CMAKE_SOURCE_DIR}/src/theme/ThemeColors.cpp ${CMAKE_SOURCE_DIR}/src/theme/ThemeColors.h
        ${CMAKE_SOURCE_DIR}/src/ui/PopupArea.cpp ${CMAKE_SOURCE_DIR}/src/ui/PopupArea.h
        # A voice channel's Voice tab, held until its settings are known.
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/VoiceChannelEditor.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/VoiceChannelEditor.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/ToggleSwitch/ToggleSwitch.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/elements/ToggleSwitch/ToggleSwitch.h)
target_link_libraries(tst_pages PRIVATE Qt6::Widgets Qt6::Concurrent Qt6::Svg)
set_tests_properties(tst_pages PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# The built translations, for the tests that read a sentence with a name in it.
add_dependencies(tst_pages SynapSYS_Client)
# The audit log section, read with the English strings.
synapsys_add_test(tst_auditlog
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/AuditLogSection.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/AuditLogSection.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/PermissionNames.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DateTimeFormat.cpp
        # The filters wrap in a narrow window.
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/FlowLayout/FlowLayout.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/FlowLayout/FlowRow.cpp
        # One settings card, names cut to fit, and an icon for the empty list.
        ${CMAKE_SOURCE_DIR}/src/ui/pages/SettingsCard.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/SettingsCard.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/ElidedLabel/ElidedLabel.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/Icons.cpp ${CMAKE_SOURCE_DIR}/src/theme/ThemeColors.cpp)
target_link_libraries(tst_auditlog PRIVATE Qt6::Widgets Qt6::Svg)
set_tests_properties(tst_auditlog PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# The built translations, so the test reads the real strings.
add_dependencies(tst_auditlog SynapSYS_Client)

# The server settings' channel tree, put in order with its arrows, and what it sends.
synapsys_add_test(tst_channellayout
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/ToggleSwitch/ToggleSwitch.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/elements/ToggleSwitch/ToggleSwitch.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/SettingsCard.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/SettingsCard.h ${CMAKE_SOURCE_DIR}/src/theme/DisplayPrefs.cpp ${CMAKE_SOURCE_DIR}/src/theme/Typography.cpp ${CMAKE_SOURCE_DIR}/src/theme/DisplayPrefs.h
        ${CMAKE_SOURCE_DIR}/src/ui/Icons.cpp ${CMAKE_SOURCE_DIR}/src/ui/Icons.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/ChannelsSection.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/ChannelsSection.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/VoiceChannelEditor.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/VoiceChannelEditor.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/channelsSection.ui
        ${CMAKE_SOURCE_DIR}/src/ui/components/views/ChannelTreeView.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/views/ChannelTreeView.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/delegates/ChannelItemDelegate.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/ChannelPermissionsPane.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/ChannelPermissionsPane.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/PermissionParts.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/PermissionParts.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/PrivateAccessBox.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/PrivateAccessBox.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/SubjectPicker.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/SubjectPicker.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/ChannelModerationEditor.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/ChannelModerationEditor.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/FlowLayout/FlowLayout.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/FlowLayout/FlowRow.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/RolePill.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/RolePill.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/RolePicker.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/RolePicker.h
        ${CMAKE_SOURCE_DIR}/src/utils/DateTimeFormat.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/PermissionNames.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/models/AdminUserModel.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/models/AdminUserModel.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/dialogs/CreateChannelDialog.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/dialogs/CreateChannelDialog.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/Overlay.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/Overlay.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/OverlayMessages.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/OverlayMessages.h
        ${CMAKE_SOURCE_DIR}/src/session/ClientSession.cpp ${CMAKE_SOURCE_DIR}/src/session/ClientSession.h
        ${CMAKE_SOURCE_DIR}/src/theme/ThemeColors.cpp ${CMAKE_SOURCE_DIR}/src/theme/ThemeColors.h
        ${CMAKE_SOURCE_DIR}/src/ui/PopupArea.cpp ${CMAKE_SOURCE_DIR}/src/ui/PopupArea.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/ElidedLabel/ElidedLabel.cpp)
target_link_libraries(tst_channellayout PRIVATE Qt6::Widgets Qt6::Svg)
set_tests_properties(tst_channellayout PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# A channel's or category's Permissions tab: the switches, the picker, moves, and what is sent.
synapsys_add_test(tst_channelpermissions
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/ToggleSwitch/ToggleSwitch.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/elements/ToggleSwitch/ToggleSwitch.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/SettingsCard.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/SettingsCard.h ${CMAKE_SOURCE_DIR}/src/theme/DisplayPrefs.cpp ${CMAKE_SOURCE_DIR}/src/theme/Typography.cpp ${CMAKE_SOURCE_DIR}/src/theme/DisplayPrefs.h
        ${CMAKE_SOURCE_DIR}/src/ui/Icons.cpp ${CMAKE_SOURCE_DIR}/src/ui/Icons.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/ChannelsSection.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/ChannelsSection.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/VoiceChannelEditor.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/VoiceChannelEditor.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/channelsSection.ui
        ${CMAKE_SOURCE_DIR}/src/ui/components/views/ChannelTreeView.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/views/ChannelTreeView.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/delegates/ChannelItemDelegate.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/ChannelPermissionsPane.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/ChannelPermissionsPane.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/PermissionParts.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/PermissionParts.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/PrivateAccessBox.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/PrivateAccessBox.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/SubjectPicker.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/SubjectPicker.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/ChannelModerationEditor.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/server/ChannelModerationEditor.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/FlowLayout/FlowLayout.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/FlowLayout/FlowRow.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/RolePill.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/RolePill.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/RolePicker.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/elements/MemberCard/RolePicker.h
        ${CMAKE_SOURCE_DIR}/src/utils/DateTimeFormat.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/pages/server/PermissionNames.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/models/AdminUserModel.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/models/AdminUserModel.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/dialogs/CreateChannelDialog.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/dialogs/CreateChannelDialog.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/Overlay.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/Overlay.h
        ${CMAKE_SOURCE_DIR}/src/ui/pages/OverlayMessages.cpp ${CMAKE_SOURCE_DIR}/src/ui/pages/OverlayMessages.h
        ${CMAKE_SOURCE_DIR}/src/session/ClientSession.cpp ${CMAKE_SOURCE_DIR}/src/session/ClientSession.h
        ${CMAKE_SOURCE_DIR}/src/theme/ThemeColors.cpp ${CMAKE_SOURCE_DIR}/src/theme/ThemeColors.h
        ${CMAKE_SOURCE_DIR}/src/ui/PopupArea.cpp ${CMAKE_SOURCE_DIR}/src/ui/PopupArea.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/elements/ElidedLabel/ElidedLabel.cpp)
target_link_libraries(tst_channelpermissions PRIVATE Qt6::Widgets Qt6::Svg)
set_tests_properties(tst_channelpermissions PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# The members list kept to who can see the open channel, groups and counts with it.
synapsys_add_test(tst_channelviewers
        ${CMAKE_SOURCE_DIR}/src/ui/components/models/ChannelViewersProxy.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/models/ChannelViewersProxy.h
        ${CMAKE_SOURCE_DIR}/src/network/BlockedUsers.cpp ${CMAKE_SOURCE_DIR}/src/network/BlockedUsers.h
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp   # BlockedUsers keeps unanswered addresses' blocks sealed (17g-7)
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/components/models/UsersTreeModel.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/models/UsersTreeModel.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/models/AdminUserModel.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/models/AdminUserModel.h)
target_link_libraries(tst_channelviewers PRIVATE Qt6::Gui)
synapsys_add_test(tst_markdownhighlighter ${CMAKE_SOURCE_DIR}/src/ui/components/elements/Markdown/MarkdownHighlighter.cpp)
target_link_libraries(tst_markdownhighlighter PRIVATE Qt6::Gui)
# LocalVault::dataDir goes through AppPaths, so anything linking the vault
# needs it too.
synapsys_add_test(tst_dmhistorystore   ${CMAKE_SOURCE_DIR}/src/network/DmHistoryStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmSessionStore.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
synapsys_add_test(tst_personalnotes    ${CMAKE_SOURCE_DIR}/src/network/PersonalNotes.cpp
        ${CMAKE_SOURCE_DIR}/src/network/PersonalNotes.h
        ${CMAKE_SOURCE_DIR}/src/utils/NotebookMarkdown.cpp
        ${CMAKE_SOURCE_DIR}/src/network/PersonalCalendar.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/IcsExport.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/IcsImport.cpp
        ${CMAKE_SOURCE_DIR}/src/network/PersonalCalendar.h
        ${CMAKE_SOURCE_DIR}/src/utils/NoteFiles.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/MessageMarkup.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AttachmentCrypto.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/FileCrypto.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmHistoryStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmSessionStore.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
# A note's source picture is checked by its PNG header (QImageReader).
target_link_libraries(tst_personalnotes PRIVATE Qt6::Gui)
synapsys_add_test(tst_localvault       ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppLockSettings.cpp
        ${CMAKE_SOURCE_DIR}/src/network/KnownAccounts.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmIdentityService.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmSessionStore.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
# Sealing every file again under a new master key (17c).
synapsys_add_test(tst_vaultrotation    ${CMAKE_SOURCE_DIR}/src/network/VaultRotation.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmHistoryStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmSessionStore.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
target_link_libraries(tst_vaultrotation PRIVATE Qt6::Concurrent)
synapsys_add_test(tst_giffavorites     ${CMAKE_SOURCE_DIR}/src/network/GifFavorites.cpp
        ${CMAKE_SOURCE_DIR}/src/network/GifFavorites.h
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
# Favourite channels: the sealed list, and the section above the channel list.
synapsys_add_test(tst_favouritechannels ${CMAKE_SOURCE_DIR}/src/network/FavouriteChannels.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/Icons.cpp ${CMAKE_SOURCE_DIR}/src/ui/Icons.h
        ${CMAKE_SOURCE_DIR}/src/network/FavouriteChannels.h
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp
        ${CMAKE_SOURCE_DIR}/src/controllers/FavouritesController.cpp ${CMAKE_SOURCE_DIR}/src/controllers/FavouritesController.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/views/ChannelTreeView.cpp ${CMAKE_SOURCE_DIR}/src/ui/components/views/ChannelTreeView.h
        ${CMAKE_SOURCE_DIR}/src/ui/components/delegates/ChannelItemDelegate.cpp
        ${CMAKE_SOURCE_DIR}/src/theme/DisplayPrefs.cpp ${CMAKE_SOURCE_DIR}/src/theme/Typography.cpp ${CMAKE_SOURCE_DIR}/src/theme/DisplayPrefs.h
        ${CMAKE_SOURCE_DIR}/src/theme/ThemeColors.cpp ${CMAKE_SOURCE_DIR}/src/theme/ThemeColors.h)
target_link_libraries(tst_favouritechannels PRIVATE Qt6::Widgets Qt6::Svg)
set_tests_properties(tst_favouritechannels PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
synapsys_add_test(tst_notifysettings ${CMAKE_SOURCE_DIR}/src/network/NotifySettings.cpp ${CMAKE_SOURCE_DIR}/src/network/NotifySettings.h
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
synapsys_add_test(tst_savedmessages ${CMAKE_SOURCE_DIR}/src/network/SavedMessages.cpp ${CMAKE_SOURCE_DIR}/src/network/SavedMessages.h
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
synapsys_add_test(tst_blockedusers ${CMAKE_SOURCE_DIR}/src/network/BlockedUsers.cpp ${CMAKE_SOURCE_DIR}/src/network/BlockedUsers.h
        ${CMAKE_SOURCE_DIR}/src/network/MemberNotes.cpp ${CMAKE_SOURCE_DIR}/src/network/MemberNotes.h
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
# The stores that keep a copy of the master key all get the rotated one (P01).
synapsys_add_test(tst_masterkeyholders ${CMAKE_SOURCE_DIR}/src/network/MasterKeyHolders.cpp ${CMAKE_SOURCE_DIR}/src/network/MasterKeyHolders.h
        ${CMAKE_SOURCE_DIR}/src/network/BlockedUsers.cpp ${CMAKE_SOURCE_DIR}/src/network/BlockedUsers.h
        ${CMAKE_SOURCE_DIR}/src/network/PlexusPeersStore.cpp ${CMAKE_SOURCE_DIR}/src/network/PlexusPeersStore.h
        ${CMAKE_SOURCE_DIR}/src/network/MemberNotes.cpp ${CMAKE_SOURCE_DIR}/src/network/MemberNotes.h
        ${CMAKE_SOURCE_DIR}/src/network/GifFavorites.cpp ${CMAKE_SOURCE_DIR}/src/network/GifFavorites.h
        ${CMAKE_SOURCE_DIR}/src/network/FavouriteChannels.cpp ${CMAKE_SOURCE_DIR}/src/network/FavouriteChannels.h
        ${CMAKE_SOURCE_DIR}/src/network/NotifySettings.cpp ${CMAKE_SOURCE_DIR}/src/network/NotifySettings.h
        ${CMAKE_SOURCE_DIR}/src/network/SavedMessages.cpp ${CMAKE_SOURCE_DIR}/src/network/SavedMessages.h
        ${CMAKE_SOURCE_DIR}/src/network/FirstContactStore.cpp ${CMAKE_SOURCE_DIR}/src/network/FirstContactStore.h
        ${CMAKE_SOURCE_DIR}/src/network/KeyLogStore.cpp ${CMAKE_SOURCE_DIR}/src/network/KeyLogStore.h
        ${CMAKE_SOURCE_DIR}/src/network/DmHistoryStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmSessionStore.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
target_compile_definitions(tst_masterkeyholders PRIVATE SYNAPSYS_CLIENT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
synapsys_add_test(tst_dmsessioncache   ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmSessionStore.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
synapsys_add_test(tst_dmunreadstore    ${CMAKE_SOURCE_DIR}/src/network/DmUnreadStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmSessionStore.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
synapsys_add_test(tst_readstatestore   ${CMAKE_SOURCE_DIR}/src/network/ReadStateStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmSessionStore.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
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
    foreach(part apoptosis accounts channels calls chat roles dms media search sessions reflexes reflex_forms logins integrity sync plexus plexus_dm plexus_dm3 plexus_call plexus_hub plexus_hub2 plexus_hub3 plexus_hub4 plexus_hub5 friends)
        set(name tst_protocol_${part})
        synapsys_add_test(${name} support/ProtocolCase.h
                          ${CMAKE_SOURCE_DIR}/src/utils/FileCrypto.cpp ${CMAKE_SOURCE_DIR}/src/utils/NCCrypt.cpp
                          ${CMAKE_SOURCE_DIR}/src/utils/TemplateImport.cpp)
        target_link_libraries(${name} PRIVATE Qt6::Network Qt6::Sql)
        target_compile_definitions(${name} PRIVATE
                SYNAPSYS_CLIENT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
        set_tests_properties(${name} PROPERTIES TIMEOUT 600 LABELS protocol)
    endforeach()

    # The client's own connection code against a real server: every source
    # of the application but its entry point, built as the application is.
    file(GLOB_RECURSE SYNAPSYS_CLIENT_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/*.cpp")
    list(FILTER SYNAPSYS_CLIENT_SOURCES EXCLUDE REGEX "/src/main\\.cpp$")
    # The call engine comes as its library, as it does to the application.
    list(FILTER SYNAPSYS_CLIENT_SOURCES EXCLUDE REGEX "/src/voice/engine/")
    # The headers too, so a class declared and moc'd in a header alone is built.
    file(GLOB_RECURSE SYNAPSYS_CLIENT_HEADERS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/*.h")
    list(FILTER SYNAPSYS_CLIENT_HEADERS EXCLUDE REGEX "/src/voice/engine/")
    file(GLOB_RECURSE SYNAPSYS_CLIENT_FORMS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/*.ui")
    synapsys_add_test(tst_clientflows ${SYNAPSYS_CLIENT_SOURCES} ${SYNAPSYS_CLIENT_HEADERS}
            ${SYNAPSYS_CLIENT_FORMS} ${CMAKE_SOURCE_DIR}/resources.qrc)
    target_include_directories(tst_clientflows PRIVATE
            ${CMAKE_SOURCE_DIR}/src/ui/components
            ${CMAKE_BINARY_DIR})
    target_compile_definitions(tst_clientflows PRIVATE SYNAPSYS_VERSION="${PROJECT_VERSION}"
            SYNAPSYS_CLIENT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    target_link_libraries(tst_clientflows PRIVATE
            Qt6::Gui Qt6::Network Qt6::Widgets Qt6::Svg Qt6::Concurrent
            Qt6::Multimedia Qt6::MultimediaWidgets Qt6::Sql microtex qrcodegen synapsys_voice_engine)
    if(TARGET Qt6::DBus)
        target_link_libraries(tst_clientflows PRIVATE Qt6::DBus)
        target_compile_definitions(tst_clientflows PRIVATE SYNAPSYS_HAVE_QTDBUS=1)
    endif()
    if(APPLE)
        target_link_libraries(tst_clientflows PRIVATE "-framework ApplicationServices")
    endif()
    # Alone: its key derivations run out of time beside the protocol parts' servers.
    set_tests_properties(tst_clientflows PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)

    # The message list as the application draws it: what its delegate keeps
    # between layouts, and what lays a row out again. Offscreen, no server.
    synapsys_add_test(tst_messagelist ${SYNAPSYS_CLIENT_SOURCES} ${SYNAPSYS_CLIENT_HEADERS}
            ${SYNAPSYS_CLIENT_FORMS} ${CMAKE_SOURCE_DIR}/resources.qrc)
    target_include_directories(tst_messagelist PRIVATE
            ${CMAKE_SOURCE_DIR}/src/ui/components
            ${CMAKE_BINARY_DIR})
    target_compile_definitions(tst_messagelist PRIVATE SYNAPSYS_VERSION="${PROJECT_VERSION}"
            SYNAPSYS_CLIENT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    target_link_libraries(tst_messagelist PRIVATE
            Qt6::Gui Qt6::Network Qt6::Widgets Qt6::Svg Qt6::Concurrent
            Qt6::Multimedia Qt6::MultimediaWidgets Qt6::Sql microtex qrcodegen synapsys_voice_engine)
    if(TARGET Qt6::DBus)
        target_link_libraries(tst_messagelist PRIVATE Qt6::DBus)
        target_compile_definitions(tst_messagelist PRIVATE SYNAPSYS_HAVE_QTDBUS=1)
    endif()
    if(APPLE)
        target_link_libraries(tst_messagelist PRIVATE "-framework ApplicationServices")
    endif()
    set_tests_properties(tst_messagelist PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(SYNAPSYS_VOICE)
        livekit_deploy_runtime(tst_clientflows tst_messagelist)
    endif()
else()
    message(STATUS "Qt6 Network/Sql not found - skipping the protocol integration test")
endif()

synapsys_add_test(tst_dmpeeridentity   ${CMAKE_SOURCE_DIR}/src/network/DmPeerIdentityStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
# First contact (17b-1): contact links, fingerprints, safety words, the verified-only gate; the QR code.
synapsys_add_test(tst_contactlink      ${CMAKE_SOURCE_DIR}/src/network/ContactLink.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/SingleInstance.cpp ${CMAKE_SOURCE_DIR}/src/utils/SingleInstance.h
        ${CMAKE_SOURCE_DIR}/src/network/ServerAddress.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/Bip39.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmPeerIdentityStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
target_link_libraries(tst_contactlink PRIVATE Qt6::Network)
synapsys_add_test(tst_qrcodegen)
# The key log (17b-2): the server's tree vectors, proofs in frames, signed heads, gossip, what the store keeps.
synapsys_add_test(tst_keylog           ${CMAKE_SOURCE_DIR}/src/network/KeyLogStore.cpp ${CMAKE_SOURCE_DIR}/src/network/KeyLogStore.h
        ${CMAKE_SOURCE_DIR}/src/network/DeviceList.cpp      # a list as a linked server's answer carries it (17g-2a)
        ${CMAKE_SOURCE_DIR}/src/network/DmPeerIdentityStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
target_link_libraries(tst_qrcodegen PRIVATE qrcodegen)
# Plexus DMs (17g-2a): the store key of a linked server's person, the stores keyed by peer, the linked servers.
synapsys_add_test(tst_plexusdm         ${CMAKE_SOURCE_DIR}/src/network/PlexusPeersStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/FirstContactStore.cpp ${CMAKE_SOURCE_DIR}/src/network/FirstContactStore.h
        ${CMAKE_SOURCE_DIR}/src/network/PlexusPeersStore.h
        ${CMAKE_SOURCE_DIR}/src/network/DmConversationState.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmSessionStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmPeerIdentityStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DeviceList.cpp
        ${CMAKE_SOURCE_DIR}/src/network/BlockedUsers.cpp ${CMAKE_SOURCE_DIR}/src/network/BlockedUsers.h
        ${CMAKE_SOURCE_DIR}/src/network/SyncEntry.cpp
        ${CMAKE_SOURCE_DIR}/src/network/SyncCrypto.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/DmRatchet.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
# Cross-server DM screens (17g-2b): the To field, found and not found alike, state lines, Requests cards, peer heads.
synapsys_add_test(tst_plexusui         ${CMAKE_SOURCE_DIR}/src/network/DeviceList.cpp
        ${CMAKE_SOURCE_DIR}/src/network/DmPeerIdentityStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
# Files, profiles, blocks and endings with linked servers' people (17g-3a): parked ids, markup rewrite, caps, stores.
synapsys_add_test(tst_plexuspeople     ${CMAKE_SOURCE_DIR}/src/network/PlexusPeersStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/PlexusPeersStore.h
        ${CMAKE_SOURCE_DIR}/src/network/BlockedUsers.cpp ${CMAKE_SOURCE_DIR}/src/network/BlockedUsers.h
        ${CMAKE_SOURCE_DIR}/src/utils/MessageMarkup.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
# Plexus Hub on the client (17g-5): the shared signing vectors, card and post checks per D5, frames, the waiting store.
synapsys_add_test(tst_hub              ${CMAKE_SOURCE_DIR}/src/controllers/hub/HubWire.cpp
        ${CMAKE_SOURCE_DIR}/src/controllers/hub/HubStore.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/MessageMarkup.cpp
        ${CMAKE_SOURCE_DIR}/src/controllers/hub/HubController.cpp ${CMAKE_SOURCE_DIR}/src/controllers/hub/HubController.h
        ${CMAKE_SOURCE_DIR}/src/network/PlexusPeersStore.cpp ${CMAKE_SOURCE_DIR}/src/network/PlexusPeersStore.h
        ${CMAKE_SOURCE_DIR}/src/utils/AvatarStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
# What the avatar store keeps, how large, and who may read it.
synapsys_add_test(tst_avatarstore ${CMAKE_SOURCE_DIR}/src/utils/AvatarStore.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
# Which received videos are handed to the player, and what it is told they are.
synapsys_add_test(tst_videosniff)       # header-only
# Which received sounds are handed to the player, what it is told they are, and that tags are cut off; fuzzed.
synapsys_add_test(tst_audiosniff ${CMAKE_SOURCE_DIR}/src/utils/AudioSource.cpp ${CMAKE_SOURCE_DIR}/src/utils/AudioSource.h)
# Names on one line: controls, separators and invisible characters, cut by code point.
synapsys_add_test(tst_textsanitize)     # header-only
target_link_libraries(tst_textsanitize PRIVATE Qt6::Gui)
# How theme files are read: no QSettings, no @Variant, nothing too large.
synapsys_add_test(tst_themefile ${CMAKE_SOURCE_DIR}/src/theme/DisplayPrefs.cpp ${CMAKE_SOURCE_DIR}/src/theme/Typography.cpp ${CMAKE_SOURCE_DIR}/src/theme/DisplayPrefs.h ${CMAKE_SOURCE_DIR}/src/theme/ThemeManager.cpp ${CMAKE_SOURCE_DIR}/src/theme/ThemeManager.h
        ${CMAKE_SOURCE_DIR}/src/theme/ThemeColors.cpp ${CMAKE_SOURCE_DIR}/src/theme/ThemeColors.h
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
target_link_libraries(tst_themefile PRIVATE Qt6::Widgets)
set_tests_properties(tst_themefile PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
synapsys_add_test(tst_secureprotocol)   # header-only
synapsys_add_test(tst_logincredential)  # header-only
synapsys_add_test(tst_role)             # header-only
synapsys_add_test(tst_voicegate)        # header-only
synapsys_add_test(tst_screencrop)       # header-only
synapsys_add_test(tst_trackpermissions) # header-only
synapsys_add_test(tst_voicetunnel       ${CMAKE_SOURCE_DIR}/src/voice/VoiceTunnel.cpp)
target_link_libraries(tst_voicetunnel PRIVATE Qt6::Network)
synapsys_add_test(tst_voicesettings     ${CMAKE_SOURCE_DIR}/src/voice/VoiceSettings.cpp)
target_link_libraries(tst_voicesettings PRIVATE Qt6::Multimedia)
synapsys_add_test(tst_cards)            # header-only
synapsys_add_test(tst_dmhistorymode)    # header-only
synapsys_add_test(tst_dmcontrol)        # header-only
synapsys_add_test(tst_friends          ${CMAKE_SOURCE_DIR}/src/controllers/friends/FriendsStore.cpp   # 17h: markers, record, merge, limits, presence
        ${CMAKE_SOURCE_DIR}/src/network/SyncEntry.cpp ${CMAKE_SOURCE_DIR}/src/network/SyncCrypto.cpp
        ${CMAKE_SOURCE_DIR}/src/network/ContactLink.cpp ${CMAKE_SOURCE_DIR}/src/network/ServerAddress.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/Bip39.cpp)
target_link_libraries(tst_friends PRIVATE Qt6::Network)
synapsys_add_test(tst_dmwire           ${CMAKE_SOURCE_DIR}/src/network/DeviceList.cpp   # the v54 DM frames (DmWire.h)
        ${CMAKE_SOURCE_DIR}/src/network/DmPeerIdentityStore.cpp
        ${CMAKE_SOURCE_DIR}/src/network/LocalVault.cpp
        ${CMAKE_SOURCE_DIR}/src/utils/AppPaths.cpp)
# What may be a reaction, a server emoji's name and token, and a message's reactions.
synapsys_add_test(tst_expressions)      # header-only
target_compile_definitions(tst_expressions PRIVATE SYNAPSYS_CLIENT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
synapsys_add_test(tst_presence)        # header-only
