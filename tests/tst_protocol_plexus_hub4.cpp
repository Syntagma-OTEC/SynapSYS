/**
 * @file tst_protocol_plexus_hub4.cpp
 * @brief Calls in hub voice and streaming channels between real servers (17g-6c, protocol 67).
 *
 * One part of the protocol tests, against three servers of its own, set up as
 * tst_protocol_plexus_hub3's are: A (the part's server, the host, with the
 * part's FakeLiveKit and MAX_HUB_CALL_MEMBERS 4), B (a relay: TURN_SECRET and
 * TURN_URLS, no LiveKit) and C (neither), which take part. A is linked with B
 * ("kestrel" on A, "syntagma" on B) and with C ("basalt" on A, "syntagma" on
 * C). Nobody ever sends media: FakeLiveKit is told who "connected".
 *
 * What is checked: voice and streaming channels made and listed, a streaming
 * channel's streams set by the host's operator; a ticket at the host (a token
 * for the device, the microphone only) and through B (the tunnel and B's
 * relay credentials; through the tunnel LiveKit sees a token minted for
 * r<B's tag>-<id>.<slot>), none for C's member (no relay there); the key
 * only once LiveKit has someone, sealed to their card's key and opened with
 * the account's identity key; who is in a call seen live and listed by
 * members of all three servers; one's own state, one screen in a voice
 * channel (ROOM_SHARE_TAKEN), streams in a streaming channel (STREAMS_FULL),
 * LiveKit's permissions following by the identities it knows; moderation
 * by rank only, at the host and from B; leaving gives the rest a new key;
 * CALL_FULL; a ban ends the call; a channel going ends its call; and the
 * host away ends the sessions of B's members.
 */

#include "support/ProtocolCase.h"
#include "support/PlexusFixture.h"
#include "support/PlexusDmSide.h"

#include <QMessageAuthenticationCode>
#include <QRegularExpression>

using synapsys::test::DmSide;
using synapsys::test::ExtraServer;
using synapsys::test::FakeLiveKit;

namespace {
    using Account = DmSide::Account;

    /** @brief B's relay. */
    const char* const kTurnSecret = "hub4-relay-secret-for-the-test";
    const char* const kTurnUrls = "turn:127.0.0.1:3479?transport=udp,turn:127.0.0.1:3479?transport=tcp";

    QByteArray blake(const QByteArray& data, int bytes = 32) {
        QByteArray out(bytes, '\0');
        crypto_generichash(reinterpret_cast<unsigned char*>(out.data()), static_cast<size_t>(bytes), reinterpret_cast<const unsigned char*>(data.constData()),
                           static_cast<unsigned long long>(data.size()), nullptr, 0);
        return out;
    }

    QString fpOf(const QByteArray& key) { return QString::fromLatin1(blake(key).toHex()); }

    /** @brief The tag a client names a server's people by (client LocalVault::serverTag()). */
    QString serverTag(const QByteArray& key) {
        const QByteArray input = QByteArray("synapsys-vault-server-v1", 25) + key;
        return QString::fromLatin1(blake(input, 16).toHex());
    }

    /** @brief Opens a sealed call key with an account's identity key pair, as its client does. */
    QByteArray openKey(const Account& a, const QString& sealedB64) {
        const QByteArray sealed = QByteArray::fromBase64(sealedB64.toLatin1());
        unsigned char pk[crypto_box_PUBLICKEYBYTES], sk[crypto_box_SECRETKEYBYTES];
        if (sealed.size() <= static_cast<int>(crypto_box_SEALBYTES)
            || crypto_sign_ed25519_pk_to_curve25519(pk, reinterpret_cast<const unsigned char*>(a.signPub.constData())) != 0
            || crypto_sign_ed25519_sk_to_curve25519(sk, reinterpret_cast<const unsigned char*>(a.signPriv.constData())) != 0)
            return {};
        QByteArray key(sealed.size() - static_cast<int>(crypto_box_SEALBYTES), '\0');
        if (crypto_box_seal_open(reinterpret_cast<unsigned char*>(key.data()), reinterpret_cast<const unsigned char*>(sealed.constData()),
                                 static_cast<unsigned long long>(sealed.size()), pk, sk) != 0)
            return {};
        return key;
    }

    /** @brief A signal connection's head as the SDK sends it through a device's tunnel. */
    QByteArray sdkHead(const QByteArray& path) {
        return "GET " + path + " HTTP/1.1\r\n"
               "Host: 127.0.0.1:41000\r\n"
               "Authorization: Bearer eyJhbGciOiJIUzI1NiJ9.e30.placeholder\r\n"
               "Connection: Upgrade\r\n"
               "Upgrade: websocket\r\n"
               "Sec-WebSocket-Version: 13\r\n"
               "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
               "\r\n";
    }

    QStringList sorted(QStringList list) {
        list.sort();
        return list;
    }
}

/**
 * @class TestProtocolPlexusHub4
 * @brief A hosts with LiveKit, B relays, C neither.
 */
class TestProtocolPlexusHub4 : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolPlexusHub4() : ProtocolCase(Setup::Owner) {
        envOverrides_.insert(QStringLiteral("PLEXUS_TEST_HOOKS"), QStringLiteral("1"));
        // Many calls for one member in a row (17g-7: the relay credential budget is three at once otherwise).
        envOverrides_.insert(QStringLiteral("PLEXUS_TEST_RELAY_BURST"), QStringLiteral("100"));
        envOverrides_.insert(QStringLiteral("QUERY_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("CHAT_RATE_LIMIT"), QStringLiteral("400"));
        envOverrides_.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
        envOverrides_.insert(QStringLiteral("MAX_HUB_CALL_MEMBERS"), QStringLiteral("4"));
        envOverrides_.insert(QStringLiteral("MAX_CONNECTIONS_PER_ADDRESS"), QStringLiteral("60"));
        envOverrides_.insert(QStringLiteral("MAX_SESSIONS_PER_ACCOUNT"), QStringLiteral("12"));
        envOverrides_.insert(QStringLiteral("MAX_PRELOGIN_PER_ADDRESS"), QStringLiteral("40"));
        envOverrides_.insert(QStringLiteral("ACCEPT_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("LOGIN_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("PASSWORD_OP_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("TURN_SECRET"), QString());
        envOverrides_.insert(QStringLiteral("TURN_URLS"), QString());
    }

private:
    struct M {
        Account* a = nullptr;
        ProtocolClient* c = nullptr;
        char at = 'A';
    };

    /** @brief A session as a test holds it: its id, and what LiveKit knows it by. */
    struct Session {
        QString callId;
        QString identity;
        QJsonObject ticket;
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

    QString hub_, lobby_, talk_, stage_;
    Session a1Talk_, b1Talk_;
    QByteArray talkKey_;
    int talkIndex_ = -1;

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
    static QString b64(const QByteArray& b) { return QString::fromLatin1(b.toBase64()); }

    /** @brief Every connection pushes reach; drained before each request so no socket stalls (5 suites run at once). */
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
            QThread::msleep(300);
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
            if (!c.await(magic, &f, static_cast<int>(std::min<qint64>(300, std::max<qint64>(100, timeoutMs - clock.elapsed()))))) continue;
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

    // --- Members ------------------------------------------------------------------------------------------------

    QString fpAt(char at) const { return at == 'A' ? hexA_ : at == 'B' ? hexB_ : hexC_; }
    QString hostFp(const M& m) const { return m.at == 'A' ? QString() : hexA_; }

    /** @return "fp:userId" of a member, as the participants name them. */
    QString who(const M& m) const { return fpAt(m.at) + QLatin1Char(':') + m.a->userId; }

    static QStringList whoIn(const QJsonArray& members) {
        QStringList out;
        for (const QJsonValue& v : members) out << v.toObject().value("fp").toString() + QLatin1Char(':') + v.toObject().value("userId").toString();
        out.sort();
        return out;
    }

    static QJsonObject memberIn(const QJsonArray& members, const QString& whoKey) {
        for (const QJsonValue& v : members)
            if (v.toObject().value("fp").toString() + QLatin1Char(':') + v.toObject().value("userId").toString() == whoKey) return v.toObject();
        return {};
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

    // --- Calls --------------------------------------------------------------------------------------------------

    QString roomOf(const QString& channel) const { return QStringLiteral("h%1_%2").arg(hub_, channel); }

    /** @return The identity LiveKit knows a member here by, on the device the test connected. */
    static QString localIdentity(const M& m) { return QStringLiteral("u%1.%2").arg(m.a->userId, m.c->deviceId); }

    Frame ticket(const M& m, const QString& channel, std::optional<bool> voice = std::nullopt) {
        QJsonObject body{ {"hostFp", hostFp(m)}, {"hub", hub_}, {"channel", channel} };
        if (voice) body.insert("voice", *voice);
        return ask(*m.c, MAGIC_HUB_CALL_TICKET, MAGIC_HUB_CALL_TICKET_RESPONSE, body);
    }

    Frame joined(const M& m, const QString& channel, const QString& callId) {
        return ask(*m.c, MAGIC_HUB_CALL_JOINED, MAGIC_HUB_CALL_JOINED_RESPONSE, { {"hostFp", hostFp(m)}, {"hub", hub_}, {"channel", channel}, {"callId", callId} });
    }

    Frame setState(const M& m, const QString& channel, QJsonObject fields) {
        fields.insert("hostFp", hostFp(m));
        fields.insert("hub", hub_);
        fields.insert("channel", channel);
        return ask(*m.c, MAGIC_HUB_CALL_SET, MAGIC_HUB_CALL_SET_RESPONSE, fields);
    }

    Frame moderate(const M& m, const QString& channel, const M& target, const QString& action) {
        return ask(*m.c, MAGIC_HUB_CALL_MODERATE, MAGIC_HUB_CALL_MODERATE_RESPONSE,
                   { {"hostFp", hostFp(m)}, {"hub", hub_}, {"channel", channel},
                     {"target", QJsonObject{ {"fp", fpAt(target.at)}, {"userId", target.a->userId} }}, {"action", action} });
    }

    Frame leave(const M& m, const QString& channel) {
        return ask(*m.c, MAGIC_HUB_CALL_LEAVE, MAGIC_HUB_CALL_LEAVE_RESPONSE, { {"hostFp", hostFp(m)}, {"hub", hub_}, {"channel", channel} });
    }

    QJsonArray callsListed(const M& m) {
        return ask(*m.c, MAGIC_HUB_CALL_LIST, MAGIC_HUB_CALL_LIST_RESPONSE, { {"hostFp", hostFp(m)}, {"hub", hub_} }).payload.value("calls").toArray();
    }

    static QStringList sourcesOf(const QJsonObject& claims) {
        QStringList out;
        for (const QJsonValue& v : claims.value("video").toObject().value("canPublishSources").toArray()) out << v.toString();
        out.sort();
        return out;
    }

    /** @return The sources of the latest UpdateParticipant LiveKit got for @p identity; nothing when none came within the wait. */
    std::optional<QStringList> grantedTo(const QString& identity, const QStringList& wanted, int timeoutMs = 8000) {
        std::optional<QStringList> last;
        waitUntil([&] {
            const auto calls = liveKit_.callsOf(QStringLiteral("UpdateParticipant"), identity);
            if (calls.isEmpty()) return false;
            QStringList got;
            for (const QJsonValue& v : calls.last().body.value("permission").toObject().value("canPublishSources").toArray()) got << v.toString();
            got.sort();
            last = got;
            return got == sorted(wanted);
        }, timeoutMs);
        return last;
    }

    /**
     * @brief A member of B or C into a call: the ticket, one signal connection through the tunnel (LiveKit sees a token minted
     *        for them), LiveKit told they are in, and the join. @p tokenOut gets the token's claims.
     */
    bool remoteIn(const M& m, const QString& channel, Session* s, QJsonObject* tokenOut = nullptr, QString* why = nullptr,
                  std::optional<bool> voice = std::nullopt) {
        const Frame t = ticket(m, channel, voice);
        if (t.status != 0) {
            if (why) *why = QStringLiteral("ticket: ") + describe(t.payload);
            return false;
        }
        s->ticket = t.payload;
        s->callId = t.payload.value("callId").toString();
        s->identity = t.payload.value("identity").toString();

        liveKit_.forgetUpgrades();
        m.c->send(MAGIC_PLEXUS_CALL_TUNNEL, { {"callId", s->callId}, {"conn", 1}, {"op", "open"}, {"data", b64(sdkHead("/route/rtc?protocol=16"))} });
        Frame down;
        if (!awaitWhere(*m.c, MAGIC_PLEXUS_CALL_TUNNEL, [&](const QJsonObject& o) {
                return o.value("callId").toString() == s->callId && o.value("op").toString() == QLatin1String("data");
            }, &down)
            || !QByteArray::fromBase64(down.payload.value("data").toString().toLatin1()).startsWith("HTTP/1.1 101")) {
            if (why) *why = QStringLiteral("no switch through the tunnel");
            return false;
        }
        const auto seen = liveKit_.upgrades();
        if (seen.isEmpty()) {
            if (why) *why = QStringLiteral("nothing reached LiveKit");
            return false;
        }
        const QJsonObject claims = FakeLiveKit::verified(seen.last().headers.value("authorization").mid(7));
        if (tokenOut) *tokenOut = claims;
        liveKit_.admit(roomOf(channel), claims.value("sub").toString());

        const Frame j = joined(m, channel, s->callId);
        if (j.status != 0) {
            if (why) *why = QStringLiteral("join: ") + describe(j.payload);
            return false;
        }
        s->ticket.insert("joinedAnswer", j.payload);
        return true;
    }

    /** @brief A member of A into a call: the ticket, LiveKit told, the join. */
    bool localIn(const M& m, const QString& channel, Session* s, QString* why = nullptr, std::optional<bool> voice = std::nullopt) {
        const Frame t = ticket(m, channel, voice);
        if (t.status != 0) {
            if (why) *why = QStringLiteral("ticket: ") + describe(t.payload);
            return false;
        }
        s->ticket = t.payload;
        s->callId = t.payload.value("callId").toString();
        s->identity = t.payload.value("identity").toString();
        liveKit_.admit(roomOf(channel), s->identity);
        const Frame j = joined(m, channel, s->callId);
        if (j.status != 0) {
            if (why) *why = QStringLiteral("join: ") + describe(j.payload);
            return false;
        }
        s->ticket.insert("joinedAnswer", j.payload);
        return true;
    }

    /** @brief Waits for an update of @p channel on @p c in which the members are exactly @p whoKeys (sorted). */
    bool updateWith(ProtocolClient& c, const QString& channel, const QStringList& whoKeys, QJsonArray* members = nullptr, int timeoutMs = 15000) {
        Frame f;
        if (!awaitWhere(c, MAGIC_HUB_CALL_UPDATE, [&](const QJsonObject& o) {
                return o.value("hub").toString() == hub_ && o.value("channel").toString() == channel && whoIn(o.value("members").toArray()) == sorted(whoKeys);
            }, &f, timeoutMs))
            return false;
        if (members) *members = f.payload.value("members").toArray();
        return true;
    }

    /** @brief Whether a sealed key in @p o carries the host's (A's) signature for session @p callId of @p channel (header keySig). */
    bool keySigned(const QJsonObject& o, const QString& channel, const QString& callId) const {
        const QByteArray sealed = QByteArray::fromBase64(o.value("sealedKey").toString().toLatin1());
        const QByteArray sig = QByteArray::fromBase64(o.value("keySig").toString().toLatin1());
        const QByteArray message = synapsys::network::hubCallKeyMessage(keyA_, hub_.toLatin1(), channel.toLatin1(), callId.toLatin1(),
                                                                        static_cast<quint32>(o.value("keyIndex").toInt()), blake(sealed));
        return sig.size() == crypto_sign_BYTES
            && crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(sig.constData()), reinterpret_cast<const unsigned char*>(message.constData()),
                                           static_cast<unsigned long long>(message.size()), reinterpret_cast<const unsigned char*>(keyA_.constData())) == 0;
    }

    /** @brief Waits for @p m's device to get a new key for @p channel with an index other than @p notIndex; it must open. */
    bool newKey(const M& m, const QString& channel, int notIndex, QByteArray* key, int* index) {
        Frame f;
        if (!awaitWhere(*m.c, MAGIC_HUB_CALL_KEY, [&](const QJsonObject& o) {
                return o.value("hub").toString() == hub_ && o.value("channel").toString() == channel && o.value("keyIndex").toInt() != notIndex;
            }, &f))
            return false;
        *key = openKey(*m.a, f.payload.value("sealedKey").toString());
        *index = f.payload.value("keyIndex").toInt();
        // Signed by the host for this device's session, which the push names (passed on unread by a home server).
        return key->size() == 32 && keySigned(f.payload, channel, f.payload.value("callId").toString());
    }

    /** @brief Waits for @p m's device to be told session @p callId of @p channel ended with @p reason. */
    bool endedFor(const M& m, const QString& channel, const QString& callId, const QString& reason, int timeoutMs = 15000) {
        Frame f;
        return awaitWhere(*m.c, MAGIC_HUB_CALL_ENDED, [&](const QJsonObject& o) {
            return o.value("hub").toString() == hub_ && o.value("channel").toString() == channel && o.value("reason").toString() == reason
                && o.value("hostFp").toString() == hostFp(m) && o.value("callId").toString() == callId;
        }, &f, timeoutMs);
    }

private slots:
    void initTestCase() {
        ProtocolCase::initTestCase();
        if (!usable_) return;

        QHash<QString, QString> env{
            {"PLEXUS_TEST_HOOKS", "1"},
            {"PLEXUS_TEST_RELAY_BURST", "100"},
            {"SEND_STALL_SECS", "3"},
            {"MAX_CONNECTIONS_PER_ADDRESS", "60"},
            {"MAX_SESSIONS_PER_ACCOUNT", "12"},
            {"MAX_PRELOGIN_PER_ADDRESS", "40"},
            {"ACCEPT_RATE_LIMIT", "100000"},
            {"LOGIN_RATE_LIMIT", "100000"},
            {"PASSWORD_OP_RATE_LIMIT", "100000"},
            {"QUERY_RATE_LIMIT", "100000"},
            {"CHAT_RATE_LIMIT", "400"},
            {"LIVEKIT_URL", ""},
            {"LIVEKIT_API_KEY", ""},
            {"LIVEKIT_API_SECRET", ""},
        };
        QHash<QString, QString> relay = env;
        relay.insert(QStringLiteral("TURN_SECRET"), QLatin1String(kTurnSecret));
        relay.insert(QStringLiteral("TURN_URLS"), QLatin1String(kTurnUrls));
        relay.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
        env.insert(QStringLiteral("TURN_SECRET"), QString());
        env.insert(QStringLiteral("TURN_URLS"), QString());
        env.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
        if (!b_.start(relay, &extrasWhy_) || !c_.start(env, &extrasWhy_)) {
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
        if (!ownerAsMember(&why) || !member(*sideA_, QStringLiteral("vone"), a1_, a1C_, &why) || !member(*sideA_, QStringLiteral("vtwo"), a2_, a2C_, &why)
            || !member(*sideB_, QStringLiteral("wone"), b1_, b1C_, &why) || !member(*sideB_, QStringLiteral("wtwo"), b2_, b2C_, &why)
            || !member(*sideC_, QStringLiteral("xone"), c1_, c1C_, &why)) {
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

    void aHubGetsVoiceAndStreamingChannels() {
        REQUIRE_ALL();

        Frame f = ask(ownerC_, MAGIC_HUB_NEW, MAGIC_HUB_NEW_RESPONSE, { {"name", QStringLiteral("Voice Hall")}, {"description", QStringLiteral("calls")} });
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

        // A voice and a streaming channel; the streaming one's streams set by the host's operator (not by a member's act).
        f = ask(*adminA_, MAGIC_HUB_CHANNEL, MAGIC_HUB_CHANNEL_RESPONSE, { {"hub", hub_}, {"op", "add"}, {"name", "talk"}, {"type", "voice"} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        talk_ = f.payload.value("channel").toString();
        f = ask(*adminA_, MAGIC_HUB_CHANNEL, MAGIC_HUB_CHANNEL_RESPONSE, { {"hub", hub_}, {"op", "add"}, {"name", "stage"}, {"type", "streaming"} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        stage_ = f.payload.value("channel").toString();
        QCOMPARE(ask(*adminA_, MAGIC_HUB_CHANNEL, MAGIC_HUB_CHANNEL_RESPONSE, { {"hub", hub_}, {"op", "settings"}, {"channel", talk_}, {"maxStreams", 2} })
                     .payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(ask(*adminA_, MAGIC_HUB_CHANNEL, MAGIC_HUB_CHANNEL_RESPONSE, { {"hub", hub_}, {"op", "settings"}, {"channel", stage_}, {"maxStreams", 17} })
                     .payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        f = ask(*adminA_, MAGIC_HUB_CHANNEL, MAGIC_HUB_CHANNEL_RESPONSE, { {"hub", hub_}, {"op", "settings"}, {"channel", stage_}, {"maxStreams", 1} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));

        for (const M& m : { owner, a1, a2, b1, b2, c1 }) QVERIFY2(joinAndWait(m), qPrintable(m.a->user));
        lobby_ = channelObject(listed(a1C_, hub_), QStringLiteral("lobby")).value("id").toString();

        // Every server lists them with their types; only the streaming one carries its streams.
        for (ProtocolClient* c : { &a1C_, &b1C_, &c1C_ }) {
            QVERIFY(waitUntil([&] { return channelObject(listed(*c, hub_), QStringLiteral("stage")).value("maxStreams").toInt() == 1; }));
            const QJsonObject entry = listed(*c, hub_);
            QCOMPARE(channelObject(entry, QStringLiteral("talk")).value("type").toString(), QStringLiteral("voice"));
            QVERIFY(!channelObject(entry, QStringLiteral("talk")).contains("maxStreams"));
            QCOMPARE(channelObject(entry, QStringLiteral("stage")).value("type").toString(), QStringLiteral("streaming"));
        }

        // B knows A hosts calls (its media); C has no relay, so no calls agreed with it.
        QVERIFY(waitUntil([&] { return linkNamed(plexusPage(*adminB_), QStringLiteral("syntagma")).value("media").toObject().value("host").toBool(); }));
    }

    void ticketsAtTheHostAndThroughAHomeServer() {
        REQUIRE_ALL();

        // A member of the host: a token for their device in the channel's room, the microphone only.
        Frame t = ticket(a1, talk_);
        QVERIFY2(t.status == 0, qPrintable(describe(t.payload)));
        QCOMPARE(t.payload.value("url").toString(), liveKit_.url());
        QCOMPARE(t.payload.value("hostFp").toString(), QString());
        QCOMPARE(t.payload.value("channel").toString(), talk_);
        a1Talk_.callId = t.payload.value("callId").toString();
        a1Talk_.identity = t.payload.value("identity").toString();
        QVERIFY(QRegularExpression(QStringLiteral("^[0-9a-f]{32}$")).match(a1Talk_.callId).hasMatch());
        const QJsonObject claims = FakeLiveKit::verified(t.payload.value("token").toString());
        QCOMPARE(claims.value("sub").toString(), localIdentity(a1));
        QCOMPARE(a1Talk_.identity, localIdentity(a1));
        QCOMPARE(claims.value("video").toObject().value("room").toString(), roomOf(talk_));
        QCOMPARE(sourcesOf(claims), QStringList{ "microphone" });
        QCOMPARE(claims.value("video").toObject().value("canPublishData").toBool(true), false);

        // The key only once LiveKit has them; never for another's session.
        Frame j = joined(a1, talk_, a1Talk_.callId);
        QCOMPARE(j.payload.value("error").toString(), QStringLiteral("NOT_IN_CALL"));
        QCOMPARE(joined(a1, talk_, QString(32, QLatin1Char('e'))).payload.value("error").toString(), QStringLiteral("NO_TICKET"));
        liveKit_.admit(roomOf(talk_), a1Talk_.identity);
        j = joined(a1, talk_, a1Talk_.callId);
        QVERIFY2(j.status == 0, qPrintable(describe(j.payload)));
        talkKey_ = openKey(a1_, j.payload.value("sealedKey").toString());
        talkIndex_ = j.payload.value("keyIndex").toInt();
        QCOMPARE(talkKey_.size(), 32);
        QVERIFY(openKey(a2_, j.payload.value("sealedKey").toString()).isEmpty());
        QCOMPARE(whoIn(j.payload.value("members").toArray()), QStringList{ who(a1) });
        QVERIFY(keySigned(j.payload, talk_, a1Talk_.callId));
        QVERIFY(!keySigned(j.payload, talk_, QString(32, QLatin1Char('e'))));

        // A member of B: the tunnel and B's relay, its credentials for this session; no token leaves the host.
        QJsonObject minted;
        QString why;
        QVERIFY2(remoteIn(b1, talk_, &b1Talk_, &minted, &why), qPrintable(why));
        const QJsonObject bt = b1Talk_.ticket;
        QCOMPARE(bt.value("tunnel").toBool(), true);
        QCOMPARE(bt.value("hostFp").toString(), hexA_);
        QVERIFY(!bt.contains("token") && !bt.contains("url"));
        const QJsonObject relay = bt.value("relay").toObject();
        QCOMPARE(relay.value("urls").toArray(), QJsonArray::fromStringList(QString::fromLatin1(kTurnUrls).split(QLatin1Char(','))));
        const QString username = relay.value("username").toString();
        QVERIFY(username.endsWith(QLatin1Char(':') + b1Talk_.callId));
        QCOMPARE(relay.value("credential").toString(),
                 QString::fromLatin1(QMessageAuthenticationCode::hash(username.toUtf8(), kTurnSecret, QCryptographicHash::Sha1).toBase64()));
        const QRegularExpression remoteShape(QStringLiteral("^r%1-%2\\.[0-9a-f]{32}$").arg(serverTag(keyB_), b1_.userId));
        QVERIFY2(remoteShape.match(b1Talk_.identity).hasMatch(), qPrintable(b1Talk_.identity));

        // At LiveKit: a token minted for that identity, in the room, the microphone only; the placeholder never arrived.
        QCOMPARE(minted.value("sub").toString(), b1Talk_.identity);
        QCOMPARE(minted.value("video").toObject().value("room").toString(), roomOf(talk_));
        QCOMPARE(sourcesOf(minted), QStringList{ "microphone" });
        QVERIFY(!liveKit_.upgrades().last().raw.contains("placeholder"));

        // The same key reaches b1 through B, sealed to b1's card: B carries it and cannot read it.
        const QJsonObject bj = b1Talk_.ticket.value("joinedAnswer").toObject();
        QCOMPARE(openKey(b1_, bj.value("sealedKey").toString()), talkKey_);
        QCOMPARE(bj.value("keyIndex").toInt(), talkIndex_);
        QVERIFY(keySigned(bj, talk_, b1Talk_.callId));   // The host's signature for b1's session, through B.
        QCOMPARE(whoIn(bj.value("members").toArray()), sorted({ who(a1), who(b1) }));

        // C has no relay: no way in. A text channel holds no call; a hub that is none is nobody's.
        QCOMPARE(ticket(c1, talk_).payload.value("error").toString(), QStringLiteral("NOT_SUPPORTED"));
        QCOMPARE(ticket(a2, lobby_).payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
        QCOMPARE(ticket(b2, lobby_).payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
        QCOMPARE(ask(a2C_, MAGIC_HUB_CALL_TICKET, MAGIC_HUB_CALL_TICKET_RESPONSE,
                     { {"hostFp", ""}, {"hub", QString(32, QLatin1Char('a'))}, {"channel", talk_} }).payload.value("error").toString(),
                 QStringLiteral("NOT_FOUND"));
        QCOMPARE(ask(a2C_, MAGIC_HUB_CALL_TICKET, MAGIC_HUB_CALL_TICKET_RESPONSE, { {"hostFp", ""}, {"hub", hub_}, {"channel", "nope"} })
                     .payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
    }

    void everyServerSeesWhoIsInACall() {
        REQUIRE_ALL();

        // Members of all three servers see a1 and b1 in the voice channel, live and when they ask.
        const QStringList both = sorted({ who(a1), who(b1) });
        for (ProtocolClient* c : { &a2C_, &b2C_, &c1C_ }) QVERIFY(updateWith(*c, talk_, both));
        for (const M& m : { a2, b2, c1 }) {
            const QJsonArray calls = callsListed(m);
            QCOMPARE(calls.size(), 1);
            QCOMPARE(calls.first().toObject().value("channel").toString(), talk_);
            QCOMPARE(whoIn(calls.first().toObject().value("members").toArray()), both);
        }
    }

    void ownStateScreensAndStreams() {
        REQUIRE_ALL();

        // One's own flags, seen by everyone.
        QCOMPARE(setState(a1, talk_, { {"muted", true}, {"deafened", true} }).status, quint8(0));
        Frame update;
        QVERIFY(awaitWhere(c1C_, MAGIC_HUB_CALL_UPDATE, [&](const QJsonObject& o) {
            const QJsonObject mine = memberIn(o.value("members").toArray(), who(a1));
            return o.value("channel").toString() == talk_ && mine.value("muted").toBool() && mine.value("deafened").toBool();
        }, &update));
        QCOMPARE(update.payload.value("hostFp").toString(), hexA_);
        QCOMPARE(setState(a1, talk_, { {"muted", false}, {"deafened", false} }).status, quint8(0));

        // A voice channel: one screen at a time, no camera, nobody out of the talk.
        QCOMPARE(setState(a1, talk_, { {"screen", true}, {"title", "Slides"} }).status, quint8(0));
        QVERIFY(grantedTo(a1Talk_.identity, { "MICROPHONE", "SCREEN_SHARE", "SCREEN_SHARE_AUDIO" }));
        QCOMPARE(setState(b1, talk_, { {"screen", true} }).payload.value("error").toString(), QStringLiteral("ROOM_SHARE_TAKEN"));
        QCOMPARE(setState(a1, talk_, { {"camera", true} }).payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(setState(b1, talk_, { {"voice", false} }).payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(setState(b1, talk_, { {"watching", true} }).status, quint8(0));
        QJsonArray shown;
        QVERIFY(waitUntil([&] {
            const QJsonArray calls = callsListed(b2);
            shown = calls.isEmpty() ? QJsonArray() : calls.first().toObject().value("members").toArray();
            return memberIn(shown, who(b1)).value("watching").toBool();
        }));
        QCOMPARE(memberIn(shown, who(a1)).value("title").toString(), QStringLiteral("Slides"));
        QVERIFY(memberIn(shown, who(a1)).value("liveSince").toDouble() > 0);

        // The screen passes on; LiveKit is told by b1's identity there, and the next connection's token carries it.
        QCOMPARE(setState(a1, talk_, { {"screen", false} }).status, quint8(0));
        QVERIFY(grantedTo(a1Talk_.identity, { "MICROPHONE" }));
        QCOMPARE(setState(b1, talk_, { {"screen", true} }).status, quint8(0));
        QVERIFY(grantedTo(b1Talk_.identity, { "MICROPHONE", "SCREEN_SHARE", "SCREEN_SHARE_AUDIO" }));
        liveKit_.forgetUpgrades();
        b1C_.send(MAGIC_PLEXUS_CALL_TUNNEL, { {"callId", b1Talk_.callId}, {"conn", 2}, {"op", "open"}, {"data", b64(sdkHead("/route/rtc?protocol=16&reconnect=1"))} });
        QVERIFY(waitUntil([&] { return !liveKit_.upgrades().isEmpty(); }, 8000));
        QCOMPARE(sourcesOf(FakeLiveKit::verified(liveKit_.upgrades().last().headers.value("authorization").mid(7))),
                 sorted({ "microphone", "screen_share", "screen_share_audio" }));
        QCOMPARE(setState(b1, talk_, { {"screen", false}, {"watching", false} }).status, quint8(0));
        QVERIFY(grantedTo(b1Talk_.identity, { "MICROPHONE" }));

        // A streaming channel with one stream at a time: a watcher has no microphone, a camera is granted, a second stream is not.
        Session a2Stage, ownerStage;
        QString why;
        QVERIFY2(localIn(a2, stage_, &a2Stage, &why, false), qPrintable(why));
        QCOMPARE(sourcesOf(FakeLiveKit::verified(a2Stage.ticket.value("token").toString())), QStringList());
        QVERIFY2(localIn(owner, stage_, &ownerStage, &why), qPrintable(why));
        QCOMPARE(sourcesOf(FakeLiveKit::verified(ownerStage.ticket.value("token").toString())), QStringList{ "microphone" });
        QCOMPARE(setState(a2, stage_, { {"camera", true}, {"title", "Cam"} }).status, quint8(0));
        QVERIFY(grantedTo(a2Stage.identity, { "CAMERA" }));
        QCOMPARE(setState(owner, stage_, { {"screen", true} }).payload.value("error").toString(), QStringLiteral("STREAMS_FULL"));
        QCOMPARE(setState(a2, stage_, { {"voice", true} }).status, quint8(0));
        QVERIFY(grantedTo(a2Stage.identity, { "CAMERA", "MICROPHONE" }));

        // Out of the stage again; the voice channel goes on with a1 and b1.
        QCOMPARE(leave(a2, stage_).status, quint8(0));
        QCOMPARE(leave(owner, stage_).status, quint8(0));
        QCOMPARE(leave(owner, stage_).payload.value("error").toString(), QStringLiteral("NOT_IN_CALL"));
        QVERIFY(waitUntil([&] { return callsListed(a1).size() == 1; }));
    }

    void moderatorsActOnLowerRanksOnly() {
        REQUIRE_ALL();

        // b2 a moderator (the host's operator gives it), so moderation comes from B too.
        QCOMPARE(ask(*adminA_, MAGIC_HUB_ADMIN_ROLE, MAGIC_HUB_ADMIN_ROLE_RESPONSE,
                     { {"hub", hub_}, {"fp", hexB_}, {"userId", b2_.userId}, {"op", "role"}, {"role", "moderator"} }).status, quint8(0));

        // The owner mutes b1: the microphone is taken at LiveKit and a stream is refused; unmute gives it back.
        Frame f = moderate(owner, talk_, b1, QStringLiteral("mute"));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QVERIFY(grantedTo(b1Talk_.identity, {}));
        QJsonArray members;
        QVERIFY(waitUntil([&] {
            const QJsonArray calls = callsListed(c1);
            members = calls.isEmpty() ? QJsonArray() : calls.first().toObject().value("members").toArray();
            return memberIn(members, who(b1)).value("serverMuted").toBool();
        }));
        QCOMPARE(setState(b1, talk_, { {"screen", true} }).payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(moderate(owner, talk_, b1, QStringLiteral("unmute")).status, quint8(0));
        QVERIFY(grantedTo(b1Talk_.identity, { "MICROPHONE" }));

        // A member moderates nobody; a moderator nobody of their rank or above; someone not in the call is not there.
        QCOMPARE(moderate(a1, talk_, b1, QStringLiteral("mute")).payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(moderate(b1, talk_, a1, QStringLiteral("mute")).payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(moderate(b2, talk_, owner, QStringLiteral("mute")).payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(moderate(b2, talk_, a2, QStringLiteral("mute")).payload.value("error").toString(), QStringLiteral("NOT_IN_CALL"));
        f = moderate(b2, talk_, a1, QStringLiteral("dance"));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // A moderator from B stops a1's screen, then disconnects b1: b1 is told through B, a1 gets a new key b1 never held.
        QCOMPARE(setState(a1, talk_, { {"screen", true} }).status, quint8(0));
        f = moderate(b2, talk_, a1, QStringLiteral("stopstream"));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QVERIFY(grantedTo(a1Talk_.identity, { "MICROPHONE" }));
        f = moderate(b2, talk_, b1, QStringLiteral("disconnect"));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QVERIFY(endedFor(b1, talk_, b1Talk_.callId, QStringLiteral("disconnected")));
        QByteArray key;
        int index = -1;
        QVERIFY(newKey(a1, talk_, talkIndex_, &key, &index));
        QVERIFY(key != talkKey_);
        talkKey_ = key;
        talkIndex_ = index;
        QVERIFY(waitUntil([&] { return !liveKit_.isIn(roomOf(talk_), b1Talk_.identity); }));
        QVERIFY(updateWith(a2C_, talk_, { who(a1) }));

        // b1's old session is gone at both ends: its tunnel takes nothing more.
        b1C_.send(MAGIC_PLEXUS_CALL_TUNNEL, { {"callId", b1Talk_.callId}, {"conn", 3}, {"op", "open"}, {"data", b64(sdkHead("/route/rtc"))} });
        QVERIFY(awaitWhere(b1C_, MAGIC_PLEXUS_CALL_TUNNEL, [&](const QJsonObject& o) {
            return o.value("callId").toString() == b1Talk_.callId && o.value("conn").toInt() == 3 && o.value("op").toString() == QLatin1String("close");
        }, nullptr, 8000));

        // The moderation is in the host's audit log.
        const Frame audit = ask(*adminA_, MAGIC_AUDIT_LOG_REQUEST, MAGIC_AUDIT_LOG_RESPONSE, { {"action", "plexus.hub_call_moderate"}, {"limit", 50} });
        QVERIFY2(audit.status == 0, qPrintable(describe(audit.payload)));
        QVERIFY(audit.payload.value("entries").toArray().size() >= 4);   // mute, unmute, stopstream, disconnect; refusals are not.
    }

    void leavingGivesTheRestANewKey() {
        REQUIRE_ALL();

        QString why;
        QVERIFY2(remoteIn(b1, talk_, &b1Talk_, nullptr, &why), qPrintable(why));
        QCOMPARE(openKey(b1_, b1Talk_.ticket.value("joinedAnswer").toObject().value("sealedKey").toString()), talkKey_);
        QVERIFY(updateWith(b2C_, talk_, sorted({ who(a1), who(b1) })));

        // b1 leaves: the host takes them out at LiveKit, the rest get a new key, b1 is not told (they asked).
        liveKit_.forget();
        QCOMPARE(leave(b1, talk_).status, quint8(0));
        QByteArray key;
        int index = -1;
        QVERIFY(newKey(a1, talk_, talkIndex_, &key, &index));
        QCOMPARE(index, (talkIndex_ + 1) % 16);
        QVERIFY(key != talkKey_);
        talkKey_ = key;
        talkIndex_ = index;
        QVERIFY(waitUntil([&] { return !liveKit_.callsOf(QStringLiteral("RemoveParticipant"), b1Talk_.identity).isEmpty(); }));
        QVERIFY(updateWith(c1C_, talk_, { who(a1) }));
        Frame stray;
        QVERIFY(!awaitWhere(b1C_, MAGIC_HUB_CALL_ENDED, [](const QJsonObject&) { return true; }, &stray, 1500));
    }

    void aMuteOutlastsTheSessionAndHoldsBeforeConnecting() {
        REQUIRE_ALL();

        // The owner mutes a1; a1 leaves and comes back: the new token has no microphone, and the participant is still muted.
        QCOMPARE(moderate(owner, talk_, a1, QStringLiteral("mute")).status, quint8(0));
        QVERIFY(grantedTo(a1Talk_.identity, {}));
        QCOMPARE(leave(a1, talk_).status, quint8(0));
        QString why;
        QVERIFY2(localIn(a1, talk_, &a1Talk_, &why), qPrintable(why));
        QCOMPARE(sourcesOf(FakeLiveKit::verified(a1Talk_.ticket.value("token").toString())), QStringList());
        QVERIFY(memberIn(a1Talk_.ticket.value("joinedAnswer").toObject().value("members").toArray(), who(a1)).value("serverMuted").toBool());
        talkKey_ = openKey(a1_, a1Talk_.ticket.value("joinedAnswer").toObject().value("sealedKey").toString());
        talkIndex_ = a1Talk_.ticket.value("joinedAnswer").toObject().value("keyIndex").toInt();

        // The same through B: b1 muted, out and in again; the token the host mints at the tunnel has no microphone.
        Session b1Again;
        QVERIFY2(remoteIn(b1, talk_, &b1Again, nullptr, &why), qPrintable(why));
        QCOMPARE(moderate(owner, talk_, b1, QStringLiteral("mute")).status, quint8(0));
        QVERIFY(grantedTo(b1Again.identity, {}));
        QCOMPARE(leave(b1, talk_).status, quint8(0));
        QJsonObject minted;
        QVERIFY2(remoteIn(b1, talk_, &b1Again, &minted, &why), qPrintable(why));
        QCOMPARE(sourcesOf(minted), QStringList());
        QVERIFY(memberIn(b1Again.ticket.value("joinedAnswer").toObject().value("members").toArray(), who(b1)).value("serverMuted").toBool());

        // Muted before connecting with a token that still has the microphone: LiveKit is told at the join, while a2 is there.
        Frame t = ticket(a2, talk_);
        QVERIFY2(t.status == 0, qPrintable(describe(t.payload)));
        const QString a2Identity = t.payload.value("identity").toString();
        const QString a2Call = t.payload.value("callId").toString();
        QCOMPARE(sourcesOf(FakeLiveKit::verified(t.payload.value("token").toString())), QStringList{ "microphone" });
        QCOMPARE(moderate(owner, talk_, a2, QStringLiteral("mute")).status, quint8(0));
        QVERIFY(waitUntil([&] { return !liveKit_.callsOf(QStringLiteral("UpdateParticipant"), a2Identity).isEmpty(); }, 8000));   // Not there yet.
        liveKit_.forget();
        liveKit_.admit(roomOf(talk_), a2Identity);
        QVERIFY(liveKit_.callsOf(QStringLiteral("UpdateParticipant"), a2Identity).isEmpty());
        Frame j = joined(a2, talk_, a2Call);
        QVERIFY2(j.status == 0, qPrintable(describe(j.payload)));
        const auto atJoin = liveKit_.callsOf(QStringLiteral("UpdateParticipant"), a2Identity);
        QVERIFY(!atJoin.isEmpty());
        QVERIFY(atJoin.first().body.value("permission").toObject().value("canPublishSources").toArray().isEmpty());

        // a2 leaves: b1 gets the new key through B, signed by the host for b1's own session. A held mute is lifted without a
        // session; once lifted, there is nothing to lift.
        drainAll();
        b1C_.forget();
        QCOMPARE(leave(a2, talk_).status, quint8(0));
        QByteArray pushed;
        int pushedIndex = -1;
        QVERIFY(newKey(b1, talk_, -1, &pushed, &pushedIndex));
        QCOMPARE(moderate(owner, talk_, a2, QStringLiteral("unmute")).status, quint8(0));
        QCOMPARE(moderate(owner, talk_, a2, QStringLiteral("unmute")).payload.value("error").toString(), QStringLiteral("NOT_IN_CALL"));

        // Unmuted in the call, the microphone comes back; out again for the next case.
        QCOMPARE(moderate(owner, talk_, b1, QStringLiteral("unmute")).status, quint8(0));
        QVERIFY(grantedTo(b1Again.identity, { "MICROPHONE" }));
        QCOMPARE(leave(b1, talk_).status, quint8(0));
        QCOMPARE(moderate(owner, talk_, a1, QStringLiteral("unmute")).status, quint8(0));
        QVERIFY(grantedTo(a1Talk_.identity, { "MICROPHONE" }));
        QVERIFY(waitUntil([&] { return whoIn(callsListed(a2).isEmpty() ? QJsonArray() : callsListed(a2).first().toObject().value("members").toArray())
                                       == QStringList{ who(a1) }; }));
        a2C_.forget();
        b2C_.forget();
        c1C_.forget();
        a1C_.forget();
    }

    void aCallHoldsMaxHubCallMembers() {
        REQUIRE_ALL();

        // Four at most (MAX_HUB_CALL_MEMBERS on A): a1 and three tickets; the fifth, from B, is refused.
        for (const M& m : { owner, a2, b2 }) {
            const Frame t = ticket(m, talk_);
            QVERIFY2(t.status == 0, qPrintable(m.a->user + QLatin1Char(' ') + describe(t.payload)));
        }
        QCOMPARE(ticket(b1, talk_).payload.value("error").toString(), QStringLiteral("CALL_FULL"));
        for (const M& m : { owner, a2, b2 }) QCOMPARE(leave(m, talk_).status, quint8(0));
        QVERIFY(waitUntil([&] { return ticket(b1, talk_).status == 0; }, 8000));
        QCOMPARE(leave(b1, talk_).status, quint8(0));
    }

    void aBanEndsTheCall() {
        REQUIRE_ALL();

        QString why;
        QVERIFY2(remoteIn(b1, talk_, &b1Talk_, nullptr, &why), qPrintable(why));
        QVERIFY(updateWith(a2C_, talk_, sorted({ who(a1), who(b1) })));

        // Banned by the host's operator: out of the call (told through B), a new key for a1, no way back in.
        QCOMPARE(ask(*adminA_, MAGIC_HUB_ADMIN_ROLE, MAGIC_HUB_ADMIN_ROLE_RESPONSE,
                     { {"hub", hub_}, {"fp", hexB_}, {"userId", b1_.userId}, {"op", "ban"}, {"removePosts", false} }).status, quint8(0));
        QVERIFY(endedFor(b1, talk_, b1Talk_.callId, QStringLiteral("banned")));
        QByteArray key;
        int index = -1;
        QVERIFY(newKey(a1, talk_, talkIndex_, &key, &index));
        talkKey_ = key;
        talkIndex_ = index;
        QVERIFY(updateWith(a2C_, talk_, { who(a1) }));
        QVERIFY(waitUntil([&] { return !listed(b1C_, hub_).value("joined").toBool(); }));
        const QString refused = ticket(b1, talk_).payload.value("error").toString();
        QVERIFY2(refused == QLatin1String("NOT_MEMBER") || refused == QLatin1String("BANNED"), qPrintable(refused));

        // Unbanned, b1 may join the hub and its calls again.
        QCOMPARE(ask(*adminA_, MAGIC_HUB_ADMIN_ROLE, MAGIC_HUB_ADMIN_ROLE_RESPONSE,
                     { {"hub", hub_}, {"fp", hexB_}, {"userId", b1_.userId}, {"op", "unban"} }).status, quint8(0));
        QVERIFY(joinAndWait(b1));
    }

    void aChannelGoingEndsItsCall() {
        REQUIRE_ALL();

        Session s;
        QString why;
        QVERIFY2(localIn(a2, stage_, &s, &why), qPrintable(why));
        QCOMPARE(ask(*adminA_, MAGIC_HUB_CHANNEL, MAGIC_HUB_CHANNEL_RESPONSE, { {"hub", hub_}, {"op", "remove"}, {"channel", stage_} }).status, quint8(0));
        QVERIFY(endedFor(a2, stage_, s.callId, QStringLiteral("channel")));
        QVERIFY(waitUntil([&] { return !liveKit_.isIn(roomOf(stage_), s.identity); }));
        QCOMPARE(ticket(a2, stage_).payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
    }

    void theHostAwayEndsTheSessionsOfItsLinkedMembers() {
        REQUIRE_ALL();

        Session b2Talk;
        QString why;
        QVERIFY2(remoteIn(b2, talk_, &b2Talk, nullptr, &why), qPrintable(why));
        QVERIFY(updateWith(a2C_, talk_, sorted({ who(a1), who(b2) })));

        // A pauses its link to B: the host takes B's people out at once; for B the host is away, and after a while its
        // member's session ends.
        QCOMPARE(pause(*adminA_, QStringLiteral("kestrel"), true).status, quint8(0));
        QVERIFY(updateWith(a2C_, talk_, { who(a1) }));
        QVERIFY(endedFor(b2, talk_, b2Talk.callId, QStringLiteral("host"), 20000));
        QVERIFY(waitUntil([&] { return !liveKit_.isIn(roomOf(talk_), b2Talk.identity); }));

        // Back: B's members may come in again.
        QCOMPARE(pause(*adminA_, QStringLiteral("kestrel"), false).status, quint8(0));
        QVERIFY(waitState(*adminB_, QStringLiteral("syntagma"), QStringLiteral("up")));
        QVERIFY(waitUntil([&] { return ticket(b2, talk_).status == 0; }, 20000));
        QCOMPARE(leave(b2, talk_).status, quint8(0));
    }

    void aNewCardKeyGetsANewCallKey() {
        REQUIRE_ALL();

        QString why;
        QVERIFY2(remoteIn(b1, talk_, &b1Talk_, nullptr, &why), qPrintable(why));
        const QByteArray before = openKey(b1_, b1Talk_.ticket.value("joinedAnswer").toObject().value("sealedKey").toString());
        const int beforeIndex = b1Talk_.ticket.value("joinedAnswer").toObject().value("keyIndex").toInt();
        QCOMPARE(before.size(), 32);

        // b1 starts over with new DM identity keys: B gives the host a new card, and the call gets a new key (a1 gets it); the
        // one sealed to b1's old key opens nothing of it.
        drainAll();
        a1C_.forget();
        b1C_.forget();
        QByteArray pub(crypto_sign_PUBLICKEYBYTES, '\0'), priv(crypto_sign_SECRETKEYBYTES, '\0');
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(priv.data()));
        b1C_.send(MAGIC_DM_KEY_UPLOAD, { {"publicKey", DmSide::randomHex(crypto_scalarmult_BYTES)}, {"signPublicKey", b64(pub)}, {"reset", true} });
        Frame hello;
        QVERIFY(b1C_.await(MAGIC_DEVICE_HELLO_RESPONSE, &hello) && hello.status == 0);
        const Account old = b1_;
        b1_.signPub = pub;
        b1_.signPriv = priv;
        QByteArray fresh;
        int index = -1;
        QVERIFY(newKey(a1, talk_, beforeIndex, &fresh, &index));
        QVERIFY(fresh != before);

        // Its device linked again, b1 asks for the key once more: sealed to the new key alone.
        const QString relisted = sideB_->relistAfterReset(b1C_, b1_);
        QVERIFY2(relisted.isEmpty(), qPrintable(relisted));
        const Frame again = joined(b1, talk_, b1Talk_.callId);
        QVERIFY2(again.status == 0, qPrintable(describe(again.payload)));
        QCOMPARE(again.payload.value("keyIndex").toInt(), index);
        QCOMPARE(openKey(b1_, again.payload.value("sealedKey").toString()), fresh);
        QVERIFY(keySigned(again.payload, talk_, b1Talk_.callId));
        QVERIFY(openKey(old, again.payload.value("sealedKey").toString()).isEmpty());

        QCOMPARE(leave(b1, talk_).status, quint8(0));
        QCOMPARE(leave(a1, talk_).status, quint8(0));
        QVERIFY(waitUntil([&] { return callsListed(a2).isEmpty(); }));
    }
};

QTEST_MAIN(TestProtocolPlexusHub4)
#include "tst_protocol_plexus_hub4.moc"
