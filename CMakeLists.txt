cmake_minimum_required(VERSION 3.16)
project(SynapSYS_Client LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_INCLUDE_CURRENT_DIR ON)

add_compile_options(-O2 -Wall -Wextra -Wpedantic -fstack-protector-strong -D_FORTIFY_SOURCE=2)
add_link_options(-Wl,-z,relro,-z,now)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Widgets Svg)

set(SOURCES
        src/main.cpp
        src/ui/MainWindow.cpp
        src/ui/components/dialogs/EditProfileDialog.cpp
        src/ui/components/dialogs/RegistrationSuccessDialog.cpp
        src/network/NetworkUtils.cpp
        src/model/qt/UiMessageModel.cpp
        src/controllers/MessageController.cpp
        src/network/SocketManager.cpp
        src/ui/components/dialogs/ChannelManagerDialog.cpp
        src/ui/components/DynQTextEdit.cpp
        src/ui/components/UiMessageView.cpp
        src/ui/components/UiMessageDelegate.cpp
        src/ui/components/dialogs/RegisterDialog.cpp
        src/controllers/UiController.cpp
        src/ui/components/floatingElements/EmojiPicker/EmojiPicker.cpp
        src/App.cpp
        src/ui/components/dialogs/RecoveryDialog.cpp
        src/controllers/EventController.cpp
        src/controllers/AppController.cpp
        src/model/qt/EmojiModel.cpp
        src/ui/components/floatingElements/EmojiPicker/EmojiFilterProxy.cpp
        src/ui/components/floatingElements/EmojiPicker/EmojiDelegate.cpp
        src/ui/components/CenteredIconTabBar.cpp
        src/ui/components/floatingElements/EmojiPicker/EmojiShortcodeMap.cpp
        src/ui/components/floatingElements/EmojiPicker/EmojiTextUtils.cpp
        src/ui/components/dialogs/ImageCropDialog.cpp
        src/ui/components/ChannelTreeView.cpp
        src/model/qt/AdminUserModel.cpp
        src/ui/components/dialogs/ManageUsersDialog.cpp
        src/ui/components/ServerCardDelegate.cpp
        src/model/qt/UsersTreeModel.cpp
        src/ui/components/UsersItemDelegate.cpp
        src/ui/components/UsersTreeView.cpp
)

set(HEADERS
        src/ui/MainWindow.h
        src/model/User.h
        src/model/Message.h
        src/ui/components/dialogs/EditProfileDialog.h
        src/ui/components/dialogs/RegistrationSuccessDialog.h
        src/utils/AuthUtils.h
        src/utils/CoreUtils.h
        src/utils/dotenv.h
        src/utils/ImageUtils.h
        src/utils/NCCrypt.h
        src/network/SecureLayer.h
        src/network/SecureProtocol.h
        src/model/qt/UiMessageModel.h
        src/network/SocketManager.h
        src/network/NetworkUtils.h
        src/controllers/MessageController.h
        src/ui/components/dialogs/ChannelManagerDialog.h
        src/ui/components/ChannelTreeView.h
        src/controllers/UiController.h
        src/ui/components/DynQTextEdit.h
        src/ui/components/UiMessageView.h
        src/ui/components/UiMessageDelegate.h
        src/ui/components/dialogs/RegisterDialog.h
        src/ui/components/floatingElements/EmojiPicker/EmojiPicker.h
        src/App.h
        src/utils/Bip39.h
        src/ui/components/dialogs/RecoveryDialog.h
        src/controllers/EventController.h
        src/controllers/AppController.h
        src/model/qt/EmojiModel.h
        src/ui/components/floatingElements/EmojiPicker/EmojiFont.h
        src/ui/components/floatingElements/EmojiPicker/EmojiFilterProxy.h
        src/ui/components/floatingElements/EmojiPicker/EmojiDelegate.h
        src/ui/components/floatingElements/EmojiPicker/EmojiShortcodeMap.h
        src/ui/components/CenteredIconTabBar.h
        src/ui/components/floatingElements/EmojiPicker/EmojiTextUtils.h
        src/ui/components/dialogs/ImageCropDialog.h
        src/model/qt/AdminUserModel.h
        src/ui/components/dialogs/ManageUsersDialog.h
        src/model/Role.h
        src/network/PinnedIdentity.h
        src/network/ServerTrustStore.h
        src/network/IdentityFingerprint.h
        src/model/SavedServer.h
        src/network/ServerManager.h
        src/ui/components/dialogs/AddServerDialog.h
        src/model/qt/ServerListModel.h
        src/ui/components/ServerCardDelegate.h
        src/ui/components/UsersTreeView.h
        src/ui/components/UsersItemDelegate.h
        src/model/qt/UsersTreeModel.h
)


set(FORMS
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/mainwindow.ui
        src/ui/components/dialogs/editProfileDialog.ui
        src/ui/components/dialogs/channelManagerDialog.ui
)

set(RESOURCES
        resources.qrc
)

set(TRANSLATIONS
        lang/client_en_US.ts
)

set(QM_FILES "")
foreach(TS_FILE ${TRANSLATIONS})
    get_filename_component(TS_NAME ${TS_FILE} NAME_WE)
    set(QM_FILE "${CMAKE_CURRENT_BINARY_DIR}/${TS_NAME}.qm")
    list(APPEND QM_FILES ${QM_FILE})

    add_custom_command(
            OUTPUT ${QM_FILE}
            COMMAND lrelease ${CMAKE_SOURCE_DIR}/${TS_FILE} -qm ${QM_FILE}
            DEPENDS ${CMAKE_SOURCE_DIR}/${TS_FILE}
            COMMENT "Compiling translation ${TS_FILE}"
    )
endforeach()

add_custom_target(Translations ALL DEPENDS ${QM_FILES})

set(CMAKE_AUTOUIC_SEARCH_PATHS
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ui
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/components
)

qt_add_executable(SynapSYS_Client
        ${SOURCES}
        ${HEADERS}
        ${FORMS}
        ${RESOURCES}
)

add_dependencies(SynapSYS_Client Translations)

foreach(QM_FILE ${QM_FILES})
    add_custom_command(TARGET SynapSYS_Client POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy ${QM_FILE} $<TARGET_FILE_DIR:SynapSYS_Client>
            COMMENT "Copying ${QM_FILE} to output directory"
    )
endforeach()

target_include_directories(SynapSYS_Client PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/components
        ${CMAKE_CURRENT_BINARY_DIR}
)

target_link_libraries(SynapSYS_Client PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Network
        Qt6::Widgets
        Qt6::Svg
        sodium
)

# Copy assets
if(WIN32)
    add_custom_command(TARGET SynapSYS_Client POST_BUILD
            COMMAND xcopy /E /I /Y "${CMAKE_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:SynapSYS_Client>/assets" > nul
            COMMENT "Copying assets (Windows)"
    )
else()
    add_custom_command(TARGET SynapSYS_Client POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/assets
            $<TARGET_FILE_DIR:SynapSYS_Client>/assets
            COMMENT "Copying assets"
    )
endif()