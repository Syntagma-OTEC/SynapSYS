# SynapSYS: What's Next

*A casual design doc for where I'm taking this thing next. If you're reading
this, you probably already know SynapSYS is my self-hosted Discord
alternative, built in C++/Qt6, end-to-end encrypted transport, the whole
deal. This doc is about what's coming after the current security overhaul.*

---

## DMs: now actually end-to-end encrypted

DMs are now **end-to-end encrypted**. The server is a mailman who can see
there's an envelope going from Alice to Bob but has no ability to open it
and read the letter inside — it relays ciphertext, nothing more.

**How it works, in plain terms:**

- Everyone gets a second, separate keypair (on top of the login stuff),
  specifically for messaging — generated and stored locally the first time
  a user logs in. The private half never leaves the device; it's stored
  encrypted at rest, sealed with the account password.
- When you DM someone for the first time, your client and their client do
  an X3DH-style handshake, using the target's identity key, signed prekey,
  and (when available) a one-time prekey. Both sides derive the same
  session key via HKDF without it ever crossing the wire.
- Messages are encrypted client-side before they touch the server. The
  server just forwards the encrypted blob — it genuinely cannot read it,
  not "I promise not to look," but "there is no way to."
- Signed prekeys rotate automatically (7-day cycle, with the previous one
  kept around briefly so in-flight handshakes against it still complete).
  One-time prekeys are uploaded in batches and replenished once the
  server-reported count drops low, so a user doesn't run out while
  offline.
- An optional way to verify you're actually talking to the real person
  (out-of-band fingerprint comparison, guarding against a shady server
  admin handing out a substituted key) is **still planned, not yet
  implemented.**
- Forward secrecy (the Signal-style "ratchet," where the key changes
  message to message) is **still planned, not yet implemented.** Right
  now each conversation uses one fixed session key for its lifetime, so
  if that key were ever compromised, everything encrypted under it back
  to session start would be exposed. Ratcheting is the fix for that,
  scoped as a later upgrade.

### Where the actual messages get stored

The server does not keep a permanent copy of DM content. It relays
encrypted blobs live when both people are online; if the recipient is
offline (and has mailbox delivery enabled), the ciphertext is queued
server-side and handed over the moment they reconnect, then deleted from
the server. DM session-lifecycle events (requests, accepts, rejects, ends)
get the same treatment when the other party isn't connected. Neither is a
log — both drain to empty on delivery.

What happens on the client after a message lands is a per-conversation
choice, same as designed:

**History mode.** Messages are saved locally, encrypted at rest, so
scrolling back later works same as any chat app.

**Ephemeral mode.** Messages live only in memory while the conversation is
open in that session. Nothing is ever written to disk. An export button to
deliberately save a copy of an ephemeral conversation is **still planned,
not yet implemented** — right now closing an ephemeral conversation (or
logging out) discards it for good, with no manual save option yet.

**The choice is made up front**, per conversation, exactly as designed:
opening a DM with someone for the first time prompts "Ephemeral or
Normal?" before any message is sent. A few implementation notes on how
this actually landed:

- The choice is per-conversation and per-client-side, not global.
- Whoever sends the DM request picks the mode; the recipient sees which
  mode was requested ("X has requested to send you messages in ephemeral
  mode") before accepting, and can reject if they don't want that.
- History loads for both requester and recipient regardless of the new
  conversation's mode — old history isn't cleared just because a new
  session (of either mode) is starting. If the new session is ephemeral,
  a divider marks where the ephemeral portion begins, shown to both
  sides.
- Mid-conversation mode switching (turning history off without
  retroactively deleting what's saved, or back on without resurrecting
  an ephemeral gap) is **not yet implemented** — the mode is currently
  fixed for the lifetime of a given session and only changes by ending
  the session and starting a new one.

**Worth staying upfront about:** "ephemeral" here means "not saved to
disk and cleared from the visible conversation on close," not a
cryptographic guarantee that bytes are unrecoverable from RAM the instant
the conversation closes. Same honest caveat as everything else
security-related in this doc — real privacy improvement, not a magic
wipe.

---

## The bigger dream: messaging across servers

This is the one where someone inevitably asks "okay but what about
`username@servername`, like email or Matrix?" It's a great idea. It's also
a genuinely much bigger project than the DM work above, so worth being
honest about that upfront rather than promising it's coming soon.

Same-server DMs were "hard," and that part's done now. Cross-server
federation is "hard, plus now two servers that have never met need to find
each other, trust each other, and not get flooded with spam from every
random server on the internet claiming to be legit." It's basically a
second protocol on top of the one that already exists.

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

*That's the roadmap as it stands. Group chat is properly encrypted end to
end at the transport level, DMs now have real E2E encryption too (with
the ratchet, identity verification, export, and mid-conversation mode
switching still to come), federation is the fun long-term dream but not
something that's being rushed into. Feedback and yelling about crypto
tradeoffs welcome as always.*

---

Backlog:
- Mentions & Replies (Notifications)
- Bulk-move messages to other channels (Encryption/Decryption bug)
- Embeds
- Background images