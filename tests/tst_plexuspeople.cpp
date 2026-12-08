#include <QtTest>

#include <sodium.h>

#include "src/controllers/plexus/PlexusPeople.h"
#include "src/store/BlockedUsers.h"
#include "src/vault/AccountFiles.h"
#include "src/model/PeerRef.h"
#include "src/store/PlexusPeersStore.h"
#include "src/network/wire/DmControl.h"
#include "src/content/MessageMarkup.h"

namespace peer = synapsys::network::peer;
namespace people = synapsys::controller::plexuspeople;
namespace markup = synapsys::utils::MessageMarkup;
using synapsys::network::BlockedUsers;
using synapsys::network::AccountFiles;
using synapsys::network::PlexusPeersStore;

namespace {
    const QString kAccount = QStringLiteral("ACC000000000000000000000000000D4");
    const QByteArray kKey(32, '\x42');

    QByteArray serverKey(unsigned char salt) {
        QByteArray pk(crypto_sign_PUBLICKEYBYTES, 0), sk(crypto_sign_SECRETKEYBYTES, 0);
        unsigned char seed[crypto_sign_SEEDBYTES];
        for (unsigned i = 0; i < sizeof(seed); ++i) seed[i] = static_cast<unsigned char>(i * 5 + salt);
        crypto_sign_seed_keypair(reinterpret_cast<unsigned char*>(pk.data()), reinterpret_cast<unsigned char*>(sk.data()), seed);
        return pk;
    }

    QString hexOf(int from, int count) {
        QByteArray bytes;
        for (int i = 0; i < count; ++i) bytes.append(static_cast<char>(from + i));
        return QString::fromLatin1(bytes.toHex());
    }

    QString id(char c) { return QString(32, QLatin1Char(c)); }

    markup::Attachment image(const QString& id) {
        markup::Attachment a;
        a.id = id;
        a.key = QByteArray(32, '\x07');
        a.type = QStringLiteral("png");
        a.width = 10;
        a.height = 20;
        a.bytes = 300;
        a.name = QStringLiteral("p.png");
        return a;
    }

    markup::FileAttachment file(const QString& id, markup::FileAttachment::Kind kind = markup::FileAttachment::Kind::File,
                                const QString& poster = QString()) {
        markup::FileAttachment f;
        f.kind = kind;
        f.id = id;
        f.key = QByteArray(32, '\x09');
        f.bytes = 1234;
        f.name = QStringLiteral("f.bin");
        f.posterId = poster;
        if (kind == markup::FileAttachment::Kind::Video) {
            f.width = 640;
            f.height = 360;
            f.durationMs = 5000;
        }
        if (kind == markup::FileAttachment::Kind::Audio) f.durationMs = 7000;
        return f;
    }

    QJsonObject peerEntry(const QString& alias, const QByteArray& key) {
        return QJsonObject{ { "alias", alias }, { "fingerprint", peer::fingerprintOf(key) },
                            { "serverKey", QString::fromLatin1(key.toBase64()) }, { "up", true }, { "dm", true } };
    }
}

/**
 * @brief Files, profiles, blocks and endings with people on linked servers (17g-3a, client plumbing).
 */
class TestPlexusPeople : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_plexuspeople"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
        QDir(AccountFiles::dataDir()).removeRecursively();
        QDir().mkpath(AccountFiles::dataDir());
    }

    void cleanupTestCase() {
        PlexusPeersStore::instance().close();
        BlockedUsers::instance().clear();
        QDir(AccountFiles::dataDir()).removeRecursively();
    }

    // --- The parked id ------------------------------------------------------------------------

    void parkedIdVector() {
        // The shared vector (PeerRef.h; the server's tst_plexusdm pins the same): fingerprint 00 01 .. 1f, file id f0 .. ff.
        const QString fingerprint = hexOf(0, 32);
        QCOMPARE(fingerprint, QStringLiteral("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"));
        QCOMPARE(hexOf(0xf0, 16), QStringLiteral("f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff"));
        QCOMPARE(peer::parkedFileId(fingerprint, hexOf(0xf0, 16)), QStringLiteral("fcf4e679abb16afc03d0ac570f003cf8"));

        // Two more, checked against an independent BLAKE2b (Python hashlib) when they were pinned.
        const QString fileId = hexOf(0, 16);
        QCOMPARE(peer::parkedFileId(fingerprint, fileId), QStringLiteral("004c39aba0ce08a0de4b332c851189c2"));

        QCOMPARE(peer::parkedFileId(QString(64, QLatin1Char('f')), QStringLiteral("0123456789abcdef0123456789abcdef")),
                 QStringLiteral("8a1ca20eed060be048dd54c22e78f97d"));

        // The fingerprint in any form the wire may write it; the id only as ids are written.
        QStringList groups;
        for (int i = 0; i < 64; i += 4) groups << fingerprint.mid(i, 4).toUpper();
        QCOMPARE(peer::parkedFileId(groups.join(QLatin1Char(':')), fileId), QStringLiteral("004c39aba0ce08a0de4b332c851189c2"));
        QVERIFY(peer::parkedFileId(fingerprint, fileId.toUpper()).isEmpty());
        QVERIFY(peer::parkedFileId(fingerprint, fileId.left(31)).isEmpty());
        QVERIFY(peer::parkedFileId(fingerprint, fileId + QLatin1Char('0')).isEmpty());
        QVERIFY(peer::parkedFileId(fingerprint.left(62), fileId).isEmpty());
        QVERIFY(peer::parkedFileId(QString(), fileId).isEmpty());
        QVERIFY(peer::parkedFileId(fingerprint, QStringLiteral("0123456789abcdef0123456789abcdeg")).isEmpty());

        // Another server or another file: another id; the same: the same, every time.
        QVERIFY(peer::parkedFileId(hexOf(1, 32), fileId) != peer::parkedFileId(fingerprint, fileId));
        QVERIFY(peer::parkedFileId(fingerprint, hexOf(1, 16)) != peer::parkedFileId(fingerprint, fileId));
        QCOMPARE(peer::parkedFileId(fingerprint, fileId), peer::parkedFileId(fingerprint, fileId));
    }

    // --- Markup: which files a send names, and what a received message names ----------------

    void markupRewrite() {
        const QString fp = hexOf(0, 32);
        const markup::LinkPreview preview{ QStringLiteral("https://example.org/a"), QStringLiteral("Example"),
                                           QStringLiteral("Title"), QString(), id('e') };
        const QString body = QStringLiteral("look https://example.org/a <img:%1:AAAA:png:1x1:1:x> <file:%1:k:1:n>").arg(id('f'));
        const QString text = markup::withReply(QStringLiteral("42"),
            markup::withAttachments({ image(id('a')) },
                markup::withFiles({ file(id('b')), file(id('c'), markup::FileAttachment::Kind::Video, id('d')),
                                    file(id('9'), markup::FileAttachment::Kind::Audio, id('a')) },
                    markup::withLinkPreview(preview, body))));

        // Every id the tokens name, in order, each once; nothing from the words after them.
        QCOMPARE(markup::attachmentIds(text), (QStringList{ id('a'), id('b'), id('c'), id('d'), id('9'), id('e') }));

        // Received: every one of them parked, at its own place; the reply, the words and everything else unchanged.
        const QString parked = people::parkIncoming(text, fp);
        QCOMPARE(parked.size(), text.size());
        QVERIFY(markup::body(parked).endsWith(body));
        QCOMPARE(markup::replyRef(parked), QStringLiteral("42"));
        QCOMPARE(markup::attachments(parked).size(), 1);
        QCOMPARE(markup::attachments(parked).first().id, peer::parkedFileId(fp, id('a')));
        QCOMPARE(markup::attachments(parked).first().key, QByteArray(32, '\x07'));
        const auto files = markup::files(parked);
        QCOMPARE(files.size(), 3);
        QCOMPARE(files.at(0).id, peer::parkedFileId(fp, id('b')));
        QCOMPARE(files.at(1).id, peer::parkedFileId(fp, id('c')));
        QCOMPARE(files.at(1).posterId, peer::parkedFileId(fp, id('d')));
        QCOMPARE(files.at(2).id, peer::parkedFileId(fp, id('9')));
        QCOMPARE(files.at(2).posterId, peer::parkedFileId(fp, id('a')));
        QCOMPARE(markup::linkPreview(parked).imageId, peer::parkedFileId(fp, id('e')));
        for (const QString& original : markup::attachmentIds(text)) QVERIFY(!parked.contains(original));

        // The words' look-alike tokens are words: never touched (and never read as attachments).
        QVERIFY(parked.contains(id('f')));

        // A video without a poster, a message without tokens, and one's own words: unchanged where nothing is named.
        const QString plain = QStringLiteral("hello <img:%1:x>").arg(id('a'));
        QCOMPARE(people::parkIncoming(plain, fp), plain);
        const QString noPoster = markup::withFiles({ file(id('c'), markup::FileAttachment::Kind::Video) }, QStringLiteral("v"));
        QCOMPARE(markup::attachmentIds(noPoster), QStringList{ id('c') });
        QCOMPARE(markup::files(people::parkIncoming(noPoster, fp)).first().posterId, QString());
    }

    void markupRewriteHostile() {
        const QString fp = hexOf(0, 32);

        // A map that answers anything but an id leaves zeros: no id survives as it came.
        const QString text = markup::withAttachments({ image(id('a')), image(id('b')) }, QStringLiteral("x"));
        const QString zeroed = markup::rewriteAttachmentIds(text, [](const QString&) { return QStringLiteral("<b>evil</b>"); });
        QCOMPARE(zeroed.size(), text.size());
        QCOMPARE(markup::attachments(zeroed).first().id, QString(32, QLatin1Char('0')));
        QVERIFY(!zeroed.contains(id('a')) && !zeroed.contains(id('b')));
        QCOMPARE(markup::rewriteAttachmentIds(text, {}), zeroed);

        // Their server not known: every id zeros, never kept as it came.
        QCOMPARE(markup::attachments(people::parkIncoming(text, QString())).first().id, QString(32, QLatin1Char('0')));

        // More tokens than a message is read to carry: each is rewritten all the same (none left to name a file here).
        QVector<markup::Attachment> many;
        for (int i = 0; i < 14; ++i) many << image(QString::number(i % 10).repeated(32));
        const QString crowded = markup::withAttachments(many, QStringLiteral("y"));
        const QString parkedCrowd = people::parkIncoming(crowded, fp);
        for (int i = 0; i < 10; ++i) QVERIFY(!parkedCrowd.contains(QString::number(i).repeated(32)));
        QCOMPARE(markup::body(parkedCrowd), QStringLiteral("y"));

        // Upper-case ids, short ids, a token split by a line break: not tokens, so not read and not rewritten.
        for (const QString& bad : { QStringLiteral("<img:%1:AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA:png:1x1:1:n>").arg(id('A')),
                                    QStringLiteral("<file:%1:AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA:1:n>").arg(id('a').left(31)),
                                    QStringLiteral("<file:%1\n:AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA:1:n>").arg(id('a')) }) {
            QCOMPARE(people::parkIncoming(bad, fp), bad);
            QVERIFY(markup::attachmentIds(bad).isEmpty());
        }

        // A token after the words is words.
        const QString late = QStringLiteral("hi ") + markup::withAttachments({ image(id('a')) }, QString());
        QCOMPARE(people::parkIncoming(late, fp), late);

        // A forward's tokens sit after its header: those are the message's, and are rewritten too.
        const QString forwarded = QStringLiteral("<fwd:d:1700000000000:alice>") + markup::withAttachments({ image(id('a')) }, QStringLiteral("z"));
        QVERIFY(markup::isForward(forwarded));
        const QString parkedFwd = people::parkIncoming(forwarded, fp);
        QCOMPARE(parkedFwd.size(), forwarded.size());
        QVERIFY(!parkedFwd.contains(id('a')));
        QVERIFY(parkedFwd.startsWith(QStringLiteral("<fwd:d:1700000000000:alice>")));
    }

    void editsAreTakenToo() {
        const QString fp = hexOf(0, 32);
        const people::NeutralWords words{ QStringLiteral("[sticker]"), QStringLiteral("@someone"), QStringLiteral("#channel"),
                                          QStringLiteral("@role") };
        namespace control = synapsys::utils::DmControl;

        // An honest edit: its new text's files parked and its tokens neutral, inside the same marker, same id.
        const QString text = markup::withReply(QStringLiteral("9"), markup::withAttachments({ image(id('a')) },
                                               markup::withFiles({ file(id('b'), markup::FileAttachment::Kind::Video, id('c')) },
                                                                 QStringLiteral("hi <@5> <emoji:3:wave>"))));
        const QString taken = people::takeIncoming(control::encodeEdit(QStringLiteral("m1"), text), fp, words);
        QString messageId, newText;
        QVERIFY(control::parseEdit(taken, messageId, newText));
        QCOMPARE(messageId, QStringLiteral("m1"));
        QCOMPARE(markup::attachments(newText).first().id, peer::parkedFileId(fp, id('a')));
        QCOMPARE(markup::files(newText).first().id, peer::parkedFileId(fp, id('b')));
        QCOMPARE(markup::files(newText).first().posterId, peer::parkedFileId(fp, id('c')));
        QCOMPARE(markup::replyRef(newText), QStringLiteral("9"));
        QVERIFY(markup::body(newText).endsWith(QStringLiteral("hi @someone :wave:")));
        for (const QString& original : { id('a'), id('b'), id('c') }) QVERIFY(!taken.contains(original));

        // A hostile one: a forward's header and tokens in the edit, a map that would keep nothing as it came.
        const QString fwd = QStringLiteral("<fwd:c:11:22:33:1700000000000:bob>") + markup::withAttachments({ image(id('d')) }, QStringLiteral("x"));
        const QString hostile = people::takeIncoming(control::encodeEdit(QStringLiteral("m2"), fwd), QString(), words);
        QVERIFY(control::parseEdit(hostile, messageId, newText));
        QVERIFY(newText.startsWith(QStringLiteral("<fwd:d:1700000000000:bob>")));
        QCOMPARE(markup::attachments(newText).first().id, QString(32, QLatin1Char('0')));
        QVERIFY(!hostile.contains(id('d')));

        // Markers that carry no text stay as they are; a plain message is taken as an edit's text is.
        for (const QString& marker : { control::encodePin(QStringLiteral("m1"), true), control::encodeDelete(QStringLiteral("m1")),
                                       control::encodeReaction(QStringLiteral("m1"), QStringLiteral("👍"), true),
                                       control::encode(control::Kind::End) })
            QCOMPARE(people::takeIncoming(marker, fp, words), marker);
        QCOMPARE(people::takeIncoming(text, fp, words), people::neutralizeRemote(people::parkIncoming(text, fp), words));

        // An Edit marker without text is no edit: left for applyEdit to refuse.
        const QString broken = control::encodeEdit(QStringLiteral("m3"), QString());
        QCOMPARE(people::takeIncoming(broken, fp, words), broken);
    }

    void remoteTokensNameNothingHere() {
        const people::NeutralWords words{ QStringLiteral("[sticker]"), QStringLiteral("@someone"), QStringLiteral("#channel"),
                                          QStringLiteral("@role") };

        // Their catalog, members, channels and roles are not this server's: neutral words, nothing looked up.
        QCOMPARE(people::neutralizeRemote(QStringLiteral("<sticker:12:party_cat>"), words), QStringLiteral("[sticker]"));
        QCOMPARE(people::neutralizeRemote(QStringLiteral("a <emoji:7:wave> b <emoji:8:ok_hand>"), words), QStringLiteral("a :wave: b :ok_hand:"));
        QCOMPARE(people::neutralizeRemote(QStringLiteral("hey <@42>, see <#5> and <@&9>"), words),
                 QStringLiteral("hey @someone, see #channel and @role"));
        QCOMPARE(people::neutralizeRemote(QStringLiteral("<@everyone> <@here>"), words), QStringLiteral("@everyone @here"));

        // A channel forward from there: a conversation's forward under its name, time kept; a conversation's stays.
        const QString channelForward = QStringLiteral("<fwd:c:11:22:33:1700000000000:bob%20b>words");
        const QString taken = people::neutralizeRemote(channelForward, words);
        QCOMPARE(taken, QStringLiteral("<fwd:d:1700000000000:bob%20b>words"));
        const auto header = synapsys::model::forward::header(taken);
        QVERIFY(header && header->dm && header->channelId == 0 && header->messageId == 0 && header->authorId == 0);
        QCOMPARE(header->name, QStringLiteral("bob b"));
        const QString dmForward = QStringLiteral("<fwd:d:1700000000000:bob>words");
        QCOMPARE(people::neutralizeRemote(dmForward, words), dmForward);

        // Shapes that are not tokens stay words; attachment tokens are parkIncoming()'s, untouched here.
        for (const QString& plain : { QStringLiteral("<@abc> <#> <emoji:x:wave> <sticker:1:a>"), QStringLiteral("mail me@example.org"),
                                      markup::withAttachments({ image(id('a')) }, QStringLiteral("p")) })
            QCOMPARE(people::neutralizeRemote(plain, words), plain);
    }

    void forwardsAndRetries() {
        const qint64 cap = 10 * people::kMiB;

        // Never to a closed conversation; words go to anyone open; files only within a remote person's cap.
        QVERIFY(!people::mayForwardTo(true, false, cap, {}));
        QVERIFY(!people::mayForwardTo(true, true, cap, {}));
        QVERIFY(people::mayForwardTo(false, false, 0, { 999 * people::kMiB }));
        QVERIFY(people::mayForwardTo(false, true, 0, {}));
        QVERIFY(!people::mayForwardTo(false, true, 0, { 1 }));
        QVERIFY(people::mayForwardTo(false, true, cap, { 1, cap }));
        QVERIFY(!people::mayForwardTo(false, true, cap, { 1, cap + 1 }));
        QVERIFY(!people::mayForwardTo(false, true, cap, { -1 }));

        // A Retry only where a second try can mend it.
        QVERIFY(!people::retryHelps(QStringLiteral("ATTACHMENT_INVALID")));
        QVERIFY(!people::retryHelps(QStringLiteral("FILE_TOO_LARGE")));
        for (const char* error : { "FILE_MISSING", "MAILBOX_FULL", "PEER_UNREACHABLE", "SERVER_BUSY", "NO_DM_SESSION", "" })
            QVERIFY2(people::retryHelps(QLatin1String(error)), error);
    }

    void requestsAndDevicesAcrossOwnDevices() {
        // A decline: the row goes without a conversation; with one it is Active again (never hidden by a request).
        QCOMPARE(people::afterDecline(false), people::AfterDecline::RemoveRow);
        QCOMPARE(people::afterDecline(true), people::AfterDecline::BackToActive);

        // A linked server's person's device session: completed with a conversation here; kept until their accept
        // while this account's request is out or the conversation was closed here; else a request, held.
        using Step = people::DeviceRequestStep;
        QCOMPARE(people::deviceRequestStep(true, false, false), Step::Complete);
        QCOMPARE(people::deviceRequestStep(true, true, true), Step::Complete);
        QCOMPARE(people::deviceRequestStep(false, true, false), Step::Park);
        QCOMPARE(people::deviceRequestStep(false, false, true), Step::Park);
        QCOMPARE(people::deviceRequestStep(false, false, false), Step::Hold);

        // An accept on a device that holds no request (the second device after a reopen): taken as a first
        // acceptance there, unless its sessions and conversation are already here or the accept is not meant for it.
        using Accept = people::AcceptStep;
        QCOMPARE(people::acceptWithoutRequestHere(true, false, false, false, false), Accept::Adopt);   // nothing here
        QCOMPARE(people::acceptWithoutRequestHere(true, false, true, false, false), Accept::Adopt);    // sync log's row, no sessions
        QCOMPARE(people::acceptWithoutRequestHere(true, false, true, true, false), Accept::Ignore);    // all here already
        QCOMPARE(people::acceptWithoutRequestHere(true, false, false, false, true), Accept::Ignore);   // the old path
        QCOMPARE(people::acceptWithoutRequestHere(true, true, false, false, false), Accept::Ignore);   // nobody found
        QCOMPARE(people::acceptWithoutRequestHere(false, false, false, false, false), Accept::Ignore); // someone here

        // A remote DEVICES_CHANGED refusal: sent once more by itself, never twice.
        QVERIFY(people::resendOnce(false));
        QVERIFY(!people::resendOnce(true));
    }

    void filesASendNames() {
        // At most ten, in order: a preview's picture past the cap is left behind.
        QVector<markup::Attachment> images;
        for (char c : { 'a', 'b', 'c', 'd', 'e', 'f' }) images << image(id(c));
        QVector<markup::FileAttachment> files;
        for (char c : { '1', '2', '3', '4' }) files << file(id(c));
        const markup::LinkPreview preview{ QStringLiteral("https://example.org/"), QString(), QStringLiteral("T"), QString(), id('9') };
        const QString text = markup::withAttachments(images, markup::withFiles(files, markup::withLinkPreview(preview,
                                                                                QStringLiteral("https://example.org/"))));
        QCOMPARE(markup::attachmentIds(text).size(), 11);
        const QStringList named = people::filesOf(text);
        QCOMPARE(named.size(), people::kMaxFilesPerSend);
        QVERIFY(!named.contains(id('9')));
        QCOMPARE(named.first(), id('a'));
        QCOMPARE(named.last(), id('4'));

        // The same file twice is named once; words alone name nothing.
        QCOMPARE(people::filesOf(markup::withAttachments({ image(id('a')), image(id('a')) }, QString())), QStringList{ id('a') });
        QVERIFY(people::filesOf(QStringLiteral("just words")).isEmpty());
    }

    // --- The composer's cap -------------------------------------------------------------------

    void composerCapLine() {
        // "Files up to N MB" only for a linked server's person while files are possible (17g-3b, board PlexusDM).
        const qint64 home = 25 * people::kMiB;
        QCOMPARE(people::capLineMb(home, false), 0);
        QCOMPARE(people::capLineMb(0, true), 0);
        QCOMPARE(people::capLineMb(-1, true), 0);
        QCOMPARE(people::capLineMb(home, true), 25);
        QCOMPARE(people::capLineMb(people::fileCapBytes(home, true, 10, true), true), 10);
        QCOMPARE(people::capLineMb(people::fileCapBytes(home, true, 10, false), true), 0);
        QCOMPARE(people::capLineMb(home + 4096, true), 25);   // the blob slack never shows as another MB
        QCOMPARE(people::capLineMb(100 * 1024, true), 1);      // under 1 MB still says 1
    }

    void composerCap() {
        const qint64 home = 25 * people::kMiB;

        // Someone here, a channel: this server's limit, whatever a linked server says.
        QCOMPARE(people::fileCapBytes(home, false, 0, false), home);
        QCOMPARE(people::fileCapBytes(home, false, 5, true), home);

        // A linked server's person: only with maxFileMb > 0 and the conversation accepted; the smaller limit.
        QCOMPARE(people::fileCapBytes(home, true, 0, true), qint64(0));
        QCOMPARE(people::fileCapBytes(home, true, -3, true), qint64(0));
        QCOMPARE(people::fileCapBytes(home, true, 10, false), qint64(0));
        QCOMPARE(people::fileCapBytes(home, true, 10, true), 10 * people::kMiB);
        QCOMPARE(people::fileCapBytes(home, true, 25, true), home);
        QCOMPARE(people::fileCapBytes(home, true, 2048, true), home);
        QCOMPARE(people::fileCapBytes(home, true, 1, true), people::kMiB);
        QCOMPARE(people::fileCapBytes(home, true, 1 << 30, true), home);   // a wild number is read as the cap, still home's

        // Why a send was not sent: the file reasons in words, anything else as the server's word.
        using NotSent = people::NotSent;
        QCOMPARE(people::notSentOf(QStringLiteral("FILE_MISSING")), NotSent::FileMissing);
        QCOMPARE(people::notSentOf(QStringLiteral("FILE_TOO_LARGE")), NotSent::FileTooLarge);
        QCOMPARE(people::notSentOf(QStringLiteral("MAILBOX_FULL")), NotSent::FilesFull);
        QCOMPARE(people::notSentOf(QStringLiteral("ATTACHMENT_INVALID")), NotSent::FileInvalid);
        QCOMPARE(people::notSentOf(QStringLiteral("PEER_UNREACHABLE")), NotSent::Busy);
        QCOMPARE(people::notSentOf(QStringLiteral("SERVER_BUSY")), NotSent::Busy);
        QCOMPARE(people::notSentOf(QStringLiteral("NO_DM_SESSION")), NotSent::Refused);
        QCOMPARE(people::notSentOf(QString()), NotSent::Refused);

        // No limit known here: nothing.
        QCOMPARE(people::fileCapBytes(0, true, 10, true), qint64(0));
        QCOMPARE(people::fileCapBytes(0, false, 10, true), qint64(0));
    }

    // --- Profiles -----------------------------------------------------------------------------

    void profileParsing() {
        const QString tag = peer::tagOfServerKey(serverKey(1));
        const QString hash = QString(64, QLatin1Char('b'));

        const auto ok = people::parseProfile(QJsonObject{ { "userId", "77" }, { "username", "juno" },
                                                          { "displayName", QStringLiteral("  Juno") + QChar(0x202E) + QStringLiteral(" \n Moon") + QChar(0x07) + QStringLiteral(" ") },
                                                          { "avatarHash", hash } }, tag);
        QVERIFY(ok);
        QCOMPARE(ok->peer, peer::remoteKey(tag, QStringLiteral("77")));
        QCOMPARE(ok->username, QStringLiteral("juno"));
        QCOMPARE(ok->displayName, QStringLiteral("Juno Moon"));   // no controls, no bidi override, one line
        QCOMPARE(ok->avatarHash, hash);

        // A display name past the cap is cut; a bad hash is none; an empty display name is none.
        const auto longName = people::parseProfile(QJsonObject{ { "userId", "78" }, { "username", "kai" },
                                                                { "displayName", QString(500, QLatin1Char('x')) },
                                                                { "avatarHash", hash.toUpper() } }, tag);
        QVERIFY(longName);
        QCOMPARE(longName->displayName.size(), 32);
        QVERIFY(longName->avatarHash.isEmpty());

        // Without a usable id or name: not a profile.
        for (const QJsonObject& bad : { QJsonObject{ { "userId", "0" }, { "username", "juno" } },
                                        QJsonObject{ { "userId", "r1-2" }, { "username", "juno" } },
                                        QJsonObject{ { "userId", "9223372036854775808" }, { "username", "juno" } },
                                        QJsonObject{ { "userId", "77" }, { "username", "j" } },
                                        QJsonObject{ { "userId", "77" }, { "username", "<b>x</b>" } },
                                        QJsonObject{ { "userId", 77 }, { "username", "juno" } },
                                        QJsonObject{ { "username", "juno" } } })
            QVERIFY(!people::parseProfile(bad, tag));
        QVERIFY(!people::parseProfile(QJsonObject{ { "userId", "77" }, { "username", "juno" } }, QStringLiteral("nottag")));

        // A list: each person once, at most a hundred.
        QJsonArray list;
        for (int i = 1; i <= 130; ++i) list.append(QJsonObject{ { "userId", QString::number(i) }, { "username", QStringLiteral("user%1").arg(i) } });
        list.prepend(QJsonObject{ { "userId", "5" }, { "username", "dupe5" } });
        const auto parsed = people::parseProfiles(list, tag);
        QCOMPARE(parsed.size(), people::kMaxProfilesPerFetch);
        QCOMPARE(parsed.first().username, QStringLiteral("dupe5"));
        QCOMPARE(std::count_if(parsed.cbegin(), parsed.cend(), [](const people::Profile& p) { return p.peer.endsWith(QStringLiteral("-5")); }), 1);
    }

    void profileBatches() {
        const QString a = peer::tagOfServerKey(serverKey(1));
        const QString b = peer::tagOfServerKey(serverKey(2));
        QStringList peers{ QStringLiteral("12"), peer::unansweredKey(a, QStringLiteral("ghost")) };
        for (int i = 1; i <= 230; ++i) peers << peer::remoteKey(a, QString::number(i));
        peers << peer::remoteKey(b, QStringLiteral("9")) << peer::remoteKey(a, QStringLiteral("1"));

        const auto batches = people::profileBatches(peers);
        QCOMPARE(batches.size(), 4);   // 100 + 100 + 30 of a, then b's one
        QCOMPARE(batches.at(0).first, a);
        QCOMPARE(batches.at(0).second.size(), 100);
        QCOMPARE(batches.at(2).second.size(), 30);
        QCOMPARE(batches.at(3), (QPair<QString, QStringList>{ b, QStringList{ QStringLiteral("9") } }));
        for (const auto& batch : batches)
            for (const QString& userId : batch.second) QVERIFY(synapsys::model::ids::isUserId(userId) && userId.toULongLong() < (quint64(1) << 63));
        QVERIFY(people::profileBatches({ QStringLiteral("5"), QStringLiteral("x") }).isEmpty());
    }

    void profileStore() {
        auto& store = PlexusPeersStore::instance();
        store.open(kAccount, kKey);

        // PEERS: a server's own name (cleaned), its icon's hash, the largest file it takes.
        const QByteArray kestrel = serverKey(3);
        QJsonObject entry = peerEntry(QStringLiteral("kestrel"), kestrel);
        entry["name"] = QStringLiteral("Kestrel") + QChar(0x202E) + QStringLiteral(" Hall\n");
        entry["iconHash"] = QString(64, QLatin1Char('c'));
        entry["maxFileMb"] = 25;
        QJsonObject other = peerEntry(QStringLiteral("osprey"), serverKey(4));
        other["iconHash"] = QStringLiteral("notahash");
        other["maxFileMb"] = -4;
        store.applyPeers(PlexusPeersStore::parsePeers(QJsonArray{ entry, other }));
        const auto k = store.byAlias(QStringLiteral("kestrel"));
        QVERIFY(k);
        QCOMPARE(k->name, QStringLiteral("Kestrel Hall"));
        QCOMPARE(k->iconHash, QString(64, QLatin1Char('c')));
        QCOMPARE(k->maxFileMb, 25);
        QVERIFY(store.byAlias(QStringLiteral("osprey"))->iconHash.isEmpty());
        QCOMPARE(store.byAlias(QStringLiteral("osprey"))->maxFileMb, 0);

        // The link goes down (PEERS says 0): the last cap said while up stays, so queued sends still take files.
        // A server no longer linked has none; one that comes up again says its own.
        QJsonObject down = entry;
        down["up"] = false;
        down["maxFileMb"] = 0;
        store.applyPeers(PlexusPeersStore::parsePeers(QJsonArray{ down, other }));
        QCOMPARE(store.byAlias(QStringLiteral("kestrel"))->maxFileMb, 25);
        store.applyPeers(PlexusPeersStore::parsePeers(QJsonArray{ down, other }));
        QCOMPARE(store.byAlias(QStringLiteral("kestrel"))->maxFileMb, 25);
        store.applyPeers(PlexusPeersStore::parsePeers(QJsonArray{ other }));
        QCOMPARE(store.byTag(k->tag)->maxFileMb, 0);
        store.applyPeers(PlexusPeersStore::parsePeers(QJsonArray{ down, other }));
        QCOMPARE(store.byAlias(QStringLiteral("kestrel"))->maxFileMb, 0);
        entry["maxFileMb"] = 10;
        store.applyPeers(PlexusPeersStore::parsePeers(QJsonArray{ entry, other }));
        QCOMPARE(store.byAlias(QStringLiteral("kestrel"))->maxFileMb, 10);

        // What a call with its people can use (17g-4): absent is nothing; gone with the link.
        QVERIFY(!store.byAlias(QStringLiteral("kestrel"))->callHost && !store.byAlias(QStringLiteral("kestrel"))->callRelay);
        entry["calls"] = QJsonObject{ {"host", true}, {"relay", false} };
        other["calls"] = QJsonObject{ {"host", "yes"}, {"relay", true} };
        store.applyPeers(PlexusPeersStore::parsePeers(QJsonArray{ entry, other }));
        QVERIFY(store.byAlias(QStringLiteral("kestrel"))->callHost);
        QVERIFY(!store.byAlias(QStringLiteral("kestrel"))->callRelay);
        QVERIFY(!store.byAlias(QStringLiteral("osprey"))->callHost);
        QVERIFY(store.byAlias(QStringLiteral("osprey"))->callRelay);
        store.applyPeers(PlexusPeersStore::parsePeers(QJsonArray{ other }));
        QVERIFY(!store.byTag(k->tag)->callHost);
        entry.remove("calls");
        other.remove("calls");
        store.applyPeers(PlexusPeersStore::parsePeers(QJsonArray{ entry, other }));

        // A profile: name, display name (cleaned again here), picture; told once per change.
        const QString juno = peer::remoteKey(k->tag, QStringLiteral("77"));
        QSignalSpy names(&store, &PlexusPeersStore::namesChanged);
        store.noteProfile(juno, QStringLiteral("juno"), { QStringLiteral("Juno\u0000 M."), QString(64, QLatin1Char('d')), QStringLiteral("Makes\u202e\nbenches"),
                                                         QStringLiteral("At the\nworkshop"), QString(64, QLatin1Char('e')) });
        QCOMPARE(names.count(), 1);
        QCOMPARE(store.profileOf(juno).bio, QStringLiteral("Makes\nbenches"));   // lines kept, nothing invisible
        QCOMPARE(store.profileOf(juno).customStatus, QStringLiteral("At the workshop"));
        QCOMPARE(store.profileOf(juno).bannerHash, QString(64, QLatin1Char('e')));
        QCOMPARE(store.nameOf(juno), QStringLiteral("juno"));
        QCOMPARE(store.profileOf(juno).displayName, QStringLiteral("Juno M."));
        QCOMPARE(store.profileOf(juno).avatarHash, QString(64, QLatin1Char('d')));
        QCOMPARE(store.shownName(juno), QStringLiteral("juno@kestrel"));   // the address never takes the display name
        store.noteProfile(juno, QStringLiteral("juno"), { QStringLiteral("Juno M."), QString(64, QLatin1Char('d')), QStringLiteral("Makes\nbenches"),
                                                         QStringLiteral("At the workshop"), QString(64, QLatin1Char('e')) });
        QCOMPARE(names.count(), 1);

        // Not for a local key, nor without a valid username.
        store.noteProfile(QStringLiteral("77"), QStringLiteral("juno"), { QStringLiteral("x"), {}, {}, {}, {} });
        store.noteProfile(peer::remoteKey(k->tag, QStringLiteral("78")), QStringLiteral("x"), { QStringLiteral("x"), {}, {}, {}, {} });
        QVERIFY(store.profileOf(QStringLiteral("77")).displayName.isEmpty());
        QVERIFY(store.nameOf(peer::remoteKey(k->tag, QStringLiteral("78"))).isEmpty());

        // Sealed with the names: back after a close and an open, maxFileMb not (PEERS says it again).
        store.close();
        store.open(kAccount, kKey);
        QCOMPARE(store.profileOf(juno).displayName, QStringLiteral("Juno M."));
        QCOMPARE(store.profileOf(juno).avatarHash, QString(64, QLatin1Char('d')));
        QCOMPARE(store.profileOf(juno).bannerHash, QString(64, QLatin1Char('e')));
        QCOMPARE(store.byTag(k->tag)->name, QStringLiteral("Kestrel Hall"));
        QCOMPARE(store.byTag(k->tag)->iconHash, QString(64, QLatin1Char('c')));
        QCOMPARE(store.byTag(k->tag)->maxFileMb, 0);

        // Forgotten (their account is gone there, or blocked): display name and picture go, the name stays for history.
        store.forgetProfile(juno);
        QVERIFY(store.profileOf(juno).displayName.isEmpty());
        QVERIFY(store.profileOf(juno).avatarHash.isEmpty());
        QCOMPARE(store.nameOf(juno), QStringLiteral("juno"));
        store.close();
        store.open(kAccount, kKey);
        QVERIFY(store.profileOf(juno).avatarHash.isEmpty());
        store.close();
    }

    // --- Blocks -------------------------------------------------------------------------------

    void remoteBlocks() {
        auto& blocks = BlockedUsers::instance();
        const QByteArray kestrel = serverKey(3);
        const QString fp = peer::fingerprintOf(kestrel);
        const QString tag = peer::tagOfServerKey(kestrel);
        bool known = false;
        blocks.setServerResolver([&](const QString& fingerprint) { return known && fingerprint == fp ? tag : QString(); });

        // A login's list: someone here, and linked servers' people by fingerprint; their server not known yet.
        QSignalSpy changed(&blocks, &BlockedUsers::changed);
        blocks.reset(QJsonArray{
            QJsonObject{ { "userId", "5" }, { "at", "100" } },
            QJsonObject{ { "server", fp.toUpper() }, { "userId", "77" }, { "at", "200" } },
            QJsonObject{ { "server", fp }, { "userId", "9223372036854775808" } },        // a client's own range: never
            QJsonObject{ { "server", "nothex" }, { "userId", "78" } },
            QJsonObject{ { "server", fp }, { "userId", "0" } },
            QJsonObject{ { "userId", peer::remoteKey(tag, QStringLiteral("79")) } },     // a remote id with no server: never
        });
        QVERIFY(blocks.isBlocked(QStringLiteral("5")));
        QCOMPARE(blocks.size(), 1);
        QCOMPARE(blocks.pendingCount(), 1);
        QVERIFY(!blocks.isBlocked(peer::remoteKey(tag, QStringLiteral("79"))));

        // The server known (PEERS or the store): taken under its store key, with when.
        known = true;
        changed.clear();
        blocks.resolvePending();
        const QString juno = peer::remoteKey(tag, QStringLiteral("77"));
        QVERIFY(blocks.isBlocked(juno));
        QCOMPARE(blocks.blockedAt(juno), qint64(200));
        QCOMPARE(blocks.pendingCount(), 0);
        QCOMPARE(changed.count(), 1);
        blocks.resolvePending();
        QCOMPARE(changed.count(), 1);

        // A server known at login: taken at once. BLOCKS_CHANGED (its id made a store key already) applies as any.
        blocks.reset(QJsonArray{ QJsonObject{ { "server", fp }, { "userId", "77" }, { "at", "1" } } });
        QVERIFY(blocks.isBlocked(juno));
        blocks.apply(juno, false, 0);
        QVERIFY(!blocks.isBlocked(juno));
        blocks.apply(juno, true, 5);
        QVERIFY(blocks.isBlocked(juno));

        // The shared cap counts what waits too; clear forgets both.
        known = false;
        QJsonArray many;
        for (int i = 1; i <= BlockedUsers::kMaxEntries + 20; ++i) many.append(QJsonObject{ { "server", fp }, { "userId", QString::number(i) } });
        blocks.reset(many);
        QCOMPARE(blocks.size() + blocks.pendingCount(), BlockedUsers::kMaxEntries);
        blocks.clear();
        QCOMPARE(blocks.pendingCount(), 0);
        QVERIFY(blocks.isEmpty());
        blocks.setServerResolver({});
    }

    // --- Endings ------------------------------------------------------------------------------

    void endVariants() {
        const QString tag = peer::tagOfServerKey(serverKey(1));
        const QString remote = peer::remoteKey(tag, QStringLiteral("77"));
        using Kind = people::EndKind;

        QCOMPARE(people::endKindOf(QJsonObject{ { "fromUserId", remote }, { "forgotten", true } }), Kind::Forgotten);
        QCOMPARE(people::endKindOf(QJsonObject{ { "fromUserId", remote }, { "by", "server" } }), Kind::ServerBlocked);
        QCOMPARE(people::endKindOf(QJsonObject{ { "fromUserId", remote }, { "by", "server" }, { "forgotten", true } }), Kind::Forgotten);
        QCOMPARE(people::endKindOf(QJsonObject{ { "fromUserId", remote } }), Kind::Person);
        QCOMPARE(people::endKindOf(QJsonObject{ { "fromUserId", remote }, { "forgotten", "true" } }), Kind::Person);
        QCOMPARE(people::endKindOf(QJsonObject{ { "fromUserId", remote }, { "forgotten", false } }), Kind::Person);
        QCOMPARE(people::endKindOf(QJsonObject{ { "fromUserId", remote }, { "by", "Server" } }), Kind::Person);
        QCOMPARE(people::endKindOf(QJsonObject{ { "fromUserId", remote }, { "by", "operator" } }), Kind::Person);

        // Someone here, whatever it carries: their own word ends it, never the server's.
        QCOMPARE(people::endKindOf(QJsonObject{ { "fromUserId", "5" }, { "forgotten", true } }), Kind::Person);
        QCOMPARE(people::endKindOf(QJsonObject{ { "fromUserId", "5" }, { "by", "server" } }), Kind::Person);

        // One's own device's copy of an ending (it names the conversation's peer in toUserId): never a closing.
        QCOMPARE(people::endKindOf(QJsonObject{ { "fromUserId", "5" }, { "toUserId", remote }, { "forgotten", true } }), Kind::Person);
        QCOMPARE(people::endKindOf(QJsonObject{ { "fromUserId", remote }, { "toUserId", "5" }, { "by", "server" } }), Kind::Person);
        QCOMPARE(people::endKindOf(QJsonObject{}), Kind::Person);
    }
};

QTEST_GUILESS_MAIN(TestPlexusPeople)
#include "tst_plexuspeople.moc"
