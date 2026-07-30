# SynapSYS: What's Next

*A casual design doc for where I'm taking this thing next. If you're reading
this, you probably already know SynapSYS is my self-hosted Discord
alternative, built in C++/Qt6, end-to-end encrypted transport, the whole
deal. This doc is about what's coming after the current security overhaul.*

---

## Where things are at right now

Quick recap so everyone's on the same page. The client-server connection is
now legit encrypted and authenticated:

- Every message between client and server gets encrypted with ChaCha20-Poly1305
  (fast, modern, same family of crypto Signal and WireGuard use).
- The key for that encryption gets negotiated fresh every session using
  X25519 Diffie-Hellman, so even if someone recorded all your traffic today,
  they can't decrypt it later even if the server's long-term key ever leaked.
- The big one: the server now proves its identity to the client, kind of
  like how SSH remembers a server's fingerprint the first time you connect
  and yells at you if it ever changes. First time you add a server, you see
  a fingerprint and approve it. After that, if someone tries to impersonate
  that server (man-in-the-middle attack, DNS hijack, whatever), your client
  will refuse to connect and warn you loudly instead of quietly handing over
  your password to an attacker.
- Registration is invite-only now too. No more randoms finding the IP and
  making an account, you need a one-time code from an admin.

Basically: nobody can eavesdrop on you, nobody can impersonate the server,
and nobody can just walk in the front door. Good foundation. Now the fun
stuff.

---

## Next big thing: actual private DMs, properly encrypted

Right now if you send someone a DM, the server can technically read it, it's
just chat data like any channel message. That's fine for group chat, less
fine for a private conversation between two people.

The plan is to make DMs **end-to-end encrypted**, meaning the server becomes
basically a mailman who can see there's an envelope going from Alice to Bob
but has zero ability to open it and read the letter inside.

**How it'd work, in plain terms:**

- Everyone gets a second, separate keypair (on top of the login stuff) that's
  specifically for messaging. Your private half of that key never leaves
  your device, ever.
- When you DM someone for the first time, your client and their client do a
  little cryptographic handshake (similar to the one just built for
  server auth, actually) and agree on a secret key that only the two of you
  know.
- Messages get encrypted with that key before they ever touch the server.
  The server just forwards the encrypted blob. It genuinely cannot read it,
  not "I promise not to look," but "there is no way to."

**The harder version of this (later):** ideally the goal is what's called
forward secrecy, where the encryption key keeps changing message to message
(this is what Signal does, it's called a "ratchet"). That way even if your
key somehow got compromised down the line, someone couldn't go back and
decrypt your entire message history, only stuff from that point forward.
That part's genuinely tricky to build correctly, so the realistic plan is:
ship basic E2E DMs first with a simpler fixed key per conversation, then
upgrade to the ratchet version once that's solid.

**Also planned:** an optional way to verify you're actually talking to the
real person and not someone the server is pretending is them (this matters
because the server is the one handing out public keys, so a shady server
admin could theoretically slip in). Think of it like comparing a code
verbally over voice chat to make sure. Totally optional, but available for
anyone who wants to be paranoid about it (respectfully).

### Where the actual messages get stored

Big question that came up: even with E2E encryption, does the server keep a
permanent copy of every DM ever sent? Answer: it shouldn't, and this is
worth designing in from the start rather than bolting on later. The server
acts as a **mailbox, not an archive** either way, it relays encrypted blobs
live when both people are online, briefly queues them if someone's offline,
and deletes its copy the moment delivery is confirmed. It never keeps a
permanent log of DM content, full stop.

What's still an open question is what happens to the message *after* it
lands on your device. Turns out this isn't really a single decision, it's
two different modes that both make sense depending on who you're talking to
and what the conversation is:

**Option A: keep history, like normal chat.**
Messages get saved locally, encrypted at rest on your device, so you can
scroll back later same as you'd expect from any chat app.

**Option B: ephemeral, nothing survives the session.**
Messages only exist in memory while the conversation's open. Close it (or
close the app) and they're gone, nothing was ever written to disk. Before
that happens, there's an "export" button to deliberately save a copy if you
actually want to keep that specific conversation, encrypted, passphrase
protected, a separate file you control.

**The plan: let the person starting the DM choose, right at the start.**
When you open a DM with someone for the first time, you pick "keep history"
or "ephemeral" for that conversation, not a buried settings toggle, an
actual choice presented up front when the conversation begins. Some
thoughts on how this should work:

- The choice is per-conversation, not global. Feels natural to keep full
  history with some people and go ephemeral with others depending on the
  conversation.
- Whoever starts the DM sets the mode for that conversation. Worth deciding
  whether the other person gets a say too, since it's their device and their
  copy of the conversation as well, one option is each side's client
  independently respects its own local choice (you can be ephemeral on your
  end while the other person keeps history on theirs, since it's a
  client-side storage decision either way, not something enforced over the
  wire).
- Switching modes mid-conversation should be possible but needs clear
  wording: turning history off doesn't retroactively delete what's already
  saved, it just stops saving new messages from that point. Turning it back
  on doesn't resurrect anything from an ephemeral gap, since nothing was
  ever stored during that window.
- Export (from ephemeral mode, or honestly from persistent mode too, as a
  backup) prompts for its own separate passphrase, gets encrypted with that,
  and produces a single portable file. Opening it later just means picking
  the file and re-entering the passphrase.

**Worth being upfront about:** "ephemeral" here means "not saved to disk and
cleared from the visible conversation," not a cryptographic guarantee that
the bytes are unrecoverable from RAM the instant the conversation closes.
Same honest caveat as everything else security-related in this doc, real
privacy improvement, not a magic wipe.

---

## The bigger dream: messaging across servers

This is the one where someone inevitably asks "okay but what about
`username@servername`, like email or Matrix?" It's a great idea. It's also
a genuinely much bigger project than the DM stuff above, so worth being
honest about that upfront rather than promising it's coming soon.

Same-server DMs are "hard." Cross-server federation is "hard, plus now two
servers that have never met need to find each other, trust each other, and
not get flooded with spam from every random server on the internet claiming
to be legit." It's basically a second protocol on top of the one that
already exists.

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

*That's the roadmap as it stands. Group chat is already properly encrypted
end to end at the transport level, DMs getting real E2E encryption is next
up, federation is the fun long-term dream but not something that's being
rushed into. Feedback and yelling about crypto tradeoffs welcome as
always.*

---