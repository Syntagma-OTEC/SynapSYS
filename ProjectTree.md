.
├── assets
│   ├── emojis.json
│   ├── icon.png
│   ├── nervdark.qss
│   ├── NotoColorEmoji-Regular.ttf
│   └── smile.svg
├── CMakeLists.txt
├── lang
│   └── client_en_US.ts
├── ProjectTree.md
├── resources.qrc
└── src
├── App.cpp
├── App.h
├── controllers
│   ├── AppController.cpp
│   ├── AppController.h
│   ├── ConfigController.cpp
│   ├── ConfigController.h
│   ├── EventController.cpp
│   ├── EventController.h
│   ├── MessageController.cpp
│   ├── MessageController.h
│   ├── UiController.cpp
│   └── UiController.h
├── main.cpp
├── model
│   ├── Message.h
│   └── User.h
├── network
│   ├── NetworkUtils.cpp
│   ├── NetworkUtils.h
│   ├── SecureLayer.h
│   ├── SecureProtocol.h
│   ├── SocketManager.cpp
│   └── SocketManager.h
├── ui
│   ├── components
│   │   ├── CenteredIconTabBar.cpp
│   │   ├── CenteredIconTabBar.h
│   │   ├── ChannelTreeView.h
│   │   ├── dialogs
│   │   │   ├── ChannelManagerDialog.cpp
│   │   │   ├── ChannelManagerDialog.h
│   │   │   ├── channelManagerDialog.ui
│   │   │   ├── EditProfileDialog.cpp
│   │   │   ├── EditProfileDialog.h
│   │   │   ├── editProfileDialog.ui
│   │   │   ├── RecoveryDialog.cpp
│   │   │   ├── RecoveryDialog.h
│   │   │   ├── RegisterDialog.cpp
│   │   │   ├── RegisterDialog.h
│   │   │   ├── RegistrationSuccessDialog.cpp
│   │   │   └── RegistrationSuccessDialog.h
│   │   ├── DynQTextEdit.cpp
│   │   ├── DynQTextEdit.h
│   │   ├── floatingElements
│   │   │   └── EmojiPicker
│   │   │       ├── EmojiDelegate.cpp
│   │   │       ├── EmojiDelegate.h
│   │   │       ├── EmojiFilterProxy.cpp
│   │   │       ├── EmojiFilterProxy.h
│   │   │       ├── EmojiFont.h
│   │   │       ├── EmojiModel.cpp
│   │   │       ├── EmojiModel.h
│   │   │       ├── EmojiPicker.cpp
│   │   │       ├── EmojiPicker.h
│   │   │       ├── EmojiShortcodeMap.cpp
│   │   │       ├── EmojiShortcodeMap.h
│   │   │       ├── EmojiTextUtils.cpp
│   │   │       └── EmojiTextUtils.h
│   │   ├── UiMessageDelegate.cpp
│   │   ├── UiMessageDelegate.h
│   │   ├── UiMessageModel.cpp
│   │   ├── UiMessageModel.h
│   │   ├── UiMessageView.cpp
│   │   └── UiMessageView.h
│   ├── MainWindow.cpp
│   ├── MainWindow.h
│   └── mainwindow.ui
└── utils
    ├── AuthUtils.h
    ├── Bip39.h
    ├── CoreUtils.h
    ├── dotenv.h
    ├── ImageUtils.h
    └── NCCrypt.h