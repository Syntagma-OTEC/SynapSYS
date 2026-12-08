# Security, for the people who use SynapSYS

This page sums up what SynapSYS protects and what it does not, in plain words.
Each part links to the full account in [SECURITY.md](../SECURITY.md), which
ships with the app beside this page. How the app handles your personal data is
in [PRIVACY.md](PRIVACY.md).

## Who can read what

**Direct messages are end-to-end encrypted.** Only you and the other person
hold the keys. The server passes on text it cannot read.
[Details](../SECURITY.md#direct-messages--the-server-cannot-read-them)

**Channel messages are not.** They are encrypted on the way, but the server
stores them in a form its operator can read. Trust a server with your channel
messages only as far as you trust the person who runs it.
[Details](../SECURITY.md#channel-messages--the-server-can-read-them)

**Hub posts can be read by the hub's host.** A hub lives on one server, and
that server sees every post, edit and reaction in it.
[Details](../SECURITY.md#plexus-hubs--the-host-can-read-them)

**Private channels are hidden from other members, not from the operator.**
[Details](../SECURITY.md#private-channels-are-private-from-members-not-from-the-operator)

**The operator can listen to channel calls.** Calls in direct messages are
end-to-end encrypted. The media server that carries calls sees who talks with
whom and when, but not what is said in a direct call.
[Details](../SECURITY.md#calls-go-through-livekit-which-sees-who-talks-with-whom-not-what-is-said)

## What stays on your device

Your keys, your direct message history (while history is on) and your personal
notebooks are kept on your device, sealed at rest. Someone who copies the files
without your password cannot open them.
[Details](../SECURITY.md#what-is-stored-on-your-own-device)

## What the server keeps

A server has to know who sent a message, to whom and when. SECURITY.md lists
everything a server stores, how long it keeps it and why.
[Details](../SECURITY.md#what-the-server-keeps)

## A copy of your data

"Download my data" in your Privacy settings saves a copy of what a server keeps
about you, after you type your password again. Your other devices are told when
you ask. Direct messages are not in it, because they live on your devices: each
conversation can be exported on its own.
[Details](../SECURITY.md#a-copy-of-your-data)

## Your password and recovery

Your password never leaves your device. The server keeps only a value it can
check a sign-in against.
[Details](../SECURITY.md#your-password)

Backup codes bring your account back with your messages. The seed phrase
brings the account back but deletes what was sealed on your devices, your
direct message history among it. Keep both somewhere safe and apart from your
device.
[Details](../SECURITY.md#the-two-recovery-paths-do-different-things-on-purpose)

## Apoptosis Codes

An Apoptosis Code protects you against theft and coercion. Typed in place of
your password on a server that has them turned on, it empties your account
instead of opening it. It is never meant to get around a lawful seizure or an
investigation.
[Details](../SECURITY.md#apoptosis-codes)

## Is this the right server?

The first time you connect, the app shows the server's fingerprint and asks
you to confirm it. After that it refuses to connect and warns you if the
fingerprint ever changes. Compare it with the operator the first time if you
can. Each server also keeps a public key log, so it cannot quietly show you
different keys for a person than it shows everyone else.
[Details](../SECURITY.md#server-identity-and-trust) and
[the key log](../SECURITY.md#the-key-log)

## Known limitations

Some gaps are still open. They are listed so you can decide for yourself.
[Known limitations](../SECURITY.md#known-limitations) and
[what is out of scope](../SECURITY.md#out-of-scope)

## Reporting a problem

Email **security@syntagma.site**. Please do not open a public issue for
anything that could affect running servers.
[Details](../SECURITY.md#reporting-a-vulnerability)
