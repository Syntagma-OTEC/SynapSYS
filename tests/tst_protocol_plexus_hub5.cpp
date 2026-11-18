/**
 * @file tst_protocol_plexus_hub5.cpp
 * @brief Moving a Plexus Hub to another host between real servers (17g-6d, protocol 68).
 *
 * One part of the protocol tests, against three servers of its own: A (the
 * part's server, the hub's first host), B (the target) and C (taking part;
 * MAX_HUBS_PER_SERVER 1, so a move there is TOO_LARGE while it hosts one of
 * its own). A is linked with B ("kestrel" on A, "syntagma" on B) and with C
 * ("basalt" on A, "syntagma" on C); B and C are linked too ("basalt" on B,
 * "kestrel" on C). Two peers the test plays itself (support/PlexusFixture.h):
 * D, linked with A only and taking part in the hub (it cannot follow it to
 * B), and P, linked with B, an old host that sends more than it announced.
 *
 * What is checked: the start (operator and owner), its refusals, decline,
 * cancel by the owner, by A's operator and by B's operator; the hub read-only
 * while it is copied (MOVING on posts at A and from C, joins, leaves, channel
 * acts, uploads, call tickets) while reading works; a stalled copy opening
 * the hub again on A; TOO_LARGE at C's accept; a played old host held to its
 * counts and a hub id that collides; then the move to B: B hosts, A and C
 * take part (re-keyed, HUB_MOVED to their members), D leaves (hub/removed
 * moved); posts, replies, edits, deletions, reactions, pins, roles, bans,
 * members, pictures and files read back from every server, old signatures
 * verifying through the former hosts' chain under A's key; new acts signed
 * for B; MOVED for anything sent for the hub at A; and a second move, B to C
 * by the owner, that appends the chain.
 */

#include "support/ProtocolCase.h"
#include "support/PlexusFixture.h"
#include "support/PlexusDmSide.h"

#include <QScopeGuard>

using synapsys::test::DmSide;
using synapsys::test::ExtraServer;
using synapsys::test::FakeLinkPeer;

namespace {
    using Account = DmSide::Account;

    /** @brief The test hook of the server (HubHandler.h): a move's stall window and whether a target holds its pulls. */
    constexpr quint32 kTestHubMove = 0x001C00F4;
    constexpr quint32 kTestHubMoveResponse = 0x101C00F4;

    /** @brief A valid 1x1 PNG, as a client uploads an avatar. */
    const char* const kTinyPng = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg==";

    QByteArray blake(const QByteArray& data, int bytes = 32) {
        QByteArray out(bytes, '\0');
        crypto_generichash(reinterpret_cast<unsigned char*>(out.data()), static_cast<size_t>(bytes), reinterpret_cast<const unsigned char*>(data.constData()),
                           static_cast<unsigned long long>(data.size()), nullptr, 0);
        return out;
    }

    QString fpOf(const QByteArray& key) { return QString::fromLatin1(blake(key).toHex()); }
    QString hashOf(const QByteArray& blob) { return QString::fromLatin1(blake(blob).toHex()); }

    QString randomId() {
        QByteArray b(16, '\0');
        randombytes_buf(b.data(), 16);
        return QString::fromLatin1(b.toHex());
    }

    QString parkedId(const QString& homeFp, const QString& attachmentId) {
        const QByteArray input = QByteArrayLiteral("SynapSYS/plexus/file/v1") + QByteArray::fromHex(homeFp.toLatin1())
                               + QByteArray::fromHex(attachmentId.toLatin1());
        return QString::fromLatin1(blake(input, 16).toHex());
    }

    bool verified(const QByteArray& key, const QByteArray& sig, const QByteArray& message) {
        return key.size() == crypto_sign_PUBLICKEYBYTES && sig.size() == crypto_sign_BYTES
            && crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(sig.constData()),
                                           reinterpret_cast<const unsigned char*>(message.constData()),
                                           static_cast<unsigned long long>(message.size()),
                                           reinterpret_cast<const unsigned char*>(key.constData())) == 0;
    }

    QByteArray filesSection(const QJsonArray& files) {
        if (files.isEmpty()) return QByteArray();
        QByteArray out(1, '\0');
        for (const QJsonValue& v : files)
            out += v.toObject().value("id").toString().toLatin1() + ':' + v.toObject().value("hash").toString().toLatin1() + '\n';
        return out;
    }

    QByteArray payloadOf(const QJsonObject& f) {
        const QString op = f.value("op").toString();
        const QByteArray files = filesSection(f.value("files").toArray());
        if (op == QLatin1String("post") || op == QLatin1String("edit")) return f.value("text").toString().toUtf8() + files;
        if (op == QLatin1String("reply")) return f.value("thread").toString().toLatin1() + f.value("text").toString().toUtf8() + files;
        if (op == QLatin1String("react") || op == QLatin1String("unreact")) return f.value("emoji").toString().toUtf8();
        const QJsonObject t = f.value("target").toObject();
        const QByteArray target = (t.value("fp").toString() + QLatin1Char(':') + t.value("userId").toString()).toUtf8();
        if (op == QLatin1String("role")) return target + ':' + f.value("role").toString().toUtf8();
        if (op == QLatin1String("ban")) return target + (f.value("removePosts").toBool() ? ":1" : ":0");
        if (op == QLatin1String("move")) return QByteArrayLiteral("move:") + f.value("target").toString().toLatin1();
        if (op == QLatin1String("movecancel")) return QByteArrayLiteral("movecancel");
        return QByteArray();
    }
}

/**
 * @class TestProtocolPlexusHub5
 * @brief A hosts, B is the target, C takes part; D and P are played.
 */
class TestProtocolPlexusHub5 : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolPlexusHub5() : ProtocolCase(Setup::Owner) {
        envOverrides_.insert(QStringLiteral("PLEXUS_TEST_HOOKS"), QStringLiteral("1"));
        envOverrides_.insert(QStringLiteral("QUERY_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("CHAT_RATE_LIMIT"), QStringLiteral("400"));
        envOverrides_.insert(QStringLiteral("UPLOAD_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("TRANSFER_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
        envOverrides_.insert(QStringLiteral("MAX_CONNECTIONS_PER_ADDRESS"), QStringLiteral("60"));
        envOverrides_.insert(QStringLiteral("MAX_SESSIONS_PER_ACCOUNT"), QStringLiteral("12"));
        envOverrides_.insert(QStringLiteral("MAX_PRELOGIN_PER_ADDRESS"), QStringLiteral("40"));
        envOverrides_.insert(QStringLiteral("ACCEPT_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("LOGIN_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("PASSWORD_OP_RATE_LIMIT"), QStringLiteral("100000"));
    }

private:
    struct M {
        Account* a = nullptr;
        ProtocolClient* c = nullptr;
        char at = 'A';
    };

    struct File {
        QByteArray blob;
        QString id;
        QJsonObject ref() const { return QJsonObject{ {"id", id}, {"hash", hashOf(blob)} }; }
    };

    ExtraServer b_, c_;
    bool extrasUp_ = false;
    QString extrasWhy_;

    std::unique_ptr<ProtocolClient> adminA_, adminB_, adminC_;
    QByteArray keyA_, keyB_, keyC_;
    QString hexA_, hexB_, hexC_;
    std::unique_ptr<DmSide> sideA_, sideB_, sideC_;

    Account owner_, a1_, a2_, a3_, b1_, c1_;
    ProtocolClient ownerC_, a1C_, a2C_, a3C_, b1C_, c1C_;
    M owner, a1, a2, a3, b1, c1;

    char hostAt_ = 'A';          ///< Where the hub lives now.
    QString hub_, lobby_, news_;
    QString rootPost_, editedPost_, deletedPost_, pinnedPost_, replyPost_, filePostA_, filePostB_, reactedPost_;
    File fileA_, fileB_;
    QStringList postIds_;        ///< Every post of the lobby still there before the move (not replies).

#define REQUIRE_ALL()                                                                   \
    do {                                                                                \
        REQUIRE_SERVER();                                                               \
        if (!extrasUp_) QFAIL(qPrintable(extrasWhy_));                                  \
    } while (false)

    static QString freshSeed() {
        if (sodium_init() < 0) return QString();
        QByteArray seed(32, '\0');
        randombytes_buf(seed.data(), seed.size());
        return QString::fromLatin1(seed.toBase64());
    }

    static QString addressOf(quint16 port) { return QStringLiteral("127.0.0.1:%1").arg(port); }
    static QString describe(const QJsonObject& o) { return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)); }
    static QByteArray itemBody(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }
    static QString b64(const QByteArray& b) { return QString::fromLatin1(b.toBase64()); }

    static inline std::vector<ProtocolClient*> everyone_;
    static inline std::vector<FakeLinkPeer*> peers_;

    static void drainAll() {
        for (ProtocolClient* c : everyone_)
            if (c->connected()) c->drain();
        for (FakeLinkPeer* p : peers_)
            if (p->connected()) p->service(0);
    }

    static Frame ask(ProtocolClient& c, quint32 magic, quint32 answer, const QJsonObject& body, int timeoutMs = 15000) {
        drainAll();
        Frame f;
        f.status = 255;
        if (!c.connected()) return f;
        c.send(magic, body);
        if (!c.await(answer, &f, timeoutMs)) f.status = 255;
        return f;
    }

    static bool waitUntil(const std::function<bool()>& done, int timeoutMs = 20000) {
        QElapsedTimer clock;
        clock.start();
        do {
            if (done()) return true;
            drainAll();
            QThread::msleep(250);
        } while (clock.elapsed() < timeoutMs);
        return false;
    }

    static bool awaitWhere(ProtocolClient& c, quint32 magic, const std::function<bool(const QJsonObject&)>& wanted, Frame* out,
                           int timeoutMs = 15000) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < timeoutMs) {
            drainAll();
            Frame f;
            if (!c.await(magic, &f, static_cast<int>(std::min<qint64>(500, std::max<qint64>(100, timeoutMs - clock.elapsed()))))) continue;
            if (wanted(f.payload)) {
                if (out) *out = f;
                return true;
            }
        }
        return false;
    }

    static QJsonObject plexusPage(ProtocolClient& c) {
        c.forget();
        return ask(c, MAGIC_PLEXUS_LINKS_FETCH, MAGIC_PLEXUS_LINKS_FETCH_RESPONSE, {}).payload;
    }

    static QJsonObject linkNamed(const QJsonObject& p, const QString& alias) {
        for (const QJsonValue& v : p.value("links").toArray())
            if (v.toObject().value("alias").toString() == alias) return v.toObject();
        return {};
    }

    static bool waitState(ProtocolClient& c, const QString& alias, const QString& state, int timeoutMs = 60000) {
        return waitUntil([&] { return linkNamed(plexusPage(c), alias).value("state").toString() == state; }, timeoutMs);
    }

    static Frame addLink(ProtocolClient& c, const QString& alias, const QString& address, const QString& fingerprint) {
        c.forget();
        return ask(c, MAGIC_PLEXUS_LINK_ADD, MAGIC_PLEXUS_LINK_ADD_RESPONSE, { {"alias", alias}, {"address", address}, {"fingerprint", fingerprint} });
    }

    static QJsonObject adminPage(ProtocolClient& c) { return ask(c, MAGIC_HUB_ADMIN_FETCH, MAGIC_HUB_ADMIN_FETCH_RESPONSE, {}).payload; }

    static QJsonObject hostedNamed(const QJsonObject& page, const QString& hub) {
        for (const QJsonValue& v : page.value("hosted").toArray())
            if (v.toObject().value("hub").toString() == hub) return v.toObject();
        return {};
    }

    static QJsonObject moveRow(const QJsonObject& page, const char* direction, const QString& hub) {
        for (const QJsonValue& v : page.value("moves").toObject().value(QLatin1String(direction)).toArray())
            if (v.toObject().value("hub").toString() == hub) return v.toObject();
        return {};
    }

    static QString serverState(const QJsonObject& hosted, const QString& fp) {
        for (const QJsonValue& v : hosted.value("servers").toArray())
            if (v.toObject().value("fp").toString() == fp) return v.toObject().value("state").toString();
        return QString();
    }

    static QJsonObject listed(ProtocolClient& c, const QString& hub) {
        for (const QJsonValue& v : ask(c, MAGIC_HUB_LIST, MAGIC_HUB_LIST_RESPONSE, {}).payload.value("hubs").toArray())
            if (v.toObject().value("hub").toString() == hub) return v.toObject();
        return {};
    }

    static QJsonObject channelObject(const QJsonObject& entry, const QString& name) {
        for (const QJsonValue& v : entry.value("channels").toArray())
            if (v.toObject().value("name").toString() == name) return v.toObject();
        return {};
    }

    static QJsonObject postWithId(const QJsonArray& posts, const QString& postId) {
        for (const QJsonValue& v : posts)
            if (v.toObject().value("postId").toString() == postId) return v.toObject();
        return {};
    }

    static bool testMove(ProtocolClient& admin, int stallSeconds, bool hold) {
        return ask(admin, kTestHubMove, kTestHubMoveResponse, { {"stallSeconds", stallSeconds}, {"holdPull", hold} }).status == 0;
    }

    // --- Members and their acts ------------------------------------------------------------------------------

    QByteArray keyOf(char at) const { return at == 'A' ? keyA_ : at == 'B' ? keyB_ : keyC_; }
    QString fpAt(char at) const { return at == 'A' ? hexA_ : at == 'B' ? hexB_ : hexC_; }
    ProtocolClient& adminAt(char at) { return at == 'A' ? *adminA_ : at == 'B' ? *adminB_ : *adminC_; }
    QString hostFp(const M& m) const { return m.at == hostAt_ ? QString() : fpAt(hostAt_); }

    /** @brief A signed act of @p m, for the host with @p hostKey (the current one when empty). */
    QJsonObject sign(const M& m, QJsonObject f, const QByteArray& hostKey = QByteArray(), const QString& hostFpOverride = QStringLiteral("-")) const {
        const QString opId = randomId();
        const QString op = f.value("op").toString();
        if (op == QLatin1String("ban") || op == QLatin1String("role") || op == QLatin1String("move") || op == QLatin1String("movecancel")) {
            f.insert("channel", hub_);
            f.insert("postId", opId);
        }
        const qint64 time = QDateTime::currentMSecsSinceEpoch();
        const QByteArray key = hostKey.isEmpty() ? keyOf(hostAt_) : hostKey;
        const QByteArray message = synapsys::network::hubPostMessage(key, hub_.toLatin1(), f.value("channel").toString().toLatin1(), keyOf(m.at),
                                                                     m.a->userId.toULongLong(), op.toLatin1(), f.value("postId").toString().toLatin1(),
                                                                     time, blake(payloadOf(f)));
        f.insert("hostFp", hostFpOverride == QLatin1String("-") ? hostFp(m) : hostFpOverride);
        f.insert("hub", hub_);
        f.insert("opId", opId);
        f.insert("time", static_cast<double>(time));
        f.insert("sig", b64(signWith(m.a->signPriv, message)));
        return f;
    }

    /** @brief Sends an act and returns its final word: "stored" or the error (a queued act waits for its state). */
    QString settle(const M& m, const QJsonObject& body) {
        for (int attempt = 0; attempt < 40; ++attempt) {
            const QString opId = body.value("opId").toString();
            m.c->forget();
            const Frame f = ask(*m.c, MAGIC_HUB_OP, MAGIC_HUB_OP_RESPONSE, body, 20000);
            if (f.status == 255) return QStringLiteral("NO_ANSWER");
            if (f.status != 0 && f.payload.value("error").toString() == QLatin1String("RATE_LIMITED")) {
                QThread::msleep(1100);
                continue;
            }
            if (f.status != 0) return f.payload.value("error").toString();
            if (f.payload.value("status").toString() == QLatin1String("stored")) return QStringLiteral("stored");
            Frame st;
            if (!awaitWhere(*m.c, MAGIC_HUB_OP_STATE, [&](const QJsonObject& o) { return o.value("opId").toString() == opId; }, &st, 30000))
                return QStringLiteral("NO_STATE");
            const QString result = st.payload.value("state").toString() == QLatin1String("stored") ? QStringLiteral("stored")
                                                                                                    : st.payload.value("error").toString();
            if (result != QLatin1String("RATE_LIMITED")) return result;
            QThread::msleep(1100);
        }
        return QStringLiteral("RATE_LIMITED");
    }

    QString act(const M& m, const QJsonObject& f) { return settle(m, sign(m, f)); }

    QString post(const M& m, const QString& channel, const QString& text, QString* postId = nullptr, const QJsonArray& files = {}) {
        const QString id = randomId();
        if (postId) *postId = id;
        QJsonObject f{ {"op", "post"}, {"channel", channel}, {"postId", id}, {"text", text} };
        if (!files.isEmpty()) f.insert("files", files);
        return act(m, f);
    }

    QString upload(const M& m, const QByteArray& blob, QString* error = nullptr) {
        const Frame begin = ask(*m.c, MAGIC_ATTACH_BEGIN, MAGIC_ATTACH_BEGIN_RESPONSE,
                                { {"ref", randomId()}, {"size", static_cast<double>(blob.size())}, {"scope", "hub"}, {"hostFp", hostFp(m)}, {"hub", hub_} });
        if (begin.status != 0) {
            if (error) *error = begin.payload.value("error").toString();
            return QString();
        }
        const QString id = begin.payload.value("attachmentId").toString();
        const int chunk = begin.payload.value("chunkSize").toInt();
        const int count = begin.payload.value("chunkCount").toInt();
        for (int i = 0; i < count; ++i) {
            const Frame f = ask(*m.c, MAGIC_ATTACH_CHUNK, MAGIC_ATTACH_CHUNK_RESPONSE,
                                { {"attachmentId", id}, {"index", i}, {"data", b64(blob.mid(static_cast<qsizetype>(i) * chunk, chunk))} });
            if (f.status != 0) {
                if (error) *error = QStringLiteral("CHUNK:") + f.payload.value("error").toString();
                return QString();
            }
        }
        return m.at == hostAt_ ? id : parkedId(fpAt(m.at), id);
    }

    QByteArray fetch(const M& m, const QString& id, QString* error = nullptr) {
        QByteArray out;
        int count = 1;
        for (int i = 0; i < count; ++i) {
            Frame f;
            for (int attempt = 0; attempt < 30; ++attempt) {
                f = ask(*m.c, MAGIC_ATTACH_FETCH, MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", id}, {"index", i}, {"hostFp", hostFp(m)}, {"hub", hub_} });
                if (f.status == 0 || f.payload.value("error").toString() != QLatin1String("RATE_LIMITED")) break;
                QThread::msleep(500);
            }
            if (f.status != 0 || f.payload.value("index").toInt() != i) {
                if (error) *error = f.status == 255 ? QStringLiteral("NO_ANSWER") : f.payload.value("error").toString();
                return QByteArray();
            }
            count = f.payload.value("chunkCount").toInt();
            out += QByteArray::fromBase64(f.payload.value("data").toString().toLatin1());
        }
        return out;
    }

    Frame history(const M& m, const QString& channel, const QString& thread = QString(), qint64 before = 0) {
        QJsonObject req{ {"hostFp", hostFp(m)}, {"hub", hub_}, {"channel", channel}, {"limit", 50} };
        if (!thread.isEmpty()) req.insert("thread", thread);
        if (before > 0) req.insert("before", static_cast<double>(before));
        return ask(*m.c, MAGIC_HUB_HISTORY, MAGIC_HUB_HISTORY_RESPONSE, req);
    }

    /** @brief Every post of a channel, page by page. */
    QJsonArray wholeHistory(const M& m, const QString& channel, QJsonArray* cards = nullptr, QJsonArray* hosts = nullptr) {
        QJsonArray all;
        qint64 before = 0;
        for (int page = 0; page < 20; ++page) {
            const Frame f = history(m, channel, QString(), before);
            if (f.status != 0) return QJsonArray();
            for (const QJsonValue& v : f.payload.value("posts").toArray()) all.append(v);
            if (cards)
                for (const QJsonValue& v : f.payload.value("cards").toArray()) cards->append(v);
            if (hosts && f.payload.contains("hosts")) *hosts = f.payload.value("hosts").toArray();
            const QJsonArray posts = f.payload.value("posts").toArray();
            if (!f.payload.value("more").toBool() || posts.isEmpty()) break;
            before = static_cast<qint64>(posts.last().toObject().value("seq").toDouble());
        }
        return all;
    }

    // --- Signatures under the hub's hosts, as a client checks them ----------------------------------------------

    /**
     * @return The key of host @p fp as the chain names it (a former host) or the current host's; empty when the chain does not
     *         lead, link by link, to @p currentKey.
     */
    static QByteArray hostKeyIn(const QJsonArray& hosts, const QString& hub, const QByteArray& currentKey, const QString& fp) {
        for (int i = 0; i < hosts.size(); ++i) {
            const QJsonObject h = hosts.at(i).toObject();
            const QByteArray key = QByteArray::fromBase64(h.value("key").toString().toLatin1());
            const QByteArray next = i + 1 < hosts.size() ? QByteArray::fromBase64(hosts.at(i + 1).toObject().value("key").toString().toLatin1()) : currentKey;
            const qint64 time = static_cast<qint64>(h.value("time").toDouble());
            if (fpOf(key) != h.value("fp").toString() || fpOf(next) != h.value("next").toString()) return {};
            if (!verified(key, QByteArray::fromBase64(h.value("sig").toString().toLatin1()),
                          synapsys::network::hubMovedMessage(key, hub.toLatin1(), next, time)))
                return {};
        }
        if (fp.isEmpty() || fp == fpOf(currentKey)) return currentKey;
        for (const QJsonValue& v : hosts)
            if (v.toObject().value("fp").toString() == fp) return QByteArray::fromBase64(v.toObject().value("key").toString().toLatin1());
        return {};
    }

    /** @brief Whether a post's signature (or its edit's) verifies under the host it names, through @p hosts, with the author's card. */
    bool postValid(const QJsonObject& post, const QJsonArray& cards, const QJsonArray& hosts, const QString& channel, char authorAt, bool edit = false) const {
        const QJsonObject e = post.value("edit").toObject();
        const QJsonObject signedPart = edit ? e : post;
        const QByteArray hostKey = hostKeyIn(hosts, hub_, keyOf(hostAt_), signedPart.value("host").toString());
        if (hostKey.isEmpty()) return false;
        QJsonObject f{ {"op", edit ? "edit" : (post.contains("thread") ? "reply" : "post")}, {"text", signedPart.value("text")},
                       {"thread", post.value("thread")}, {"files", signedPart.value("files")} };
        const QJsonObject author = post.value("author").toObject();
        const QByteArray message = synapsys::network::hubPostMessage(hostKey, hub_.toLatin1(), channel.toLatin1(), keyOf(authorAt),
                                                                     author.value("userId").toString().toULongLong(),
                                                                     f.value("op").toString().toLatin1(), post.value("postId").toString().toLatin1(),
                                                                     static_cast<qint64>(signedPart.value("time").toDouble()), blake(payloadOf(f)));
        for (const QJsonValue& c : cards) {
            if (c.toObject().value("fp") != author.value("fp") || c.toObject().value("userId") != author.value("userId")) continue;
            if (verified(QByteArray::fromBase64(c.toObject().value("signPub").toString().toLatin1()),
                         QByteArray::fromBase64(signedPart.value("sig").toString().toLatin1()), message))
                return true;
        }
        return false;
    }

    /** @brief Whether a card verifies under the host it names, through @p hosts, signed by its server's key. */
    bool cardValid(const QJsonObject& card, const QJsonArray& hosts, char at) const {
        const QByteArray hostKey = hostKeyIn(hosts, hub_, keyOf(hostAt_), card.value("host").toString());
        if (hostKey.isEmpty()) return false;
        const QByteArray message = synapsys::network::hubMemberMessage(
            hostKey, hub_.toLatin1(), keyOf(at), card.value("userId").toString().toULongLong(), card.value("username").toString().toUtf8(),
            card.value("displayName").toString().toUtf8(), card.value("avatarHash").toString().toLatin1(),
            QByteArray::fromBase64(card.value("signPub").toString().toLatin1()), static_cast<qint64>(card.value("issuedAt").toDouble()));
        return verified(keyOf(at), QByteArray::fromBase64(card.value("cardSig").toString().toLatin1()), message);
    }

    bool member(DmSide& side, const QString& prefix, Account& a, ProtocolClient& c, QString* why) {
        if (!side.registerAccount(prefix, &a)) {
            *why = QStringLiteral("could not register ") + prefix;
            return false;
        }
        if (!side.connect(c, a, 0, why)) return false;
        c.collect(200);
        return true;
    }

    bool ownerAsMember(QString* why) {
        owner_.userId = ownerId_;
        owner_.user = QStringLiteral("admin");
        owner_.pass = ownerPass_;
        owner_.signPub.resize(crypto_sign_PUBLICKEYBYTES);
        owner_.signPriv.resize(crypto_sign_SECRETKEYBYTES);
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(owner_.signPub.data()), reinterpret_cast<unsigned char*>(owner_.signPriv.data()));
        owner_.dhHex = DmSide::randomHex(crypto_scalarmult_BYTES);
        owner_.keeper = sideA_->newDevice();
        return sideA_->connect(ownerC_, owner_, 0, why);
    }

    bool joinAndWait(const M& m) {
        const Frame f = ask(*m.c, MAGIC_HUB_JOIN, MAGIC_HUB_JOIN_RESPONSE, { {"hostFp", hostFp(m)}, {"hub", hub_} });
        if (f.status != 0) return false;
        return waitUntil([&] { return listed(*m.c, hub_).value("joined").toBool(); });
    }

    /** @brief Starts a move by A's operator (or @p admin's) to @p target; the answer. */
    Frame operatorMove(ProtocolClient& admin, const QString& target) {
        return ask(admin, MAGIC_HUB_ADMIN_MOVE, MAGIC_HUB_ADMIN_MOVE_RESPONSE, { {"hub", hub_}, {"target", target} }, 20000);
    }

    /** @brief The owner's signed move to @p target: its answer, asked again while the owner's act budget is spent. */
    Frame ownerMove(const QString& target) {
        Frame f;
        for (int attempt = 0; attempt < 20; ++attempt) {
            f = ask(ownerC_, MAGIC_HUB_OP, MAGIC_HUB_OP_RESPONSE, sign(owner, { {"op", "move"}, {"target", target} }), 20000);
            if (f.payload.value("error").toString() != QLatin1String("RATE_LIMITED")) return f;
            QThread::msleep(1100);
        }
        return f;
    }

    Frame answerMove(ProtocolClient& admin, const QString& hostFpText, bool accept) {
        return ask(admin, MAGIC_HUB_ADMIN_MOVE_ANSWER, MAGIC_HUB_ADMIN_MOVE_ANSWER_RESPONSE, { {"hostFp", hostFpText}, {"hub", hub_}, {"accept", accept} });
    }

    /** @brief Waits until the old host's operator page shows the move in @p state ("" for none). */
    bool waitOutgoing(ProtocolClient& admin, const QString& state, int timeoutMs = 20000) {
        return waitUntil([&] { return moveRow(adminPage(admin), "outgoing", hub_).value("state").toString() == state; }, timeoutMs);
    }

    bool waitIncoming(ProtocolClient& admin, const QString& state, int timeoutMs = 20000) {
        return waitUntil([&] { return moveRow(adminPage(admin), "incoming", hub_).value("state").toString() == state; }, timeoutMs);
    }

    /** @brief Whether the hub is writable on A again: a post by a1 is stored. */
    bool writable(const M& m) { return post(m, lobby_, QStringLiteral("still here")) == QLatin1String("stored"); }

    // --- The played servers --------------------------------------------------------------------------------------

    /** @brief A played server with hub/v1 linked with @p port's server under @p alias there. */
    bool playedLink(FakeLinkPeer& peer, ProtocolClient& admin, quint16 port, const QString& alias, QString* why) {
        peer.setFeatures({ QStringLiteral("link/v1"), QStringLiteral("hub/v1") });
        peer.setAutoPong(true);
        if (addLink(admin, alias, QStringLiteral("127.0.0.1:9"), peer.fingerprint()).status != 0) {
            *why = alias + QStringLiteral(": link not added");
            return false;
        }
        if (!peer.open(port, why) || !peer.hello(why)) return false;
        if (!waitState(admin, alias, QStringLiteral("up"), 10000)) {
            *why = alias + QStringLiteral(": link not up");
            return false;
        }
        return true;
    }

private slots:
    void initTestCase() {
        ProtocolCase::initTestCase();
        if (!usable_) return;

        QHash<QString, QString> env{
            {"PLEXUS_TEST_HOOKS", "1"},
            {"SEND_STALL_SECS", "3"},
            {"MAX_CONNECTIONS_PER_ADDRESS", "60"},
            {"MAX_SESSIONS_PER_ACCOUNT", "12"},
            {"MAX_PRELOGIN_PER_ADDRESS", "40"},
            {"ACCEPT_RATE_LIMIT", "100000"},
            {"LOGIN_RATE_LIMIT", "100000"},
            {"PASSWORD_OP_RATE_LIMIT", "100000"},
            {"QUERY_RATE_LIMIT", "100000"},
            {"CHAT_RATE_LIMIT", "400"},
            {"UPLOAD_RATE_LIMIT", "100000"},
            {"TRANSFER_RATE_LIMIT", "100000"},
        };
        env.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
        const bool startedB = b_.start(env, &extrasWhy_);
        env.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
        env.insert(QStringLiteral("MAX_HUBS_PER_SERVER"), QStringLiteral("1"));
        if (!startedB || !c_.start(env, &extrasWhy_)) {
            extrasWhy_ = QStringLiteral("the second or third server did not start: ") + extrasWhy_;
            return;
        }

        Frame f;
        adminA_ = std::make_unique<ProtocolClient>();
        adminB_ = std::make_unique<ProtocolClient>();
        adminC_ = std::make_unique<ProtocolClient>();
        if (!loginOwner(*adminA_, &f) || f.status != 0 || !b_.loginOwner(*adminB_, nullptr) || !c_.loginOwner(*adminC_, nullptr)) {
            extrasWhy_ = QStringLiteral("an owner could not log in");
            return;
        }
        for (auto* c : { adminA_.get(), adminB_.get(), adminC_.get() }) c->collect(300);
        keyA_ = adminA_->serverIdentityKey();
        keyB_ = adminB_->serverIdentityKey();
        keyC_ = adminC_->serverIdentityKey();
        hexA_ = fpOf(keyA_);
        hexB_ = fpOf(keyB_);
        hexC_ = fpOf(keyC_);

        const QString fpA = plexusPage(*adminA_).value("ownFingerprint").toString();
        const QString fpB = plexusPage(*adminB_).value("ownFingerprint").toString();
        const QString fpC = plexusPage(*adminC_).value("ownFingerprint").toString();
        const bool linked = addLink(*adminA_, QStringLiteral("kestrel"), addressOf(b_.port()), fpB).status == 0
                         && addLink(*adminB_, QStringLiteral("syntagma"), addressOf(server_.port()), fpA).status == 0
                         && addLink(*adminA_, QStringLiteral("basalt"), addressOf(c_.port()), fpC).status == 0
                         && addLink(*adminC_, QStringLiteral("syntagma"), addressOf(server_.port()), fpA).status == 0
                         && addLink(*adminB_, QStringLiteral("basalt"), addressOf(c_.port()), fpC).status == 0
                         && addLink(*adminC_, QStringLiteral("kestrel"), addressOf(b_.port()), fpB).status == 0;
        if (!linked || !waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up")) || !waitState(*adminA_, QStringLiteral("basalt"), QStringLiteral("up"))
            || !waitState(*adminB_, QStringLiteral("syntagma"), QStringLiteral("up")) || !waitState(*adminC_, QStringLiteral("syntagma"), QStringLiteral("up"))
            || !waitState(*adminB_, QStringLiteral("basalt"), QStringLiteral("up")) || !waitState(*adminC_, QStringLiteral("kestrel"), QStringLiteral("up"))) {
            extrasWhy_ = QStringLiteral("the links did not come up");
            return;
        }

        sideA_ = std::make_unique<DmSide>(server_.port(), [this](ProtocolClient& c) {
            Frame login;
            return loginOwner(c, &login) && login.status == 0;
        });
        sideB_ = std::make_unique<DmSide>(b_.port(), [this](ProtocolClient& c) { return b_.loginOwner(c, nullptr); });
        sideC_ = std::make_unique<DmSide>(c_.port(), [this](ProtocolClient& c) { return c_.loginOwner(c, nullptr); });
        QString why;
        if (!ownerAsMember(&why) || !member(*sideA_, QStringLiteral("mone"), a1_, a1C_, &why) || !member(*sideA_, QStringLiteral("mtwo"), a2_, a2C_, &why)
            || !member(*sideA_, QStringLiteral("mthree"), a3_, a3C_, &why) || !member(*sideB_, QStringLiteral("none"), b1_, b1C_, &why)
            || !member(*sideC_, QStringLiteral("pone"), c1_, c1C_, &why)) {
            extrasWhy_ = QStringLiteral("the members could not be set up: ") + why;
            return;
        }
        // Pictures for b1 and c1: their cards sign the hash, the host keeps the picture; both move.
        if (ask(b1C_, MAGIC_UPDATE, MAGIC_UPDATE_RESPONSE, { {"avatar", QString::fromLatin1(kTinyPng)} }).status != 0
            || ask(c1C_, MAGIC_UPDATE, MAGIC_UPDATE_RESPONSE, { {"avatar", QString::fromLatin1(kTinyPng)} }).status != 0) {
            extrasWhy_ = QStringLiteral("a picture was not taken");
            return;
        }
        owner = { &owner_, &ownerC_, 'A' };
        a1 = { &a1_, &a1C_, 'A' };
        a2 = { &a2_, &a2C_, 'A' };
        a3 = { &a3_, &a3C_, 'A' };
        b1 = { &b1_, &b1C_, 'B' };
        c1 = { &c1_, &c1C_, 'C' };
        everyone_ = { adminA_.get(), adminB_.get(), adminC_.get(), &ownerC_, &a1C_, &a2C_, &a3C_, &b1C_, &c1C_ };
        extrasUp_ = true;
    }

    void cleanupTestCase() {
        everyone_.clear();
        peers_.clear();
        adminA_.reset();
        adminB_.reset();
        adminC_.reset();
        b_.fixture().stop();
        c_.fixture().stop();
        ProtocolCase::cleanupTestCase();
    }

    void aHubOfThreeServersFillsUp() {
        REQUIRE_ALL();

        Frame f = ask(ownerC_, MAGIC_HUB_NEW, MAGIC_HUB_NEW_RESPONSE, { {"name", QStringLiteral("Moving Hall")}, {"description", QStringLiteral("on the move")} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        hub_ = f.payload.value("hub").toString();
        for (const char* alias : { "kestrel", "basalt" })
            QVERIFY(ask(*adminA_, MAGIC_HUB_INVITE, MAGIC_HUB_INVITE_RESPONSE, { {"hub", hub_}, {"alias", alias} }).status == 0);
        for (ProtocolClient* admin : { adminB_.get(), adminC_.get() }) {
            QVERIFY(waitUntil([&] { return adminPage(*admin).value("invites").toArray().size() == 1; }));
            QVERIFY(ask(*admin, MAGIC_HUB_ANSWER, MAGIC_HUB_ANSWER_RESPONSE, { {"hostFp", hexA_}, {"hub", hub_}, {"accept", true} }).status == 0);
        }
        QVERIFY(waitUntil([&] {
            const QJsonObject hosted = hostedNamed(adminPage(*adminA_), hub_);
            return serverState(hosted, hexB_) == QLatin1String("member") && serverState(hosted, hexC_) == QLatin1String("member");
        }));
        f = ask(*adminA_, MAGIC_HUB_CHANNEL, MAGIC_HUB_CHANNEL_RESPONSE, { {"hub", hub_}, {"op", "add"}, {"name", "news"}, {"type", "announcement"} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        news_ = f.payload.value("channel").toString();
        for (const M& m : { owner, a1, a2, b1, c1 }) QVERIFY2(joinAndWait(m), qPrintable(m.a->user));
        lobby_ = channelObject(listed(b1C_, hub_), QStringLiteral("lobby")).value("id").toString();
        QVERIFY(lobby_.size() == 32);
        QVERIFY(waitUntil([&] { return !channelObject(listed(c1C_, hub_), QStringLiteral("news")).isEmpty(); }));

        // More than one page of the copy's posts (50 a page): 64 posts from all three servers, at the host's pace.
        for (int i = 0; i < 16; ++i)
            for (const M& m : { owner, a1, b1, c1 }) {
                QString id;
                QCOMPARE(post(m, lobby_, QStringLiteral("post %1 by %2").arg(i).arg(m.a->user), &id), QStringLiteral("stored"));
                postIds_ << id;
            }

        // A thread, an edit, a deletion, reactions, a pin, an announcement, a role, a ban.
        QCOMPARE(post(a1, lobby_, QStringLiteral("root of a thread"), &rootPost_), QStringLiteral("stored"));
        replyPost_ = randomId();
        QCOMPARE(act(c1, { {"op", "reply"}, {"channel", lobby_}, {"postId", replyPost_}, {"thread", rootPost_}, {"text", "a reply from C"} }),
                 QStringLiteral("stored"));
        QCOMPARE(post(b1, lobby_, QStringLiteral("before the edit"), &editedPost_), QStringLiteral("stored"));
        QCOMPARE(act(b1, { {"op", "edit"}, {"channel", lobby_}, {"postId", editedPost_}, {"text", "after the edit"} }), QStringLiteral("stored"));
        QCOMPARE(post(c1, lobby_, QStringLiteral("to be deleted"), &deletedPost_), QStringLiteral("stored"));
        QCOMPARE(act(c1, { {"op", "delete"}, {"channel", lobby_}, {"postId", deletedPost_} }), QStringLiteral("stored"));
        reactedPost_ = rootPost_;
        for (const M& m : { b1, c1, owner })
            QCOMPARE(act(m, { {"op", "react"}, {"channel", lobby_}, {"postId", reactedPost_}, {"emoji", QString::fromUtf8("\xf0\x9f\x91\x8d")} }),
                     QStringLiteral("stored"));
        pinnedPost_ = postIds_.at(3);
        QCOMPARE(act(owner, { {"op", "pin"}, {"channel", lobby_}, {"postId", pinnedPost_} }), QStringLiteral("stored"));
        QCOMPARE(post(owner, news_, QStringLiteral("an announcement")), QStringLiteral("stored"));
        QCOMPARE(act(owner, { {"op", "role"}, {"target", QJsonObject{ {"fp", hexB_}, {"userId", b1_.userId} }}, {"role", "moderator"} }),
                 QStringLiteral("stored"));
        QCOMPARE(act(owner, { {"op", "ban"}, {"target", QJsonObject{ {"fp", hexA_}, {"userId", a2_.userId} }}, {"removePosts", false} }),
                 QStringLiteral("stored"));

        // Files: at the host and from B.
        fileA_.blob = randomBlob(300 * 1024);
        fileA_.id = upload(a1, fileA_.blob);
        fileB_.blob = randomBlob(600 * 1024);
        fileB_.id = upload(b1, fileB_.blob);
        QVERIFY(!fileA_.id.isEmpty() && !fileB_.id.isEmpty());
        QCOMPARE(post(a1, lobby_, QStringLiteral("file from A"), &filePostA_, QJsonArray{ fileA_.ref() }), QStringLiteral("stored"));
        QCOMPARE(post(b1, lobby_, QStringLiteral("file from B"), &filePostB_, QJsonArray{ fileB_.ref() }), QStringLiteral("stored"));
        postIds_ << rootPost_ << editedPost_ << filePostA_ << filePostB_;
    }

    void aMoveIsStartedOnlyWhereItCanGo() {
        REQUIRE_ALL();

        // The operator's alone; a server not linked; the host itself; a malformed target.
        Frame f = ask(a1C_, MAGIC_HUB_ADMIN_MOVE, MAGIC_HUB_ADMIN_MOVE_RESPONSE, { {"hub", hub_}, {"target", hexB_} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(operatorMove(*adminA_, fpOf(randomBlob(32))).payload.value("error").toString(), QStringLiteral("NOT_LINKED"));
        QCOMPARE(operatorMove(*adminA_, hexA_).payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(operatorMove(*adminA_, QStringLiteral("nothex")).payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        // Only the owner moves by act; a member's move is NOT_ALLOWED.
        const QString target = hexB_;
        QCOMPARE(act(a1, { {"op", "move"}, {"target", target} }), QStringLiteral("NOT_ALLOWED"));
        // Nothing to cancel.
        QCOMPARE(ask(*adminA_, MAGIC_HUB_ADMIN_MOVE, MAGIC_HUB_ADMIN_MOVE_RESPONSE, { {"hub", hub_}, {"cancel", true} }).payload.value("error").toString(),
                 QStringLiteral("NOT_FOUND"));
    }

    void aDeclinedMoveLeavesTheHubWhereItWas() {
        REQUIRE_ALL();
        Frame f = operatorMove(*adminA_, hexB_);
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(f.payload.value("unlinked").toArray().size(), 0);   // C is linked with B.

        // A second start while one is asked: MOVE_PENDING (hub, and link).
        QCOMPARE(operatorMove(*adminA_, hexC_).payload.value("error").toString(), QStringLiteral("MOVE_PENDING"));

        // Listed at both ends; the hub is not frozen while only asked.
        QVERIFY(waitIncoming(*adminB_, QStringLiteral("asked")));
        const QJsonObject incoming = moveRow(adminPage(*adminB_), "incoming", hub_);
        QCOMPARE(incoming.value("hostFp").toString(), hexA_);
        QVERIFY(incoming.value("posts").toInt() >= 64);
        QVERIFY(incoming.value("bytes").toDouble() >= 900 * 1024);
        QCOMPARE(moveRow(adminPage(*adminA_), "outgoing", hub_).value("by").toString(), QStringLiteral("operator"));
        QCOMPARE(listed(a1C_, hub_).value("moving").toObject().value("state").toString(), QStringLiteral("asked"));
        QCOMPARE(listed(a1C_, hub_).value("moving").toObject().value("to").toString(), hexB_);
        QVERIFY(writable(a1));

        QVERIFY(answerMove(*adminB_, hexA_, false).status == 0);
        QVERIFY(waitOutgoing(*adminA_, QString()));
        QVERIFY(moveRow(adminPage(*adminB_), "incoming", hub_).isEmpty());
        QVERIFY(listed(a1C_, hub_).value("moving").toObject().isEmpty());
    }

    void aMoveFreezesTheHubWhileItCopies() {
        REQUIRE_ALL();
        QVERIFY(testMove(*adminB_, 0, true));
        auto release = qScopeGuard([&] { testMove(*adminB_, 0, false); });

        // The owner moves it, by a signed act; B's operator accepts; B holds its pulls, so the copy waits.
        Frame f = ownerMove(hexB_);
        QVERIFY2(f.status == 0 && f.payload.value("status").toString() == QLatin1String("stored"), qPrintable(describe(f.payload)));
        QVERIFY(waitIncoming(*adminB_, QStringLiteral("asked")));
        QCOMPARE(moveRow(adminPage(*adminA_), "outgoing", hub_).value("by").toString(), QStringLiteral("owner"));
        QVERIFY(answerMove(*adminB_, hexA_, true).status == 0);
        QVERIFY(waitOutgoing(*adminA_, QStringLiteral("copying")));
        QVERIFY(waitUntil([&] { return listed(c1C_, hub_).value("moving").toObject().value("state").toString() == QLatin1String("copying"); }));

        // Every write answers MOVING: posts at the host and from C and B, a join, a leave, a channel, an upload, a call ticket.
        QCOMPARE(post(a1, lobby_, QStringLiteral("frozen?")), QStringLiteral("MOVING"));
        QCOMPARE(post(c1, lobby_, QStringLiteral("frozen from C?")), QStringLiteral("MOVING"));
        QCOMPARE(post(b1, lobby_, QStringLiteral("frozen from B?")), QStringLiteral("MOVING"));
        QCOMPARE(ask(a3C_, MAGIC_HUB_JOIN, MAGIC_HUB_JOIN_RESPONSE, { {"hostFp", ""}, {"hub", hub_} }).payload.value("error").toString(), QStringLiteral("MOVING"));
        QCOMPARE(ask(a1C_, MAGIC_HUB_LEAVE, MAGIC_HUB_LEAVE_RESPONSE, { {"hostFp", ""}, {"hub", hub_} }).payload.value("error").toString(), QStringLiteral("MOVING"));
        QCOMPARE(ask(c1C_, MAGIC_HUB_LEAVE, MAGIC_HUB_LEAVE_RESPONSE, { {"hostFp", hexA_}, {"hub", hub_} }).payload.value("error").toString(), QStringLiteral("MOVING"));
        QCOMPARE(ask(*adminA_, MAGIC_HUB_CHANNEL, MAGIC_HUB_CHANNEL_RESPONSE, { {"hub", hub_}, {"op", "add"}, {"name", "more"} }).payload.value("error").toString(),
                 QStringLiteral("MOVING"));
        QString error;
        QVERIFY(upload(a1, randomBlob(1000), &error).isEmpty());
        QCOMPARE(error, QStringLiteral("MOVING"));
        QCOMPARE(ask(a1C_, MAGIC_HUB_CALL_TICKET, MAGIC_HUB_CALL_TICKET_RESPONSE, { {"hostFp", ""}, {"hub", hub_}, {"channel", lobby_} })
                     .payload.value("error").toString(), QStringLiteral("MOVING"));
        QCOMPARE(act(owner, { {"op", "move"}, {"target", hexC_} }), QStringLiteral("MOVE_PENDING"));

        // A hub/answer from a linked server the hub never invited calls nothing off (only an invited server's answer would).
        {
            FakeLinkPeer stranger;
            peers_.push_back(&stranger);
            auto forget = qScopeGuard([&] { peers_.erase(std::remove(peers_.begin(), peers_.end(), &stranger), peers_.end()); });
            QString why;
            QVERIFY2(playedLink(stranger, *adminA_, server_.port(), QStringLiteral("osprey"), &why), qPrintable(why));
            stranger.sendItem(1, QStringLiteral("hub/answer"), itemBody({ {"hub", hub_}, {"accept", true} }), true);
            QVERIFY(!waitUntil([&] { return moveRow(adminPage(*adminA_), "outgoing", hub_).value("state").toString() != QLatin1String("copying"); }, 2000));
            QVERIFY(ask(*adminA_, MAGIC_PLEXUS_LINK_REMOVE, MAGIC_PLEXUS_LINK_REMOVE_RESPONSE, { {"alias", "osprey"} }).status == 0);
            QCOMPARE(moveRow(adminPage(*adminA_), "outgoing", hub_).value("state").toString(), QStringLiteral("copying"));
        }

        // Reading works: history at the host and from C, the members.
        QVERIFY(history(a1, lobby_).status == 0);
        QVERIFY(history(c1, lobby_).status == 0);
        QVERIFY(ask(c1C_, MAGIC_HUB_MEMBERS, MAGIC_HUB_MEMBERS_RESPONSE, { {"hostFp", hexA_}, {"hub", hub_}, {"offset", 0}, {"limit", 50} }).status == 0);

        // B's operator calls it off after accepting: the hub opens again on A, and nothing of it is left on B; members online
        // hear HUB_CHANGED (their banner goes with the list's moving{}).
        a1C_.forget();
        QVERIFY(answerMove(*adminB_, hexA_, false).status == 0);
        QVERIFY(waitOutgoing(*adminA_, QString()));
        QVERIFY(awaitWhere(a1C_, MAGIC_HUB_CHANGED, [](const QJsonObject&) { return true; }, nullptr));
        QVERIFY(listed(a1C_, hub_).value("moving").toObject().isEmpty());
        QVERIFY(writable(a1));
        QVERIFY(waitUntil([&] { return listed(c1C_, hub_).value("moving").toObject().isEmpty(); }));
        QVERIFY(writable(c1));
    }

    void theOwnerAndTheOperatorCallAMoveOff() {
        REQUIRE_ALL();
        QVERIFY(testMove(*adminB_, 0, true));
        auto release = qScopeGuard([&] { testMove(*adminB_, 0, false); });

        // The owner's signed movecancel.
        QVERIFY(operatorMove(*adminA_, hexB_).status == 0);
        QVERIFY(waitIncoming(*adminB_, QStringLiteral("asked")));
        QVERIFY(answerMove(*adminB_, hexA_, true).status == 0);
        QVERIFY(waitOutgoing(*adminA_, QStringLiteral("copying")));
        QCOMPARE(act(owner, { {"op", "movecancel"} }), QStringLiteral("stored"));
        QVERIFY(waitIncoming(*adminB_, QString()));
        QVERIFY(writable(a1));

        // A's operator.
        QVERIFY(operatorMove(*adminA_, hexB_).status == 0);
        QVERIFY(waitIncoming(*adminB_, QStringLiteral("asked")));
        QVERIFY(answerMove(*adminB_, hexA_, true).status == 0);
        QVERIFY(waitOutgoing(*adminA_, QStringLiteral("copying")));
        QVERIFY(ask(*adminA_, MAGIC_HUB_ADMIN_MOVE, MAGIC_HUB_ADMIN_MOVE_RESPONSE, { {"hub", hub_}, {"cancel", true} }).status == 0);
        QVERIFY(waitIncoming(*adminB_, QString()));
        QVERIFY(writable(a1));
    }

    void aStalledCopyOpensTheHubAgain() {
        REQUIRE_ALL();
        QVERIFY(testMove(*adminA_, 2, false));
        QVERIFY(testMove(*adminB_, 2, true));
        auto release = qScopeGuard([&] {
            testMove(*adminA_, 0, false);
            testMove(*adminB_, 0, false);
        });
        QVERIFY(operatorMove(*adminA_, hexB_).status == 0);
        QVERIFY(waitIncoming(*adminB_, QStringLiteral("asked")));
        QVERIFY(answerMove(*adminB_, hexA_, true).status == 0);
        QVERIFY(waitOutgoing(*adminA_, QStringLiteral("copying")));

        // No page for the window: both ends give up, the hub is A's and writable again.
        QVERIFY(waitOutgoing(*adminA_, QString(), 15000));
        QVERIFY(waitIncoming(*adminB_, QString(), 15000));
        QVERIFY(writable(a1));
    }

    void aTargetAtItsLimitsAnswersTooLarge() {
        REQUIRE_ALL();

        // C hosts one hub of its own, its MAX_HUBS_PER_SERVER: a move there does not fit.
        Frame f = ask(*adminC_, MAGIC_HUB_NEW, MAGIC_HUB_NEW_RESPONSE, { {"name", QStringLiteral("Own")} });
        QVERIFY(f.status == 0);
        const QString own = f.payload.value("hub").toString();
        QVERIFY(operatorMove(*adminA_, hexC_).status == 0);
        QVERIFY(waitIncoming(*adminC_, QStringLiteral("asked")));
        QCOMPARE(answerMove(*adminC_, hexA_, true).payload.value("error").toString(), QStringLiteral("TOO_LARGE"));
        QVERIFY(answerMove(*adminC_, hexA_, false).status == 0);
        QVERIFY(waitOutgoing(*adminA_, QString()));
        QVERIFY(ask(*adminC_, MAGIC_HUB_CLOSE, MAGIC_HUB_CLOSE_RESPONSE, { {"hub", own} }).status == 0);
    }

    void aPlayedOldHostIsHeldToItsCounts() {
        REQUIRE_ALL();
        FakeLinkPeer p;
        peers_.push_back(&p);
        auto forget = qScopeGuard([&] { peers_.erase(std::remove(peers_.begin(), peers_.end(), &p), peers_.end()); });
        QString why;
        QVERIFY2(playedLink(p, *adminB_, b_.port(), QStringLiteral("osprey"), &why), qPrintable(why));
        quint64 seq = 1;
        const QString playedHub = randomId();
        const QString playedFp = fpOf(p.publicKey());
        QJsonObject counts{ {"channels", 1}, {"servers", 1}, {"cards", 0}, {"members", 0}, {"roles", 0}, {"bans", 0}, {"posts", 0},
                            {"replies", 0}, {"pins", 0}, {"reactions", 0}, {"avatars", 0}, {"files", 0}, {"chunks", 0} };
        p.sendItem(seq++, QStringLiteral("hub/moveask"),
                   itemBody({ {"hub", playedHub}, {"name", "Played"}, {"description", ""}, {"members", 0}, {"posts", 0}, {"bytes", 0},
                              {"servers", QJsonArray()}, {"counts", counts}, {"by", "operator"} }), true);
        QVERIFY(waitUntil([&] { return !moveRow(adminPage(*adminB_), "incoming", playedHub).isEmpty(); }));
        QVERIFY(ask(*adminB_, MAGIC_HUB_ADMIN_MOVE_ANSWER, MAGIC_HUB_ADMIN_MOVE_ANSWER_RESPONSE, { {"hostFp", playedFp}, {"hub", playedHub}, {"accept", true} }).status == 0);
        FakeLinkPeer::ReceivedItem answer;
        QVERIFY(p.awaitItem(QStringLiteral("hub/moveanswer"), &answer));
        QVERIFY(QJsonDocument::fromJson(answer.body).object().value("accept").toBool());

        // The meta as announced; then two channels where one was announced: B gives up (invalid) and keeps nothing.
        QJsonObject frame;
        QVERIFY(p.awaitLive([](const QJsonObject& o) { return o.value("op").toString() == QLatin1String("moveExport"); }, &frame));
        QCOMPARE(frame.value("section").toString(), QStringLiteral("meta"));
        p.sendLive({ {"hub", playedHub}, {"op", "moveExportAnswer"}, {"req", frame.value("req")}, {"section", "meta"}, {"next", ""},
                     {"items", QJsonArray{ QJsonObject{ {"hub", playedHub}, {"name", "Played"}, {"description", ""}, {"creatorFp", playedFp},
                                                        {"creator", "1"}, {"createdAt", 1000.0}, {"hosts", QJsonArray()}, {"counts", counts},
                                                        {"bytes", 0} } }} });
        QVERIFY(p.awaitLive([](const QJsonObject& o) { return o.value("op").toString() == QLatin1String("moveExport"); }, &frame));
        QCOMPARE(frame.value("section").toString(), QStringLiteral("channels"));
        QJsonArray channels;
        for (int i = 0; i < 2; ++i)
            channels.append(QJsonObject{ {"id", randomId()}, {"name", QStringLiteral("c%1").arg(i)}, {"type", "text"}, {"position", i}, {"last", 0} });
        p.sendLive({ {"hub", playedHub}, {"op", "moveExportAnswer"}, {"req", frame.value("req")}, {"section", "channels"}, {"next", ""}, {"items", channels} });
        FakeLinkPeer::ReceivedItem cancel;
        QVERIFY(p.awaitItem(QStringLiteral("hub/movecancel"), &cancel));
        QCOMPARE(QJsonDocument::fromJson(cancel.body).object().value("reason").toString(), QStringLiteral("invalid"));
        QVERIFY(waitUntil([&] { return moveRow(adminPage(*adminB_), "incoming", playedHub).isEmpty(); }));

        // A hub of an id B hosts already: refused at once (collision).
        Frame f = ask(*adminB_, MAGIC_HUB_NEW, MAGIC_HUB_NEW_RESPONSE, { {"name", QStringLiteral("B's own")} });
        QVERIFY(f.status == 0);
        const QString taken = f.payload.value("hub").toString();
        p.sendItem(seq++, QStringLiteral("hub/moveask"),
                   itemBody({ {"hub", taken}, {"name", "Played"}, {"description", ""}, {"members", 0}, {"posts", 0}, {"bytes", 0},
                              {"servers", QJsonArray()}, {"counts", counts}, {"by", "operator"} }));
        FakeLinkPeer::ReceivedItem collision;
        QVERIFY(p.awaitItem(QStringLiteral("hub/movecancel"), &collision));
        QCOMPARE(QJsonDocument::fromJson(collision.body).object().value("reason").toString(), QStringLiteral("collision"));

        // A copied channel of an id one of B's hubs holds: a collision, and B's channel stays its hub's, as it was.
        const QJsonArray ownChannels = hostedNamed(adminPage(*adminB_), taken).value("channels").toArray();
        QVERIFY(!ownChannels.isEmpty());
        const QJsonObject heldChannel = ownChannels.first().toObject();
        const QString secondHub = randomId();
        p.sendItem(seq++, QStringLiteral("hub/moveask"),
                   itemBody({ {"hub", secondHub}, {"name", "Played"}, {"description", ""}, {"members", 0}, {"posts", 0}, {"bytes", 0},
                              {"servers", QJsonArray()}, {"counts", counts}, {"by", "operator"} }));
        QVERIFY(waitUntil([&] { return !moveRow(adminPage(*adminB_), "incoming", secondHub).isEmpty(); }));
        QVERIFY(ask(*adminB_, MAGIC_HUB_ADMIN_MOVE_ANSWER, MAGIC_HUB_ADMIN_MOVE_ANSWER_RESPONSE, { {"hostFp", playedFp}, {"hub", secondHub}, {"accept", true} }).status == 0);
        QVERIFY(p.awaitItem(QStringLiteral("hub/moveanswer"), &answer));
        QVERIFY(p.awaitLive([](const QJsonObject& o) { return o.value("op").toString() == QLatin1String("moveExport"); }, &frame));
        QCOMPARE(frame.value("section").toString(), QStringLiteral("meta"));
        p.sendLive({ {"hub", secondHub}, {"op", "moveExportAnswer"}, {"req", frame.value("req")}, {"section", "meta"}, {"next", ""},
                     {"items", QJsonArray{ QJsonObject{ {"hub", secondHub}, {"name", "Played"}, {"description", ""}, {"creatorFp", playedFp},
                                                        {"creator", "1"}, {"createdAt", 1000.0}, {"hosts", QJsonArray()}, {"counts", counts},
                                                        {"bytes", 0} } }} });
        QVERIFY(p.awaitLive([](const QJsonObject& o) { return o.value("op").toString() == QLatin1String("moveExport"); }, &frame));
        QCOMPARE(frame.value("section").toString(), QStringLiteral("channels"));
        p.sendLive({ {"hub", secondHub}, {"op", "moveExportAnswer"}, {"req", frame.value("req")}, {"section", "channels"}, {"next", ""},
                     {"items", QJsonArray{ QJsonObject{ {"id", heldChannel.value("id")}, {"name", "taken over"}, {"type", "text"}, {"position", 0},
                                                        {"last", 0} } }} });
        QVERIFY(p.awaitItem(QStringLiteral("hub/movecancel"), &collision));
        QCOMPARE(QJsonDocument::fromJson(collision.body).object().value("reason").toString(), QStringLiteral("collision"));
        QVERIFY(waitUntil([&] { return moveRow(adminPage(*adminB_), "incoming", secondHub).isEmpty(); }));
        const QJsonArray channelsAfter = hostedNamed(adminPage(*adminB_), taken).value("channels").toArray();
        QCOMPARE(channelsAfter.size(), ownChannels.size());
        QCOMPARE(channelsAfter.first().toObject().value("id").toString(), heldChannel.value("id").toString());
        QCOMPARE(channelsAfter.first().toObject().value("name").toString(), heldChannel.value("name").toString());

        QVERIFY(ask(*adminB_, MAGIC_HUB_CLOSE, MAGIC_HUB_CLOSE_RESPONSE, { {"hub", taken} }).status == 0);
        QVERIFY(ask(*adminB_, MAGIC_PLEXUS_LINK_REMOVE, MAGIC_PLEXUS_LINK_REMOVE_RESPONSE, { {"alias", "osprey"} }).status == 0);
    }

    void theHubMovesToB() {
        REQUIRE_ALL();

        // D, played and linked with A only, takes part with a member: it cannot follow the hub to B.
        FakeLinkPeer d;
        peers_.push_back(&d);
        auto forget = qScopeGuard([&] { peers_.erase(std::remove(peers_.begin(), peers_.end(), &d), peers_.end()); });
        QString why;
        QVERIFY2(playedLink(d, *adminA_, server_.port(), QStringLiteral("heron"), &why), qPrintable(why));
        quint64 seq = 1;
        QVERIFY(ask(*adminA_, MAGIC_HUB_INVITE, MAGIC_HUB_INVITE_RESPONSE, { {"hub", hub_}, {"alias", "heron"} }).status == 0);
        FakeLinkPeer::ReceivedItem invite;
        QVERIFY(d.awaitItem(QStringLiteral("hub/invite"), &invite));
        d.sendItem(seq++, QStringLiteral("hub/answer"), itemBody({ {"hub", hub_}, {"accept", true} }), true);
        const QString hexD = fpOf(d.publicKey());
        QVERIFY(waitUntil([&] { return serverState(hostedNamed(adminPage(*adminA_), hub_), hexD) == QLatin1String("member"); }));
        QByteArray pub(crypto_sign_PUBLICKEYBYTES, '\0'), sec(crypto_sign_SECRETKEYBYTES, '\0');
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(sec.data()));
        const qint64 issued = QDateTime::currentMSecsSinceEpoch();
        const QByteArray cardMessage = synapsys::network::hubMemberMessage(keyA_, hub_.toLatin1(), d.publicKey(), 41, "playedd", "", "", pub, issued);
        d.sendItem(seq++, QStringLiteral("hub/join"),
                   itemBody({ {"hub", hub_}, {"card", QJsonObject{ {"fp", hexD}, {"userId", "41"}, {"username", "playedd"}, {"displayName", ""},
                                                                    {"avatarHash", ""}, {"signPub", b64(pub)}, {"issuedAt", static_cast<double>(issued)},
                                                                    {"cardSig", b64(d.signAsServer(cardMessage))} }} }));
        FakeLinkPeer::ReceivedItem joined;
        QVERIFY(d.awaitItem(QStringLiteral("hub/joined"), &joined));
        QVERIFY(QJsonDocument::fromJson(joined.body).object().value("ok").toBool());

        // A's operator moves it to B; D is named as the server that leaves.
        a1C_.forget();
        b1C_.forget();
        c1C_.forget();
        Frame f = operatorMove(*adminA_, hexB_);
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(f.payload.value("unlinked").toArray(), QJsonArray{ hexD });
        QVERIFY(waitIncoming(*adminB_, QStringLiteral("asked")));
        QCOMPARE(moveRow(adminPage(*adminB_), "incoming", hub_).value("unlinked").toArray(), QJsonArray{ hexD });
        QVERIFY(answerMove(*adminB_, hexA_, true).status == 0);

        // The switch: B hosts it, A and C take part, every member online hears where it went.
        QVERIFY(waitUntil([&] { return listed(b1C_, hub_).value("hostFp").toString().isEmpty() && !listed(b1C_, hub_).isEmpty(); }, 60000));
        hostAt_ = 'B';
        Frame moved;
        QVERIFY(awaitWhere(b1C_, MAGIC_HUB_MOVED, [&](const QJsonObject& o) { return o.value("hub").toString() == hub_; }, &moved));
        QCOMPARE(moved.payload.value("oldHostFp").toString(), hexA_);
        QCOMPARE(moved.payload.value("newHostFp").toString(), QString());
        QVERIFY(awaitWhere(a1C_, MAGIC_HUB_MOVED, [&](const QJsonObject& o) { return o.value("hub").toString() == hub_; }, &moved));
        QCOMPARE(moved.payload.value("oldHostFp").toString(), QString());
        QCOMPARE(moved.payload.value("newHostFp").toString(), hexB_);
        QVERIFY(awaitWhere(c1C_, MAGIC_HUB_MOVED, [&](const QJsonObject& o) { return o.value("hub").toString() == hub_; }, &moved));
        QCOMPARE(moved.payload.value("oldHostFp").toString(), hexA_);
        QCOMPARE(moved.payload.value("newHostFp").toString(), hexB_);
        QVERIFY(waitUntil([&] { return listed(a1C_, hub_).value("hostFp").toString() == hexB_ && listed(a1C_, hub_).value("joined").toBool(); }));
        QVERIFY(waitUntil([&] { return listed(c1C_, hub_).value("hostFp").toString() == hexB_ && listed(c1C_, hub_).value("joined").toBool(); }));
        QVERIFY(hostedNamed(adminPage(*adminA_), hub_).isEmpty());
        const QJsonObject hostedB = hostedNamed(adminPage(*adminB_), hub_);
        QCOMPARE(serverState(hostedB, hexB_), QStringLiteral("host"));
        QCOMPARE(serverState(hostedB, hexA_), QStringLiteral("member"));
        QCOMPARE(serverState(hostedB, hexC_), QStringLiteral("member"));
        QCOMPARE(serverState(hostedB, hexD), QString());

        // D was told it is out (moved).
        FakeLinkPeer::ReceivedItem removed;
        QVERIFY(d.awaitItem(QStringLiteral("hub/removed"), &removed, 20000));
        QCOMPARE(QJsonDocument::fromJson(removed.body).object().value("reason").toString(), QStringLiteral("moved"));
    }

    void everythingReadsBackFromEveryServer() {
        REQUIRE_ALL();
        for (const M& viewer : { a1, b1, c1 }) {
            QJsonArray cards, hosts;
            const QJsonArray posts = wholeHistory(viewer, lobby_, &cards, &hosts);
            QVERIFY2(!posts.isEmpty(), qPrintable(viewer.a->user));
            QCOMPARE(hosts.size(), 1);
            QCOMPARE(hosts.first().toObject().value("fp").toString(), hexA_);
            QCOMPARE(hosts.first().toObject().value("next").toString(), hexB_);
            for (const QString& id : postIds_) {
                const QJsonObject p = postWithId(posts, id);
                QVERIFY2(!p.isEmpty(), qPrintable(id));
                // Signed for A: it says so, and verifies through the chain under A's key.
                QCOMPARE(p.value("host").toString(), hexA_);
                const char at = p.value("author").toObject().value("fp").toString() == hexA_ ? 'A'
                              : p.value("author").toObject().value("fp").toString() == hexB_ ? 'B' : 'C';
                QVERIFY2(postValid(p, cards, hosts, lobby_, at), qPrintable(describe(p)));
            }
            const QJsonObject edited = postWithId(posts, editedPost_);
            QCOMPARE(edited.value("edit").toObject().value("text").toString(), QStringLiteral("after the edit"));
            QVERIFY(postValid(edited, cards, hosts, lobby_, 'B', true));
            const QJsonObject deleted = postWithId(posts, deletedPost_);
            QVERIFY(deleted.contains("del") && !deleted.contains("text"));
            QCOMPARE(deleted.value("del").toObject().value("host").toString(), hexA_);
            const QJsonObject root = postWithId(posts, rootPost_);
            QCOMPARE(root.value("replies").toObject().value("count").toInt(), 1);
            QCOMPARE(root.value("reactions").toArray().first().toObject().value("count").toInt(), 3);
            QVERIFY(postWithId(posts, pinnedPost_).value("pinned").toBool());
            for (const QJsonValue& c : cards)
                if (c.toObject().value("host").toString() == hexA_) {
                    const QString fp = c.toObject().value("fp").toString();
                    QVERIFY(cardValid(c.toObject(), hosts, fp == hexA_ ? 'A' : fp == hexB_ ? 'B' : 'C'));
                }

            // The thread, the pins, the announcement.
            const Frame thread = history(viewer, lobby_, rootPost_);
            QVERIFY(thread.status == 0);
            const QJsonObject reply = postWithId(thread.payload.value("posts").toArray(), replyPost_);
            QVERIFY(postValid(reply, thread.payload.value("cards").toArray(), thread.payload.value("hosts").toArray(), lobby_, 'C'));
            const Frame pins = ask(*viewer.c, MAGIC_HUB_PINS, MAGIC_HUB_PINS_RESPONSE, { {"hostFp", hostFp(viewer)}, {"hub", hub_}, {"channel", lobby_}, {"offset", 0} });
            QCOMPARE(pins.payload.value("posts").toArray().size(), 1);
            QVERIFY(pins.payload.contains("hosts"));
            QCOMPARE(history(viewer, news_).payload.value("posts").toArray().size(), 1);

            // The files, byte for byte, from the new host.
            for (const File* file : { &fileA_, &fileB_ }) {
                QString error;
                const QByteArray got = fetch(viewer, file->id, &error);
                QVERIFY2(got == file->blob, qPrintable(viewer.a->user + QStringLiteral(": ") + error));
            }

            // The members: everyone of A, B and C but the banned, none of D's; cards for A's issued under A.
            const Frame members = ask(*viewer.c, MAGIC_HUB_MEMBERS, MAGIC_HUB_MEMBERS_RESPONSE, { {"hostFp", hostFp(viewer)}, {"hub", hub_}, {"offset", 0}, {"limit", 200} });
            QVERIFY(members.status == 0);
            QStringList ids;
            for (const QJsonValue& v : members.payload.value("members").toArray()) ids << v.toObject().value("userId").toString() + v.toObject().value("fp").toString();
            for (const M& m : { owner, a1, b1, c1 }) QVERIFY2(ids.contains(m.a->userId + fpAt(m.at)), qPrintable(m.a->user));
            QVERIFY(!ids.contains(a2_.userId + hexA_));
            QCOMPARE(ids.size(), 4);
            bool ownerListed = false;
            for (const QJsonValue& v : members.payload.value("roles").toArray())
                if (v.toObject().value("role").toString() == QLatin1String("owner") && v.toObject().value("fp").toString() == hexA_
                    && v.toObject().value("userId").toString() == owner_.userId)
                    ownerListed = true;
            QVERIFY(ownerListed);
        }

        // Pictures moved: b1's from B's store, as before.
        Frame members = ask(c1C_, MAGIC_HUB_MEMBERS, MAGIC_HUB_MEMBERS_RESPONSE, { {"hostFp", hexB_}, {"hub", hub_}, {"offset", 0}, {"limit", 200} });
        QString hash;
        for (const QJsonValue& v : members.payload.value("members").toArray())
            if (v.toObject().value("userId").toString() == b1_.userId) hash = v.toObject().value("avatarHash").toString();
        QVERIFY(!hash.isEmpty());
        const Frame avatar = ask(c1C_, MAGIC_HUB_AVATAR, MAGIC_HUB_AVATAR_RESPONSE, { {"hostFp", hexB_}, {"hub", hub_}, {"fp", hexB_}, {"userId", b1_.userId}, {"hash", hash} });
        QVERIFY2(avatar.status == 0, qPrintable(describe(avatar.payload)));

        // Roles and bans: b1 is B's moderator still (a moderator reads roles); the owner bans, so the ban list is there.
        const Frame roles = ask(ownerC_, MAGIC_HUB_ROLES, MAGIC_HUB_ROLES_RESPONSE, { {"hostFp", hexB_}, {"hub", hub_} });
        QVERIFY2(roles.status == 0, qPrintable(describe(roles.payload)));
        QCOMPARE(roles.payload.value("bans").toArray().size(), 1);
        bool moderator = false;
        for (const QJsonValue& v : roles.payload.value("roles").toArray())
            if (v.toObject().value("userId").toString() == b1_.userId && v.toObject().value("role").toString() == QLatin1String("moderator")) moderator = true;
        QVERIFY(moderator);

        // Search on the new host builds its own index.
        Frame found;
        for (int attempt = 0; attempt < 30; ++attempt) {
            found = ask(b1C_, MAGIC_HUB_SEARCH, MAGIC_HUB_SEARCH_RESPONSE, { {"hostFp", ""}, {"hub", hub_}, {"text", "thread"}, {"offset", 0}, {"limit", 10} });
            if (found.payload.value("error").toString() != QLatin1String("RATE_LIMITED")) break;
            QThread::msleep(1000);
        }
        QVERIFY2(found.status == 0 && !postWithId(found.payload.value("posts").toArray(), rootPost_).isEmpty(), qPrintable(describe(found.payload)));
    }

    void afterTheMoveActsAreSignedForB() {
        REQUIRE_ALL();

        // New acts, signed for B, from all three servers; they carry no host (the current one).
        QString idA, idB, idC;
        QCOMPARE(post(a1, lobby_, QStringLiteral("after the move from A"), &idA), QStringLiteral("stored"));
        QCOMPARE(post(b1, lobby_, QStringLiteral("after the move at B"), &idB), QStringLiteral("stored"));
        QCOMPARE(post(c1, lobby_, QStringLiteral("after the move from C"), &idC), QStringLiteral("stored"));
        const Frame page = history(c1, lobby_);
        for (const auto& [id, at] : { std::pair{ idA, 'A' }, std::pair{ idB, 'B' }, std::pair{ idC, 'C' } }) {
            const QJsonObject p = postWithId(page.payload.value("posts").toArray(), id);
            QVERIFY(!p.isEmpty() && !p.contains("host"));
            QVERIFY(postValid(p, page.payload.value("cards").toArray(), page.payload.value("hosts").toArray(), lobby_, at));
        }
        postIds_ << idB;

        // An edit of a moved post is B's: its edit carries no host, the post's own signature still A's.
        QCOMPARE(act(b1, { {"op", "edit"}, {"channel", lobby_}, {"postId", editedPost_}, {"text", "edited at B"} }), QStringLiteral("stored"));
        QJsonArray cards, hosts;
        const QJsonObject edited = postWithId(wholeHistory(a1, lobby_, &cards, &hosts), editedPost_);
        QCOMPARE(edited.value("host").toString(), hexA_);
        QVERIFY(!edited.value("edit").toObject().contains("host"));
        QVERIFY(postValid(edited, cards, hosts, lobby_, 'B', true));

        // Anything for the hub at A answers MOVED with B: A's own members (hostFp ""), C's (hostFp A), a call ticket, a fetch.
        Frame f = ask(a1C_, MAGIC_HUB_HISTORY, MAGIC_HUB_HISTORY_RESPONSE, { {"hostFp", ""}, {"hub", hub_}, {"channel", lobby_}, {"limit", 5} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MOVED"));
        QCOMPARE(f.payload.value("newHostFp").toString(), hexB_);
        f = ask(c1C_, MAGIC_HUB_HISTORY, MAGIC_HUB_HISTORY_RESPONSE, { {"hostFp", hexA_}, {"hub", hub_}, {"channel", lobby_}, {"limit", 5} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MOVED"));
        QCOMPARE(f.payload.value("newHostFp").toString(), hexB_);
        f = ask(b1C_, MAGIC_HUB_HISTORY, MAGIC_HUB_HISTORY_RESPONSE, { {"hostFp", hexA_}, {"hub", hub_}, {"channel", lobby_}, {"limit", 5} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MOVED"));
        QCOMPARE(f.payload.value("newHostFp").toString(), QString());
        // An op signed for A, sent as before the move: MOVED (the client signs it again for B on Retry).
        f = ask(a1C_, MAGIC_HUB_OP, MAGIC_HUB_OP_RESPONSE,
                sign(a1, { {"op", "post"}, {"channel", lobby_}, {"postId", randomId()}, {"text", "stale"} }, keyA_, QString()));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MOVED"));
        QCOMPARE(f.payload.value("newHostFp").toString(), hexB_);
        f = ask(c1C_, MAGIC_HUB_OP, MAGIC_HUB_OP_RESPONSE,
                sign(c1, { {"op", "post"}, {"channel", lobby_}, {"postId", randomId()}, {"text", "stale"} }, keyA_, hexA_));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MOVED"));
        f = ask(a1C_, MAGIC_ATTACH_FETCH, MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", fileA_.id}, {"index", 0}, {"hostFp", ""}, {"hub", hub_} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MOVED"));

        // The owner is A's member and still the owner; a2's ban holds on B.
        QCOMPARE(ask(a2C_, MAGIC_HUB_JOIN, MAGIC_HUB_JOIN_RESPONSE, { {"hostFp", hexB_}, {"hub", hub_} }).status, quint8(0));
        Frame late;
        QVERIFY(awaitWhere(a2C_, MAGIC_HUB_JOIN_RESPONSE, [&](const QJsonObject& o) { return o.value("error").toString() == QLatin1String("BANNED"); }, &late, 20000));
    }

    void aSecondMoveAppendsTheChain() {
        REQUIRE_ALL();

        // The owner (A's member) moves it from B to C, by an act signed for B that goes through A.
        Frame f = ownerMove(hexC_);
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        Frame st;
        if (f.payload.value("status").toString() == QLatin1String("queued")) {
            const QString opId = f.payload.value("opId").toString();
            QVERIFY(awaitWhere(ownerC_, MAGIC_HUB_OP_STATE, [&](const QJsonObject& o) { return o.value("opId").toString() == opId; }, &st, 30000));
            QVERIFY2(st.payload.value("state").toString() == QLatin1String("stored"), qPrintable(describe(st.payload)));
        }
        QVERIFY(waitIncoming(*adminC_, QStringLiteral("asked")));
        QVERIFY(answerMove(*adminC_, hexB_, true).status == 0);
        QVERIFY(waitUntil([&] { return listed(c1C_, hub_).value("hostFp").toString().isEmpty() && !listed(c1C_, hub_).isEmpty(); }, 60000));
        hostAt_ = 'C';
        QVERIFY(waitUntil([&] { return listed(b1C_, hub_).value("hostFp").toString() == hexC_; }));
        QVERIFY(waitUntil([&] { return listed(a1C_, hub_).value("hostFp").toString() == hexC_; }));

        // The chain: A to B, B to C; posts signed for A and for B verify under their keys on C.
        for (const M& viewer : { a1, b1, c1 }) {
            QJsonArray cards, hosts;
            const QJsonArray posts = wholeHistory(viewer, lobby_, &cards, &hosts);
            QCOMPARE(hosts.size(), 2);
            QCOMPARE(hosts.at(0).toObject().value("fp").toString(), hexA_);
            QCOMPARE(hosts.at(1).toObject().value("fp").toString(), hexB_);
            QCOMPARE(hosts.at(1).toObject().value("next").toString(), hexC_);
            for (const QString& id : postIds_) {
                const QJsonObject p = postWithId(posts, id);
                QVERIFY2(!p.isEmpty(), qPrintable(id));
                const char at = p.value("author").toObject().value("fp").toString() == hexA_ ? 'A'
                              : p.value("author").toObject().value("fp").toString() == hexB_ ? 'B' : 'C';
                QVERIFY2(postValid(p, cards, hosts, lobby_, at), qPrintable(describe(p)));
            }
            QVERIFY(fetch(viewer, fileB_.id) == fileB_.blob);
        }
        QVERIFY(writable(b1));
        QVERIFY(writable(c1));
        QVERIFY(writable(a1));
    }
};

QTEST_GUILESS_MAIN(TestProtocolPlexusHub5)
#include "tst_protocol_plexus_hub5.moc"
