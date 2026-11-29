/**
 * @file tst_protocol_plexus_hub3.cpp
 * @brief Plexus Hub files and search between real servers (17g-6b, protocol 66).
 *
 * One part of the protocol tests, against three servers of its own, set up as
 * tst_protocol_plexus_hub2's are: A (the part's server, the host, with
 * MAX_ATTACHMENT_MB 2 and MAX_HUB_FILES_MB 16) and B and C, which take part.
 * A is linked with B ("kestrel" on A, "syntagma" on B) and with C ("basalt"
 * on A, "syntagma" on C); B and C are not linked with each other. A peer the
 * test plays itself (support/PlexusFixture.h) sends file chunks and acts no
 * real server would.
 *
 * What is checked: uploads for a hub at the host and from both taking-part
 * servers, posts and replies naming them (signed with the files section),
 * every file fetched by members of all three servers byte for byte (one of
 * two link chunks, several stored chunks); a forged hash, a file not whole,
 * another author's file, a file on another post, an edit adding one, and
 * files too large refused; an edit dropping a file deletes it; delete,
 * remove and a ban with removePosts delete theirs; MAX_HUB_FILES_MB; with the
 * host away a post with files waits in the queue and is stored after, a fetch
 * is HOST_OFFLINE, and unsend drops what waits; search by words, author, has,
 * channel, in pages, replies with their thread, removed posts never found, a
 * taking-part server's operator block filtering results, and the host's
 * search budget.
 */

#include "support/ProtocolCase.h"
#include "support/PlexusFixture.h"
#include "support/PlexusDmSide.h"

#include <QScopeGuard>
#include <QtEndian>

using synapsys::test::DmSide;
using synapsys::test::ExtraServer;
using synapsys::test::ownFingerprint;
using synapsys::test::FakeLinkPeer;

namespace {
    using Account = DmSide::Account;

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

    /** @brief The 17g-3a derivation: the id a host keeps a file from a linked server under. */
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

    /** @brief The files section of a payload (header, protocol 66): 0x00 and "<id>:<hash>\n" each, nothing for none. */
    QByteArray filesSection(const QJsonArray& files) {
        if (files.isEmpty()) return QByteArray();
        QByteArray out(1, '\0');
        for (const QJsonValue& v : files)
            out += v.toObject().value("id").toString().toLatin1() + ':' + v.toObject().value("hash").toString().toLatin1() + '\n';
        return out;
    }

    /** @brief The bytes an act's signature binds the hash of. */
    QByteArray payloadOf(const QJsonObject& f) {
        const QString op = f.value("op").toString();
        const QByteArray files = filesSection(f.value("files").toArray());
        if (op == QLatin1String("post") || op == QLatin1String("edit")) return f.value("text").toString().toUtf8() + files;
        if (op == QLatin1String("reply")) return f.value("thread").toString().toLatin1() + f.value("text").toString().toUtf8() + files;
        if (op == QLatin1String("ban")) {
            const QJsonObject t = f.value("target").toObject();
            return (t.value("fp").toString() + QLatin1Char(':') + t.value("userId").toString()).toUtf8() + (f.value("removePosts").toBool() ? ":1" : ":0");
        }
        return QByteArray();
    }

    /** @brief A file token as the client's markup writes it (the key is a dummy: the server never reads it). */
    QString fileToken(const QString& id, qint64 size, const QString& name) {
        return QStringLiteral("<file:%1:%2:%3:%4>").arg(id, QString(43, QLatin1Char('k'))).arg(size).arg(name);
    }

    QString imageToken(const QString& id, qint64 size) {
        return QStringLiteral("<img:%1:%2:png:10x10:%3:pic.png>").arg(id, QString(43, QLatin1Char('k'))).arg(size);
    }
}

/**
 * @class TestProtocolPlexusHub3
 * @brief A hosts, B and C take part; a played peer forges.
 */
class TestProtocolPlexusHub3 : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolPlexusHub3() : ProtocolCase(Setup::Owner) {
        envOverrides_.insert(QStringLiteral("PLEXUS_TEST_HOOKS"), QStringLiteral("1"));
        envOverrides_.insert(QStringLiteral("QUERY_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("CHAT_RATE_LIMIT"), QStringLiteral("400"));
        envOverrides_.insert(QStringLiteral("UPLOAD_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("TRANSFER_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
        envOverrides_.insert(QStringLiteral("MAX_ATTACHMENT_MB"), QStringLiteral("2"));
        envOverrides_.insert(QStringLiteral("MAX_HUB_FILES_MB"), QStringLiteral("16"));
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

    /** @brief A file as a test keeps it: the bytes, the id the host keeps it under, and the act's entry. */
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

    Account owner_, a1_, a2_, b1_, b2_, c1_;
    ProtocolClient ownerC_, a1C_, a2C_, b1C_, b2C_, c1C_;
    M owner, a1, a2, b1, b2, c1;

    QString hub_, lobby_, media_;
    QString a1Post_, b1Post_, c1Reply_;
    File a1File_, b1File_, c1File_;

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

    /** @brief Every connection hub pushes reach; drained before each request so no socket stalls (5 suites run at once). */
    static inline std::vector<ProtocolClient*> everyone_;

    static void drainAll() {
        for (ProtocolClient* c : everyone_)
            if (c->connected()) c->drain();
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

    static Frame pause(ProtocolClient& c, const QString& alias, bool paused) {
        return ask(c, MAGIC_PLEXUS_LINK_PAUSE, MAGIC_PLEXUS_LINK_PAUSE_RESPONSE, { {"alias", alias}, {"paused", paused} });
    }

    static QJsonObject adminPage(ProtocolClient& c) { return ask(c, MAGIC_HUB_ADMIN_FETCH, MAGIC_HUB_ADMIN_FETCH_RESPONSE, {}).payload; }

    static QJsonObject hostedNamed(const QJsonObject& page, const QString& hub) {
        for (const QJsonValue& v : page.value("hosted").toArray())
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

    static QStringList idsOf(const QJsonArray& posts) {
        QStringList out;
        for (const QJsonValue& v : posts) out << v.toObject().value("postId").toString();
        return out;
    }

    static QJsonObject cardFor(const QJsonArray& cards, const QJsonObject& author, const QString& signPub) {
        for (const QJsonValue& v : cards)
            if (v.toObject().value("fp") == author.value("fp") && v.toObject().value("userId") == author.value("userId")
                && v.toObject().value("signPub").toString() == signPub)
                return v.toObject();
        return {};
    }

    // --- Members and their acts ------------------------------------------------------------------------------

    QByteArray keyOf(char at) const { return at == 'A' ? keyA_ : at == 'B' ? keyB_ : keyC_; }
    QString fpAt(char at) const { return at == 'A' ? hexA_ : at == 'B' ? hexB_ : hexC_; }
    QString hostFp(const M& m) const { return m.at == 'A' ? QString() : hexA_; }

    QJsonObject sign(const M& m, QJsonObject f) const {
        const QString opId = randomId();
        const QString op = f.value("op").toString();
        if (op == QLatin1String("ban")) {
            f.insert("channel", hub_);
            f.insert("postId", opId);
        }
        const qint64 time = QDateTime::currentMSecsSinceEpoch();
        const QByteArray message = synapsys::network::hubPostMessage(keyA_, hub_.toLatin1(), f.value("channel").toString().toLatin1(), keyOf(m.at),
                                                                     m.a->userId.toULongLong(), op.toLatin1(), f.value("postId").toString().toLatin1(),
                                                                     time, blake(payloadOf(f)));
        f.insert("hostFp", hostFp(m));
        f.insert("hub", hub_);
        f.insert("opId", opId);
        f.insert("time", static_cast<double>(time));
        f.insert("sig", b64(signWith(m.a->signPriv, message)));
        return f;
    }

    /** @brief Sends an act and returns its final word: "stored", "queued" (with @p waitStored false) or the error. */
    QString settle(const M& m, const QJsonObject& body, bool waitStored = true, QString* opIdOut = nullptr) {
        for (int attempt = 0; attempt < 30; ++attempt) {
            const QString opId = body.value("opId").toString();
            if (opIdOut) *opIdOut = opId;
            m.c->forget();
            const Frame f = ask(*m.c, MAGIC_HUB_OP, MAGIC_HUB_OP_RESPONSE, body);
            if (f.status == 255) return QStringLiteral("NO_ANSWER");
            if (f.status != 0 && f.payload.value("error").toString() == QLatin1String("RATE_LIMITED")) {
                QThread::msleep(1100);
                continue;
            }
            if (f.status != 0) return f.payload.value("error").toString();
            if (f.payload.value("status").toString() == QLatin1String("stored")) return QStringLiteral("stored");
            if (!waitStored) return QStringLiteral("queued");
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

    /** @brief Uploads @p blob for the hub from @p m; @p error gets ATTACH_BEGIN's refusal. @return The id the host keeps it under. */
    QString upload(const M& m, const QByteArray& blob, QString* error = nullptr, QString* attachmentId = nullptr) {
        const QString ref = randomId();
        const Frame begin = ask(*m.c, MAGIC_ATTACH_BEGIN, MAGIC_ATTACH_BEGIN_RESPONSE,
                                { {"ref", ref}, {"size", static_cast<double>(blob.size())}, {"scope", "hub"}, {"hostFp", hostFp(m)}, {"hub", hub_} });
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
            if (f.status != 0 || (i == count - 1 && !f.payload.value("stored").toBool())) {
                if (error) *error = QStringLiteral("CHUNK:") + f.payload.value("error").toString();
                return QString();
            }
        }
        if (attachmentId) *attachmentId = id;
        return m.at == 'A' ? id : parkedId(fpAt(m.at), id);
    }

    File uploaded(const M& m, int size) {
        File f;
        f.blob = randomBlob(size);
        f.id = upload(m, f.blob);
        return f;
    }

    /** @brief Fetches a whole hub file as @p m: the bytes, or empty with @p error set. */
    QByteArray fetch(const M& m, const QString& id, QString* error = nullptr) {
        QByteArray out;
        int count = 1;
        for (int i = 0; i < count; ++i) {
            Frame f;
            for (int attempt = 0; attempt < 20; ++attempt) {
                f = ask(*m.c, MAGIC_ATTACH_FETCH, MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", id}, {"index", i}, {"hostFp", hostFp(m)}, {"hub", hub_} });
                if (f.status == 0 || f.payload.value("error").toString() != QLatin1String("RATE_LIMITED")) break;
                QThread::msleep(500);
            }
            if (f.status != 0 || f.payload.value("index").toInt() != i || f.payload.value("attachmentId").toString() != id) {
                if (error) *error = f.status == 255 ? QStringLiteral("NO_ANSWER") : f.payload.value("error").toString();
                return QByteArray();
            }
            count = f.payload.value("chunkCount").toInt();
            out += QByteArray::fromBase64(f.payload.value("data").toString().toLatin1());
        }
        return out;
    }

    QString fetchError(const M& m, const QString& id) {
        QString error;
        return fetch(m, id, &error).isEmpty() ? error : QStringLiteral("fetched");
    }

    QJsonObject postBody(const QString& channel, const QString& postId, const QString& text, const QList<File>& files) const {
        QJsonArray refs;
        for (const File& f : files) refs.append(f.ref());
        QJsonObject o{ {"op", "post"}, {"channel", channel}, {"postId", postId}, {"text", text} };
        if (!refs.isEmpty()) o.insert("files", refs);
        return o;
    }

    QString postFiles(const M& m, const QString& channel, const QString& text, const QList<File>& files, QString* postId) {
        *postId = randomId();
        return act(m, postBody(channel, *postId, text, files));
    }

    QJsonArray history(const M& m, const QString& channel, Frame* out = nullptr, const QString& thread = QString()) {
        QJsonObject req{ {"hostFp", hostFp(m)}, {"hub", hub_}, {"channel", channel}, {"limit", 50} };
        if (!thread.isEmpty()) req.insert("thread", thread);
        const Frame f = ask(*m.c, MAGIC_HUB_HISTORY, MAGIC_HUB_HISTORY_RESPONSE, req);
        if (out) *out = f;
        return f.payload.value("posts").toArray();
    }

    /** @brief A search; one answered RATE_LIMITED (the index being built, or a budget) is asked again after retryAfterSeconds. */
    Frame search(const M& m, QJsonObject q, bool again = true) {
        q.insert("hostFp", hostFp(m));
        q.insert("hub", hub_);
        if (!q.contains("offset")) q.insert("offset", 0);
        Frame f;
        for (int attempt = 0; attempt < 30; ++attempt) {
            f = ask(*m.c, MAGIC_HUB_SEARCH, MAGIC_HUB_SEARCH_RESPONSE, q);
            if (!again || f.payload.value("error").toString() != QLatin1String("RATE_LIMITED")) return f;
            QThread::msleep(static_cast<unsigned long>(1000 * std::max(1, f.payload.value("retryAfterSeconds").toInt())));
        }
        return f;
    }

    /** @brief Whether @p post's own signature (or its edit's) verifies with its files, under the author's card in @p cards. */
    bool postValid(const QJsonObject& post, const QJsonArray& cards, const QString& channel, char at, bool edit = false) const {
        const QJsonObject e = post.value("edit").toObject();
        QJsonObject f{ {"op", edit ? "edit" : (post.contains("thread") ? "reply" : "post")}, {"text", edit ? e.value("text") : post.value("text")},
                       {"thread", post.value("thread")}, {"files", edit ? e.value("files") : post.value("files")} };
        const QJsonObject author = post.value("author").toObject();
        const qint64 time = static_cast<qint64>((edit ? e.value("time") : post.value("time")).toDouble());
        const QByteArray message = synapsys::network::hubPostMessage(keyA_, hub_.toLatin1(), channel.toLatin1(), keyOf(at),
                                                                     author.value("userId").toString().toULongLong(),
                                                                     f.value("op").toString().toLatin1(), post.value("postId").toString().toLatin1(),
                                                                     time, blake(payloadOf(f)));
        for (const QJsonValue& c : cards) {
            if (c.toObject().value("fp") != author.value("fp") || c.toObject().value("userId") != author.value("userId")) continue;
            if (verified(QByteArray::fromBase64(c.toObject().value("signPub").toString().toLatin1()),
                         QByteArray::fromBase64((edit ? e.value("sig") : post.value("sig")).toString().toLatin1()), message))
                return true;
        }
        return false;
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

    // --- The played server ------------------------------------------------------------------------------------

    /** @brief A played server with hub/v1, linked with A, invited to and taking part in the hub. */
    bool playedServer(FakeLinkPeer& peer, const QString& alias, quint64* seq, QString* why) {
        peer.setFeatures({ QStringLiteral("link/v1"), QStringLiteral("hub/v1") });
        if (addLink(*adminA_, alias, QStringLiteral("127.0.0.1:9"), peer.fingerprint()).status != 0) {
            *why = alias + QStringLiteral(": link not added");
            return false;
        }
        if (!peer.open(server_.port(), why) || !peer.hello(why)) return false;
        if (!waitState(*adminA_, alias, QStringLiteral("up"), 10000)) {
            *why = alias + QStringLiteral(": link not up");
            return false;
        }
        const Frame f = ask(*adminA_, MAGIC_HUB_INVITE, MAGIC_HUB_INVITE_RESPONSE, { {"hub", hub_}, {"alias", alias} });
        FakeLinkPeer::ReceivedItem item;
        if (f.status != 0 || !peer.awaitItem(QStringLiteral("hub/invite"), &item)) {
            *why = alias + QStringLiteral(": no invite");
            return false;
        }
        peer.sendItem((*seq)++, QStringLiteral("hub/answer"), itemBody({ {"hub", hub_}, {"accept", true} }), true);
        const QString fp = fpOf(peer.publicKey());
        return waitUntil([&] { return serverState(hostedNamed(adminPage(*adminA_), hub_), fp) == QLatin1String("member"); });
    }

    bool playedJoin(FakeLinkPeer& peer, quint64* seq, quint64 userId, QByteArray* secret) {
        QByteArray pub(crypto_sign_PUBLICKEYBYTES, '\0'), sec(crypto_sign_SECRETKEYBYTES, '\0');
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(sec.data()));
        const qint64 issued = QDateTime::currentMSecsSinceEpoch();
        const QByteArray username = QByteArray("played") + QByteArray::number(userId);
        const QByteArray message = synapsys::network::hubMemberMessage(keyA_, hub_.toLatin1(), peer.publicKey(), userId, username, "", "", pub, issued);
        const QJsonObject card{ {"fp", fpOf(peer.publicKey())}, {"userId", QString::number(userId)}, {"username", QString::fromLatin1(username)},
                                {"displayName", ""}, {"avatarHash", ""}, {"signPub", b64(pub)}, {"issuedAt", static_cast<double>(issued)},
                                {"cardSig", b64(peer.signAsServer(message))} };
        peer.sendItem((*seq)++, QStringLiteral("hub/join"), itemBody({ {"hub", hub_}, {"card", card} }));
        FakeLinkPeer::ReceivedItem joined;
        for (int i = 0; i < 6; ++i) {
            drainAll();
            if (!peer.awaitItem(QStringLiteral("hub/joined"), &joined)) return false;
            const QJsonObject o = QJsonDocument::fromJson(joined.body).object();
            if (o.value("userId").toString() != QString::number(userId)) continue;
            *secret = sec;
            return o.value("ok").toBool();
        }
        return false;
    }

    /** @brief One hub/file item (binary "SPH1"), as a home server queues it. */
    static QByteArray fileItem(const QString& hub, const QString& fileId, quint64 userId, int index, int count, qint64 size, const QByteArray& data) {
        const QByteArray header = QJsonDocument(QJsonObject{ {"hub", hub}, {"fileId", fileId}, {"userId", QString::number(userId)}, {"index", index},
                                                             {"count", count}, {"size", static_cast<double>(size)} }).toJson(QJsonDocument::Compact);
        QByteArray out("SPH1");
        const quint16 length = qToBigEndian(static_cast<quint16>(header.size()));
        out.append(reinterpret_cast<const char*>(&length), 2);
        out += header;
        out += data;
        return out;
    }

    /** @brief A post of a played member, signed with @p secret over the files given. */
    QByteArray playedPost(FakeLinkPeer& peer, quint64 userId, const QByteArray& secret, const QJsonArray& files, QString* opId) {
        const QString postId = randomId();
        *opId = randomId();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const QJsonObject f{ {"op", "post"}, {"text", "played files"}, {"files", files} };
        const QByteArray sig = signWith(secret, synapsys::network::hubPostMessage(keyA_, hub_.toLatin1(), lobby_.toLatin1(), peer.publicKey(), userId,
                                                                                          "post", postId.toLatin1(), now, blake(payloadOf(f))));
        return itemBody({ {"hub", hub_}, {"opId", *opId}, {"userId", QString::number(userId)}, {"op", "post"}, {"channel", lobby_},
                          {"postId", postId}, {"time", static_cast<double>(now)}, {"text", "played files"}, {"files", files}, {"sig", b64(sig)} });
    }

    /** @brief The opstate the host sends back for @p opId. */
    QJsonObject playedState(FakeLinkPeer& peer, const QString& opId) {
        for (int i = 0; i < 10; ++i) {
            drainAll();
            FakeLinkPeer::ReceivedItem state;
            if (!peer.awaitItem(QStringLiteral("hub/opstate"), &state, 15000)) return {};
            const QJsonObject o = QJsonDocument::fromJson(state.body).object();
            if (o.value("opId").toString() == opId) return o;
        }
        return {};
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

        const QString fpA = ownFingerprint(*adminA_);
        const QString fpB = ownFingerprint(*adminB_);
        const QString fpC = ownFingerprint(*adminC_);
        const bool linked = addLink(*adminA_, QStringLiteral("kestrel"), addressOf(b_.port()), fpB).status == 0
                         && addLink(*adminB_, QStringLiteral("syntagma"), addressOf(server_.port()), fpA).status == 0
                         && addLink(*adminA_, QStringLiteral("basalt"), addressOf(c_.port()), fpC).status == 0
                         && addLink(*adminC_, QStringLiteral("syntagma"), addressOf(server_.port()), fpA).status == 0;
        if (!linked || !waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up")) || !waitState(*adminA_, QStringLiteral("basalt"), QStringLiteral("up"))
            || !waitState(*adminB_, QStringLiteral("syntagma"), QStringLiteral("up")) || !waitState(*adminC_, QStringLiteral("syntagma"), QStringLiteral("up"))) {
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
        if (!ownerAsMember(&why) || !member(*sideA_, QStringLiteral("fone"), a1_, a1C_, &why) || !member(*sideA_, QStringLiteral("ftwo"), a2_, a2C_, &why)
            || !member(*sideB_, QStringLiteral("gone"), b1_, b1C_, &why) || !member(*sideB_, QStringLiteral("gtwo"), b2_, b2C_, &why)
            || !member(*sideC_, QStringLiteral("hone"), c1_, c1C_, &why)) {
            extrasWhy_ = QStringLiteral("the members could not be set up: ") + why;
            return;
        }
        owner = { &owner_, &ownerC_, 'A' };
        a1 = { &a1_, &a1C_, 'A' };
        a2 = { &a2_, &a2C_, 'A' };
        b1 = { &b1_, &b1C_, 'B' };
        b2 = { &b2_, &b2C_, 'B' };
        c1 = { &c1_, &c1C_, 'C' };
        everyone_ = { adminA_.get(), adminB_.get(), adminC_.get(), &ownerC_, &a1C_, &a2C_, &b1C_, &b2C_, &c1C_ };
        extrasUp_ = true;
    }

    void cleanupTestCase() {
        everyone_.clear();
        adminA_.reset();
        adminB_.reset();
        adminC_.reset();
        b_.fixture().stop();
        c_.fixture().stop();
        ProtocolCase::cleanupTestCase();
    }

    void everyoneJoinsAHubOfThreeServers() {
        REQUIRE_ALL();

        Frame f = ask(ownerC_, MAGIC_HUB_NEW, MAGIC_HUB_NEW_RESPONSE, { {"name", QStringLiteral("File Hall")}, {"description", QStringLiteral("files")} });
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
        f = ask(*adminA_, MAGIC_HUB_CHANNEL, MAGIC_HUB_CHANNEL_RESPONSE, { {"hub", hub_}, {"op", "add"}, {"name", "media"} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        media_ = f.payload.value("channel").toString();

        for (const M& m : { owner, a1, a2, b1, b2, c1 }) QVERIFY2(joinAndWait(m), qPrintable(m.a->user));
        lobby_ = channelObject(listed(b1C_, hub_), QStringLiteral("lobby")).value("id").toString();
        QVERIFY(lobby_.size() == 32);
        QVERIFY(waitUntil([&] { return !channelObject(listed(c1C_, hub_), QStringLiteral("media")).isEmpty(); }));

        // The file cap each member's posts may carry there: A's 2 MB, at home and from B (the host's hello says it).
        QCOMPARE(listed(a1C_, hub_).value("maxFileMb").toInt(), 2);
        QCOMPARE(listed(b1C_, hub_).value("maxFileMb").toInt(), 2);
    }

    void filesArePostedAtTheHostAndFromBothServers() {
        REQUIRE_ALL();

        // a1 at the host (one stored chunk and a piece), b1 from B (three stored chunks), c1 from C (two link chunks of 2 MiB).
        a1File_ = uploaded(a1, 300 * 1024);
        b1File_ = uploaded(b1, 600 * 1024);
        c1File_ = uploaded(c1, 2100000);
        QVERIFY(!a1File_.id.isEmpty() && !b1File_.id.isEmpty() && !c1File_.id.isEmpty());

        QCOMPARE(postFiles(a1, lobby_, fileToken(a1File_.id, a1File_.blob.size(), "a.bin") + " alpha", { a1File_ }, &a1Post_), QStringLiteral("stored"));
        QCOMPARE(postFiles(b1, lobby_, fileToken(b1File_.id, b1File_.blob.size(), "b.bin") + " bravo", { b1File_ }, &b1Post_), QStringLiteral("stored"));
        c1Reply_ = randomId();
        QCOMPARE(act(c1, { {"op", "reply"}, {"channel", lobby_}, {"postId", c1Reply_}, {"thread", a1Post_},
                           {"text", fileToken(c1File_.id, c1File_.blob.size(), "c.bin") + " charlie"}, {"files", QJsonArray{ c1File_.ref() }} }),
                 QStringLiteral("stored"));

        // Each post carries its files with sizes, and its signature verifies with them, at A, B and C.
        for (const M& viewer : { a2, b2, c1 }) {
            Frame page;
            const QJsonArray posts = history(viewer, lobby_, &page);
            for (const auto& [postId, file, at] : { std::tuple{ a1Post_, a1File_, 'A' }, std::tuple{ b1Post_, b1File_, 'B' } }) {
                const QJsonObject p = postWithId(posts, postId);
                const QJsonArray files = p.value("files").toArray();
                QCOMPARE(files.size(), 1);
                QCOMPARE(files.first().toObject().value("id").toString(), file.id);
                QCOMPARE(files.first().toObject().value("hash").toString(), hashOf(file.blob));
                QCOMPARE(static_cast<qint64>(files.first().toObject().value("size").toDouble()), static_cast<qint64>(file.blob.size()));
                QVERIFY2(postValid(p, page.payload.value("cards").toArray(), lobby_, at), qPrintable(describe(p)));
            }
            Frame thread;
            const QJsonObject reply = postWithId(history(viewer, lobby_, &thread, a1Post_), c1Reply_);
            QCOMPARE(reply.value("files").toArray().size(), 1);
            QVERIFY2(postValid(reply, thread.payload.value("cards").toArray(), lobby_, 'C'), qPrintable(describe(reply)));
        }
    }

    void everyMemberFetchesEveryFile() {
        REQUIRE_ALL();
        for (const File* file : { &a1File_, &b1File_, &c1File_ }) {
            for (const M& viewer : { a2, b2, c1 }) {
                QString error;
                const QByteArray got = fetch(viewer, file->id, &error);
                QVERIFY2(!got.isEmpty(), qPrintable(viewer.a->user + QStringLiteral(": ") + error));
                QCOMPARE(got.size(), file->blob.size());
                QCOMPARE(hashOf(got), hashOf(file->blob));
                QVERIFY(got == file->blob);
            }
        }

        // Only through the hub: the same id without it is no file of anyone's here; another hub's or a made-up id is NOT_FOUND.
        QCOMPARE(ask(a2C_, MAGIC_ATTACH_FETCH, MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", a1File_.id}, {"index", 0} }).payload.value("error").toString(),
                 QStringLiteral("NOT_FOUND"));
        QCOMPARE(fetchError(b2, randomId()), QStringLiteral("NOT_FOUND"));
        QCOMPARE(fetchError(a2, randomId()), QStringLiteral("NOT_FOUND"));
    }

    void filesThatDoNotFitAreRefused() {
        REQUIRE_ALL();

        // Too large: at the host (2 MB) and from B (the lower of both caps).
        QString error;
        QVERIFY(upload(a1, randomBlob(3 * 1024 * 1024), &error).isEmpty());
        QCOMPARE(error, QStringLiteral("FILE_TOO_LARGE"));
        QVERIFY(upload(b1, randomBlob(3 * 1024 * 1024), &error).isEmpty());
        QCOMPARE(error, QStringLiteral("FILE_TOO_LARGE"));
        // Only for members: a non-member, a hub that is not there.
        Account outsider;
        ProtocolClient outsiderC;
        QString why;
        QVERIFY2(member(*sideA_, QStringLiteral("fout"), outsider, outsiderC, &why), qPrintable(why));
        const Frame begin = ask(outsiderC, MAGIC_ATTACH_BEGIN, MAGIC_ATTACH_BEGIN_RESPONSE,
                                { {"ref", "r"}, {"size", 10}, {"scope", "hub"}, {"hostFp", ""}, {"hub", hub_} });
        QCOMPARE(begin.payload.value("error").toString(), QStringLiteral("NOT_MEMBER"));

        // A forged hash: refused at the host, and at B before anything is queued.
        File x = uploaded(a1, 1000);
        QString postId = randomId();
        QJsonObject body = postBody(lobby_, postId, "forged", { x });
        QJsonArray wrong{ QJsonObject{ {"id", x.id}, {"hash", hashOf("other")} } };
        body.insert("files", wrong);
        QCOMPARE(act(a1, body), QStringLiteral("INVALID_FORMAT"));
        File y = uploaded(b1, 1000);
        body = postBody(lobby_, randomId(), "forged", { y });
        body.insert("files", QJsonArray{ QJsonObject{ {"id", y.id}, {"hash", hashOf("other")} } });
        QCOMPARE(act(b1, body), QStringLiteral("INVALID_FORMAT"));

        // Another author's upload, a file on another post already, an edit adding a file.
        QString unused;
        QCOMPARE(postFiles(a2, lobby_, "not mine", { x }, &unused), QStringLiteral("NOT_FOUND"));
        QCOMPARE(postFiles(b2, lobby_, "not mine", { y }, &unused), QStringLiteral("NOT_FOUND"));
        QCOMPARE(postFiles(a1, lobby_, "again", { a1File_ }, &unused), QStringLiteral("NOT_FOUND"));
        QCOMPARE(act(a1, { {"op", "edit"}, {"channel", lobby_}, {"postId", a1Post_}, {"text", "alpha more"},
                           {"files", QJsonArray{ a1File_.ref(), x.ref() }} }), QStringLiteral("NOT_ALLOWED"));

        // The forged ones went nowhere: x is still a1's to post, properly.
        QString fine;
        QCOMPARE(postFiles(a1, media_, fileToken(x.id, 1000, "x.bin") + " xray", { x }, &fine), QStringLiteral("stored"));
    }

    void aPlayedServerCannotSlipFilesPastTheHost() {
        REQUIRE_ALL();
        FakeLinkPeer heron;
        quint64 seq = 1;
        QString why;
        QVERIFY2(playedServer(heron, QStringLiteral("heron"), &seq, &why), qPrintable(why));
        QByteArray k700, k701;
        QVERIFY(playedJoin(heron, &seq, 700, &k700));
        QVERIFY(playedJoin(heron, &seq, 701, &k701));
        const QString hexH = fpOf(heron.publicKey());

        // A whole file of 700's, posted by 700 with its hash: stored.
        const QByteArray blob = randomBlob(5000);
        const QString attId = randomId();
        const QString id = parkedId(hexH, attId);
        heron.sendItem(seq++, QStringLiteral("hub/file"), fileItem(hub_, attId, 700, 0, 1, blob.size(), blob));
        QString opId;
        heron.sendItem(seq++, QStringLiteral("hub/op"), playedPost(heron, 700, k700, { QJsonObject{ {"id", id}, {"hash", hashOf(blob)} } }, &opId));
        QCOMPARE(playedState(heron, opId).value("state").toString(), QStringLiteral("stored"));
        QVERIFY(fetch(a2, id) == blob);

        // A forged hash.
        const QByteArray blob2 = randomBlob(4000);
        const QString att2 = randomId();
        heron.sendItem(seq++, QStringLiteral("hub/file"), fileItem(hub_, att2, 700, 0, 1, blob2.size(), blob2));
        heron.sendItem(seq++, QStringLiteral("hub/op"),
                       playedPost(heron, 700, k700, { QJsonObject{ {"id", parkedId(hexH, att2)}, {"hash", hashOf("not it")} } }, &opId));
        QCOMPARE(playedState(heron, opId).value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // Another author's file: 701 names 700's (whole, on no post).
        const QByteArray blob3 = randomBlob(3000);
        const QString att3 = randomId();
        heron.sendItem(seq++, QStringLiteral("hub/file"), fileItem(hub_, att3, 700, 0, 1, blob3.size(), blob3));
        heron.sendItem(seq++, QStringLiteral("hub/op"),
                       playedPost(heron, 701, k701, { QJsonObject{ {"id", parkedId(hexH, att3)}, {"hash", hashOf(blob3)} } }, &opId));
        QCOMPARE(playedState(heron, opId).value("error").toString(), QStringLiteral("NOT_FOUND"));

        // A file not whole: one link chunk of two.
        const qint64 size = 2 * 1024 * 1024 + 100;
        const QString att4 = randomId();
        heron.sendItem(seq++, QStringLiteral("hub/file"), fileItem(hub_, att4, 700, 0, 2, size, randomBlob(2 * 1024 * 1024)));
        heron.sendItem(seq++, QStringLiteral("hub/op"),
                       playedPost(heron, 700, k700, { QJsonObject{ {"id", parkedId(hexH, att4)}, {"hash", hashOf("x")} } }, &opId));
        QCOMPARE(playedState(heron, opId).value("error").toString(), QStringLiteral("NOT_FOUND"));

        // Larger than the host takes: refused as such.
        const qint64 big = 3 * 1024 * 1024;
        const QString att5 = randomId();
        heron.sendItem(seq++, QStringLiteral("hub/file"), fileItem(hub_, att5, 700, 0, 2, big, randomBlob(2 * 1024 * 1024)));
        heron.sendItem(seq++, QStringLiteral("hub/op"),
                       playedPost(heron, 700, k700, { QJsonObject{ {"id", parkedId(hexH, att5)}, {"hash", hashOf("y")} } }, &opId));
        QCOMPARE(playedState(heron, opId).value("error").toString(), QStringLiteral("FILE_TOO_LARGE"));

        // Chunks of one file that disagree on its size: the file is refused, nothing of it kept (review 1).
        const QString att6 = randomId();
        heron.sendItem(seq++, QStringLiteral("hub/file"), fileItem(hub_, att6, 700, 1, 2, 2100000, randomBlob(2100000 - 2 * 1024 * 1024)));
        heron.sendItem(seq++, QStringLiteral("hub/file"), fileItem(hub_, att6, 700, 0, 1, 100 * 1024, randomBlob(100 * 1024)));
        heron.sendItem(seq++, QStringLiteral("hub/op"),
                       playedPost(heron, 700, k700, { QJsonObject{ {"id", parkedId(hexH, att6)}, {"hash", hashOf("z")} } }, &opId));
        QCOMPARE(playedState(heron, opId).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(fetchError(a2, parkedId(hexH, att6)), QStringLiteral("NOT_FOUND"));

        // Chunks out of order and delivered twice: whole once the last piece is in, stored with the post (review 4).
        const QByteArray two = randomBlob(2 * 1024 * 1024 + 5000);
        const QString att7 = randomId();
        const QByteArray tail = two.mid(2 * 1024 * 1024);
        const QByteArray head = two.left(2 * 1024 * 1024);
        heron.sendItem(seq++, QStringLiteral("hub/file"), fileItem(hub_, att7, 700, 1, 2, two.size(), tail));
        heron.sendItem(seq++, QStringLiteral("hub/file"), fileItem(hub_, att7, 700, 1, 2, two.size(), tail));
        heron.sendItem(seq++, QStringLiteral("hub/file"), fileItem(hub_, att7, 700, 0, 2, two.size(), head));
        heron.sendItem(seq++, QStringLiteral("hub/file"), fileItem(hub_, att7, 700, 0, 2, two.size(), head));
        heron.sendItem(seq++, QStringLiteral("hub/op"),
                       playedPost(heron, 700, k700, { QJsonObject{ {"id", parkedId(hexH, att7)}, {"hash", hashOf(two)} } }, &opId));
        QCOMPARE(playedState(heron, opId).value("state").toString(), QStringLiteral("stored"));
        QVERIFY(fetch(c1, parkedId(hexH, att7)) == two);

        // The played server goes; its posts stay with their files.
        QVERIFY(ask(*adminA_, MAGIC_PLEXUS_LINK_REMOVE, MAGIC_PLEXUS_LINK_REMOVE_RESPONSE, { {"alias", "heron"} }).status == 0);
        QVERIFY(waitUntil([&] { return fetch(a2, id) == blob; }, 5000));
    }

    void anEditDroppingAFileDeletesIt() {
        REQUIRE_ALL();
        const File keep = uploaded(b1, 2000);
        const File drop = uploaded(b1, 3000);
        QString postId;
        QCOMPARE(postFiles(b1, lobby_, "two files", { keep, drop }, &postId), QStringLiteral("stored"));
        QVERIFY(fetch(a2, drop.id) == drop.blob);

        // The edit keeps one: its own signature covers the kept file; the post's still covers both.
        QCOMPARE(act(b1, { {"op", "edit"}, {"channel", lobby_}, {"postId", postId}, {"text", "one file"}, {"files", QJsonArray{ keep.ref() }} }),
                 QStringLiteral("stored"));
        Frame page;
        const QJsonObject p = postWithId(history(c1, lobby_, &page), postId);
        QCOMPARE(p.value("files").toArray().size(), 2);
        QCOMPARE(p.value("edit").toObject().value("files").toArray().size(), 1);
        QVERIFY2(postValid(p, page.payload.value("cards").toArray(), lobby_, 'B'), qPrintable(describe(p)));
        QVERIFY2(postValid(p, page.payload.value("cards").toArray(), lobby_, 'B', true), qPrintable(describe(p)));

        // The dropped one is gone for everyone; the kept one is there.
        QCOMPARE(fetchError(a2, drop.id), QStringLiteral("NOT_FOUND"));
        QCOMPARE(fetchError(c1, drop.id), QStringLiteral("NOT_FOUND"));
        QVERIFY(fetch(c1, keep.id) == keep.blob);
    }

    void filesGoWithTheirPostsEveryWay() {
        REQUIRE_ALL();

        // Deleted by its author.
        const File d = uploaded(a1, 1500);
        QString deleted;
        QCOMPARE(postFiles(a1, lobby_, "to delete", { d }, &deleted), QStringLiteral("stored"));
        QCOMPARE(act(a1, { {"op", "delete"}, {"channel", lobby_}, {"postId", deleted} }), QStringLiteral("stored"));
        QCOMPARE(fetchError(b2, d.id), QStringLiteral("NOT_FOUND"));
        QCOMPARE(fetchError(a2, d.id), QStringLiteral("NOT_FOUND"));

        // Removed by the owner.
        const File r = uploaded(c1, 1500);
        QString removed;
        QCOMPARE(postFiles(c1, lobby_, "to remove", { r }, &removed), QStringLiteral("stored"));
        QCOMPARE(act(owner, { {"op", "remove"}, {"channel", lobby_}, {"postId", removed} }), QStringLiteral("stored"));
        QCOMPARE(fetchError(a2, r.id), QStringLiteral("NOT_FOUND"));

        // b2 banned with removePosts: every file of theirs goes; unbanned after.
        const File one = uploaded(b2, 1200);
        const File two = uploaded(b2, 1300);
        QString p1, p2;
        QCOMPARE(postFiles(b2, lobby_, "b2 one", { one }, &p1), QStringLiteral("stored"));
        QCOMPARE(postFiles(b2, media_, "b2 two", { two }, &p2), QStringLiteral("stored"));
        QVERIFY(fetch(a2, two.id) == two.blob);
        QCOMPARE(act(owner, { {"op", "ban"}, {"target", QJsonObject{ {"fp", hexB_}, {"userId", b2_.userId} }}, {"removePosts", true} }),
                 QStringLiteral("stored"));
        QCOMPARE(fetchError(a2, one.id), QStringLiteral("NOT_FOUND"));
        QCOMPARE(fetchError(c1, two.id), QStringLiteral("NOT_FOUND"));
        QVERIFY(waitUntil([&] { return !listed(b2C_, hub_).value("joined").toBool(); }));
        const Frame f = ask(*adminA_, MAGIC_HUB_ADMIN_ROLE, MAGIC_HUB_ADMIN_ROLE_RESPONSE,
                            { {"hub", hub_}, {"fp", hexB_}, {"userId", b2_.userId}, {"op", "unban"} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QVERIFY(joinAndWait(b2));
    }

    void aHubHoldsNoMoreThanMaxHubFilesMb() {
        REQUIRE_ALL();

        // Filled at the host with files of almost 2 MB until the next would pass 16 MB: refused at the upload.
        QStringList fillers;
        QString error;
        for (int i = 0; i < 9 && error.isEmpty(); ++i) {
            const QByteArray blob = randomBlob(2000000);
            const QString id = upload(a1, blob, &error);
            if (id.isEmpty()) break;
            QString postId;
            QCOMPARE(postFiles(a1, media_, "filler", { File{ blob, id } }, &postId), QStringLiteral("stored"));
            fillers << postId;
        }
        QCOMPARE(error, QStringLiteral("HUB_STORAGE_FULL"));
        QVERIFY(fillers.size() >= 2);

        // Uploads under way count (review 6): with room for one more file only, the second begun at once is refused, and once
        // the first is let go the room is there again.
        QVERIFY(!fillers.isEmpty());
        QCOMPARE(act(a1, { {"op", "delete"}, {"channel", media_}, {"postId", fillers.takeLast()} }), QStringLiteral("stored"));
        const auto begin = [&](QString* id) {
            const Frame f = ask(a1C_, MAGIC_ATTACH_BEGIN, MAGIC_ATTACH_BEGIN_RESPONSE,
                                { {"ref", randomId()}, {"size", 2000000}, {"scope", "hub"}, {"hostFp", ""}, {"hub", hub_} });
            if (id) *id = f.payload.value("attachmentId").toString();
            return f.status == 0 ? QStringLiteral("begun") : f.payload.value("error").toString();
        };
        QString open;
        QCOMPARE(begin(&open), QStringLiteral("begun"));
        QCOMPARE(begin(nullptr), QStringLiteral("HUB_STORAGE_FULL"));
        a1C_.send(MAGIC_ATTACH_RELEASE, { {"attachmentId", open} });
        QThread::msleep(300);
        const QByteArray refill = randomBlob(2000000);
        const QString refillId = upload(a1, refill, &error);
        QVERIFY2(!refillId.isEmpty(), qPrintable(error));
        QString refillPost;
        QCOMPARE(postFiles(a1, media_, "filler", { File{ refill, refillId } }, &refillPost), QStringLiteral("stored"));
        fillers << refillPost;

        // From B the upload is B's to take; the host refuses the parked file, and so the post.
        const File late = uploaded(b1, 2000000);
        QVERIFY(!late.id.isEmpty());
        QString refusedPost;
        QCOMPARE(postFiles(b1, media_, "too much", { late }, &refusedPost), QStringLiteral("HUB_STORAGE_FULL"));

        // Room again once the fillers go; B's member uploads again and it is stored.
        for (const QString& postId : fillers) QCOMPARE(act(a1, { {"op", "delete"}, {"channel", media_}, {"postId", postId} }), QStringLiteral("stored"));
        const File again = uploaded(b1, 2000000);
        QString stored;
        QCOMPARE(postFiles(b1, media_, "fits now", { again }, &stored), QStringLiteral("stored"));
        QCOMPARE(act(b1, { {"op", "delete"}, {"channel", media_}, {"postId", stored} }), QStringLiteral("stored"));
    }

    void withTheHostAwayFilesWaitInTheQueue() {
        REQUIRE_ALL();
        QVERIFY(pause(*adminB_, QStringLiteral("syntagma"), true).status == 0);
        auto resume = qScopeGuard([&] { pause(*adminB_, QStringLiteral("syntagma"), false); });
        QVERIFY(waitUntil([&] { return !listed(b1C_, hub_).value("up").toBool(); }));

        // A fetch and a search are HOST_OFFLINE; an upload is taken, and the post with it waits.
        QCOMPARE(fetchError(b2, a1File_.id), QStringLiteral("HOST_OFFLINE"));
        QCOMPARE(search(b2, { {"text", "alpha"} }).payload.value("error").toString(), QStringLiteral("HOST_OFFLINE"));
        const File waiting = uploaded(b1, 400 * 1024);
        QVERIFY(!waiting.id.isEmpty());
        const QString postId = randomId();
        QString opId;
        QCOMPARE(settle(b1, sign(b1, postBody(lobby_, postId, "sent later", { waiting })), false, &opId), QStringLiteral("queued"));

        // Another one waits and is taken back: unsend drops its files with it.
        const File unsent = uploaded(b1, 1000);
        const QString unsentPost = randomId();
        QString unsentOp;
        QCOMPARE(settle(b1, sign(b1, postBody(lobby_, unsentPost, "never sent", { unsent })), false, &unsentOp), QStringLiteral("queued"));
        const Frame u = ask(b1C_, MAGIC_HUB_UNSEND, MAGIC_HUB_UNSEND_RESPONSE, { {"hostFp", hexA_}, {"hub", hub_}, {"opId", unsentOp} });
        QVERIFY2(u.status == 0, qPrintable(describe(u.payload)));

        // Back: the first is stored with its file, which everyone fetches; the unsent one never comes, nor its file.
        b1C_.forget();
        QVERIFY(pause(*adminB_, QStringLiteral("syntagma"), false).status == 0);
        resume.dismiss();
        Frame st;
        QVERIFY(awaitWhere(b1C_, MAGIC_HUB_OP_STATE, [&](const QJsonObject& o) { return o.value("opId").toString() == opId; }, &st, 40000));
        QCOMPARE(st.payload.value("state").toString(), QStringLiteral("stored"));
        QVERIFY(waitUntil([&] { return listed(b2C_, hub_).value("up").toBool(); }));
        QVERIFY(fetch(c1, waiting.id) == waiting.blob);
        QVERIFY(fetch(b2, waiting.id) == waiting.blob);
        QVERIFY(postWithId(history(a2, lobby_), unsentPost).isEmpty());
        QCOMPARE(fetchError(a2, unsent.id), QStringLiteral("NOT_FOUND"));
    }

    void searchFindsPostsAndRepliesTheMemberMayRead() {
        REQUIRE_ALL();

        // Thirty posts with one word, a reply, an image, a link, in two channels.
        QString first;
        for (int i = 0; i < 30; ++i) {
            QString postId;
            QCOMPARE(postFiles(i % 2 ? a2 : c1, i % 3 ? lobby_ : media_, QStringLiteral("zephyr number %1").arg(i), {}, &postId), QStringLiteral("stored"));
            if (i == 0) first = postId;
        }
        const QString reply = randomId();
        QCOMPARE(act(b1, { {"op", "reply"}, {"channel", lobby_}, {"postId", reply}, {"thread", b1Post_}, {"text", "quokka in a thread"} }),
                 QStringLiteral("stored"));
        QString imagePost, linkPost;
        const File pic = uploaded(a2, 800);
        QCOMPARE(postFiles(a2, media_, imageToken(pic.id, 800) + " a picture", { pic }, &imagePost), QStringLiteral("stored"));
        QCOMPARE(postFiles(c1, lobby_, "see https://example.org/page", {}, &linkPost), QStringLiteral("stored"));

        // Words, at home and over both links; newest first, 25 a page, then the rest; each result names its channel.
        for (const M& m : { a1, b2, c1 }) {
            Frame f = search(m, { {"text", "zeph"} });
            QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
            QCOMPARE(f.payload.value("total").toInt(), 30);
            QCOMPARE(f.payload.value("posts").toArray().size(), 25);
            QVERIFY(f.payload.value("more").toBool());
            QCOMPARE(f.payload.value("posts").toArray().first().toObject().value("text").toString(), QStringLiteral("zephyr number 29"));
            QCOMPARE(f.payload.value("posts").toArray().first().toObject().value("channel").toString(), lobby_);
            f = search(m, { {"text", "zeph"}, {"offset", 25} });
            QCOMPARE(f.payload.value("offset").toInt(), 25);
            QCOMPARE(f.payload.value("posts").toArray().size(), 5);
            QVERIFY(!f.payload.value("more").toBool());
            QVERIFY(idsOf(f.payload.value("posts").toArray()).contains(first));
        }

        // A channel, an author, both.
        Frame f = search(b2, { {"text", "zephyr"}, {"channel", media_} });
        QCOMPARE(f.payload.value("total").toInt(), 10);
        f = search(a1, { {"author", QJsonObject{ {"fp", hexA_}, {"userId", a2_.userId} }}, {"text", "zephyr"} });
        QCOMPARE(f.payload.value("total").toInt(), 15);
        f = search(c1, { {"author", QJsonObject{ {"fp", hexC_}, {"userId", c1_.userId} }}, {"channel", media_}, {"text", "zephyr"} });
        QCOMPARE(f.payload.value("total").toInt(), 5);

        // Replies, with their thread.
        f = search(c1, { {"text", "quokka"} });
        QCOMPARE(f.payload.value("total").toInt(), 1);
        QCOMPARE(f.payload.value("posts").toArray().first().toObject().value("thread").toString(), b1Post_);

        // What posts hold.
        f = search(b2, { {"has", "image"} });
        QVERIFY(idsOf(f.payload.value("posts").toArray()).contains(imagePost));
        f = search(b2, { {"has", "link"} });
        QVERIFY(idsOf(f.payload.value("posts").toArray()).contains(linkPost));
        f = search(a1, { {"has", "file"} });
        QVERIFY(idsOf(f.payload.value("posts").toArray()).contains(a1Post_));
        QVERIFY(!idsOf(f.payload.value("posts").toArray()).contains(linkPost));
        f = search(a1, { {"has", "file"}, {"text", "bravo"} });
        QCOMPARE(idsOf(f.payload.value("posts").toArray()), QStringList{ b1Post_ });

        // Edited words are found, the old ones not; a removed post and a deleted one never.
        QCOMPARE(act(c1, { {"op", "edit"}, {"channel", lobby_}, {"postId", linkPost}, {"text", "wombat now"} }), QStringLiteral("stored"));
        QCOMPARE(search(a1, { {"text", "wombat"} }).payload.value("total").toInt(), 1);
        QCOMPARE(search(a1, { {"text", "example"} }).payload.value("total").toInt(), 0);
        QCOMPARE(act(owner, { {"op", "remove"}, {"channel", lobby_}, {"postId", linkPost} }), QStringLiteral("stored"));
        QCOMPARE(search(b2, { {"text", "wombat"} }).payload.value("total").toInt(), 0);
        QCOMPARE(act(a2, { {"op", "delete"}, {"channel", media_}, {"postId", imagePost} }), QStringLiteral("stored"));
        QCOMPARE(search(a1, { {"text", "picture"} }).payload.value("total").toInt(), 0);

        // Nothing to look by, too long, not a member.
        QCOMPARE(search(a1, { {"channel", lobby_} }).payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(search(a1, { {"text", QString(301, QLatin1Char('a'))} }).payload.value("error").toString(), QStringLiteral("TOO_LONG"));
    }

    void anOperatorBlockKeepsThePersonOutOfResults() {
        REQUIRE_ALL();

        // B's operator blocks c1: B's members find none of c1's posts; A's still do.
        Frame f = ask(*adminB_, MAGIC_PLEXUS_USER_BLOCK, MAGIC_PLEXUS_USER_BLOCK_RESPONSE, { {"fingerprint", hexC_}, {"userId", c1_.userId}, {"blocked", true} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        const auto unblock = qScopeGuard([&] {
            ask(*adminB_, MAGIC_PLEXUS_USER_BLOCK, MAGIC_PLEXUS_USER_BLOCK_RESPONSE, { {"fingerprint", hexC_}, {"userId", c1_.userId}, {"blocked", false} });
        });
        const QJsonObject byC1{ {"fp", hexC_}, {"userId", c1_.userId} };
        f = search(b2, { {"text", "zephyr"} });
        for (const QJsonValue& v : f.payload.value("posts").toArray()) QVERIFY(v.toObject().value("author").toObject() != byC1);
        for (const QJsonValue& v : f.payload.value("cards").toArray())
            QVERIFY(!(v.toObject().value("fp") == byC1.value("fp") && v.toObject().value("userId") == byC1.value("userId")));
        bool seen = false;
        for (const QJsonValue& v : search(a1, { {"text", "zephyr"} }).payload.value("posts").toArray())
            if (v.toObject().value("author").toObject() == byC1) seen = true;
        QVERIFY(seen);
    }

    void theHostKeepsToItsSearchBudget() {
        REQUIRE_ALL();

        // Ten searches in ten seconds per member at the host, over the link too.
        QThread::msleep(10500);
        for (const M& m : { b2, a2 }) {
            int refused = 0;
            QStringList seen;
            for (int i = 0; i < 12; ++i) {
                const Frame f = search(m, { {"text", "zephyr"} }, false);
                const QString error = f.payload.value("error").toString();
                if (error == QLatin1String("RATE_LIMITED")) ++refused;
                else if (!error.isEmpty()) seen << error;
            }
            QVERIFY2(seen.isEmpty(), qPrintable(seen.join(QLatin1Char(','))));
            QVERIFY2(refused >= 1, qPrintable(m.a->user + QStringLiteral(": ") + QString::number(refused)));
        }
    }
};

QTEST_GUILESS_MAIN(TestProtocolPlexusHub3)
#include "tst_protocol_plexus_hub3.moc"
