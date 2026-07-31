## Project reference: what lives where

Handy to paste into a new chat for context. Covers the security/auth/server
layer specifically, not the whole codebase (UI, DB, message handling etc.
aren't detailed here).

### Server side

**`Server.h` / `Server.cpp`**
The main server process. Owns the listening socket, the accept loop, and
holds the long-lived singletons: `ServerIdentity` (signing key) and
`InviteCodeService` (invite codes), both created once at startup and handed
down to every client connection. Prints the server's identity fingerprint
to the console log on boot so it can be eyeball-matched against what
clients see.

**`ClientTask.h`**
Thin `QRunnable` wrapper, one per connected client, run on the thread pool.
Just carries pointers/refs (message handler, user DB, server state, server
identity, invite service) into `handleClient`.

**`ClientController.h` / `ClientController.cpp`**
The actual per-client connection loop (`handleClient`). Does the handshake:
reads the client's ephemeral pubkey + nonce, does X25519 key exchange,
signs `nonce + ephemeralPubkey + serverName` with the server's Ed25519
identity key, sends back the signed ack. After handshake, loops reading
encrypted requests and dispatching them by magic number to
`CommandController`.

**`CommandController.h` / `CommandController.cpp`**
Where actual commands get handled: login, register (now invite-gated),
chat send, message edit/delete, channel updates, account recovery, admin
user-management actions. This is the business logic layer, one function per
`MAGIC_*` protocol message.

**`ServerIdentity.h`**
Server's long-term Ed25519 signing identity. Loads a seed from
`SERVER_IDENTITY_SEED_B64` in `.env`, derives the actual keypair, exposes
`sign()` and `publicKeyBytes()`. Wipes the private key on destruction.

**`IdentityFingerprint.h`**
Tiny shared helper, turns a raw Ed25519 pubkey into a human-readable
fingerprint string (`a1b2:c3d4:...`). Used by both server (startup log) and
client (trust prompts). Deliberately dependency-free so the server binary
doesn't need to know the client's trust-store code exists.

**`InviteCodeService.h`**
Generates and validates single-use registration invite codes with expiry.
File-backed (`invite_codes.json`). `/invite` console command generates a
code; `handleRegister` calls `validateAndConsume` before creating any
account.

**`ServerState.h`**
Shared struct: connected clients, sockets, per-client `SecureLayer`
instances (keyed by socket, `shared_ptr`), the shutdown flag, mutex for
thread-safe access from multiple client threads at once.

**`ConsoleController.h` / `.cpp`**
The ncurses TUI admin console. Log pane, command list, input line.
Commands: `/shutdown`, `/clients`, `/kick`, `/broadcast`, `/invite`,
`/help`. UTF-8 safe (Cyrillic/German won't split mid-character on
backspace or line wrapping).

### Client side

**`SocketManager.h` / `.cpp`**
The client's connection brain. Does the handshake from the client side:
generates ephemeral X25519 keypair + random nonce, sends both, verifies the
server's signed response against the presented identity key, checks that
key against the local trust store (TOFU: first-time = ask user, known = must
match, mismatch = hard refuse). Handles login, register (now with invite
code), message sending, profile updates, recovery flows. Emits Qt signals
for basically everything (`loginSuccessful`, `registerFailed`,
`newServerIdentityDiscovered`, `serverIdentityChanged`, etc).

**`SecureLayer.h`**
The actual crypto workhorse, used identically on both client and server.
Does the X25519 DH, derives the AEAD session key via BLAKE2b, encrypts
and decrypts with ChaCha20-Poly1305-IETF. Wipes key material on
destruction, non-copyable (move-only) so key material can't get silently
duplicated.

**`SecureProtocol.h`**
Wire format: magic numbers for every request/response type
(`MAGIC_LOGIN`, `MAGIC_CHAT_SEND`, etc.), the packet header struct
(magic, status, body size, encryption flags, AEAD nonce), and
serialize/deserialize logic for framing messages over the raw TCP stream.

**`ServerTrustStore.h`**
Client's local "known_hosts" equivalent (`known_servers.json`). Maps a
saved server's id → its pinned Ed25519 identity pubkey. This is what makes
the "server identity changed, refusing to connect" warning possible.

**`ServerManager.h`**
Client's saved-servers list (`saved_servers.json`). Each entry: a
client-generated UUID (independent of the identity key on purpose), the
server's self-reported name, host, port. Powers the login page's server
dropdown.

**`SavedServer.h`**
Just the plain struct: `id`, `name`, `host`, `port`. Used by `ServerManager`.

**`AddServerDialog.h`**
Small dialog, host + port only (no name field, since the server tells you
its own name on first connect). Triggers a probe-only handshake connection
when submitted.

**`AppController.cpp`**
Glue layer between UI and everything above. Handles login/register button
clicks, wires up the trust-prompt dialogs (new server discovered / identity
changed), populates the server dropdown, routes messages between
`SocketManager` and the UI models.

**`RegisterDialog.h` / `.cpp`**
Registration form: username, password, invite code. Client-side validation
before it's even allowed to hit "register."

**`mainwindow.ui`**
Login page has `comboServers` (saved server dropdown) + `btnAddServer`
next to the username/password fields.

## Project Tree
Client
├── assets
│   ├── dark.qss
│   ├── emojis.json
│   ├── icon.png
│   ├── icon.png~
│   └── smile.svg
├── BUILD.md
├── cmake
│   ├── FindSodium.cmake
│   ├── Packaging.cmake
│   └── toolchain-mingw-w64.cmake
├── CMakeLists.txt
├── CMakePresets.json
├── dev_uninstall.sh
├── lang
│   ├── client_de_DE.ts
│   └── client_en_US.ts
├── packaging
│   └── linux
│       └── synapsys.desktop
├── resources.qrc
├── resrc
│   ├── ProjectPlan.md
│   └── ProjectReference.md
└── src
├── App.cpp
├── App.h
├── controllers
│   ├── AppController.cpp
│   ├── AppController.h
│   ├── EventController.cpp
│   ├── EventController.h
│   ├── MessageController.cpp
│   ├── MessageController.h
│   ├── UiController.cpp
│   └── UiController.h
├── i18n
│   ├── TranslationManager.cpp
│   └── TranslationManager.h
├── main.cpp
├── model
│   ├── Message.h
│   ├── Role.h
│   ├── SavedServer.h
│   └── User.h
├── network
│   ├── IdentityFingerprint.h
│   ├── SecureLayer.h
│   ├── SecureProtocol.h
│   ├── ServerManager.h
│   ├── ServerTrustStore.h
│   ├── SocketManager.cpp
│   └── SocketManager.h
├── ui
│   ├── components
│   │   ├── delegates
│   │   │   ├── ServerCardDelegate.cpp
│   │   │   ├── ServerCardDelegate.h
│   │   │   ├── UiMessageDelegate.cpp
│   │   │   ├── UiMessageDelegate.h
│   │   │   ├── UsersItemDelegate.cpp
│   │   │   └── UsersItemDelegate.h
│   │   ├── dialogs
│   │   │   ├── AddServerDialog.h
│   │   │   ├── ChannelManagerDialog.cpp
│   │   │   ├── ChannelManagerDialog.h
│   │   │   ├── channelManagerDialog.ui
│   │   │   ├── EditProfileDialog.cpp
│   │   │   ├── EditProfileDialog.h
│   │   │   ├── editProfileDialog.ui
│   │   │   ├── ImageCropDialog.cpp
│   │   │   ├── ImageCropDialog.h
│   │   │   ├── LanguageDialog.cpp
│   │   │   ├── LanguageDialog.h
│   │   │   ├── ManageUsersDialog.cpp
│   │   │   ├── ManageUsersDialog.h
│   │   │   ├── RecoveryDialog.cpp
│   │   │   ├── RecoveryDialog.h
│   │   │   ├── RegisterDialog.cpp
│   │   │   ├── RegisterDialog.h
│   │   │   ├── RegistrationSuccessDialog.cpp
│   │   │   └── RegistrationSuccessDialog.h
│   │   ├── elements
│   │   │   ├── CenteredIconTabBar
│   │   │   │   ├── CenteredIconTabBar.cpp
│   │   │   │   └── CenteredIconTabBar.h
│   │   │   ├── DynQTextEdit
│   │   │   │   ├── DynQTextEdit.cpp
│   │   │   │   └── DynQTextEdit.h
│   │   │   └── EmojiPicker
│   │   │       ├── EmojiDelegate.cpp
│   │   │       ├── EmojiDelegate.h
│   │   │       ├── EmojiFilterProxy.cpp
│   │   │       ├── EmojiFilterProxy.h
│   │   │       ├── EmojiFont.h
│   │   │       ├── EmojiPicker.cpp
│   │   │       ├── EmojiPicker.h
│   │   │       ├── EmojiShortcodeMap.cpp
│   │   │       ├── EmojiShortcodeMap.h
│   │   │       ├── EmojiTextUtils.cpp
│   │   │       └── EmojiTextUtils.h
│   │   ├── models
│   │   │   ├── AdminUserModel.cpp
│   │   │   ├── AdminUserModel.h
│   │   │   ├── EmojiModel.cpp
│   │   │   ├── EmojiModel.h
│   │   │   ├── ServerListModel.h
│   │   │   ├── UiMessageModel.cpp
│   │   │   ├── UiMessageModel.h
│   │   │   ├── UsersTreeModel.cpp
│   │   │   └── UsersTreeModel.h
│   │   └── views
│   │       ├── ChannelTreeView.cpp
│   │       ├── ChannelTreeView.h
│   │       ├── UiMessageView.cpp
│   │       ├── UiMessageView.h
│   │       ├── UsersTreeView.cpp
│   │       └── UsersTreeView.h
│   ├── MainWindow.cpp
│   ├── MainWindow.h
│   └── mainwindow.ui
└── utils
    ├── AuthUtils.h
    ├── AvatarCache.h
    ├── Bip39.h
    ├── CoreUtils.h
    └── NCCrypt.h

Server
├── assets
│   ├── server_icon.png
│   └── user.png
├── CMakeLists.txt
├── example-dotenv.txt
├── ProjectTree.md
├── src
│   ├── controller
│   │   ├── ClientController.cpp
│   │   ├── ClientController.h
│   │   ├── CommandController.cpp
│   │   ├── CommandController.h
│   │   ├── ConsoleController.cpp
│   │   ├── ConsoleController.h
│   │   ├── MessageController.cpp
│   │   ├── MessageController.h
│   │   ├── PresenceController.cpp
│   │   └── PresenceController.h
│   ├── main.cpp
│   ├── model
│   │   ├── Message.h
│   │   ├── Role.h
│   │   ├── ServerServices.h
│   │   ├── ServerState.h
│   │   └── User.h
│   ├── network
│   │   ├── ClientTask.h
│   │   ├── IdentityFingerprint.h
│   │   ├── SecureLayer.h
│   │   ├── SecureProtocol.h
│   │   ├── Server.cpp
│   │   ├── Server.h
│   │   ├── ServerIcon.h
│   │   └── ServerIdentity.h
│   ├── services
│   │   ├── InviteCodeService.h
│   │   ├── MessageDatabase.cpp
│   │   ├── MessageDatabase.h
│   │   ├── RateLimiter.h
│   │   ├── UserDatabase.cpp
│   │   └── UserDatabase.h
│   └── utils
│      ├── AuthUtils.h
│      ├── CoreUtils.h
│      ├── dotenv.h
│      ├── ImageUtils.h
│      ├── LogStreamBuf.h
│      └── SocketUtils.h
└── tools
   └── idKeygen.cpp