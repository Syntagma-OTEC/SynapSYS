# Privacy notice for the SynapSYS app

This notice says, in plain words, which personal data the SynapSYS app
handles, where it goes and how long it stays. It covers the app as it is
shipped. The full technical account is in SECURITY.md, which ships
with it.

## Who is responsible

SynapSYS is software. There is no SynapSYS service: every server is run by
someone (its **operator**), on their own machine, for their own community.

- **The operator of each server you join** decides how that server is run and
  is responsible for the personal data it handles (the "controller" in the
  sense of the GDPR). Ask them who they are, how to reach them, and which
  rules they add to what is described here. Their server's name and address
  are shown when you connect.
- **The makers of the app receive nothing from you.** The app has no account
  with us, sends no usage statistics, no crash reports and no advertising
  identifiers, and does not check for updates. Nothing you do in it reaches
  us.

## What the app sends, and to whom

The app talks only to the places listed here.

**1. The servers you add.** To use a server, the app sends it:

- your account: username, display name, profile (bio, status, pictures,
  banner) and a value derived from your password (never the password itself);
- what you write and share in channels: messages, files, pictures, reactions,
  polls, events and the like;
- your direct messages, **encrypted end to end**: the server forwards them but
  cannot read them;
- that you are online, idle or busy, which channel you have open and when you
  are typing;
- your IP address, which every connection over the internet reveals.

The operator can read channel messages and files, as with any chat server that
keeps them. They cannot read your direct messages or direct-message files.

Before a JPEG, PNG or WebP picture is sent, the app keeps only the parts of
the file that are needed to show it. Camera details, location, comments,
times and anything the app does not know are left out.

**2. The operator's call server (LiveKit),** when you join a call or watch a
stream. It sees your IP address, which call you are in, when you join and
leave, whether your microphone is open, and how much you send. It does not
see what is said or shown: sound, pictures and screens are encrypted on your
device. Direct-message calls are encrypted end to end: not even the operator
can listen. In channel calls the server makes the call's key, so the operator
could. Leaving a call, or losing the connection to the server, leaves the
call room and releases your microphone.

**3. Websites you link to,** only for link previews and only when you send
the link. When you paste a link, your device fetches a little of the page
(its title, description and picture), so that site sees your IP address. The
people who read your message see the preview you sent and never load the
page. You can turn this off under Settings → Chat ("Show a preview for links
I send"); it is never done in ephemeral conversations.

**4. A template service,** only when a server owner imports a server
template from a link. The app fetches the template from the service the link
points to, which sees that request and the owner's IP address.

**5. Your web browser,** when you open a link from a message or the app's
"Source code" button. From then on that is your browser's business, not the
app's.

**6. Your name server (DNS),** to find a server you add by its name.

**GIF search** goes through the server: the GIF provider sees the server's
address and the search words, never yours.

## What the app keeps on your device

In your user data folder, most of it sealed (encrypted) under a key that only
your password opens:

- your direct-message keys and, unless you choose otherwise per conversation,
  your direct-message history;
- saved messages, your notes about members, favorites, notification settings,
  read positions and reminders;
- copies of pictures and files you opened, so they need not be fetched again;
- the servers you trust and their identity fingerprints;
- your settings (theme, language, sounds, call devices and volumes);
- a remembered sign-in, if you choose to stay signed in, kept in your system's
  credential store where there is one.

Nothing of this leaves your device unless you send it. The app lock keeps it
closed until your password is typed. Exporting a direct conversation makes
one HTML file, on your device only, with its pictures at full size and not
encrypted; the other person is told that you exported it. Deleting your account from this device,
or removing a server from the list, removes what belongs to it.

## What a server keeps, and for how long

As shipped, a server keeps your account, profile and what you wrote until it
is deleted; direct messages for you only until they reach you (or not at all,
if you turn mailbox delivery off); and your IP address only in memory, for as
long as you are connected, to limit abuse. It does not record your IP address
in its log, keeps no "last seen" time and no login history, and keeps no
read receipts. Names, usernames and other data in its databases are
encrypted under a key only the operator's passphrase opens.

An operator can change the software, keep backups or record network traffic,
and nobody outside can see that. What a particular server really keeps is up
to its operator: ask them. The details of the software's own rules are in
SECURITY.md, "What the server keeps".

A copy of your data that you ask for is written to a file on the server,
encrypted under a key that exists only while the server runs. It is deleted
once your app has downloaded it, or after seven days at the latest. A copy the
operator writes for you at the console is not encrypted, and stays until the
operator deletes it.

## Your rights

Under the GDPR (and similar laws elsewhere) you can ask the **operator** of a
server for a copy of your data, to correct it, to delete it, to restrict or
object to its use, and to have it in a portable form; and you can complain to
a data protection authority. The app gives you some of this directly:

- **Copy:** under Settings → Profile & Settings → Privacy, "Download my data"
  saves a .zip of what the server keeps about you: your account and profile,
  what you wrote in channels, posts and comments, your roles and settings, and
  the files you sent, with a README that says what is where. You type your
  password again, and you can ask once a day. Your direct messages are not in
  it, because the server does not have them: export each conversation from it.
  The copy holds your own data only: what names other people as well is
  counted, not given out (see SECURITY.md, "A copy of your data").
- **Correct:** edit your profile at any time.
- **Delete:** delete your account under Settings → Profile & Settings →
  Security. You choose whether your messages go with it and whether anything
  that still names you is removed as well (see SECURITY.md, "When
  things are deleted").
- **Erase under pressure:** where the operator has turned them on, an
  Apoptosis Code typed in place of your password erases your account's data
  and this device's copy (see SECURITY.md, "Apoptosis Codes").
- **Direct messages:** these are on your device and the other person's, not
  on the server; delete them in the app, or remove the conversation.

Anything else goes to the operator: a copy when you can no longer sign in, a
correction you cannot make yourself, a question about backups, or restricting
your account. The operator can stop an account signing in while keeping it as
it is, and its messages stay visible.

## Children

SynapSYS is not made for children. An operator who lets children join is
responsible for what the law requires for them.

## Changes to this notice

This notice belongs to the version of the app it ships with. A new version
may change it; the app's source code, and its history, are public.

---

**For operators:** this notice describes the software. If you run a server
for others, you will usually need a privacy notice of your own that names you
and how to reach you, says why and on which legal basis you handle their data
(for a chat service, typically the agreement to provide it, and your
legitimate interest in keeping it safe), how long you keep backups and logs,
and which other services you use (hosting, the call server, a GIF provider).
This file can be a starting point; it is not legal advice.
