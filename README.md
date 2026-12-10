# SynapSYS Client

Desktop client for SynapSYS — a self-hosted chat platform for small, invite-only
communities. C++17 and Qt 6.

Direct messages are end-to-end encrypted. Channel messages are encrypted in
transit but readable by the server operator. That distinction is deliberate and
is documented in [SECURITY.md](SECURITY.md) — please read it before relying on
either. Which personal data the app handles, and where it goes, is summed up in
plain words in [PRIVACY.md](docs/PRIVACY.md).

**Status:** pre-1.0. Free software under the [AGPL-3.0](LICENSE).

## What it does

- Servers, categories and channels, with ranked roles: permissions per
  role, allow/deny overwrites per channel and category, private channels, and a
  hierarchy the server enforces
- Members grouped and coloured by role, each with a status line of their
  own; a click on one opens their card with banner, avatar, status, roles,
  bio and a button to message them
- Channels and direct messages behind two tabs in the left column, with your
  own profile at its foot
- Replies, mentions of people, channels and roles, images and GIF search
- Files and videos, 25 MB each unless the server allows more: a file is saved
  where you choose, a video plays in the app from a poster, and neither is
  decrypted anywhere else
- Math: ```` ```math ```` blocks and `` $`...`$ `` inline,
  drawn by MicroTeX in Latin Modern Math
- Link previews, fetched by the sender only, so readers never contact the site
- Desktop notifications for mentions, replies and direct messages while the
  window is in the background
- Direct messages with X3DH key agreement and a Double Ratchet
- Per-conversation **ephemeral mode** — nothing written to disk — switched on
  or off mid-conversation when both people agree; saved history exports to a
  single HTML file, which the other person is told about
- Trust-on-first-use server identity pinning with fingerprint confirmation
- Switching between saved servers in place: the server header's menu or a
  column of their own (User Settings → Display), Ctrl+K, Ctrl+1–9 and Ctrl+Tab,
  each server with its own remembered login
- Message editing, deletion and bulk moderation
- **Reflexes**: automations made without code under Server Settings → Reflexes —
  welcomes, commands, buttons that hand out roles, forms, reminders, counters
  and guards against floods and raids — run by the server with the permissions
  of whoever saved them (see [SECURITY.md](SECURITY.md#reflexes))
- Account recovery by BIP39 seed phrase or single-use backup codes, and
  deleting your own account, with or without your messages and their metadata
- **Apoptosis Codes** against theft and coercion: typed in place of your
  password on a server that arms them, your code erases your account there and
  this device's copy, and the sign-in looks like any other (see
  [SECURITY.md](SECURITY.md#apoptosis-codes))
- An app lock that asks for your password when the app starts and after it has
  been idle, so a remembered sign-in no longer opens it on its own
- Light/dark themes plus user-defined palettes; an optional wallpaper behind
  the chat, with adjustable panel opacity and blur; English and German; date
  and time formats — all under Settings → Profile & Settings → Display

## Building

See [BUILD.md](docs/BUILD.md). Short version, on Linux:

```bash
cmake --preset linux-release && cmake --build --preset linux-release
```

Requires Qt 6, libsodium and CMake 3.21+. On Windows, the MSVC build has calls and the MSYS2 build does not; see docs/BUILD.md.
SynapSYS runs on Linux and Windows; macOS is not supported.

## Tests

```bash
./runtest.sh
```

Builds the debug preset and runs the suite through `ctest`. Debug on purpose —
Release compiles out every `Q_ASSERT`.

## Connecting for the first time

1. **Add a server** by its address: `chat.example.org`, or with a port,
   `chat.example.org:1676`. Without a port the client looks for the server's
   DNS service record each time it connects, and uses port 1644 when there is
   none. The client connects, verifies the server's signature, and shows you
   its fingerprint.
2. **Check that fingerprint** against what the operator published, ideally over
   a different channel. Confirming pins it.
3. **Register** with an invite code from the operator. You will be shown an
   account ID, a seed phrase and backup codes **once** — store them somewhere
   safe. They are the only way back into the account if you forget the password.
4. If a server's identity key ever changes, the client refuses to connect and
   warns you. That is either a reinstall on the operator's side or something
   worth asking about.

## Where your data lives

Everything is under your platform's application data directory:

| Platform | Path |
|---|---|
| Linux | `~/.local/share/Syntagma/SynapSYS/` |
| Windows | `%LOCALAPPDATA%\Syntagma\SynapSYS\` |

Settings (the username you last logged in with, selected server, theme, language, date and time
format, wallpaper opacity and blur, notifications, link previews) are stored
separately: `~/.config/Syntagma/SynapSYS.conf` on Linux, and under
`HKEY_CURRENT_USER\Software\Syntagma\SynapSYS` in the registry on Windows. The
remembered logins themselves, one per saved server, are kept in your system's
credential store (on Windows in the registry, sealed by the system).

Key material and message history are sealed at rest with XSalsa20-Poly1305
under a master key that your password wraps through Argon2id; see
[SECURITY.md](SECURITY.md) for the file-by-file breakdown. Deleting this
directory logs you out and **permanently destroys** your DM identity, session
keys and local history — there is no server-side copy to restore from.

## Repository layout

```
src/
  app/             The entry point and the application object.
  controllers/     Application logic, by feature: core/ (AppController, the composition root),
                   chat/, channels/, calendar/ (the one calendar controller), personal/, voice/,
                   devices/, session/, dm/, plexus/, friends/, hub/, reflex/, servers/, and
                   sources/ (what the chat views and the calendar read).
  content/         Text readers, writers and sanitizers: markup, ICS, transcripts, templates.
  crypto/          Ratchet, handshake, device identity, key log checks and wipe helpers.
  i18n/            Loading the translations and switching the language.
  media/           Pictures, sound and video: probes, encoders, the avatar cache, inline video.
  network/         Sockets, the secure transport and uploads; wire/ parses DM, hub and link data.
  shared/          Wire and crypto contract files, byte-identical with the server repo.
  platform/        Operating-system code: paths, credentials, single instance, idle time.
  prefs/           Settings kept with QSettings.
  session/         ClientSession - the single owner of per-login state.
  store/           Sealed local stores and files kept on disk; dm/ holds the DM ones.
  sync/            The device sync log, its catch-up and compaction, and the link transfer.
  theme/           Colors, typography roles, the style sheet and the wallpaper.
  ui/              Widgets by feature: base/ (shared building blocks), shell/ (the window and
                   page framework), chat/, composer/, channels/, panels/, people/, dm/,
                   plexus/, sidebar/, servers/, voice/, media/, account/, notify/,
                   personal/, prompts/, and pages/ (chat, login, startup, settings).
  vault/           The master key, its wraps and their rotation.
  voice/           Calls: the engine, call identity and policy, X11 capture, the signalling tunnel.
  model/           Data types; the ones on the manifest are shared with the server repo.
tests/             Qt Test suite, run via ctest.
docs/              Build guide, privacy notice, licence terms, user security page and protocol.
```

The files listed in `src/shared/SHA256SUMS` are kept **byte-identical** to
their copies in the server repository: the wire and crypto headers, 17 model
headers, the transcript test, docs/PROTOCOL.md, CONTRIBUTING.md and docs/ADDITIONAL_TERMS.md. The
`shared_manifest` test fails when one of them changes without the manifest, and
CONTRIBUTING.md says how to change them. `tests/tst_transcripts.cpp` pins every
signed transcript byte for byte and `tests/tst_role.cpp` the permission rules,
in both repositories.
`src/model/Events.h`, `Message.h` and `User.h` exist on both sides but differ.

## Licence

**AGPL-3.0.** See [LICENSE](LICENSE).

If you run a modified version as a network service, the AGPL requires you to
offer its source to that service's users. Unmodified, there is nothing to do.

- [ADDITIONAL_TERMS.md](docs/ADDITIONAL_TERMS.md) — warranty and liability under
  German law, as § 7(a) permits. It does not restrict any right the AGPL grants.
- [TRADEMARKS.md](docs/TRADEMARKS.md) — the code is AGPL, the names are not. Fork
  freely; call it something else.
- [CONTRIBUTING.md](CONTRIBUTING.md) and [CLA.md](docs/CLA.md) — if you want to send
  a patch.
- [THIRD_PARTY_LICENSES.md](docs/THIRD_PARTY_LICENSES.md) — Qt, libsodium and the
  rest.
