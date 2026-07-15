.
├── CMakeLists.txt
├── lang
│   └── client_en_US.ts
├── resources.qrc
└── src
    ├── App.cpp
    ├── App.h
    ├── controllers
    │   ├── AppController.cpp
    │   ├── AppController.h
    │   ├── ConfigController.cpp
    │   ├── ConfigController.h
    │   ├── EventController.cpp
    │   ├── EventController.h
    │   ├── MessageController.cpp
    │   ├── MessageController.h
    │   ├── UiController.cpp
    │   └── UiController.h
    ├── main.cpp
    ├── model
    │   ├── Message.h
    │   └── User.h
    ├── network
    │   ├── NetworkUtils.cpp
    │   ├── NetworkUtils.h
    │   ├── SecureLayer.h
    │   ├── SecureProtocol.h
    │   ├── SocketManager.cpp
    │   └── SocketManager.h
    ├── ui
    │   ├── ChannelManagerDialog.cpp
    │   ├── ChannelManagerDialog.h
    │   ├── channelManagerDialog.ui
    │   ├── components
    │   │   ├── ChannelTreeView.h
    │   │   ├── DynQTextEdit.cpp
    │   │   ├── DynQTextEdit.h
    │   │   ├── UiMessageDelegate.cpp
    │   │   ├── UiMessageDelegate.h
    │   │   ├── UiMessageModel.cpp
    │   │   ├── UiMessageModel.h
    │   │   ├── UiMessageView.cpp
    │   │   └── UiMessageView.h
    │   ├── EditProfileDialog.cpp
    │   ├── EditProfileDialog.h
    │   ├── editProfileDialog.ui
    │   ├── EmojiPicker.cpp
    │   ├── EmojiPicker.h
    │   ├── MainWindow.cpp
    │   ├── MainWindow.h
    │   ├── mainwindow.ui
    │   ├── RecoveryDialog.cpp
    │   ├── RecoveryDialog.h
    │   ├── RegisterDialog.cpp
    │   ├── RegisterDialog.h
    │   ├── RegistrationSuccessDialog.cpp
    │   └── RegistrationSuccessDialog.h
    └── utils
        ├── AuthUtils.h
        ├── Bip39.h
        ├── CoreUtils.h
        ├── dotenv.h
        └── ImageUtils.h