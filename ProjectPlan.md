# SynapSYS: What's Next

*A casual design doc for where I'm taking this thing next. If you're reading
this, you probably already know SynapSYS is my self-hosted Discord
alternative, built in C++/Qt6, invite-only, with end-to-end encrypted DMs.
This doc is three things: what landed recently, what's coming next, and the
backlog of smaller stuff.*

---

## Done recently

### DMs: actually end-to-end encrypted

The server is a mailman who can see there's an envelope going from Alice to
Bob but has no ability to open it — it relays ciphertext, nothing more.

- Everyone gets a separate keypair just for messaging, generated locally on
  first login. The private half never leaves the device and is stored
  encrypted at rest, under a master key the account password unlocks.
- The first DM between two people runs an X3DH-style handshake (identity
  key, signed prekey, one-time prekey when there is one). The agreed key
  never crosses the wire, and it seeds a Double Ratchet, so every message
  gets its own key: a key taken off a device today doesn't open
  yesterday's messages.
- Each peer's DM key is pinned on first contact, and every conversation has
  a safety number to compare out of band. That catches a shady server admin
  handing out a substituted key.
- Signed prekeys rotate every 7 days; one-time prekeys are topped up before
  they run out.
- If the recipient is offline, the ciphertext waits in a server-side
  mailbox and is deleted once delivered. It's a queue, not a log.
- Per conversation, you pick **Normal** (history saved locally, encrypted)
  or **Ephemeral** (nothing ever written to disk) up front, and the other
  side sees which one you asked for before accepting. "Ephemeral" means
  "not saved", not "unrecoverable from RAM" — real privacy improvement, not
  a magic wipe.

### Roles and profiles

The fixed administrator / moderator / member split is gone. Roles work like
Discord's now: any number of them, each with a colour and a set of
permissions, ordered in a hierarchy. Channels and categories take per-role
allow/deny overwrites, which is how private channels happen. An **Owner**
role replaces the old administrator: exactly one account holds it, it holds
everything, and nobody can act on it. The server bootstraps it on first run
the same way it used to bootstrap the admin.

Everything is checked server-side; the client just stops offering what your
roles don't allow. Roles are edited from the client (Administration → Manage
Roles), channel permissions from the channel manager.

Profiles came along with it: a bio and a banner next to the avatar, shown on
a member card when you click someone in the member list. Theme, language and
date format moved into the same dialog, which is now Profile & Settings.

### Messages got a lot richer

Markdown renders in messages and previews in the composer as you type, with
highlighted code, tables and GitHub-style alerts. Mentions, replies and
unread badges are in, `@everyone` included (and only pinging when your role
allows it). Images can be sent in channels and DMs — each file with its own
key, and DM images deleted from the server once they've been fetched. There's
a GIF picker with favourites, searched through KLIPY when the server has a
key for it. Times show in your local time with day separators. Roles can be
mentioned, links get a preview that only the sender's client fetches, and
mentions and DMs raise a desktop notification while the window is in the
background.

### Wallpapers

An optional picture behind the chat, kept on the device and the same for
every theme. The panels over it keep the theme's colours but turn as
see-through as you like, and the picture can be blurred behind them. The
hand-painted parts of the message view (hover, the action pill, selection)
now read the theme's own colours instead of approximating them.

### Hardening

Two security passes over the transport and the handlers: the client stops
trusting what the wire says about itself, the server bounds every send,
connection, upload and rate, and anything another user sends is
shape-checked before it reaches libsodium. Remembered logins live in the OS
keychain, a bootstrapped owner must pick a password before anything else
works, and backup codes now keep your DM history on recovery. Dropped
connections reconnect instead of logging you out.

---

## What's next

### Finishing ephemeral mode

Two pieces of the DM design are still open. An **export button**, so an
ephemeral conversation can be deliberately saved — right now closing one (or
logging out) discards it for good. And **mid-conversation mode switching**:
turning history off without retroactively deleting what's saved, or back on
without resurrecting an ephemeral gap. Today the mode is fixed for the
lifetime of a session and only changes by ending it and starting a new one.

### Math in messages

GitHub's syntax: a ```` ```math ```` fence for display math, and `` $`...`$ ``
inline. The fence already parses (it's a code block with language "math")
and just shows as plain code until there's a renderer. The content is LaTeX,
so it needs a real one: MicroTeX (C++, MIT) draws through QPainter with no
browser engine, which fits. It isn't packaged for Arch, so it'd be vendored
along with a math font, and it has to build on Windows too. The parser takes
untrusted input, so it gets a length cap and a nesting cap, and a formula
that fails to parse just stays code. It plugs into MessageDocument right
next to the code blocks: a math run gets drawn by MicroTeX instead of as
text.

### The bigger dream: messaging across servers

This is the one where someone inevitably asks "okay but what about
`username@servername`, like email or Matrix?" It's a great idea. It's also
a genuinely much bigger project than the DM work, so worth being honest
about that upfront rather than promising it's coming soon.

Same-server DMs were "hard," and that part's done. Cross-server federation
is "hard, plus now two servers that have never met need to find each other,
trust each other, and not get flooded with spam from every random server on
the internet claiming to be legit." It's basically a second protocol on top
of the one that already exists.

**Realistic plan, if/when this happens:** not an open "anyone's server can
talk to anyone's" system like Matrix. More like an old-school trusted relay
list, Syntagma and maybe one or two sister communities' servers manually
agreeing to federate, swapping server fingerprints ahead of time (same
trust idea as the client-server handshake, just server-to-server), and
only routing messages between servers that have explicitly agreed to trust
each other. Way more tractable than open federation, and honestly fits how
Syntagma actually operates anyway (invite-only, curated, not trying to be
a public network).

This one's a "someday, and only with a clear reason to build it" item, not
a near-term roadmap item.

---

## Backlog

- Set up the Gitea act_runner
