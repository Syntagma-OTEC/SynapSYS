# SynapSYS: What's Next

*A casual design doc for where I'm taking this thing next. If you're reading
this, you probably already know SynapSYS is my self-hosted Discord
alternative, built in C++/Qt6, invite-only, with end-to-end encrypted DMs.
This doc is three things: what landed recently, what's coming next, and the
backlog of smaller stuff.*

---

## Done recently

### Math in messages

Formulas render now, in GitHub's syntax: a ```` ```math ```` block for display
math and `` $`...`$ `` inline, drawn by MicroTeX (vendored under
`third_party/`, static, builds on Windows too) in Latin Modern Math, as paths
straight through QPainter. Inline formulas sit on the text's baseline,
fractions and all. Since every formula is someone else's input, the parser
never sees anything that defines macros, changes global state or touches
files, formulas are capped in length, nesting and laid-out size, and anything
refused or broken just stays code. Saved conversations carry the formulas as
inline SVG.

### Ephemeral mode, finished

A conversation's history can now be switched on or off halfway through, and
it takes both people: one asks, the other agrees. The switch rides inside the
conversation's own encryption, and each direction flips at a marker in its
own stream, so both sides always agree on which messages were kept, even
with messages crossing mid-switch (a simulation throws thousands of random
interleavings at it). Turning history off keeps what was saved; turning it
back on doesn't bring back the ephemeral stretch, which shows as a gap.
Conversations start with history saved, so starting one no longer asks which
mode. And saved history can be exported as a single HTML file in the app's
dark theme, images and all; the other person sees a line saying you saved a
copy. Nothing ephemeral ever goes into an export.

### Leaving, and what's left behind

You can delete your own account now, from the Security tab, with your
password. The account and everything the users database knows about it go;
you choose whether your channel messages go too, and whether the server may
keep the metadata (who wrote what, where, when). Messages that stay show as
Deleted User with the default picture. The device you delete from forgets
the account as well. Deleted messages no longer leave a "message deleted"
line either: they just disappear, like on Discord. Usernames and bios are
encrypted in the database now, under a key in the server's `.env`, and the
old `users.role` column is gone. SECURITY.md spells out exactly what the
server keeps, for how long and why. Deleting a channel or category now
takes its messages and their files along as well, instead of leaving them
in the database where nobody could reach them.

---

## What's next

### Voice chats

TBD.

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

### Even further out: voice and video

Voice and video calls, in DMs and in voice channels, with screen sharing.
This comes after federation, if it comes at all, but the shape of it is
worked out now so nothing built before then paints it into a corner.

**Not a homemade UDP protocol.** Voice alone could get away with one: Opus
over UDP, sealed with keys from the session the client already has. Video
can't. Keeping a stream watchable on a bad connection means adapting the
bitrate per viewer, sending several qualities, resending lost packets and
asking for fresh keyframes, and that's years of work WebRTC already did. So
it's WebRTC. And not over the existing TCP connection either (or a
WebSocket, which is the same thing): one lost packet stalls everything
behind it, and live audio would rather drop a late packet than wait for it.

**The split.** The SynapSYS server stays in charge, and LiveKit does the
carrying.

- The SynapSYS server decides who may join which call, with new role
  permissions (Connect, Speak, Video, Screen Share), and shows who's in
  one. On joining, it hands the client a short-lived ticket for that one
  call, signed with a secret it shares with LiveKit.
- LiveKit (open source, Apache 2.0, one Go binary running next to the
  server) is the relay. Every call goes through it, one-to-one DMs
  included, and it forwards media without decoding it. It trusts the
  ticket and knows nothing else about users.
- The client uses libwebrtc through LiveKit's SDK, which ships libwebrtc
  prebuilt, so nobody has to build Chromium. That brings Google's echo
  cancellation, jitter buffer, congestion control, hardware encoding and
  screen capture, PipeWire included.

Why a relay even for DMs: peer-to-peer would show each person's IP to the
other, needs STUN/TURN to get through routers, and falls over past four or
five people. Through the relay, only the server side sees addresses, which
it already does.

Why not write the relay myself: that's the part that takes months for
video, and it's the code parsing hostile media packets straight off the
internet. Better in a memory-safe, battle-tested server than in fresh C++.

**Encryption.** Media is encrypted frame by frame on the client, so LiveKit
forwards what it can't read.

- DM calls get their key through the DM ratchet: end to end, like the DMs
  themselves.
- Channel calls get their key from the SynapSYS server at first, which
  matches channel text: the operator could listen in, and SECURITY.md will
  say so. Truly end-to-end channel calls can come later. Nothing is
  stored, so the only hard part is a new key on every join and leave.
- Audio goes at a constant bitrate, or padded to fixed sizes: encrypted
  variable-bitrate speech leaks words through its packet sizes.

**What it costs.**

- Operators run a second process, with its own ports (UDP, plus a TCP
  fallback for networks that block it) and its own updates. The `.env`
  grows a LiveKit address and secret.
- LiveKit sees metadata: who's in which call and when, IP addresses and
  traffic timing, though not the content. All of it goes into
  SECURITY.md's table of what the server keeps.

**Before any of it: a trial.** A local LiveKit, the SDK in a tiny Qt app,
a tone from one client to another and a screen share, on Linux and
Windows. The open question is LiveKit's C++ SDK: how complete it is, and
how it builds on Windows. If it isn't up to it, the fallback is the
prebuilt libwebrtc used directly, with LiveKit's protocol on top. More
work, but still no Chromium build.

Like federation, this is a "someday" item, and it comes after federation.

---

## Backlog

- Set up the Gitea act_runner
