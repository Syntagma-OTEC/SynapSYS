# SynapSYS: What's Next

*A casual design doc for where I'm taking this thing next. If you're reading
this, you probably already know SynapSYS is my self-hosted Discord
alternative, built in C++/Qt6, invite-only, with end-to-end encrypted DMs.
This doc is three things: what landed recently, what's coming next, and the
backlog of smaller stuff.*

---

## Done recently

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

---

## Backlog

- Set up the Gitea act_runner
