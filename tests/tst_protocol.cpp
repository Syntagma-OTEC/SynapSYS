/**
 * @file tst_protocol.cpp
 * @brief Every protocol magic, against a real server.
 *
 * The unit tests either side of this one check pieces in isolation. This one
 * checks the thing they cannot: that a real server, started for this run on its
 * own databases, replies the way the client expects. It exists because the
 * server's I/O layer was rewritten underneath a protocol nobody was exercising
 * end to end.
 *
 * Each case names the magic it covers. Cases run in declaration order and share
 * one server and one pair of accounts, because registration and login are
 * prerequisites for nearly everything else and re-doing them per case would
 * trade a lot of runtime for no extra coverage.
 *
 * Skips rather than fails when there is no server binary or no database it may
 * create. See ServerFixture.
 */

#include <QRandomGenerator>
#include <climits>
#include <QtTest>
#include "src/model/Docs.h"
#include "src/model/Events.h"
#include "src/model/Forward.h"
#include "src/model/Lists.h"
#include "src/model/Media.h"
#include "src/model/Scheduling.h"
#include "src/model/Template.h"
#include "src/utils/TemplateImport.h"
#include <functional>
#include <QBuffer>
#include <QRegularExpression>

#include <limits>

#include "src/utils/FileCrypto.h"
#include "src/utils/NCCrypt.h"
#include "src/model/Thread.h"
#include "src/model/Card.h"
#include "src/model/SearchText.h"
#include "src/model/Expressions.h"
#include "support/ProtocolClient.h"
#include "support/ServerFixture.h"
#include "support/FakeKlipy.h"
#include "support/FakeLiveKit.h"

#include "src/network/SecureProtocol.h"
#include "src/model/Role.h"
#include "src/model/User.h"
#include "src/utils/DmRatchet.h"

#include <sodium.h>

#include <QCryptographicHash>

#include "src/utils/LoginCredential.h"

using synapsys::test::ProtocolClient;
using synapsys::test::ServerFixture;
using synapsys::test::FakeKlipy;
using synapsys::test::FakeLiveKit;
using Frame = ProtocolClient::Frame;

namespace {
    QString sha256Hex(const QString& text) {
        return QString::fromLatin1(
            QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex());
    }

    /** @brief 64 random hex characters: all a credential or a verifier is to the server. */
    QString randomHex64() {
        QByteArray k(32, 0);
        randombytes_buf(k.data(), k.size());
        return QString::fromLatin1(k.toHex());
    }

    /**
     * @brief The verifiers of a set of backup codes, as a client sends them.
     *
     * The server keeps a hash of each and never derives one, so random ones
     * do: what is tested is what it does with them.
     */
    QJsonArray verifierSet(QStringList* out = nullptr) {
        QJsonArray set;
        for (int i = 0; i < synapsys::auth::kBackupCodeCount; ++i) {
            const QString v = randomHex64();
            set.append(v);
            if (out) *out << v;
        }
        return set;
    }

    /**
     * @brief A registration as a client sends it: with the login salt it
     *        chose and the verifiers of the backup codes it made.
     */
    QJsonObject registration(const QString& name, const QString& credential, const QString& invite,
                             QStringList* verifiers = nullptr, QString* salt = nullptr) {
        const QString loginSalt = synapsys::auth::newLoginSalt();
        if (salt) *salt = loginSalt;
        return QJsonObject{
            {"username", name}, {"password", credential}, {"inviteCode", invite},
            {"salt", loginSalt}, {"verifiers", verifierSet(verifiers)},
        };
    }

    /** @brief A hex X25519 public key, for the DM key upload cases. */
    QString randomHexKey() {
        QByteArray k(crypto_scalarmult_BYTES, 0);
        randombytes_buf(k.data(), k.size());
        return QString::fromLatin1(k.toHex());
    }

    QString randomB64Key(int bytes) {
        QByteArray k(bytes, 0);
        randombytes_buf(k.data(), k.size());
        return QString::fromLatin1(k.toBase64());
    }
}

class TestProtocol : public QObject {
    Q_OBJECT

private:
    FakeKlipy klipy_;       ///< Before the server, which is pointed at it.
    FakeLiveKit liveKit_;   ///< Likewise.
    ServerFixture server_;
    bool usable_ = false;
    QString skipReason_;

    // Two accounts, shared by every case that needs a peer.
    QString userA_, passA_, accountA_, idA_;
    QString userB_, passB_, accountB_, idB_;

    QString channelId_;     ///< A channel created by the channel case.
    QString messageId_;     ///< A message sent by the chat case.

    QString ownerPass_;     ///< The owner's password once the bootstrap case chose one.
    QString saltA_;         ///< The login salt the first account registered with.
    QStringList verifiersA_; ///< The verifiers of the first account's backup codes.
    QString ownerId_;       ///< The owner's user id, from its first login.

    /**
     * @brief Skips or fails the current case when there is no usable server.
     *
     * A macro rather than a function on purpose: QSKIP returns from whatever
     * function it is written in, so inside a helper it would skip the helper
     * and let the case run on against a server that is not there.
     */
#define REQUIRE_SERVER()                                                            \
    do {                                                                            \
        if (!usable_) QSKIP(qPrintable(skipReason_));                               \
        if (!server_.serverStillRunning())                                          \
            QFAIL(qPrintable(QStringLiteral("server died:\n%1").arg(server_.serverOutput()))); \
    } while (false)

    /** @brief Opens a connection and logs in as one of the two accounts. */
    bool login(ProtocolClient& client, const QString& user, const QString& pass, Frame* out) {
        QString error;
        if (!client.open(server_.port(), &error)) {
            qWarning() << "handshake failed:" << error;
            return false;
        }

        client.send(MAGIC_LOGIN, { {"username", user}, {"password", pass} });
        return client.await(MAGIC_LOGIN_RESPONSE, out);
    }

    /**
     * @brief Asks for the salt a login by @p name is derived with.
     * @param client An open connection.
     * @return The salt, or an empty string if there was no answer.
     */
    static QString loginSaltOf(ProtocolClient& client, const QString& name) {
        client.send(MAGIC_LOGIN_SALT, { {"username", name} });
        Frame f;
        if (!client.await(MAGIC_LOGIN_SALT_RESPONSE, &f) || f.status != 0) return {};
        return f.payload.value("salt").toString();
    }

    /** @brief Logs in as the bootstrapped owner, once the bootstrap case chose its password. */
    bool loginOwner(ProtocolClient& client, Frame* out) {
        if (ownerPass_.isEmpty()) return false;
        return login(client, QStringLiteral("admin"), ownerPass_, out);
    }

    /** @brief The id of a role by name, from a login response or a role list. */
    static QString roleIdNamed(const QJsonObject& payload, const QString& name) {
        for (const QJsonValue& v : payload.value("roles").toArray())
            if (v.toObject().value("name").toString() == name) return v.toObject().value("id").toString();
        return QString();
    }

    /**
     * @brief Gives or takes a role as the owner, over the protocol.
     *
     * The server keeps roles in memory, so the only way to grant one the
     * server will honour is the way a client does it.
     */
    bool changeRole(const QString& userId, const QString& roleName, bool add, QString* why = nullptr) {
        ProtocolClient owner;
        Frame login;
        if (!loginOwner(owner, &login) || login.status != 0) {
            if (why) *why = QStringLiteral("owner login failed");
            return false;
        }

        const QString roleId = roleIdNamed(login.payload, roleName);
        if (roleId.isEmpty()) {
            if (why) *why = QStringLiteral("no role named ") + roleName;
            return false;
        }

        owner.collect(300); owner.forget();
        owner.send(MAGIC_USER_MGMT_ACTION, { {"action", add ? QStringLiteral("add_role") : QStringLiteral("remove_role")},
                                              {"userId", userId}, {"roleId", roleId} });

        Frame f;
        if (!owner.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f)) {
            if (why) *why = QStringLiteral("no answer");
            return false;
        }
        if (f.status != 0) {
            if (why) *why = f.payload.value("error").toString();
            return false;
        }

        return true;
    }

    /**
     * @brief Runs a request from @p a to @p b and b's acceptance, so the pair
     * has an accepted session on the server.
     */
    bool establishDmSession(ProtocolClient& a, ProtocolClient& b, const QString& idOfA, const QString& idOfB) {
        a.send(MAGIC_DM_REQUEST, {
            {"toUserId", idOfB},
            {"ephemeralPublicKey", randomB64Key(crypto_scalarmult_BYTES)},
            {"spkKeyId", QStringLiteral("42")},
            {"ephemeral", false}
        });

        Frame req;
        if (!b.await(MAGIC_DM_REQUEST, &req)) return false;

        b.send(MAGIC_DM_REQUEST_ACCEPT, { {"toUserId", idOfA} });
        Frame accept;
        return a.await(MAGIC_DM_REQUEST_ACCEPT, &accept);
    }

    /**
     * @brief Uploads a blob in chunks, the way the client does.
     * @return Its attachment id, or empty with @p error set.
     */
    QString uploadBlob(ProtocolClient& c, const QByteArray& blob, const QString& toUserId, QString* error) {
        QJsonObject begin{ {"ref", QStringLiteral("r1")}, {"size", blob.size()},
                           {"scope", toUserId.isEmpty() ? QStringLiteral("channel") : QStringLiteral("dm")} };
        if (!toUserId.isEmpty()) begin["toUserId"] = toUserId;
        c.send(MAGIC_ATTACH_BEGIN, begin);
        Frame f;
        if (!c.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f)) {
            *error = QStringLiteral("no answer to begin");
            return {};
        }
        if (f.status != 0) {
            *error = f.payload.value("error").toString();
            return {};
        }

        const QString id = f.payload.value("attachmentId").toString();
        const int chunk = f.payload.value("chunkSize").toInt();
        const int count = f.payload.value("chunkCount").toInt();

        for (int i = 0; i < count; ++i) {
            c.send(MAGIC_ATTACH_CHUNK, { {"attachmentId", id}, {"index", i},
                                          {"data", QString::fromLatin1(blob.mid(qsizetype(i) * chunk, chunk).toBase64())} });

            if (!c.await(MAGIC_ATTACH_CHUNK_RESPONSE, &f)) {
                *error = QStringLiteral("no answer to a chunk");
                return {};
            }
            if (f.status != 0) {
                *error = f.payload.value("error").toString();
                return {};
            }
            if ((i == count - 1) != f.payload.value("stored").toBool()) {
                *error = QStringLiteral("stored at the wrong chunk");
                return {};
            }
        }

        return id;
    }

    /**
     * @brief Fetches a whole blob.
     * @return Its bytes, or empty with @p error set.
     */
    QByteArray fetchBlob(ProtocolClient& c, const QString& id, QString* error) {
        QByteArray out;
        int count = 1;

        for (int i = 0; i < count; ++i) {
            c.send(MAGIC_ATTACH_FETCH, { {"attachmentId", id}, {"index", i} });
            Frame f;
            if (!c.await(MAGIC_ATTACH_FETCH_RESPONSE, &f)) {
                *error = QStringLiteral("no answer to a fetch");
                return {};
            }
            if (f.status != 0) {
                *error = f.payload.value("error").toString();
                return {};
            }

            count = f.payload.value("chunkCount").toInt();
            out += QByteArray::fromBase64(f.payload.value("data").toString().toLatin1());
        }

        return out;
    }

    /** @brief Sends one channel batch and waits for its answer. */
    static bool channelBatch(ProtocolClient& c, const QJsonArray& ops, Frame* answer) {
        c.send(MAGIC_CHANNEL_UPDATE, { {"ops", ops} });
        return c.await(MAGIC_CHANNEL_RESPONSE, answer);
    }

    /** @brief The categories of a tree, in order, each with its channels in order. */
    static QStringList treeLayout(const Frame& tree) {
        QStringList out;
        for (const QJsonValue& cat : tree.payload.value("channels").toArray()) {
            QStringList names;
            for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                names << ch.toObject().value("name").toString();
            out << cat.toObject().value("name").toString() + ":" + names.join(',');
        }
        return out;
    }

    /** @brief Only the entries of a layout whose category is named one of @p names, in order. */
    static QStringList only(const QStringList& layout, const QStringList& names) {
        QStringList out;
        for (const QString& entry : layout)
            if (names.contains(entry.section(':', 0, 0))) out << entry;
        return out;
    }

    /** @brief One layout entry: a category and its channels, in order. */
    static QJsonObject laid(const QString& category, const QStringList& channels) {
        return QJsonObject{ {"category", category}, {"channels", QJsonArray::fromStringList(channels)} };
    }

    /** @brief A small plan: two roles, a category only they see, and a forum, an announcements and a text channel in it. */
    static QJsonObject smallPlan(const QString& prefix) {
        using namespace synapsys::model;
        namespace tmpl = synapsys::model::tmpl;

        tmpl::Plan plan;
        plan.name = QStringLiteral("Club");
        plan.roles = {
            { "r0", prefix + " Member", 0x58ff, false, false, SendMessages },
            { "r1", prefix + " Mod", 0xce1414, true, true, KickMembers | ManageMessages | ManageAnnouncements },
        };
        plan.categories = { { "k2", prefix + " Club",
                              { { tmpl::everyoneRef(), 0, ViewChannel }, { "r0", ViewChannel, 0 }, { "r1", ViewChannel, 0 } } } };
        plan.channels = {
            // A set of its own: the category's, with the moderators managing the forum's posts.
            { "c3", "k2", "help", ChannelType::Forum,
              { { tmpl::everyoneRef(), 0, ViewChannel }, { "r0", ViewChannel, 0 }, { "r1", ViewChannel | ManageForumPosts, 0 } }, false },
            { "c4", "k2", "news", ChannelType::Announcements, {} },
            { "c5", "k2", "talk", ChannelType::Text, {} },
        };
        return plan.toJson();
    }

    static bool importPlan(ProtocolClient& c, const QJsonObject& plan, Frame* answer) {
        c.send(MAGIC_TEMPLATE_IMPORT, plan);
        return c.await(MAGIC_TEMPLATE_IMPORT_RESPONSE, answer);
    }

    /** @brief The plan with one role's name changed. */
    static QJsonObject renamedRole(QJsonObject plan, int index, const QString& name) {
        QJsonArray roles = plan["roles"].toArray();
        QJsonObject role = roles[index].toObject();
        role["name"] = name;
        roles[index] = role;
        plan["roles"] = roles;
        return plan;
    }

    /** @brief A category of a channel tree by id, or an empty object. */
    static QJsonObject categoryIn(const QJsonArray& tree, const QString& id) {
        for (const QJsonValue& v : tree)
            if (v.toObject().value("id").toString() == id) return v.toObject();
        return {};
    }

    /** @brief Asks for a page of the audit log and waits for it. */
    static bool auditPage(ProtocolClient& c, const QJsonObject& query, Frame* answer) {
        c.send(MAGIC_AUDIT_LOG_REQUEST, query);
        return c.await(MAGIC_AUDIT_LOG_RESPONSE, answer);
    }

    /** @brief The entries of an audit log page whose target has this id. */
    static QList<QJsonObject> aboutTarget(const Frame& page, const QString& id) {
        QList<QJsonObject> out;
        for (const QJsonValue& v : page.payload.value("entries").toArray())
            if (v.toObject().value("target").toObject().value("id").toString() == id) out << v.toObject();
        return out;
    }

    /** @brief Creates a role as the owner and returns its id, or empty. */
    QString makeRole(ProtocolClient& owner, const QString& name, quint64 permissions) {
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("create")}, {"name", name},
                                        {"permissions", QString::number(permissions)} });
        Frame made;
        if (!owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &made) || made.status != 0) return {};
        owner.collect(300); owner.forget();
        return made.payload.value("roleId").toString();
    }

    /** @brief Gives @everyone these on top of what it starts with. @return Whether the server took it. */
    bool everyoneAlso(ProtocolClient& owner, quint64 extra) {
        using namespace synapsys::model;
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("update")}, {"roleId", QString::number(kEveryoneRoleId)},
                                        {"permissions", QString::number(kEveryoneDefault | extra)} });
        Frame f;
        const bool ok = owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f) && f.status == 0;
        owner.collect(300); owner.forget();
        return ok;
    }

    /** @brief @everyone as it starts again, when a case that gave it more is over, however it ends. */
    struct EveryoneBack {
        TestProtocol& test;
        ProtocolClient& owner;
        ~EveryoneBack() { test.everyoneAlso(owner, 0); }
    };

    /** @brief Deletes roles as the owner. */
    void dropRoles(ProtocolClient& owner, const QStringList& ids) {
        for (const QString& id : ids) {
            owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("delete")}, {"roleId", id} });
            Frame f;
            owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f);
        }

        owner.collect(300); owner.forget();
    }

    /** @brief A channel's key from a tree, as the client reads it. */
    static uint32_t keyIn(const Frame& tree, const QString& channelId) {
        for (const QJsonValue& cat : tree.payload.value("channels").toArray())
            for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                if (ch.toObject().value("id").toString() == channelId)
                    return static_cast<uint32_t>(ch.toObject().value("key").toString().toULongLong());
        return 0;
    }

    /** @brief What a tree says its reader may do in a channel. */
    static quint64 permsIn(const Frame& tree, const QString& channelId) {
        for (const QJsonValue& cat : tree.payload.value("channels").toArray())
            for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                if (ch.toObject().value("id").toString() == channelId)
                    return ch.toObject().value("permissions").toString().toULongLong();
        return 0;
    }

    /** @brief Logs a throwaway account in, or fails the case. */
    bool loginAs(ProtocolClient& c, const QString& name, const QString& pass) {
        Frame f;
        if (!login(c, name, pass, &f) || f.status != 0) return false;
        c.collect(300); c.forget();
        return true;
    }

    static QByteArray randomBlob(int size) {
        QByteArray b(size, Qt::Uninitialized);
        randombytes_buf(b.data(), b.size());
        return b;
    }

    /**
     * @brief Waits for a roster that says what @p shows wants.
     *
     * Rosters are folded on an interval, so the one that answers a login may
     * still be on its way when a change is made; the first roster to arrive is
     * not necessarily the one that carries the change.
     */
    static bool awaitRosterWhere(ProtocolClient& watcher, const std::function<bool(const QJsonObject&)>& shows,
                                 Frame* out, int timeoutMs = 8000) {
        QElapsedTimer clock;
        clock.start();
        for (;;) {
            // The roster as the client holds it: the full one, with every change since.
            const QJsonObject roster = watcher.roster();
            if (!roster.isEmpty() && shows(roster)) {
                if (out) { out->magic = MAGIC_USER_LIST_UPDATE; out->payload = roster; }
                return true;
            }
            const int left = int(timeoutMs - clock.elapsed());
            if (left <= 0 || !watcher.awaitRosterChange(left)) return false;
        }
    }

    /** @return The roster entry of the connected account @p userId, empty if it is not listed online. */
    static QJsonObject activeEntry(const QJsonObject& roster, const QString& userId) {
        for (const QJsonValue& v : roster.value("activeUsers").toArray())
            if (v.toObject().value("userId").toString() == userId) return v.toObject();
        return {};
    }

    /**
     * @brief Waits for a roster in which @p name is listed the way @p wanted says.
     * @param wanted "online", "idle" or "dnd" for listed as connected with that presence; "offline" for listed as not.
     */
    static bool awaitRosterShowing(ProtocolClient& watcher, const QString& name, const QString& wanted,
                                   Frame* last = nullptr, int timeoutMs = 6000) {
        return awaitRosterWhere(watcher, [&](const QJsonObject& roster) {
            QString shown;
            for (const QJsonValue& v : roster.value("activeUsers").toArray())
                if (v.toObject().value("username").toString() == name) shown = v.toObject().value("presence").toString();
            for (const QJsonValue& v : roster.value("inactiveUsers").toArray())
                if (v.toObject().value("username").toString() == name) shown = QStringLiteral("offline");
            return shown == wanted;
        }, last, timeoutMs);
    }

    /** @return Whether any roster change among @p frames names @p name. */
    static bool changeNames(const QVector<Frame>& frames, const QString& name) {
        for (const Frame& fr : frames) {
            if (fr.magic != MAGIC_USER_LIST_DELTA) continue;
            for (const QJsonValue& v : fr.payload.value("changed").toArray())
                if (v.toObject().value("username").toString().startsWith(name)) return true;
        }
        return false;
    }

    // --- Calls ---

    /** @brief A voice channel, a streaming channel and a text channel in a category of their own, deleted at the end. */
    struct CallPlace {
        ProtocolClient& owner;
        QString category, voice, streaming, text;
        ~CallPlace() {
            owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
            Frame done;
            owner.await(MAGIC_CHANNEL_RESPONSE, &done);
            owner.collect(500);
        }
    };

    std::unique_ptr<CallPlace> makeCallPlace(ProtocolClient& owner, const QString& tag) {
        Frame f;
        const bool made = channelBatch(owner, {
            QJsonObject{ {"type", "create_category"}, {"name", "Calls " + tag}, {"client_id", "temp-cc"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "talk"}, {"client_id", "temp-cv"}, {"category_id", "temp-cc"},
                         {"channel_type", "voice"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "shows"}, {"client_id", "temp-cs"}, {"category_id", "temp-cc"},
                         {"channel_type", "streaming"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "words"}, {"client_id", "temp-ct"}, {"category_id", "temp-cc"} } }, &f);
        if (!made || !f.payload.value("success").toBool()) return nullptr;

        const QJsonObject ids = f.payload.value("mappings").toObject();
        // Made in place: a temporary's destructor would delete the category at once.
        std::unique_ptr<CallPlace> place(new CallPlace{ owner, ids.value("temp-cc").toString(), ids.value("temp-cv").toString(),
                                                        ids.value("temp-cs").toString(), ids.value("temp-ct").toString() });
        owner.collect(400); owner.forget();
        return place;
    }

    /** @brief Asks for a ticket. @return The answer's payload; "error" set on a refusal. */
    static QJsonObject callTicket(ProtocolClient& c, const QString& channel) {
        c.send(MAGIC_CALL_TICKET, { {"channelId", channel} });
        Frame f;
        if (!c.await(MAGIC_CALL_TICKET_RESPONSE, &f)) return { {"error", "no answer"} };
        return f.payload;
    }

    /** @brief Says it joined. @return The answer's payload. */
    static QJsonObject callJoined(ProtocolClient& c, const QString& channel, const QJsonObject& extra = {}) {
        QJsonObject body = extra;
        body["channelId"] = channel;
        c.send(MAGIC_CALL_JOINED, body);
        Frame f;
        if (!c.await(MAGIC_CALL_JOINED_RESPONSE, &f)) return { {"error", "no answer"} };
        return f.payload;
    }

    /** @brief Ticket, in at LiveKit, joined. @return The join's payload. */
    QJsonObject joinCall(ProtocolClient& c, const QString& channel, const QString& userId) {
        const QJsonObject ticket = callTicket(c, channel);
        if (ticket.contains("error")) return ticket;
        liveKit_.admit("c" + channel, "u" + userId);
        return callJoined(c, channel);
    }

    /** @brief Sends a call request and waits for its answer. @return Its payload; "error" set on a refusal. */
    static QJsonObject callAsk(ProtocolClient& c, quint32 magic, quint32 answer, const QJsonObject& body) {
        c.send(magic, body);
        Frame f;
        if (!c.await(answer, &f)) return { {"error", "no answer"} };
        return f.payload;
    }

    /** @return The last route @p c was sent by now, after waiting a moment for more; empty when none came. */
    static QJsonObject lastRoute(ProtocolClient& c) {
        QJsonObject route;
        for (const Frame& f : c.collect(600))
            if (f.magic == MAGIC_CALL_ROUTE) route = f.payload;
        return route;
    }

    static QStringList idsIn(const QJsonObject& route, const char* list) {
        QStringList out;
        for (const QJsonValue& v : route.value(QLatin1String(list)).toArray()) out << v.toString();
        out.sort();
        return out;
    }

    /** @return The room @p userId is in, as @p members lists it. */
    static QString roomOf(const QJsonArray& members, const QString& userId) {
        for (const QJsonValue& m : members)
            // No room said is the lobby, as the client reads it (protocol 47 leaves defaults out).
            if (m.toObject().value("id").toString() == userId) return m.toObject().value("room").toString(QStringLiteral("0"));
        return {};
    }

    static QStringList memberIds(const QJsonArray& members) {
        QStringList out;
        for (const QJsonValue& m : members) out << m.toObject().value("id").toString();
        return out;
    }

    /** @brief Waits for what LiveKit is asked about someone. */
    bool awaitLiveKitCall(const QString& method, const QString& identity, int timeoutMs = 6000) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < timeoutMs) {
            if (!liveKit_.callsOf(method, identity).isEmpty()) return true;
            QTest::qWait(50);
        }
        return false;
    }

private slots:

    // --- Fixture ---

    void initTestCase() {
        QVERIFY(sodium_init() >= 0);

        server_.setExtraEnv({
            {"KLIPY_API_KEY", QLatin1String(FakeKlipy::kKey)}, {"KLIPY_API_BASE", klipy_.base()},
            {"LIVEKIT_URL", liveKit_.url()}, {"LIVEKIT_API_KEY", QLatin1String(FakeLiveKit::kKey)},
            {"LIVEKIT_API_SECRET", QLatin1String(FakeLiveKit::kSecret)},
            // The budgets the connection cases exercise, short enough to wait
            // out. The chat limit is high because several cases send bursts.
            {"CHAT_RATE_LIMIT", "200"},
            {"SEND_STALL_SECS", "3"},
            {"SOCKET_SEND_BUFFER_KB", "64"},
            {"PRELOGIN_TIMEOUT_SECS", "4"},
            {"HANDSHAKE_TIMEOUT_SECS", "2"},
            {"MAX_CONNECTIONS_PER_ADDRESS", "40"},
            // The cases log the same accounts in many times in a row, and a
            // closed connection takes a moment to be gone; the cap has a case of its own.
            {"MAX_SESSIONS_PER_ACCOUNT", "12"},
            // Every recovery case spends some of the address's budget.
            {"RECOVERY_RATE_LIMIT", "100"},
            // Password changes and checks are budgeted per account, six in ten minutes.
            {"PASSWORD_OP_RATE_LIMIT", "100000"},
            // Every case connects from the loopback, so the per-address
            // pre-login cap has to leave room for the crowd cases, which
            // handshake two dozen clients before logging any of them in.
            {"MAX_PRELOGIN_PER_ADDRESS", "30"},
            // Every case connects from the loopback, many times a second at times.
            {"ACCEPT_RATE_LIMIT", "100000"},
            {"LOGIN_RATE_LIMIT", "100000"},
            // The profile case saves more than ten times; its own budget is not what it checks.
            {"SERVER_PROFILE_RATE_LIMIT", "1000"},
        });

        usable_ = server_.start(&skipReason_);
        if (!usable_) {
            qInfo().noquote() << "protocol test skipped:" << skipReason_;
            return;
        }

        const qint64 stamp = QDateTime::currentMSecsSinceEpoch();
        userA_ = QStringLiteral("alice%1").arg(stamp);
        userB_ = QStringLiteral("bob%1").arg(stamp);
        passA_ = sha256Hex(QStringLiteral("correct horse battery staple"));
        passB_ = sha256Hex(QStringLiteral("hunter2 but longer"));
    }

    void cleanupTestCase() { server_.stop(); }

    // --- Handshake, before any magic applies ---

    void handshakeSignsItsIdentity() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        QCOMPARE(client.serverName(), QStringLiteral("TestServer"));
        QCOMPARE(client.serverIdentityKey().size(), crypto_sign_PUBLICKEYBYTES);
    }

    void handshakeRejectsAnUnsignedImpostor() {
        REQUIRE_SERVER();

        // The client verifies the signature over its own nonce, so a replayed
        // HANDSHAKE_OK from a previous connection must not verify against a new
        // one. Two handshakes, and the identity key is the same but the
        // signature is not.
        ProtocolClient first, second;
        QString error;
        QVERIFY2(first.open(server_.port(), &error), qPrintable(error));
        QVERIFY2(second.open(server_.port(), &error), qPrintable(error));
        QCOMPARE(first.serverIdentityKey(), second.serverIdentityKey());
        QVERIFY(first.serverSignature() != second.serverSignature());
    }

    void theLineSaysNeitherWhichServerNorWhatIsAsked() {
        REQUIRE_SERVER();

        // In clear, the handshake's answer is the version and an ephemeral
        // key: no identity key, no name, no icon, nothing that tells one
        // server from another.
        QTcpSocket raw;
        raw.connectToHost(QHostAddress::LocalHost, server_.port());
        QVERIFY(raw.waitForConnected(5000));

        QByteArray nonce(32, '\0'), pub(crypto_box_PUBLICKEYBYTES, '\0'), priv(crypto_box_SECRETKEYBYTES, '\0');
        randombytes_buf(nonce.data(), static_cast<size_t>(nonce.size()));
        crypto_box_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(priv.data()));
        raw.write(QJsonDocument(QJsonObject{ {"type", "HANDSHAKE"}, {"pubkey", QString::fromLatin1(pub.toBase64())},
                                             {"nonce", QString::fromLatin1(nonce.toBase64())} }).toJson(QJsonDocument::Compact));

        QByteArray answer;
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 5000 && !QJsonDocument::fromJson(answer).isObject()) {
            raw.waitForReadyRead(200);
            answer += raw.readAll();
        }

        const QJsonObject ok = QJsonDocument::fromJson(answer).object();
        QCOMPARE(ok.value("type").toString(), QStringLiteral("HANDSHAKE_OK"));
        QStringList keys = ok.keys();
        keys.sort();
        QCOMPARE(keys, (QStringList{ "proto", "pubkey", "type" }));
        QVERIFY(!answer.contains("TestServer"));
        raw.abort();

        // Frames carry no kind and no status in clear, and are padded: two
        // short requests of different kinds and lengths look the same.
        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        const QByteArray typing = client.layerSealForTest(MAGIC_TYPING_START, QByteArrayLiteral("{}"));
        const QByteArray salt = client.layerSealForTest(MAGIC_LOGIN_SALT, QJsonDocument(QJsonObject{
            {"username", QString(40, u'x')} }).toJson(QJsonDocument::Compact));
        QCOMPARE(typing.size(), salt.size());
        QCOMPARE(typing.size(), 4 + AEAD_NONCE_SIZE + 256 + 16);

        // Nowhere in the frame is the magic of what it is.
        QByteArray magic(4, '\0');
        qToBigEndian<quint32>(MAGIC_TYPING_START, reinterpret_cast<uchar*>(magic.data()));
        QVERIFY(!typing.left(4 + AEAD_NONCE_SIZE).contains(magic));

        // A larger body goes to the next size up, not to its own length.
        const QByteArray longer = client.layerSealForTest(MAGIC_CHAT_SEND, QByteArray(300, 'a'));
        QCOMPARE(longer.size(), 4 + AEAD_NONCE_SIZE + 512 + 16);
    }

    // --- MAGIC_REGISTER / MAGIC_REGISTER_RESPONSE ---

    void registerRejectsABadInviteCode() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(MAGIC_REGISTER, registration(QStringLiteral("nobody%1").arg(QDateTime::currentMSecsSinceEpoch()),
                                                 sha256Hex("whatever"), QStringLiteral("NOT-A-REAL-CODE")));

        Frame f;
        QVERIFY(client.await(MAGIC_REGISTER_RESPONSE, &f));
        QVERIFY(f.status != 0);
        QVERIFY(!f.payload.value("error").toString().isEmpty());
    }

    // ---- The server key and its passphrase (13a) -------------------------

    void theServerSaysItsCodesAreOffByDefault() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));
        QVERIFY(!client.codesArmed());

        // The data key is in the key file, never in the .env, and only the server can read it.
        const QString key = server_.workingDirectory() + "/server.key";
        QVERIFY(QFileInfo::exists(key));
        QCOMPARE(QFileInfo(key).size(), 112);
        QCOMPARE(QFile::permissions(key) & ~(QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser),
                 QFile::Permissions());
    }

    void theServerSaysWhenItsCodesAreArmed() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture armed;
        armed.setExtraEnv({ {"SYNAPSYS_APOPTOSIS", "on"} });
        QString why;
        QVERIFY2(armed.start(&why), qPrintable(why));

        ProtocolClient client;
        QVERIFY2(client.open(armed.port(), &why), qPrintable(why));
        QVERIFY(client.codesArmed());
        QVERIFY(armed.serverOutput().contains("Apoptosis Codes: armed"));
    }

    void anUnknownSwitchValueStopsTheServer() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture odd;
        odd.setExtraEnv({ {"SYNAPSYS_APOPTOSIS", "maybe"} });
        QString why;
        QVERIFY(!odd.start(&why));
        QVERIFY2(odd.serverOutput().contains("SYNAPSYS_APOPTOSIS must be on or off"), qPrintable(odd.serverOutput()));
    }

    // ---- Apoptosis Codes (13c) --------------------------------------------

    /** @brief The owner of a fixture of its own, signed in with a password it chose; empty on failure. */
    QString bootOwnerOf(ServerFixture& fixture, ProtocolClient& owner) {
        static const QRegularExpression pattern(QStringLiteral("one-time password: ([A-Z2-7-]+)"));
        // The console writes it once it is up, a moment after the port opens.
        QRegularExpressionMatch m = pattern.match(fixture.operatorSecrets());
        for (int i = 0; i < 100 && !m.hasMatch(); ++i) {
            QTest::qWait(100);
            m = pattern.match(fixture.operatorSecrets());
        }
        QString why;
        if (!m.hasMatch() || !owner.open(fixture.port(), &why)) {
            qWarning() << "owner boot: no one-time password or no connection" << why;
            return {};
        }

        const QString salt = loginSaltOf(owner, QStringLiteral("admin"));
        const QString credential = synapsys::auth::loginCredential(m.captured(1), salt, owner.serverIdentityKey());
        owner.send(MAGIC_LOGIN, { {"username", QStringLiteral("admin")}, {"password", credential} });
        Frame f;
        if (!owner.await(MAGIC_LOGIN_RESPONSE, &f) || f.status != 0) {
            qWarning() << "owner boot: login refused" << f.payload;
            return {};
        }
        owner.collect(300); owner.forget();

        const QString chosen = sha256Hex(QStringLiteral("owner-of-an-armed-server"));
        owner.send(MAGIC_UPDATE, { {"current", credential}, {"new", chosen} });
        if (!owner.await(MAGIC_UPDATE_RESPONSE, &f) || f.status != 0) {
            qWarning() << "owner boot: password not set" << f.payload;
            return {};
        }
        owner.collect(300); owner.forget();
        return chosen;
    }

    /** @brief Logs in on a new connection to @p port and answers with the login's reply. */
    static bool loginOn(quint16 port, ProtocolClient& c, const QString& name, const QString& credential, Frame* out,
                        const QJsonObject& extra = {}) {
        QString why;
        if (!c.open(port, &why)) return false;
        QJsonObject request{ {"username", name}, {"password", credential} };
        for (auto it = extra.begin(); it != extra.end(); ++it) request.insert(it.key(), it.value());
        c.send(MAGIC_LOGIN, request);
        return c.await(MAGIC_LOGIN_RESPONSE, out);
    }

    /** @brief The top-level keys of a login reply. */
    static QStringList keysOf(const Frame& f) {
        QStringList keys = f.payload.keys();
        keys.sort();
        return keys;
    }

    void everyLoginSaysWhereTheCodeStands() {
        REQUIRE_SERVER();

        // A new account whose first sign-in brings the code chosen while it was being made.
        ProtocolClient c;
        QString why;
        QVERIFY2(c.open(server_.port(), &why), qPrintable(why));
        const QString name = QStringLiteral("coded%1").arg(QDateTime::currentMSecsSinceEpoch() % 100000);
        const QString pass = sha256Hex(name + "-password");
        const QString code = sha256Hex(name + "-code");
        c.send(MAGIC_REGISTER, registration(name, pass, server_.inviteCode(30)));
        Frame f;
        QVERIFY(c.await(MAGIC_REGISTER_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        c.close();

        // Without the code: none yet, and still none for a code equal to the password.
        ProtocolClient first;
        QVERIFY(loginOn(server_.port(), first, name, pass, &f, { {"apoptosis", pass} }));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("apoptosis").toObject().value("state").toString(), QStringLiteral("none"));
        QCOMPARE(f.payload.value("localPurge").toInt(-1), 0);
        QCOMPARE(f.payload.value("wipeMark").toString().size(), 32);
        const QString mark = f.payload.value("wipeMark").toString();
        first.close();

        ProtocolClient second;
        QVERIFY(loginOn(server_.port(), second, name, pass, &f, { {"apoptosis", code}, {"apoptosisOwn", true} }));
        QCOMPARE(f.status, quint8(0));
        QJsonObject state = f.payload.value("apoptosis").toObject();
        QCOMPARE(state.value("state").toString(), QStringLiteral("code"));
        QVERIFY(state.value("own").toBool());
        QCOMPARE(f.payload.value("wipeMark").toString(), mark);
        second.collect(300); second.forget();

        // A first code only goes into an empty slot.
        ProtocolClient third;
        QVERIFY(loginOn(server_.port(), third, name, pass, &f, { {"apoptosis", sha256Hex("another")}, {"apoptosisOwn", false} }));
        QVERIFY(f.payload.value("apoptosis").toObject().value("own").toBool());
        third.close();

        // Off on this server: the code is a wrong password, and erases nothing.
        ProtocolClient typed;
        QVERIFY(loginOn(server_.port(), typed, name, code, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
        typed.close();

        // Setting one: the password, never the password as the code, and a sane request.
        second.send(MAGIC_APOPTOSIS_SET, { {"current", pass}, {"code", pass}, {"own", true} });
        QVERIFY(second.await(MAGIC_APOPTOSIS_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CODE_IS_PASSWORD"));
        second.send(MAGIC_APOPTOSIS_SET, { {"current", sha256Hex("not it")}, {"code", sha256Hex("x")}, {"own", true} });
        QVERIFY(second.await(MAGIC_APOPTOSIS_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("WRONG_PASSWORD"));
        second.send(MAGIC_APOPTOSIS_SET, { {"current", pass}, {"code", QStringLiteral("short")}, {"own", true} });
        QVERIFY(second.await(MAGIC_APOPTOSIS_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        const QString newer = sha256Hex(name + "-newer");
        second.send(MAGIC_APOPTOSIS_SET, { {"current", pass}, {"code", newer}, {"own", false} });
        QVERIFY(second.await(MAGIC_APOPTOSIS_SET_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        state = f.payload.value("apoptosis").toObject();
        QCOMPARE(state.value("state").toString(), QStringLiteral("code"));
        QVERIFY(!state.value("own").toBool());

        // Nothing to remove while the slot holds a code; and the password may not become the code.
        second.send(MAGIC_APOPTOSIS_REMOVE, { {"current", pass} });
        QVERIFY(second.await(MAGIC_APOPTOSIS_REMOVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOTHING_TO_REMOVE"));
        second.send(MAGIC_UPDATE, { {"current", pass}, {"new", newer} });
        QVERIFY(second.await(MAGIC_UPDATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("PASSWORD_IS_CODE"));

        // Stored sealed, never as a hash anyone could read.
        const QList<QVariantList> slot = server_.query(QStringLiteral("SELECT apoptosis FROM users WHERE apoptosis IS NOT NULL"));
        QVERIFY(!slot.isEmpty());
        for (const QVariantList& row : slot) QVERIFY2(!row.value(0).toString().contains("argon2"), "a code's hash is stored in the clear");
    }

    void anApoptosisCodeErasesTheAccountOnceAndThenOnlySignsIn() {
        if (!usable_) QSKIP(qPrintable(skipReason_));
        if (server_.mongoCount(server_.messageCollection(), "{}") < 0) QSKIP("mongosh is not available to look");

        // A few database connections are plenty, and leave room for parallel runs of the suite.
        ServerFixture armed;
        armed.setExtraEnv({ {"SYNAPSYS_APOPTOSIS", "on"}, {"DB_POOL_SIZE", "4"} });
        QString why;
        QVERIFY2(armed.start(&why), qPrintable(why));

        // An owner, a channel, and a member with things to erase.
        ProtocolClient owner;
        const QString ownerPass = bootOwnerOf(armed, owner);
        QVERIFY2(!ownerPass.isEmpty(), qPrintable(armed.serverOutput()));
        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Here"}, {"client_id", "temp-cat-1"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "talk"}, {"client_id", "temp-ch-1"},
                                {"category_id", "temp-cat-1"} });
        owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", ops} });
        Frame f;
        QVERIFY(owner.await(MAGIC_CHANNEL_RESPONSE, &f));
        const QString channel = f.payload.value("mappings").toObject().value("temp-ch-1").toString();
        QVERIFY2(!channel.isEmpty(), QJsonDocument(f.payload).toJson(QJsonDocument::Compact).constData());

        ProtocolClient reg;
        QVERIFY2(reg.open(armed.port(), &why), qPrintable(why));
        const QString name = QStringLiteral("member");
        const QString pass = sha256Hex("member-password");
        const QString code = sha256Hex("member-code");
        reg.send(MAGIC_REGISTER, registration(name, pass, armed.inviteCode(0)));
        QVERIFY(reg.await(MAGIC_REGISTER_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        const QString memberId = f.payload.value("user").toObject().value("userId").toString();
        reg.close();

        ProtocolClient member;
        QVERIFY(loginOn(armed.port(), member, name, pass, &f, { {"apoptosis", code}, {"apoptosisOwn", true} }));
        QCOMPARE(f.payload.value("apoptosis").toObject().value("state").toString(), QStringLiteral("code"));
        QCOMPARE(f.payload.value("erased").toInt(-1), 0);
        const QString markBefore = f.payload.value("wipeMark").toString();
        const QStringList passwordKeys = keysOf(f);
        member.collect(400); member.forget();

        for (int i = 0; i < 2; ++i)
            member.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("mine %1").arg(i)}, {"channelId", channel} });
        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("the owner's")}, {"channelId", channel} });
        member.send(MAGIC_DM_KEY_UPLOAD, { {"publicKey", randomHexKey()}, {"signPublicKey", randomB64Key(crypto_sign_PUBLICKEYBYTES)} });
        member.send(MAGIC_UPDATE, { {"displayName", QStringLiteral("Someone Here")} });
        QVERIFY(member.await(MAGIC_UPDATE_RESPONSE, &f));
        const QString byMember = QStringLiteral("{user_id: NumberLong('%1')}").arg(memberId);
        QTRY_COMPARE_WITH_TIMEOUT(armed.mongoCount(armed.messageCollection(), byMember), qint64(2), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(armed.mongoCount(armed.messageCollection(), "{}") >= 3, 5000);
        const qint64 everything = armed.mongoCount(armed.messageCollection(), "{}");

        const QString row = QStringLiteral("SELECT dm_public_key IS NULL, display_name IS NULL FROM users WHERE user_id = %1").arg(memberId);
        QList<QVariantList> before = armed.query(row);
        QCOMPARE(before.size(), 1);
        QCOMPARE(before[0][0].toInt(), 0);
        QCOMPARE(before[0][1].toInt(), 0);

        // The code, typed where the password goes: an ordinary login, the account empty behind it.
        ProtocolClient forced;
        QVERIFY(loginOn(armed.port(), forced, name, code, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("localPurge").toInt(-1), 1);
        QCOMPARE(f.payload.value("erased").toInt(-1), 1);
        QVERIFY(f.payload.value("wipeMark").toString() != markBefore);
        const QString markAfter = f.payload.value("wipeMark").toString();
        // Told what it would have been told before: whoever made someone type it learns nothing here.
        QCOMPARE(f.payload.value("apoptosis").toObject().value("state").toString(), QStringLiteral("code"));
        QCOMPARE(keysOf(f), passwordKeys);
        QVERIFY(f.payload.value("user").toObject().value("displayName").toString().isEmpty());

        // Its other session went, as a revoked one does.
        bool ended = !member.connected();
        for (const Frame& frame : member.collect(1500))
            if (frame.payload.value("error").toString() == QLatin1String("SESSION_REVOKED")
                || frame.payload.value("reason").toString() == QLatin1String("SESSION_REVOKED")) ended = true;
        ended = ended || !member.connected();
        QVERIFY2(ended, "the account's other session outlived the code");

        // What it wrote is gone outright; what others wrote stays. The answer
        // comes before the erase, which then runs: so waited for.
        QTRY_COMPARE_WITH_TIMEOUT(armed.mongoCount(armed.messageCollection(), byMember), qint64(0), 15000);
        QCOMPARE(armed.mongoCount(armed.messageCollection(), "{}"), everything - 2);
        QList<QVariantList> after;
        for (int i = 0; i < 150; ++i) {
            after = armed.query(row);
            if (after.size() == 1 && after[0][0].toInt() == 1 && after[0][1].toInt() == 1) break;
            QTest::qWait(100);
        }
        QCOMPARE(after.size(), 1);
        QCOMPARE(after[0][0].toInt(), 1);
        QCOMPARE(after[0][1].toInt(), 1);
        forced.close();

        // Now it only signs in.
        ProtocolClient again;
        QVERIFY(loginOn(armed.port(), again, name, code, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("localPurge").toInt(-1), 0);
        QCOMPARE(f.payload.value("erased").toInt(-1), 1);
        QCOMPARE(f.payload.value("wipeMark").toString(), markAfter);
        again.close();

        // The password sees the extra sign-in, and may remove it.
        ProtocolClient holder;
        QVERIFY(loginOn(armed.port(), holder, name, pass, &f));
        QCOMPARE(f.payload.value("localPurge").toInt(-1), 0);
        QJsonObject state = f.payload.value("apoptosis").toObject();
        QCOMPARE(state.value("state").toString(), QStringLiteral("extra"));
        QVERIFY(state.value("usedMs").toString().toLongLong() > 0);
        QCOMPARE(f.payload.value("erased").toInt(-1), 1);
        holder.collect(300); holder.forget();
        holder.send(MAGIC_APOPTOSIS_REMOVE, { {"current", code} });
        QVERIFY(holder.await(MAGIC_APOPTOSIS_REMOVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("WRONG_PASSWORD"));
        holder.send(MAGIC_APOPTOSIS_REMOVE, { {"current", pass} });
        QVERIFY(holder.await(MAGIC_APOPTOSIS_REMOVE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("apoptosis").toObject().value("state").toString(), QStringLiteral("none"));
        holder.close();

        ProtocolClient gone;
        QVERIFY(loginOn(armed.port(), gone, name, code, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
        gone.close();

        // The owner's own code erases only the owner's own data: the server stays the owner's.
        const QString ownerCode = sha256Hex("owner-code");
        owner.collect(300); owner.forget();
        owner.send(MAGIC_APOPTOSIS_SET, { {"current", ownerPass}, {"code", ownerCode}, {"own", true} });
        QVERIFY(owner.await(MAGIC_APOPTOSIS_SET_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        ProtocolClient ownerForced;
        QVERIFY(loginOn(armed.port(), ownerForced, QStringLiteral("admin"), ownerCode, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("localPurge").toInt(-1), 1);
        QCOMPARE(f.payload.value("user").toObject().value("role").toString(), QStringLiteral("Owner"));
        QCOMPARE(f.payload.value("permissions").toString(), QString::number(synapsys::model::kAllPermissions));
        QTRY_COMPARE_WITH_TIMEOUT(armed.mongoCount(armed.messageCollection(), "{}"), everything - 3, 15000);
        QVERIFY(armed.serverStillRunning());
    }

    void anArmedLoginTakesAsLongWithACodeAsWithout() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture armed;
        armed.setExtraEnv({ {"SYNAPSYS_APOPTOSIS", "on"}, {"DB_POOL_SIZE", "4"} });
        QString why;
        QVERIFY2(armed.start(&why), qPrintable(why));

        // Two accounts, one with a code and one without.
        auto make = [&](const QString& name, int invite, const QString& code) {
            ProtocolClient c;
            if (!c.open(armed.port(), &why)) return false;
            c.send(MAGIC_REGISTER, registration(name, sha256Hex(name), armed.inviteCode(invite)));
            Frame f;
            if (!c.await(MAGIC_REGISTER_RESPONSE, &f) || f.status != 0) return false;
            c.close();
            ProtocolClient first;
            const QJsonObject extra = code.isEmpty() ? QJsonObject() : QJsonObject{ {"apoptosis", code} };
            return loginOn(armed.port(), first, name, sha256Hex(name), &f, extra) && f.status == 0;
        };
        QVERIFY(make(QStringLiteral("withcode"), 1, sha256Hex("withcode-code")));
        QVERIFY(make(QStringLiteral("without"), 2, QString()));

        // A wrong password, timed: the same two hashes either way, so nothing tells the two apart.
        auto timed = [&](const QString& name) {
            qint64 best = std::numeric_limits<qint64>::max();
            for (int i = 0; i < 2; ++i) {
                ProtocolClient c;
                Frame f;
                QElapsedTimer t;
                if (!c.open(armed.port(), &why)) return qint64(-1);
                t.start();
                c.send(MAGIC_LOGIN, { {"username", name}, {"password", sha256Hex("wrong")} });
                if (!c.await(MAGIC_LOGIN_RESPONSE, &f) || f.payload.value("error").toString() != QLatin1String("CREDENTIALS"))
                    return qint64(-1);
                best = std::min(best, t.elapsed());
            }
            return best;
        };
        const qint64 with = timed(QStringLiteral("withcode"));
        const qint64 without = timed(QStringLiteral("without"));
        qInfo("an armed wrong login: %lld ms with a code, %lld ms without", static_cast<long long>(with),
              static_cast<long long>(without));
        QVERIFY(with > 0 && without > 0);
        const double ratio = double(with) / double(without);
        QVERIFY2(ratio > 0.6 && ratio < 1.6, qPrintable(QStringLiteral("ratio %1").arg(ratio)));
    }

    void aWrongPassphraseKeepsTheServerShut() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        const QByteArray right = fx.passphrase();

        fx.setPassphrase(right + "x");
        QVERIFY(!fx.restart(&why));
        QVERIFY2(fx.serverOutput().contains("Wrong passphrase"), qPrintable(fx.serverOutput()));
        // Nothing listened: the passphrase is checked before the port is opened.
        QVERIFY(!fx.serverOutput().contains("Server listening"));

        fx.setPassphrase(QByteArray());
        QVERIFY(!fx.restart(&why));

        fx.setPassphrase(right);
        QVERIFY2(fx.restart(&why), qPrintable(why));
    }

    /** @brief Sets Second Apoptosis as the console's /second-apoptosis does: its Argon2id hash beside the key file. */
    static bool setSecondApoptosis(const ServerFixture& fx, const QByteArray& code) {
        char hash[crypto_pwhash_STRBYTES] = {};
        if (crypto_pwhash_str(hash, code.constData(), static_cast<unsigned long long>(code.size()),
                              crypto_pwhash_OPSLIMIT_INTERACTIVE, crypto_pwhash_MEMLIMIT_INTERACTIVE) != 0)
            return false;
        QFile f(fx.workingDirectory() + "/second-apoptosis");
        if (!f.open(QIODevice::WriteOnly)) return false;
        f.write(hash);
        f.close();
        return f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    }

    void secondApoptosisAtTheStartPromptDestroysTheKey() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        fx.setExtraEnv({{QStringLiteral("SYNAPSYS_APOPTOSIS"), QStringLiteral("on")}});
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));

        const QByteArray code = QByteArrayLiteral("a console code for this test");
        QVERIFY(setSecondApoptosis(fx, code));
        const QString keyFile = fx.workingDirectory() + "/server.key";
        QVERIFY(QFile::exists(keyFile));

        // Typed at the start prompt: the start ends as a last wrong passphrase
        // ends it, and the key file and the code are gone.
        fx.setPassphrase(code);
        QVERIFY(!fx.restart(&why));
        QVERIFY2(fx.serverOutput().contains("Wrong passphrase"), qPrintable(fx.serverOutput()));
        QVERIFY(!fx.serverOutput().contains("Server listening"));
        QVERIFY(!QFile::exists(keyFile));
        QVERIFY(!QFile::exists(fx.workingDirectory() + "/second-apoptosis"));

        // The next start makes a new key, under which the accounts do not
        // open: it refuses, and leaves no key file to hide that next time.
        fx.setPassphrase(QByteArrayLiteral("a brand new passphrase"));
        QVERIFY(!fx.restart(&why));
        QVERIFY2(fx.serverOutput().contains("sealed under a server key this server does not have"),
                 qPrintable(fx.serverOutput()));
        QVERIFY(!fx.serverOutput().contains("Server listening"));
        QVERIFY(!QFile::exists(keyFile));
    }

    void secondApoptosisDoesNothingWhileOff() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        const QByteArray right = fx.passphrase();

        const QByteArray code = QByteArrayLiteral("a console code for this test");
        QVERIFY(setSecondApoptosis(fx, code));

        // Off, the code is only a wrong passphrase.
        fx.setPassphrase(code);
        QVERIFY(!fx.restart(&why));
        QVERIFY2(fx.serverOutput().contains("Wrong passphrase"), qPrintable(fx.serverOutput()));
        QVERIFY(QFile::exists(fx.workingDirectory() + "/server.key"));

        fx.setPassphrase(right);
        QVERIFY2(fx.restart(&why), qPrintable(why));
    }

    void aPassphraseThatIsAlsoTheCodeStillOpensTheKey() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        fx.setExtraEnv({{QStringLiteral("SYNAPSYS_APOPTOSIS"), QStringLiteral("on")}});
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));

        // The console refuses this pairing; a hash file written by hand must not destroy the key either.
        QVERIFY(setSecondApoptosis(fx, fx.passphrase()));
        QVERIFY2(fx.restart(&why), qPrintable(why));
        QVERIFY(QFile::exists(fx.workingDirectory() + "/server.key"));
        QVERIFY(QFile::exists(fx.workingDirectory() + "/second-apoptosis"));
    }

    void secondApoptosisAtTheStartPromptAlsoDropsBothDatabases() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        fx.setExtraEnv({{QStringLiteral("SYNAPSYS_APOPTOSIS"), QStringLiteral("on")},
                        {QStringLiteral("SECOND_APOPTOSIS_DROP"), QStringLiteral("on")}});
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        if (fx.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");

        // The first start has finished setting up both databases before anything fires.
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(fx.workingDirectory() + "/sealed-text-v2"), 20000);
        QVERIFY(!fx.query(QStringLiteral("SHOW TABLES")).isEmpty());
        const QString mongoThere = QStringLiteral(
            "print(db.adminCommand({listDatabases: 1, nameOnly: true}).databases.some(x => x.name === d.getName()))");
        QCOMPARE(fx.mongoEval(mongoThere), QStringLiteral("true"));

        // Typed at the start prompt: the key, then both databases, and nothing on
        // screen but what a last wrong passphrase says.
        const QByteArray code = QByteArrayLiteral("a console code for this test");
        QVERIFY(setSecondApoptosis(fx, code));
        fx.setPassphrase(code);
        QVERIFY(!fx.restart(&why));
        QVERIFY2(fx.serverOutput().contains("Wrong passphrase"), qPrintable(fx.serverOutput()));
        QVERIFY2(!fx.serverOutput().contains("dropped", Qt::CaseInsensitive), qPrintable(fx.serverOutput()));
        QVERIFY(!QFile::exists(fx.workingDirectory() + "/server.key"));

        QString queryError;
        QVERIFY(fx.query(QStringLiteral("SHOW TABLES"), &queryError).isEmpty());
        QVERIFY2(queryError.isEmpty(), qPrintable(queryError));
        QCOMPARE(fx.mongoEval(mongoThere), QStringLiteral("false"));

        // The schema is kept, so the next start comes up as a new server.
        fx.setPassphrase(QByteArrayLiteral("a brand new passphrase"));
        QVERIFY2(fx.restart(&why), qPrintable(why));
        QVERIFY(!fx.query(QStringLiteral("SHOW TABLES")).isEmpty());
    }

    void anUnknownDropValueStopsTheServer() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture odd;
        odd.setExtraEnv({ {"SECOND_APOPTOSIS_DROP", "maybe"} });
        QString why;
        QVERIFY(!odd.start(&why));
        QVERIFY2(odd.serverOutput().contains("SECOND_APOPTOSIS_DROP must be on or off"), qPrintable(odd.serverOutput()));
    }

    void secondApoptosisNeedsAPrivateFile() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));

        QVERIFY(setSecondApoptosis(fx, QByteArrayLiteral("a console code for this test")));
        QVERIFY(QFile::setPermissions(fx.workingDirectory() + "/second-apoptosis",
                                      QFile::ReadOwner | QFile::WriteOwner | QFile::ReadOther));
        QVERIFY(!fx.restart(&why));
        QVERIFY2(fx.serverOutput().contains("readable by other users"), qPrintable(fx.serverOutput()));
    }

    void aDataKeyInTheEnvMovesIntoTheKeyFile() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        fx.useLegacyDataKey();
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));

        // The key went into the key file and its line out of the .env.
        QFile env(fx.workingDirectory() + "/.env");
        QVERIFY(env.open(QIODevice::ReadOnly));
        const QByteArray envText = env.readAll();
        QVERIFY(!envText.contains("DATA_KEY_B64"));
        QVERIFY(envText.contains("USR_DB_NAME"));
        QVERIFY(QFileInfo::exists(fx.workingDirectory() + "/server.key"));
        QVERIFY(fx.serverOutput().contains("taken out of the .env"));

        // A name sealed under the moved key still opens after a restart under the key file.
        const QString name = QStringLiteral("moved%1").arg(QRandomGenerator::global()->bounded(100000));
        const QString pass = sha256Hex(QStringLiteral("moved key passphrase"));
        {
            ProtocolClient client;
            QVERIFY2(client.open(fx.port(), &why), qPrintable(why));
            QJsonObject request = registration(name, pass, fx.inviteCode(0));
            request["recoveryKey"] = QString::fromLatin1(QByteArray(32, '\x07').toHex());
            client.send(MAGIC_REGISTER, request);
            Frame f;
            QVERIFY(client.await(MAGIC_REGISTER_RESPONSE, &f));
            QCOMPARE(f.status, quint8(0));
        }

        QVERIFY2(fx.restart(&why), qPrintable(why));

        ProtocolClient client;
        QVERIFY2(client.open(fx.port(), &why), qPrintable(why));
        client.send(MAGIC_LOGIN, { {"username", name}, {"password", pass} });
        Frame f;
        QVERIFY(client.await(MAGIC_LOGIN_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("user").toObject().value("username").toString(), name);
    }

    void storedTextFromBeforeIsSealedAtStart() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        if (fx.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");
        // The first start has finished its own sealing before anything is changed under it.
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(fx.workingDirectory() + "/sealed-text-v2"), 20000);

        // As a server before 13a-2 left them: plain strings, a nested one, a list item's history.
        const QString coll = fx.messageCollection();
        QCOMPARE(fx.mongoEval(QStringLiteral(
            "d.getCollection('%1').insertOne({_id: NumberLong('900001'), content: 'old plain words', "
            "invocation: {user: NumberLong('7'), kind: 'command', name: 'roll', args: 'd20 twice'}, deleted: false});"
            "d.getCollection('%1').insertOne({_id: NumberLong('900002'), content: '', deleted: true});"
            "d.list_items.insertOne({_id: NumberLong('900003'), title: 'Buy milk', column: 'todo', "
            "activity: [{kind: 'move', from: 'Todo', to: 'Done', by: NumberLong('7')}, {kind: 'check', by: NumberLong('7')}]});"
            "d.meta.deleteMany({_id: /^sealed-text-v2/}); print('ok')").arg(coll)), QStringLiteral("ok"));
        // And without the server's own note that it is done, as before the update.
        QVERIFY(QFile::remove(fx.workingDirectory() + "/sealed-text-v2"));

        QVERIFY2(fx.restart(&why), qPrintable(why));
        // The port opens before the sealing runs, so wait for it to say it is done.
        QTRY_VERIFY_WITH_TIMEOUT(fx.mongoCount("meta", "{_id: 'sealed-text-v2'}") == 1, 20000);
        QVERIFY2(fx.serverOutput().contains("Stored text sealed to its documents"), qPrintable(fx.serverOutput()));

        const auto count = [&](const QString& c, const QString& filter) { return fx.mongoCount(c, filter); };
        QCOMPARE(count(coll, "{_id: NumberLong('900001'), content: {$type: 'binData'}, "
                             "'invocation.name': {$type: 'binData'}, 'invocation.args': {$type: 'binData'}, "
                             "'invocation.kind': 'command'}"), qint64(1));
        QCOMPARE(count(coll, "{_id: NumberLong('900002'), content: ''}"), qint64(1));
        QCOMPARE(count("list_items", "{_id: NumberLong('900003'), title: {$type: 'binData'}, column: 'todo', "
                                     "'activity.0.from': {$type: 'binData'}, 'activity.0.to': {$type: 'binData'}, "
                                     "'activity.0.kind': 'move', 'activity.1.kind': 'check'}"), qint64(1));

        // Nothing of the words is left in what is stored.
        QCOMPARE(fx.mongoEval(QStringLiteral(
            "print(JSON.stringify(d.getCollection('%1').find({}).toArray()).includes('old plain') "
            "|| JSON.stringify(d.list_items.find({}).toArray()).includes('Buy milk'))").arg(coll)), QStringLiteral("false"));

        // Sealed straight into the format bound to each document.
        QCOMPARE(fx.mongoEval(QStringLiteral(
            "const m = d.getCollection('%1').findOne({_id: NumberLong('900001')}); "
            "const l = d.list_items.findOne({_id: NumberLong('900003')}); "
            "print([m.content.buffer[0], m.invocation.args.buffer[0], l.title.buffer[0], l.activity[0].from.buffer[0]].join(','))")
            .arg(coll)), QStringLiteral("2,2,2,2"));
    }

    void aFieldLeftUnsealedIsDoneAgainAtTheNextStart() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        if (fx.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");
        // The first start has finished its own sealing before anything is changed under it.
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(fx.workingDirectory() + "/sealed-text-v2"), 20000);

        // As a start killed between sealing a field and noticing a value it missed: the field
        // is marked done, a plain value is still in it, and the whole is not marked done.
        const QString coll = fx.messageCollection();
        QCOMPARE(fx.mongoEval(QStringLiteral(
            "d.getCollection('%1').insertOne({_id: NumberLong('900011'), content: 'missed words', deleted: false});"
            "d.meta.deleteMany({_id: /^sealed-text-v2/});"
            "d.meta.insertOne({_id: 'sealed-text-v2:%1.content'}); print('ok')").arg(coll)), QStringLiteral("ok"));
        QVERIFY(QFile::remove(fx.workingDirectory() + "/sealed-text-v2"));

        QVERIFY2(fx.restart(&why), qPrintable(why));
        QTRY_VERIFY_WITH_TIMEOUT(fx.serverOutput().contains("not sealed to their documents yet"), 20000);
        QCOMPARE(fx.mongoCount("meta", "{_id: 'sealed-text-v2'}"), qint64(0));
        QCOMPARE(fx.mongoCount("meta", QStringLiteral("{_id: 'sealed-text-v2:%1.content'}").arg(coll)), qint64(0));

        // The next start does that field again, and only then is the whole done.
        QVERIFY2(fx.restart(&why), qPrintable(why));
        QTRY_VERIFY_WITH_TIMEOUT(fx.mongoCount("meta", "{_id: 'sealed-text-v2'}") == 1, 20000);
        QCOMPARE(fx.mongoEval(QStringLiteral(
            "print(d.getCollection('%1').findOne({_id: NumberLong('900011')}).content.buffer[0])").arg(coll)),
                 QStringLiteral("2"));
        QVERIFY(QFile::exists(fx.workingDirectory() + "/sealed-text-v2"));
    }

    void aDeletedMarkerDoesNotGetPlainTextSealed() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        if (fx.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(fx.workingDirectory() + "/sealed-text-v2"), 20000);

        // Someone with the database but not the server's files: the marker deleted, and
        // plain words written where sealed ones belong, hoping the next start seals them.
        const QString coll = fx.messageCollection();
        QCOMPARE(fx.mongoEval(QStringLiteral(
            "d.meta.deleteMany({_id: /^sealed-text-v2/});"
            "d.getCollection('%1').insertOne({_id: NumberLong('900021'), content: 'forged words', deleted: false});"
            "print('ok')").arg(coll)), QStringLiteral("ok"));

        QVERIFY2(fx.restart(&why), qPrintable(why));
        QTRY_VERIFY_WITH_TIMEOUT(fx.serverOutput().contains("changed from outside the server"), 20000);
        QVERIFY(!fx.serverOutput().contains("Stored text sealed to its documents"));
        QCOMPARE(fx.mongoCount(coll, "{_id: NumberLong('900021'), content: 'forged words'}"), qint64(1));
        QCOMPARE(fx.mongoCount("meta", "{_id: 'sealed-text-v2'}"), qint64(1));
    }

    void registerCreatesAnAccount() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        QJsonObject request = registration(userA_, passA_, server_.inviteCode(0), &verifiersA_, &saltA_);
        request["recoveryKey"] = QString::fromLatin1(QByteArray(32, '\x07').toHex());
        client.send(MAGIC_REGISTER, request);

        Frame f;
        QVERIFY(client.await(MAGIC_REGISTER_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        accountA_ = f.payload.value("accountId").toString();
        QVERIFY(!accountA_.isEmpty());

        const QJsonObject user = f.payload.value("user").toObject();
        QCOMPARE(user.value("username").toString(), userA_);
        idA_ = user.value("userId").toString();
        QVERIFY(idA_.toULongLong() != 0);

        // The codes were made by the client, and the server never knew them.
        QVERIFY2(!f.payload.contains("backupCodes"), "the server answered with backup codes it should never have had");

        // The record must name the avatar, not carry it - that is the whole
        // point of the roster change.
        QVERIFY(user.contains("avatarHash"));
    }

    void registerRefusesADuplicateUsername() {
        REQUIRE_SERVER();
        QVERIFY2(!userA_.isEmpty() && !accountA_.isEmpty(), "registration case must run first");

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(MAGIC_REGISTER, registration(userA_, passA_, server_.inviteCode(1)));

        Frame f;
        QVERIFY(client.await(MAGIC_REGISTER_RESPONSE, &f));
        QVERIFY(f.status != 0);
    }

    void registerRefusesAReusedInviteCode() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        // Code 0 was consumed by the successful registration above.
        client.send(MAGIC_REGISTER, registration(QStringLiteral("reuse%1").arg(QDateTime::currentMSecsSinceEpoch()),
                                                 sha256Hex("whatever"), server_.inviteCode(0)));

        Frame f;
        QVERIFY(client.await(MAGIC_REGISTER_RESPONSE, &f));
        QVERIFY(f.status != 0);
    }

    void registerCreatesTheSecondAccount() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        QJsonObject request = registration(userB_, passB_, server_.inviteCode(2));
        request["recoveryKey"] = QString::fromLatin1(QByteArray(32, '\x09').toHex());
        client.send(MAGIC_REGISTER, request);

        Frame f;
        QVERIFY(client.await(MAGIC_REGISTER_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        accountB_ = f.payload.value("accountId").toString();
        idB_      = f.payload.value("user").toObject().value("userId").toString();
        QVERIFY(!accountB_.isEmpty());
        QVERIFY(idB_.toULongLong() != 0);
    }

    // --- MAGIC_LOGIN / MAGIC_LOGIN_RESPONSE ---

    void loginRejectsAWrongPassword() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(MAGIC_LOGIN, { {"username", userA_}, {"password", sha256Hex("not it")} });

        Frame f;
        QVERIFY(client.await(MAGIC_LOGIN_RESPONSE, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
    }

    void loginRejectsAnUnknownUser() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(MAGIC_LOGIN, { {"username", QStringLiteral("nosuchuser")}, {"password", sha256Hex("x")} });

        // The same answer as a wrong password: telling the two apart is what
        // an attacker enumerating usernames is after.
        Frame f;
        QVERIFY(client.await(MAGIC_LOGIN_RESPONSE, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
    }

    void loginSucceedsAndCarriesTheChannelTree() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame f;
        QVERIFY(login(client, userA_, passA_, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(f.payload.contains("channels"));

        // The fixture points the server at FakeKlipy, so search is on.
        QCOMPARE(f.payload.value("gifSearch").toBool(), true);

        const QJsonObject user = f.payload.value("user").toObject();
        QCOMPARE(user.value("username").toString(), userA_);

        // Own record, so the image comes inline as well as the hash.
        QVERIFY(user.contains("profilePicture"));
        QVERIFY(user.contains("avatarHash"));
    }

    // --- The message of the day, MAGIC_USER_LIST_UPDATE, MAGIC_USER_LIST_DELTA ---

    void loginCarriesTheMotdAndIsFollowedByTheRoster() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame session;
        QVERIFY(login(client, userA_, passA_, &session));

        // In the login answer, as written: the client shows it under the
        // server's name, which says where it is from.
        const QString motd = session.payload.value("motd").toString();
        QVERIFY(motd.contains(QStringLiteral("test server")));
        QVERIFY(!motd.startsWith(QStringLiteral("[SERVER]")));

        Frame roster;
        QVERIFY(client.await(MAGIC_USER_LIST_UPDATE, &roster));
        QVERIFY(roster.payload.contains("activeUsers"));
        QVERIFY(roster.payload.contains("inactiveUsers"));

        // Names the avatar rather than shipping it. This is the property the
        // whole of #6 rests on, and nothing else asserts it against a server.
        bool sawSelf = false;
        for (const QJsonValue& v : roster.payload.value("activeUsers").toArray()) {
            const QJsonObject u = v.toObject();
            QVERIFY2(!u.contains("profilePicture"),
                     "roster carried a full avatar; it is supposed to carry a hash");
            QVERIFY(u.contains("avatarHash"));
            if (u.value("username").toString() == userA_) sawSelf = true;
        }
        QVERIFY2(sawSelf, "the roster did not list the user who just logged in");
    }

    void aSecondLoginReachesTheFirstAsAChange() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(a.awaitRosterChange());
        a.collect(1500);
        a.forget();

        ProtocolClient b;
        QVERIFY(login(b, userB_, passB_, &ignored));

        // Not a whole roster, and not an announcement of its own: the one
        // entry that changed, listed among the connected.
        Frame change;
        QVERIFY2(a.await(MAGIC_USER_LIST_DELTA, &change), "the first client was never told about the second");
        bool online = false;
        for (const QJsonValue& v : change.payload.value("changed").toArray())
            if (v.toObject().value("username").toString() == userB_) online = v.toObject().value("online").toBool();
        QVERIFY2(online, "the change did not list the second account among the connected");
        QVERIFY(!a.sawAny(MAGIC_USER_LIST_UPDATE));
        QVERIFY(!a.sawAny(MAGIC_USER_STATUS_UPDATE));
        QVERIFY(awaitRosterShowing(a, userB_, QStringLiteral("online")));

        // And the way back.
        b.close();
        QVERIFY2(awaitRosterShowing(a, userB_, QStringLiteral("offline")), "the second account's leaving never reached the first");
    }

    // --- MAGIC_AVATAR_REQUEST / MAGIC_AVATAR_RESPONSE ---

    void avatarsAreFetchedByHash() {
        REQUIRE_SERVER();

        ProtocolClient client, other;
        Frame session;
        QVERIFY(login(client, userA_, passA_, &session));
        QVERIFY(login(other, userB_, passB_, &session));

        // Nobody is given a picture: one of their own, then fetched by its hash.
        client.collect(200); client.forget();
        const QString png = QStringLiteral(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8DwHwAFBQIAX8jx0gAAAABJRU5ErkJggg==");
        client.send(MAGIC_UPDATE, { {"avatar", png} });
        Frame updated;
        QVERIFY(client.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.status, quint8(0));
        const QString hash = updated.payload.value("user").toObject().value("avatarHash").toString();
        QVERIFY(!hash.isEmpty());

        other.collect(300); other.forget();
        other.send(MAGIC_AVATAR_REQUEST, { {"hashes", QJsonArray{ hash }} });
        Frame f;
        QVERIFY(other.await(MAGIC_AVATAR_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        const QJsonObject avatars = f.payload.value("avatars").toObject();
        QVERIFY2(avatars.contains(hash), "the server did not return the avatar it had just named");

        // Content addressed: what came back must hash to what was asked for.
        const QString image = avatars.value(hash).toString();
        QCOMPARE(QString::fromLatin1(
                     QCryptographicHash::hash(image.toUtf8(), QCryptographicHash::Sha256).toHex()),
                 hash);

        // As it was: no picture.
        client.collect(200); client.forget();
        client.send(MAGIC_UPDATE, { {"clearAvatar", true} });
        QVERIFY(client.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.status, quint8(0));
    }

    void aPictureRemovedLeavesNone() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame updated;
        QVERIFY(login(a, userA_, passA_, &updated));
        a.collect(200); a.forget();

        // A picture of their own, a one-pixel PNG, then none: the client makes one of the initial.
        const QString png = QStringLiteral(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8DwHwAFBQIAX8jx0gAAAABJRU5ErkJggg==");

        a.send(MAGIC_UPDATE, { {"avatar", png} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.status, quint8(0));
        QVERIFY(!updated.payload.value("user").toObject().value("avatarHash").toString().isEmpty());
        a.collect(200); a.forget();

        a.send(MAGIC_UPDATE, { {"clearAvatar", true} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.status, quint8(0));
        QVERIFY(updated.payload.value("user").toObject().value("avatarHash").toString().isEmpty());
        QVERIFY(updated.payload.value("user").toObject().value("profilePicture").toString().isEmpty());
    }

    void unknownAvatarHashesAreSimplyAbsent() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame session;
        QVERIFY(login(client, userA_, passA_, &session));

        const QString nobodys = QString(64, QLatin1Char('a'));
        client.send(MAGIC_AVATAR_REQUEST, { {"hashes", QJsonArray{ nobodys }} });

        Frame f;
        QVERIFY(client.await(MAGIC_AVATAR_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY2(!f.payload.value("avatars").toObject().contains(nobodys),
                 "the server invented an avatar for a hash nobody has");
    }

    void malformedAvatarHashesAreIgnored() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame session;
        QVERIFY(login(client, userA_, passA_, &session));

        client.send(MAGIC_AVATAR_REQUEST, {
            {"hashes", QJsonArray{ QStringLiteral("../../etc/passwd"), QStringLiteral("' OR 1=1 --"), QString() }}
        });

        Frame f;
        QVERIFY(client.await(MAGIC_AVATAR_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(f.payload.value("avatars").toObject().isEmpty());
    }

    // --- MAGIC_UPDATE / MAGIC_UPDATE_RESPONSE ---

    void profileUpdateRenamesAndIsBroadcast() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        const QString renamed = userA_ + QStringLiteral("_renamed");
        a.send(MAGIC_UPDATE, { {"username", renamed} });

        Frame f;
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("user").toObject().value("username").toString(), renamed);

        // Everyone else's copy has to catch up without a reconnect.
        Frame roster;
        QVERIFY2(awaitRosterWhere(b, [&](const QJsonObject& r) {
                     for (const QJsonValue& v : r.value("activeUsers").toArray())
                         if (v.toObject().value("username").toString() == renamed) return true;
                     return false;
                 }, &roster),
                 "the other client was never sent a roster with the new username");

        userA_ = renamed;
    }

    void profileUpdateCarriesABioAndABanner() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        // A one-pixel PNG: the server re-encodes it, so only the shape matters.
        static const QString png = QStringLiteral(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg==");

        a.send(MAGIC_UPDATE, { {"bio", QStringLiteral("  hello\x01 there  ")}, {"banner", png} });
        Frame updated;
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.status, quint8(0));
        const QJsonObject me = updated.payload.value("user").toObject();

        // Trimmed and stripped of control characters.
        QCOMPARE(me.value("bio").toString(), QStringLiteral("hello there"));
        const QString bannerHash = me.value("bannerHash").toString();
        QCOMPARE(bannerHash.size(), 64);

        // The roster carries both to everyone, and the banner comes through
        // the avatar fetch like any other picture.
        Frame roster;
        QVERIFY2(awaitRosterWhere(b, [&](const QJsonObject& r) {
                     return activeEntry(r, idA_).value("bio").toString() == QLatin1String("hello there");
                 }, &roster), "Bob was never sent a roster with Alice's bio");
        QCOMPARE(activeEntry(roster.payload, idA_).value("bannerHash").toString(), bannerHash);

        b.collect(200); b.forget();
        b.send(MAGIC_AVATAR_REQUEST, { {"hashes", QJsonArray{ bannerHash }} });
        Frame pictures;
        QVERIFY(b.await(MAGIC_AVATAR_RESPONSE, &pictures));
        QVERIFY2(!pictures.payload.value("avatars").toObject().value(bannerHash).toString().isEmpty(),
                 "the banner did not come back by its hash");

        // Too long is refused; junk is not a banner; removal empties the hash.
        a.send(MAGIC_UPDATE, { {"bio", QString(synapsys::model::User::kBioMaxLength + 1, QLatin1Char('x'))} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("BIO_TOO_LONG"));

        a.send(MAGIC_UPDATE, { {"banner", QStringLiteral("bm90IGEgcG5n")} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("BANNER_INVALID"));

        a.send(MAGIC_UPDATE, { {"clearBanner", true}, {"bio", QString()} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.status, quint8(0));
        QVERIFY(updated.payload.value("user").toObject().value("bannerHash").toString().isEmpty());
        QVERIFY(updated.payload.value("user").toObject().value("bio").toString().isEmpty());
    }

    void profileUpdateCarriesACustomStatus() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        // One line: breaks and other control characters become spaces, runs of them one.
        a.send(MAGIC_UPDATE, { {"customStatus", QStringLiteral("  out\n\tfor \x01 lunch  ")} });
        Frame updated;
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.status, quint8(0));
        QCOMPARE(updated.payload.value("user").toObject().value("customStatus").toString(), QStringLiteral("out for lunch"));

        Frame roster;
        QVERIFY2(awaitRosterWhere(b, [&](const QJsonObject& r) {
                     return activeEntry(r, idA_).value("customStatus").toString() == QLatin1String("out for lunch");
                 }, &roster), "Bob was never sent a roster with Alice's status");

        // An update without the key leaves it; too long is refused; empty clears it.
        a.send(MAGIC_UPDATE, { {"bio", QStringLiteral("unrelated")} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.payload.value("user").toObject().value("customStatus").toString(), QStringLiteral("out for lunch"));

        a.send(MAGIC_UPDATE, { {"customStatus", QString(synapsys::model::User::kStatusMaxLength + 1, QLatin1Char('x'))} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("STATUS_TOO_LONG"));

        a.send(MAGIC_UPDATE, { {"customStatus", QString()}, {"bio", QString()} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.status, quint8(0));
        QVERIFY(updated.payload.value("user").toObject().value("customStatus").toString().isEmpty());
    }

    void profileUpdateCarriesADisplayName() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame updated;
        QVERIFY(login(a, userA_, passA_, &updated));
        QVERIFY(login(b, userB_, passB_, &updated));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        // One line, nothing invisible: breaks become spaces, a zero-width space goes.
        a.send(MAGIC_UPDATE, { {"displayName", QStringLiteral("  Alice \n of  the\u200B Lab  ")} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.status, quint8(0));
        QCOMPARE(updated.payload.value("user").toObject().value("displayName").toString(), QStringLiteral("Alice of the Lab"));

        Frame roster;
        QVERIFY2(awaitRosterWhere(b, [&](const QJsonObject& r) {
                     return activeEntry(r, idA_).value("displayName").toString() == QLatin1String("Alice of the Lab");
                 }, &roster), "Bob was never sent a roster with Alice's display name");

        // Kept sealed, like the username beside it.
        QString why;
        const auto rows = server_.query(QStringLiteral("SELECT display_name FROM users WHERE user_id = %1").arg(idA_.toULongLong()), &why);
        QVERIFY2(!rows.isEmpty(), qPrintable(why));
        const QString stored = rows.first().value(0).toString();
        QVERIFY(!stored.isEmpty());
        QVERIFY2(!stored.contains(QStringLiteral("Alice")), "the display name is stored in the clear");

        // Never another member's username, whatever the case, spacing or look-alike letters; one's own is fine.
        const QString lookAlike = QString::fromUcs4(U"\u0299\u1D0F\u0299 ") + userB_.mid(3);
        a.send(MAGIC_UPDATE, { {"displayName", lookAlike} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("DISPLAY_NAME_TAKEN"));

        // Nor a name mixing Latin letters with another script's look-alikes.
        a.send(MAGIC_UPDATE, { {"displayName", QStringLiteral("B\u041EB ") + userB_.mid(3)} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("DISPLAY_NAME_INVALID"));

        a.send(MAGIC_UPDATE, { {"displayName", userA_.toUpper()} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.status, quint8(0));

        // Never what a mention of everyone reads as; never too long; always text.
        for (const QString& name : { QStringLiteral("@everyone"), QStringLiteral("H E R E"), QStringLiteral("...") }) {
            a.send(MAGIC_UPDATE, { {"displayName", name} });
            QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
            QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("DISPLAY_NAME_INVALID"));
        }

        a.send(MAGIC_UPDATE, { {"displayName", QString(synapsys::model::User::kDisplayNameMaxLength + 1, QLatin1Char('x'))} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("DISPLAY_NAME_TOO_LONG"));

        a.send(MAGIC_UPDATE, { {"displayName", 42} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // Without the key it stays; empty clears it.
        a.send(MAGIC_UPDATE, { {"bio", QStringLiteral("unrelated")} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.payload.value("user").toObject().value("displayName").toString(), userA_.toUpper());

        a.send(MAGIC_UPDATE, { {"displayName", QString()}, {"bio", QString()} });
        QVERIFY(a.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.status, quint8(0));
        QVERIFY(updated.payload.value("user").toObject().value("displayName").toString().isEmpty());
        QVERIFY(server_.query(QStringLiteral("SELECT 1 FROM users WHERE user_id = %1 AND display_name IS NULL").arg(idA_.toULongLong()), &why).size() == 1);
    }

    void profileUpdateRefusesAnOversizedAvatar() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(300); client.forget();

        client.send(MAGIC_UPDATE, { {"avatar", QString(300 * 1024, QLatin1Char('A'))} });

        Frame f;
        QVERIFY(client.await(MAGIC_UPDATE_RESPONSE, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("AVATAR_TOO_LARGE"));
    }

    void profileUpdateRefusesAWrongCurrentPassword() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(300); client.forget();

        client.send(MAGIC_UPDATE, {
            {"current", sha256Hex("definitely not the password")},
            {"new", sha256Hex("a new one")}
        });

        Frame f;
        QVERIFY(client.await(MAGIC_UPDATE_RESPONSE, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("WRONG_PASSWORD"));
    }

    // --- The bootstrapped owner, before anything needs a role granted ---

    void theBootstrappedOwnerMustSetAPasswordFirst() {
        REQUIRE_SERVER();

        // The server created the owner on its first run. Without a terminal
        // it writes the one-time password to a file only its user can read,
        // and only says where: never to its output, which a service manager
        // or a container would keep.
        static const QRegularExpression pattern(QStringLiteral("one-time password: ([A-Z2-7-]+)"));
        QVERIFY2(!pattern.match(server_.serverOutput()).hasMatch(), "the owner's one-time password reached the server output");

        const QRegularExpressionMatch m = pattern.match(server_.operatorSecrets());
        QVERIFY2(m.hasMatch(), "no owner one-time password in console-secrets.txt");

        const QFile::Permissions others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup
                                          | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther;
        QVERIFY2(!(server_.operatorSecretsPermissions() & others), "console-secrets.txt is readable by others");
        const QString oneTime = m.captured(1);

        // What the owner logs in with is the credential of LoginCredential.h,
        // bound to this server's key, not the SHA-256 of the password, which
        // any server it was ever sent to could have used elsewhere.
        ProtocolClient owner;
        QString error;
        QVERIFY2(owner.open(server_.port(), &error), qPrintable(error));
        const QString salt = loginSaltOf(owner, QStringLiteral("admin"));
        QVERIFY2(synapsys::auth::isLoginSalt(salt), "no login salt for the owner");
        const QString credential = synapsys::auth::loginCredential(oneTime, salt, owner.serverIdentityKey());

        {
            ProtocolClient old;
            Frame refused;
            QVERIFY(this->login(old, QStringLiteral("admin"), sha256Hex(oneTime), &refused));
            QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
        }

        owner.send(MAGIC_LOGIN, { {"username", QStringLiteral("admin")}, {"password", credential} });
        Frame login;
        QVERIFY(owner.await(MAGIC_LOGIN_RESPONSE, &login));
        QCOMPARE(login.status, quint8(0));

        // Told back, for the password checks a session makes later.
        QCOMPARE(login.payload.value("loginSalt").toString(), salt);
        QVERIFY2(login.payload.value("user").toObject().value("mustChangePassword").toBool(),
                 "the owner was not told to change its password");
        QCOMPARE(login.payload.value("user").toObject().value("role").toString(), QStringLiteral("Owner"));

        // The owner role is held, and it is everything.
        const QJsonArray held = login.payload.value("user").toObject().value("roles").toArray();
        QVERIFY(held.contains(QJsonValue(QString::number(synapsys::model::kOwnerRoleId))));
        QCOMPARE(login.payload.value("permissions").toString(), QString::number(synapsys::model::kAllPermissions));
        QCOMPARE(roleIdNamed(login.payload, QStringLiteral("Owner")), QString::number(synapsys::model::kOwnerRoleId));
        ownerId_ = login.payload.value("user").toObject().value("userId").toString();
        QVERIFY(!ownerId_.isEmpty());
        owner.collect(400); owner.forget();

        // Nothing else works yet.
        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("hello there")}, {"channelId", QStringLiteral("1")} });
        Frame refused;
        QVERIFY2(owner.await(MAGIC_ERROR, &refused), "the owner was allowed to chat before setting a password");
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("PASSWORD_CHANGE_REQUIRED"));

        // Choosing a password clears the requirement.
        owner.send(MAGIC_UPDATE, { {"current", credential}, {"new", sha256Hex("owner-chose-this")} });
        Frame updated;
        QVERIFY(owner.await(MAGIC_UPDATE_RESPONSE, &updated));
        QCOMPARE(updated.status, quint8(0));
        QVERIFY(!updated.payload.value("user").toObject().value("mustChangePassword").toBool());
        ownerPass_ = sha256Hex("owner-chose-this");
        owner.collect(300); owner.forget();

        owner.send(MAGIC_TYPING_START, { {"channelId", QStringLiteral("1")} });
        for (const Frame& f : owner.collect(500))
            QVERIFY2(!(f.magic == MAGIC_ERROR && f.payload.value("error").toString() == QLatin1String("PASSWORD_CHANGE_REQUIRED")),
                     "still gated after the password was set");
    }

    // --- MAGIC_CHANNEL_UPDATE / MAGIC_CHANNEL_RESPONSE ---


    void theOwnerStartsWithTheCrown() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        // The only account given a picture: the owner's, made with it.
        ProtocolClient owner;
        Frame session;
        QVERIFY(loginOwner(owner, &session));
        QVERIFY2(!session.payload.value("user").toObject().value("avatarHash").toString().isEmpty(), "the owner was not given the crown");
    }
    void channelBatchIsRefusedForAMember() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(400); client.forget();

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Nope"}, {"client_id", "temp-cat-0"} });
        client.send(MAGIC_CHANNEL_UPDATE, { {"ops", ops} });

        // The client hides channel management from members; the server is
        // where that has to hold.
        Frame f;
        QVERIFY(client.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
    }

    void channelBatchCreatesACategoryAndChannel() {
        REQUIRE_SERVER();

        // Alice becomes an administrator the way a client would make her one.
        QString why;
        QVERIFY2(changeRole(idA_, QStringLiteral("Administrator"), true, &why), qPrintable(why));

        // Someone who only completed the handshake, and a member who logged in.
        ProtocolClient stranger;
        QString error;
        QVERIFY2(stranger.open(server_.port(), &error), qPrintable(error));

        ProtocolClient client, member;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        QVERIFY(login(member, userB_, passB_, &ignored));
        client.collect(400); client.forget();
        member.collect(400); member.forget();
        stranger.collect(200); stranger.forget();

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Test Category"}, {"client_id", "temp-cat-1"} });
        ops.append(QJsonObject{ {"type", "create_channel"},  {"name", "test-channel"},
                                {"client_id", "temp-ch-1"},  {"category_id", "temp-cat-1"} });

        client.send(MAGIC_CHANNEL_UPDATE, { {"ops", ops} });

        Frame f;
        QVERIFY(client.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY2(f.payload.value("success").toBool(),
                 qPrintable(f.payload.value("error").toString()));

        // The response maps the client's temporary ids onto real ones, which is
        // how the tree stops being provisional.
        const QJsonObject mappings = f.payload.value("mappings").toObject();
        if (mappings.contains("temp-ch-1")) channelId_ = mappings.value("temp-ch-1").toString();
        QVERIFY2(!channelId_.isEmpty(), "no real id came back for the created channel");

        // Every logged-in client, the creator included, gets the new tree with
        // the channel's key, so nothing is ever encrypted without it.
        auto keyIn = [this](const Frame& tree) {
            for (const QJsonValue& cat : tree.payload.value("channels").toArray())
                for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                    if (ch.toObject().value("id").toString() == channelId_)
                        return ch.toObject().value("key").toString();
            return QString();
        };

        Frame creatorTree, memberTree;
        QVERIFY2(client.await(MAGIC_CHANNEL_STRUCTURE, &creatorTree), "the creator never got the new tree");
        QVERIFY2(member.await(MAGIC_CHANNEL_STRUCTURE, &memberTree), "a member never got the new tree");
        QVERIFY2(!keyIn(creatorTree).isEmpty(), "the new channel came without its key");
        QCOMPARE(keyIn(memberTree), keyIn(creatorTree));

        for (const Frame& f : stranger.collect(1000))
            QVERIFY2(f.magic != MAGIC_CHANNEL_STRUCTURE, "channel keys went to a connection that never logged in");
    }

    void channelBatchRejectsAnUnknownOperation() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(400); client.forget();

        client.send(MAGIC_CHANNEL_UPDATE, {
            {"ops", QJsonArray{ QJsonObject{ {"type", "detonate"}, {"name", "boom"} } }}
        });

        Frame f;
        QVERIFY(client.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY(!f.payload.value("success").toBool());

        // Back to a member, so nothing after this runs with more than it had.
        QString why;
        QVERIFY2(changeRole(idA_, QStringLiteral("Administrator"), false, &why), qPrintable(why));
    }

    void deletingAChannelTakesItsMessagesAndFilesWithIt() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        if (server_.mongoCount(server_.messageCollection(), "{}") < 0) QSKIP("mongosh is not available to look");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(400); owner.forget();

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Doomed"}, {"client_id", "temp-cat-d"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "doomed-one"}, {"client_id", "temp-ch-d1"}, {"category_id", "temp-cat-d"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "doomed-two"}, {"client_id", "temp-ch-d2"}, {"category_id", "temp-cat-d"} });

        owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", ops} });
        QVERIFY(owner.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-cat-d").toString();
        const QString one = ids.value("temp-ch-d1").toString(), two = ids.value("temp-ch-d2").toString();
        owner.collect(400); owner.forget();

        // A file on a message in one channel, plain messages in both.
        QString error;
        const QString file = uploadBlob(owner, randomBlob(4096), QString(), &error);
        QVERIFY2(!file.isEmpty(), qPrintable(error));

        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("<img:...>kept?")}, {"channelId", one}, {"attachments", QJsonArray{ file }} });
        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("first")}, {"channelId", one} });
        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("second")}, {"channelId", two} });
        owner.collect(800);
        const QString inEither = QStringLiteral("{channelId: {$in: ['%1', '%2']}}").arg(one, two);
        QCOMPARE(server_.mongoCount(server_.messageCollection(), inEither), 3);
        QCOMPARE(server_.mongoCount("attachments", QStringLiteral("{_id: '%1'}").arg(file)), 1);

        // Deleting one channel takes its own messages and nothing else.
        owner.forget();
        owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_channel"}, {"id", one} } }} });
        QVERIFY(owner.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QCOMPARE(server_.mongoCount(server_.messageCollection(), QStringLiteral("{channelId: '%1'}").arg(one)), 0);
        QCOMPARE(server_.mongoCount("attachments", QStringLiteral("{_id: '%1'}").arg(file)), 0);
        QCOMPARE(server_.mongoCount("attachment_chunks", QStringLiteral("{attachmentId: '%1'}").arg(file)), 0);
        QCOMPARE(server_.mongoCount(server_.messageCollection(), QStringLiteral("{channelId: '%1'}").arg(two)), 1);

        // Deleting the category takes every channel left in it, and theirs.
        owner.collect(400); owner.forget();
        owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QCOMPARE(server_.mongoCount(server_.messageCollection(), inEither), 0);
        QCOMPARE(server_.mongoCount("channels", QStringLiteral("{_id: {$in: [NumberLong('%1'), NumberLong('%2')]}}").arg(one, two)), 0);
    }

    void theFirstChannelIsLikeAnyOther() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner;
        Frame login;
        QVERIFY(loginOwner(owner, &login));
        owner.collect(400); owner.forget();

        // Made once, on the first start, and marked so it is not made again.
        QCOMPARE(server_.mongoCount("meta", QStringLiteral("{_id: 'structure'}")), 1);
        QCOMPARE(server_.mongoCount("channels", QStringLiteral("{isDefault: {$exists: true}}")), 0);

        QString channel, category;
        for (const QJsonValue& cat : login.payload.value("channels").toArray())
            for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                if (ch.toObject().value("name").toString() == QLatin1String("General")) {
                    channel = ch.toObject().value("id").toString();
                    category = cat.toObject().value("id").toString();
                }
        QVERIFY2(!channel.isEmpty(), "no General channel in the tree");

        // There is no default to set any more.
        Frame f;
        owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "set_default_channel"}, {"id", channel} } }} });
        QVERIFY(owner.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY(!f.payload.value("success").toBool());
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // And it goes like any other, with the category that holds it.
        owner.collect(400); owner.forget();
        owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QCOMPARE(server_.mongoCount("channels", QStringLiteral("{_id: NumberLong('%1')}").arg(channel)), 0);
    }

    void channelsHaveAKindThatDecidesWhatTheyHold() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(400); owner.forget();

        // A name that is no kind, the wrong shape: the whole batch is refused, its category with it.
        for (const QJsonValue& bad : { QJsonValue(QStringLiteral("bogus")), QJsonValue(3), QJsonValue(QString()) }) {
            QJsonArray ops;
            ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Kinds refused"}, {"client_id", "temp-kr"} });
            ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "nope"}, {"client_id", "temp-kn"},
                                    {"category_id", "temp-kr"}, {"channel_type", bad} });

            QVERIFY(channelBatch(owner, ops, &f));
            QVERIFY(!f.payload.value("success").toBool());
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        }
        QCOMPARE(server_.mongoCount("categories", QStringLiteral("{name: 'Kinds refused'}")), 0);

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Kinds"}, {"client_id", "temp-k"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "plain"}, {"client_id", "temp-kt"}, {"category_id", "temp-k"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "talk"}, {"client_id", "temp-kv"}, {"category_id", "temp-k"},
                                {"channel_type", "voice"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "stage"}, {"client_id", "temp-ks"}, {"category_id", "temp-k"},
                                {"channel_type", "streaming"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "pages"}, {"client_id", "temp-kd"}, {"category_id", "temp-k"},
                                {"channel_type", "docs"} });

        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-k").toString();
        const QString plain = ids.value("temp-kt").toString(), talk = ids.value("temp-kv").toString(),
                      stage = ids.value("temp-ks").toString(), pages = ids.value("temp-kd").toString();
        owner.collect(400); owner.forget();

        // Kept with the channel, text when none was named.
        const auto stored = [this](const QString& id, const char* type) {
            return server_.mongoCount("channels", QStringLiteral("{_id: NumberLong('%1'), type: '%2'}").arg(id, QLatin1String(type)));
        };

        QCOMPARE(stored(plain, "text"), 1);
        QCOMPARE(stored(talk, "voice"), 1);
        QCOMPARE(stored(stage, "streaming"), 1);

        // Everyone gets each one's kind with the tree, and what they may do
        // there: nothing to do with messages where there are none.
        ProtocolClient member;
        Frame login;
        QVERIFY(this->login(member, userB_, passB_, &login));

        QHash<QString, QJsonObject> seen;
        for (const QJsonValue& cat : login.payload.value("channels").toArray())
            for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                seen.insert(ch.toObject().value("id").toString(), ch.toObject());

        QCOMPARE(seen.value(plain).value("type").toString(), QStringLiteral("text"));
        QCOMPARE(seen.value(talk).value("type").toString(), QStringLiteral("voice"));
        QCOMPARE(seen.value(stage).value("type").toString(), QStringLiteral("streaming"));

        const auto perms = [&seen](const QString& id) { return seen.value(id).value("permissions").toString().toULongLong(); };
        QVERIFY(perms(plain) & SendMessages);
        QVERIFY(!(perms(plain) & kContentPermissions));
        // A voice channel keeps a chat below its rooms, a streaming channel one beside its streams; docs hold pages, no messages.
        QVERIFY(perms(talk) & (ViewChannel | SendMessages));
        QVERIFY(perms(stage) & (ViewChannel | SendMessages));
        QVERIFY(perms(pages) & ViewChannel);

        // Not even the owner, whose Administrator would allow anything.
        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("anyone there?")}, {"channelId", pages} });
        QVERIFY(owner.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        owner.collect(300);
        QCOMPARE(server_.mongoCount(server_.messageCollection(), QStringLiteral("{channelId: '%1'}").arg(pages)), 0);

        // Nor are messages moved into one.
        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("said in text")}, {"channelId", plain} });
        QVERIFY(owner.await(MAGIC_CHAT_MESSAGE, &f));
        const QString said = f.payload.value("message").toObject().value("id").toString();
        QVERIFY(!said.isEmpty());

        owner.collect(300); owner.forget();
        owner.send(MAGIC_MSG_BULK_MOVE, { {"targetChannelId", pages}, {"items", QJsonArray{
            QJsonObject{ {"messageId", said}, {"content", QStringLiteral("x")} } }} });
        QVERIFY(owner.await(MAGIC_MSG_BULK_MOVE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        QCOMPARE(server_.mongoCount(server_.messageCollection(), QStringLiteral("{channelId: '%1'}").arg(pages)), 0);

        owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
    }

    void threadsBranchOffATextChannelAndKeepItsRules() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        const QString aId = f.payload.value("user").toObject().value("userId").toString();
        QVERIFY(login(b, userB_, passB_, &f));
        const QString bId = f.payload.value("user").toObject().value("userId").toString();
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Branches"}, {"client_id", "temp-br"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "trunk"}, {"client_id", "temp-tr"}, {"category_id", "temp-br"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "other"}, {"client_id", "temp-ot"}, {"category_id", "temp-br"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "hall"}, {"client_id", "temp-hl"}, {"category_id", "temp-br"},
                                {"channel_type", "docs"} });

        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-br").toString(), trunk = ids.value("temp-tr").toString(),
                      other = ids.value("temp-ot").toString(), hall = ids.value("temp-hl").toString();

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));

        // A thread's messages are sealed under its channel's key, as the client seals them.
        const uint32_t trunkKey = keyIn(tree, trunk);
        QVERIFY(trunkKey != 0);
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        // A message to start from, and one in another channel.
        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("start here")}, {"channelId", trunk} });
        QVERIFY(a.await(MAGIC_CHAT_MESSAGE, &f));
        const QString starter = f.payload.value("message").toObject().value("id").toString();
        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("elsewhere")}, {"channelId", other} });
        QVERIFY(a.await(MAGIC_CHAT_MESSAGE, &f));
        const QString elsewhere = f.payload.value("message").toObject().value("id").toString();
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }

        // Malformed, from somebody else's channel's message, in a channel without messages: refused.
        auto create = [&](ProtocolClient& c, const QJsonObject& body) {
            c.send(MAGIC_THREAD_CREATE, body);
            Frame answer;
            return c.await(MAGIC_THREAD_CREATE_RESPONSE, &answer) ? answer.payload : QJsonObject{ {"error", "NO_ANSWER"} };
        };

        QCOMPARE(create(a, { {"channelId", trunk}, {"name", "   "} }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(create(a, { {"channelId", trunk}, {"name", QString(kThreadNameMax + 1, QLatin1Char('x'))} }).value("error").toString(),
                 QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(create(a, { {"channelId", "abc"}, {"name", "x"} }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(create(a, { {"channelId", trunk}, {"name", "x"}, {"messageId", "0"} }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(create(a, { {"channelId", trunk}, {"name", "x"}, {"messageId", elsewhere} }).value("error").toString(),
                 QStringLiteral("MESSAGE_NOT_FOUND"));
        QCOMPARE(create(a, { {"channelId", hall}, {"name", "x"} }).value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Started from the message: its starter follows it, and the channel is told.
        const QJsonObject made = create(a, { {"channelId", trunk}, {"name", QStringLiteral("  first\nbranch ")}, {"messageId", starter} });
        QCOMPARE(made.value("status").toString(), QStringLiteral("success"));
        const Thread started = Thread::fromJson(made.value("thread").toObject());
        QVERIFY(started.id != 0);
        QCOMPARE(QString::number(started.channelId), trunk);
        QCOMPARE(started.name, QStringLiteral("first branch"));
        QCOMPARE(QString::number(started.starterMessageId), starter);
        QCOMPARE(started.followers, QVector<quint64>{ aId.toULongLong() });

        const QString tid = QString::number(started.id);
        QVERIFY(b.await(MAGIC_THREAD_UPDATE, &f));
        QCOMPARE(f.payload.value("op").toString(), QStringLiteral("created"));
        QCOMPARE(f.payload.value("thread").toObject().value("id").toString(), tid);

        // One message, one thread; and none inside a thread.
        QCOMPARE(create(b, { {"channelId", trunk}, {"name", "again"}, {"messageId", starter} }).value("error").toString(),
                 QStringLiteral("THREAD_EXISTS"));
        QCOMPARE(create(b, { {"channelId", tid}, {"name", "nested"} }).value("error").toString(), QStringLiteral("FORBIDDEN"));

        // The message says so in the channel's history.
        b.send(MAGIC_CHANNEL_HISTORY, { {"channelId", trunk} });
        QVERIFY(b.await(MAGIC_CHANNEL_HISTORY, &f));
        bool marked = false;
        for (const QJsonValue& v : f.payload.value("messages").toArray())
            if (v.toObject().value("id").toString() == starter) marked = v.toObject().value("threadId").toString() == tid;
        QVERIFY2(marked, "the starting message does not name its thread");

        // Written in like a channel: whoever writes follows it, and its channel is told.
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }
        const QString sealedReply = QString::fromStdString(NCCrypt(trunkKey).msgEncrypt("a reply in the thread"));
        b.send(MAGIC_CHAT_SEND, { {"content", sealedReply}, {"channelId", tid} });

        // The thread first, the message after it: a client that had forgotten
        // the thread knows it, and its key, by the time the message comes.
        QVector<Frame> seen;
        int message = -1, update = -1;
        QElapsedTimer waited;
        waited.start();
        while ((message < 0 || update < 0) && waited.elapsed() < 8000) {
            for (const Frame& fr : a.collect(200)) {
                if (fr.magic == MAGIC_CHAT_MESSAGE && message < 0) message = int(seen.size());
                if (fr.magic == MAGIC_THREAD_UPDATE && update < 0) update = int(seen.size());
                seen.append(fr);
            }
        }

        QVERIFY(message >= 0 && update >= 0);
        QVERIFY2(update < message, "the thread's news came after its message");
        QCOMPARE(seen[message].payload.value("message").toObject().value("channelId").toString(), tid);

        Thread after = Thread::fromJson(seen[update].payload.value("thread").toObject());
        QCOMPARE(after.messageCount, 1);

        // News of a message leaves the followers out (they grow with the thread, and every reader gets this);
        // who follows is in the thread list below.
        QCOMPARE(seen[update].payload.value("op").toString(), QStringLiteral("activity"));
        QVERIFY(!seen[update].payload.value("thread").toObject().contains(QStringLiteral("followers")));

        b.send(MAGIC_CHANNEL_HISTORY, { {"channelId", tid} });
        QVERIFY(b.await(MAGIC_CHANNEL_HISTORY, &f));
        QCOMPARE(f.payload.value("messages").toArray().size(), 1);

        // Listed with its channel, and in the tree of whoever follows it.
        b.send(MAGIC_THREAD_LIST, { {"channelId", trunk} });
        QVERIFY(b.await(MAGIC_THREAD_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("threads").toArray().size(), 1);
        QVERIFY(!f.payload.value("more").toBool());
        QVERIFY(Thread::fromJson(f.payload.value("threads").toArray().at(0).toObject()).followers.contains(bId.toULongLong()));

        b.send(MAGIC_THREAD_LIST, { {"channelId", tid} });
        QVERIFY(b.await(MAGIC_THREAD_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Asked for by id, as the channel's messages name them: only that channel's, and only asked for properly.
        b.send(MAGIC_THREAD_LIST, { {"channelId", trunk}, {"ids", QJsonArray{ tid, starter }} });
        QVERIFY(b.await(MAGIC_THREAD_LIST_RESPONSE, &f));
        QVERIFY(f.payload.value("byId").toBool());
        QCOMPARE(f.payload.value("threads").toArray().size(), 1);
        QCOMPARE(f.payload.value("threads").toArray().at(0).toObject().value("id").toString(), tid);

        b.send(MAGIC_THREAD_LIST, { {"channelId", other}, {"ids", QJsonArray{ tid }} });
        QVERIFY(b.await(MAGIC_THREAD_LIST_RESPONSE, &f));
        QVERIFY2(f.payload.value("threads").toArray().isEmpty(), "a thread was given out under a channel it is not in");

        QJsonArray tooMany;
        for (int i = 0; i <= kThreadPageSize; ++i) tooMany.append(tid);
        for (const QJsonValue& ids : { QJsonValue(tid), QJsonValue(QJsonArray{}), QJsonValue(QJsonArray{ "0" }),
                                       QJsonValue(QJsonArray{ 12 }), QJsonValue(tooMany) }) {
            b.send(MAGIC_THREAD_LIST, { {"channelId", trunk}, {"ids", ids} });
            QVERIFY(b.await(MAGIC_THREAD_LIST_RESPONSE, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        }

        {
            ProtocolClient again;
            Frame tree;
            QVERIFY(login(again, userB_, passB_, &tree));

            bool listed = false;
            for (const QJsonValue& cat : tree.payload.value("channels").toArray())
                for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                    if (ch.toObject().value("id").toString() == trunk)
                        for (const QJsonValue& t : ch.toObject().value("threads").toArray())
                            listed |= t.toObject().value("id").toString() == tid;
            QVERIFY2(listed, "the tree does not carry the thread under its channel");
        }

        // Renamed by its starter, not by just anyone; followed and left.
        b.send(MAGIC_THREAD_RENAME, { {"threadId", tid}, {"name", "mine now"} });
        QVERIFY(b.await(MAGIC_THREAD_RENAME_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(MAGIC_THREAD_RENAME, { {"threadId", tid}, {"name", "renamed branch"} });
        QVERIFY(a.await(MAGIC_THREAD_RENAME_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        b.send(MAGIC_THREAD_FOLLOW, { {"threadId", tid}, {"on", false} });
        QVERIFY(b.await(MAGIC_THREAD_FOLLOW_RESPONSE, &f));
        QVERIFY(!Thread::fromJson(f.payload.value("thread").toObject()).followers.contains(bId.toULongLong()));

        b.send(MAGIC_THREAD_FOLLOW, { {"threadId", tid}, {"on", "yes"} });
        QVERIFY(b.await(MAGIC_THREAD_FOLLOW_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // Found by search, which says which thread it is in.
        {
            b.collect(300); b.forget();
            Frame found;
            QElapsedTimer clock;
            clock.start();
            for (;;) {
                b.send(MAGIC_SEARCH, { {"requestId", 7701}, {"text", QStringLiteral("reply")} });
                QVERIFY(b.await(MAGIC_SEARCH_RESPONSE, &found));
                if (found.payload.value("error").toString() != QLatin1String("INDEXING")) break;
                QVERIFY2(clock.elapsed() < 15000, "the index never became ready");
                QTest::qWait(200);
            }

            bool inThread = false;
            for (const QJsonValue& v : found.payload.value("messages").toArray())
                inThread |= v.toObject().value("channelId").toString() == tid;
            QVERIFY2(inThread, "the reply in the thread was not found");
            QCOMPARE(found.payload.value("threads").toObject().value(tid).toObject().value("channelId").toString(), trunk);
        }

        // Kept from whoever may not see its channel: no history, no sending, no list, no news of it.
        QJsonArray hide;
        hide.append(QJsonObject{ {"type", "set_permissions"}, {"id", trunk}, {"kind", "channel"},
                                 {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} });

        QVERIFY(channelBatch(owner, hide, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }
        b.send(MAGIC_CHANNEL_HISTORY, { {"channelId", tid} });
        QVERIFY(b.await(MAGIC_CHANNEL_HISTORY, &f));
        QVERIFY(f.payload.value("messages").toArray().isEmpty());

        b.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("sneaking in")}, {"channelId", tid} });
        QVERIFY(b.await(MAGIC_ERROR, &f));

        b.send(MAGIC_THREAD_FOLLOW, { {"threadId", tid}, {"on", true} });
        QVERIFY(b.await(MAGIC_THREAD_FOLLOW_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("THREAD_NOT_FOUND"));

        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("only for some")}, {"channelId", tid} });
        for (const Frame& fr : b.collect(1200)) {
            QVERIFY2(fr.magic != MAGIC_CHAT_MESSAGE, "a message in a hidden thread reached someone who cannot see it");
            QVERIFY2(fr.magic != MAGIC_THREAD_UPDATE, "news of a hidden thread reached someone who cannot see it");
        }
        QCOMPARE(server_.mongoCount(server_.messageCollection(), QStringLiteral("{channelId: '%1', content: 'sneaking in'}").arg(tid)), 0);

        // Deleted only by someone who manages the channel's messages, with what was said in it.
        a.send(MAGIC_THREAD_DELETE, { {"threadId", tid} });
        QVERIFY(a.await(MAGIC_THREAD_DELETE_RESPONSE, &f));
        QVERIFY(!f.payload.value("error").toString().isEmpty());

        owner.send(MAGIC_THREAD_DELETE, { {"threadId", tid} });
        QVERIFY(owner.await(MAGIC_THREAD_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QCOMPARE(server_.mongoCount("threads", QStringLiteral("{_id: NumberLong('%1')}").arg(tid)), 0);
        QCOMPARE(server_.mongoCount(server_.messageCollection(), QStringLiteral("{channelId: '%1'}").arg(tid)), 0);
        QCOMPARE(server_.mongoCount(server_.messageCollection(),
                                    QStringLiteral("{_id: NumberLong('%1'), threadId: {$exists: true}}").arg(starter)), 0);

        // A channel's threads go with it.
        QVERIFY(create(owner, { {"channelId", trunk}, {"name", "doomed"} }).value("status").toString() == QLatin1String("success"));

        owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QCOMPARE(server_.mongoCount("threads", QStringLiteral("{channelId: NumberLong('%1')}").arg(trunk)), 0);
    }

    void threadCountsFollowDeletesAndMoves() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(400); owner.forget();

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Counted"}, {"client_id", "temp-ct"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "tally"}, {"client_id", "temp-ty"}, {"category_id", "temp-ct"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "aside"}, {"client_id", "temp-as"}, {"category_id", "temp-ct"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-ct").toString(), tally = ids.value("temp-ty").toString(),
                      aside = ids.value("temp-as").toString();

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t tallyKey = keyIn(tree, tally), asideKey = keyIn(tree, aside);
        QVERIFY(tallyKey != 0 && asideKey != 0);
        owner.collect(400); owner.forget();

        owner.send(MAGIC_THREAD_CREATE, { {"channelId", tally}, {"name", "counted"} });
        QVERIFY(owner.await(MAGIC_THREAD_CREATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        const QString tid = f.payload.value("thread").toObject().value("id").toString();

        // Said in a channel, as its id comes back to whoever said it.
        auto say = [&](const QString& channel, uint32_t key, const char* text) {
            owner.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(text))}, {"channelId", channel} });
            QElapsedTimer clock;
            clock.start();
            Frame said;
            while (clock.elapsed() < 8000 && owner.await(MAGIC_CHAT_MESSAGE, &said)) {
                const QJsonObject m = said.payload.value("message").toObject();
                if (m.value("channelId").toString() == channel) return m.value("id").toString();
            }
            return QString();
        };

        // The count the thread is listed with, once what was asked before has settled.
        auto count = [&] {
            owner.collect(400); owner.forget();
            owner.send(MAGIC_THREAD_LIST, { {"channelId", tally}, {"ids", QJsonArray{ tid }} });
            Frame listed;
            if (!owner.await(MAGIC_THREAD_LIST_RESPONSE, &listed)) return -1;
            const QJsonArray threads = listed.payload.value("threads").toArray();
            return threads.size() == 1 ? Thread::fromJson(threads.at(0).toObject()).messageCount : -1;
        };

        auto move = [&](const QString& messageId, const QString& target) {
            owner.collect(300); owner.forget();
            owner.send(MAGIC_MSG_BULK_MOVE, { {"targetChannelId", target}, {"items", QJsonArray{
                QJsonObject{ {"messageId", messageId}, {"content", QStringLiteral("x")} } }} });
            Frame moved;
            return owner.await(MAGIC_MSG_BULK_MOVE_BROADCAST, &moved);
        };

        const QString one = say(tid, tallyKey, "one"), two = say(tid, tallyKey, "two"), three = say(tid, tallyKey, "three");
        QVERIFY(!one.isEmpty() && !two.isEmpty() && !three.isEmpty());
        QCOMPARE(count(), 3);

        // Deleted once, counted once, however often it is asked for.
        owner.send(MAGIC_MSG_DELETE, { {"messageId", one}, {"channelId", tid} });
        QCOMPARE(count(), 2);
        owner.send(MAGIC_MSG_DELETE, { {"messageId", one}, {"channelId", tid} });
        QCOMPARE(count(), 2);

        // Moved out, one fewer; moved in, one more.
        QVERIFY2(move(two, aside), "a message could not be moved out of its thread");
        QCOMPARE(count(), 1);

        const QString outside = say(aside, asideKey, "from outside");
        QVERIFY(!outside.isEmpty());
        QVERIFY2(move(outside, tid), "a message could not be moved into a thread");
        QCOMPARE(count(), 2);

        // Kept on the thread itself, which is what a listing reads.
        QCOMPARE(server_.mongoCount("threads", QStringLiteral("{_id: NumberLong('%1'), messageCount: 2}").arg(tid)), 1);

        owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
    }

    void pollsAndFormsAreCountedCheckedAndKeptToTheirReaders() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        namespace cards = synapsys::model::cards;
        using namespace synapsys::model;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        const QString aId = f.payload.value("user").toObject().value("userId").toString();
        QVERIFY(login(b, userB_, passB_, &f));
        const QString bId = f.payload.value("user").toObject().value("userId").toString();
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Cards"}, {"client_id", "temp-cc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "votes"}, {"client_id", "temp-cv"}, {"category_id", "temp-cc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "talk"}, {"client_id", "temp-ct"}, {"category_id", "temp-cc"},
                                {"channel_type", "docs"} });

        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-cc").toString(), votes = ids.value("temp-cv").toString(),
                      talk = ids.value("temp-ct").toString();

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, votes);
        QVERIFY(key != 0);

        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        auto create = [&](ProtocolClient& c, const QJsonObject& body) {
            c.send(MAGIC_CARD_CREATE, body);
            Frame answer;
            return c.await(MAGIC_CARD_CREATE_RESPONSE, &answer) ? answer.payload : QJsonObject{ {"error", "NO_ANSWER"} };
        };

        auto ask = [&](ProtocolClient& c, quint32 magic, quint32 response, const QJsonObject& body) {
            c.send(magic, body);
            Frame answer;
            return c.await(response, &answer) ? answer.payload : QJsonObject{ {"error", "NO_ANSWER"} };
        };

        const QString pollWords = seal(QStringLiteral("{\"question\":\"Lunch?\",\"options\":[\"Pizza\",\"Soup\",\"Salad\"]}"));
        const QJsonObject single{ {"options", 3}, {"multiple", false}, {"showVoters", true} };

        // Only what fits: a kind there is, a shape that holds, a closing time on offer, somewhere that holds messages.
        QCOMPARE(create(a, { {"channelId", votes}, {"kind", "quiz"}, {"content", pollWords}, {"spec", single}, {"closesIn", 0} })
                     .value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(create(a, { {"channelId", votes}, {"kind", "poll"}, {"content", pollWords},
                             {"spec", QJsonObject{ {"options", 1}, {"multiple", false}, {"showVoters", false} }}, {"closesIn", 0} })
                     .value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(create(a, { {"channelId", votes}, {"kind", "poll"}, {"content", pollWords},
                             {"spec", QJsonObject{ {"options", cards::kMaxPollOptions + 1}, {"multiple", false}, {"showVoters", false} }},
                             {"closesIn", 0} }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(create(a, { {"channelId", votes}, {"kind", "poll"}, {"content", pollWords}, {"spec", single}, {"closesIn", 5} })
                     .value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(create(a, { {"channelId", votes}, {"kind", "poll"}, {"content", ""}, {"spec", single}, {"closesIn", 0} })
                     .value("error").toString(), QStringLiteral("CONTENT_INVALID"));
        QCOMPARE(create(a, { {"channelId", talk}, {"kind", "poll"}, {"content", pollWords}, {"spec", single}, {"closesIn", 0} })
                     .value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Made: the channel sees it with nothing counted yet.
        const QJsonObject made = create(a, { {"channelId", votes}, {"kind", "poll"}, {"content", pollWords}, {"spec", single}, {"closesIn", 0} });
        QCOMPARE(made.value("status").toString(), QStringLiteral("success"));
        const QString poll = made.value("messageId").toString();

        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &f));
        QJsonObject sent = f.payload.value("message").toObject();
        QCOMPARE(sent.value("id").toString(), poll);
        QCOMPARE(sent.value("kind").toString(), QStringLiteral("poll"));
        QCOMPARE(sent.value("content").toString(), pollWords);
        QCOMPARE(sent.value("card").toObject().value("counts").toArray(), (QJsonArray{ 0, 0, 0 }));
        QVERIFY(!sent.value("card").toObject().value("closed").toBool());

        // A vote counts once, changes, and is taken back; everyone is told, nobody but the voter what they picked.
        QJsonObject voted = ask(b, MAGIC_CARD_VOTE, MAGIC_CARD_VOTE_RESPONSE, { {"messageId", poll}, {"picks", QJsonArray{ 1 }} });
        QCOMPARE(voted.value("status").toString(), QStringLiteral("success"));
        QCOMPARE(voted.value("card").toObject().value("counts").toArray(), (QJsonArray{ 0, 1, 0 }));
        QCOMPARE(voted.value("card").toObject().value("mine").toArray(), (QJsonArray{ 1 }));
        QCOMPARE(voted.value("card").toObject().value("picks").toArray().at(1).toArray(), (QJsonArray{ bId }));

        QVERIFY(a.await(MAGIC_CARD_UPDATE, &f));
        QCOMPARE(f.payload.value("messageId").toString(), poll);
        QCOMPARE(f.payload.value("card").toObject().value("voters").toInt(), 1);
        QVERIFY2(!f.payload.value("card").toObject().contains("mine"), "somebody's own vote went out to everyone");

        for (const QJsonArray& wrong : { QJsonArray{ 0, 1 }, QJsonArray{ 5 }, QJsonArray{ -1 }, QJsonArray{ "1" }, QJsonArray{ 1.5 } })
            QCOMPARE(ask(b, MAGIC_CARD_VOTE, MAGIC_CARD_VOTE_RESPONSE, { {"messageId", poll}, {"picks", wrong} }).value("error").toString(),
                     QStringLiteral("INVALID_FORMAT"));

        voted = ask(b, MAGIC_CARD_VOTE, MAGIC_CARD_VOTE_RESPONSE, { {"messageId", poll}, {"picks", QJsonArray{ 2 }} });
        QCOMPARE(voted.value("card").toObject().value("counts").toArray(), (QJsonArray{ 0, 0, 1 }));

        voted = ask(b, MAGIC_CARD_VOTE, MAGIC_CARD_VOTE_RESPONSE, { {"messageId", poll}, {"picks", QJsonArray{}} });
        QCOMPARE(voted.value("card").toObject().value("counts").toArray(), (QJsonArray{ 0, 0, 0 }));
        QCOMPARE(voted.value("card").toObject().value("voters").toInt(), 0);

        QCOMPARE(ask(a, MAGIC_CARD_VOTE, MAGIC_CARD_VOTE_RESPONSE, { {"messageId", poll}, {"picks", QJsonArray{ 0 }} })
                     .value("status").toString(), QStringLiteral("success"));

        // The history says what each reader picked, to them alone.
        auto cardIn = [&](ProtocolClient& c, const QString& channel, const QString& id) {
            c.collect(200); c.forget();
            c.send(MAGIC_CHANNEL_HISTORY, { {"channelId", channel} });
            Frame page;
            if (!c.await(MAGIC_CHANNEL_HISTORY, &page)) return QJsonObject();
            for (const QJsonValue& v : page.payload.value("messages").toArray())
                if (v.toObject().value("id").toString() == id) return v.toObject().value("card").toObject();
            return QJsonObject();
        };

        QCOMPARE(cardIn(b, votes, poll).value("mine").toArray(), QJsonArray{});
        QCOMPARE(cardIn(a, votes, poll).value("mine").toArray(), (QJsonArray{ 0 }));
        QCOMPARE(cardIn(b, votes, poll).value("counts").toArray(), (QJsonArray{ 1, 0, 0 }));

        // Its words are not edited; it is closed by its author, not by just anyone, and takes no votes after.
        QCOMPARE(ask(b, MAGIC_CARD_CLOSE, MAGIC_CARD_CLOSE_RESPONSE, { {"messageId", poll} }).value("error").toString(),
                 QStringLiteral("FORBIDDEN"));
        QCOMPARE(ask(a, MAGIC_CARD_CLOSE, MAGIC_CARD_CLOSE_RESPONSE, { {"messageId", poll} }).value("status").toString(),
                 QStringLiteral("success"));
        QCOMPARE(ask(b, MAGIC_CARD_VOTE, MAGIC_CARD_VOTE_RESPONSE, { {"messageId", poll}, {"picks", QJsonArray{ 1 }} })
                     .value("error").toString(), QStringLiteral("CARD_CLOSED"));
        QVERIFY(cardIn(b, votes, poll).value("closed").toBool());

        a.send(MAGIC_MSG_EDIT, { {"messageId", poll}, {"channelId", votes}, {"content", seal("changed")} });
        bool edited = false;
        for (const Frame& fr : b.collect(600)) edited |= fr.magic == MAGIC_MSG_EDIT_BROADCAST;
        QVERIFY2(!edited, "a card's words were edited");

        // Several at once, and nobody named.
        const QJsonObject anonymous{ {"options", 2}, {"multiple", true}, {"showVoters", false} };
        const QString quiet = create(a, { {"channelId", votes}, {"kind", "poll"}, {"content", pollWords}, {"spec", anonymous},
                                          {"closesIn", 3600} }).value("messageId").toString();
        QVERIFY(!quiet.isEmpty());

        voted = ask(b, MAGIC_CARD_VOTE, MAGIC_CARD_VOTE_RESPONSE, { {"messageId", quiet}, {"picks", QJsonArray{ 1, 0 }} });
        QCOMPARE(voted.value("card").toObject().value("counts").toArray(), (QJsonArray{ 1, 1 }));
        QCOMPARE(voted.value("card").toObject().value("voters").toInt(), 1);
        QVERIFY2(!voted.value("card").toObject().contains("picks"), "an anonymous poll named its voters");
        QVERIFY(voted.value("card").toObject().value("closesAt").toString().endsWith('Z'));

        // A form: only a shape that holds.
        auto question = [](const char* type, bool required, int choices = 0) {
            QJsonObject q{ {"type", type}, {"required", required} };
            if (choices) q["choices"] = choices;
            return q;
        };

        QJsonArray tooMany;
        for (int i = 0; i <= cards::kMaxFormQuestions; ++i) tooMany.append(question("short", false));
        const QString formWords = seal(QStringLiteral("{\"title\":\"Sign up\",\"description\":\"\",\"questions\":[]}"));
        for (const QJsonArray& wrong : { QJsonArray{}, tooMany, QJsonArray{ question("one", true, 1) },
                                         QJsonArray{ question("colour", true) }, QJsonArray{ QJsonObject{ {"type", "short"} } } })
            QCOMPARE(create(a, { {"channelId", votes}, {"kind", "form"}, {"content", formWords}, {"spec", QJsonObject{ {"questions", wrong} }},
                                 {"closesIn", 0} }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        const QJsonArray questions{ question("short", true), question("one", true, 3), question("several", false, 3),
                                    question("number", false), question("date", false), question("scale", false),
                                    question("paragraph", false) };
        const QString form = create(a, { {"channelId", votes}, {"kind", "form"}, {"content", formWords},
                                         {"spec", QJsonObject{ {"questions", questions} }}, {"closesIn", 0} }).value("messageId").toString();
        QVERIFY(!form.isEmpty());

        // Answers are checked against it: required ones, the kind each question asks for.
        auto submit = [&](ProtocolClient& c, const QJsonArray& answers) {
            return ask(c, MAGIC_CARD_SUBMIT, MAGIC_CARD_SUBMIT_RESPONSE, { {"messageId", form}, {"answers", answers} });
        };

        const QJsonObject name{ {"q", 0}, {"text", seal("Bea")} };
        const QJsonObject pick{ {"q", 1}, {"picks", QJsonArray{ 2 }} };

        QCOMPARE(submit(b, { name }).value("error").toString(), QStringLiteral("ANSWER_REQUIRED"));
        for (const QJsonObject& wrong : { QJsonObject{ {"q", 1}, {"picks", QJsonArray{ 0, 1 }} }, QJsonObject{ {"q", 5}, {"scale", 6} },
                                          QJsonObject{ {"q", 4}, {"date", "2026-13-01"} }, QJsonObject{ {"q", 3}, {"number", "4"} },
                                          QJsonObject{ {"q", 0}, {"picks", QJsonArray{ 0 }} }, QJsonObject{ {"q", 9}, {"text", seal("x")} } })
            QCOMPARE(submit(b, { name, pick, wrong }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(submit(b, { name, pick, QJsonObject{ {"q", 6}, {"text", seal(QString(cards::kMaxParagraphChars + 40, 'x'))} } })
                     .value("error").toString(), QStringLiteral("ANSWER_TOO_LONG"));

        const QJsonArray answers{ name, pick, QJsonObject{ {"q", 3}, {"number", 4.5} }, QJsonObject{ {"q", 4}, {"date", "2026-10-06"} },
                                  QJsonObject{ {"q", 5}, {"scale", 4} } };
        QJsonObject answered = submit(b, answers);
        QCOMPARE(answered.value("status").toString(), QStringLiteral("success"));
        QVERIFY(answered.value("card").toObject().value("answered").toBool());
        QCOMPARE(answered.value("card").toObject().value("responses").toInt(), 1);

        answered = submit(b, { name, QJsonObject{ {"q", 1}, {"picks", QJsonArray{ 0 }} } });
        QCOMPARE(answered.value("card").toObject().value("responses").toInt(), 1);

        // One's own answers, to change them; everyone's only for its author and those who manage the channel's messages.
        QJsonObject mine = ask(b, MAGIC_CARD_MINE, MAGIC_CARD_MINE_RESPONSE, { {"messageId", form} });
        QCOMPARE(mine.value("answers").toArray().size(), 2);

        QVERIFY(ask(a, MAGIC_CARD_MINE, MAGIC_CARD_MINE_RESPONSE, { {"messageId", form} }).value("answers").isNull());
        QCOMPARE(ask(b, MAGIC_CARD_ANSWERS, MAGIC_CARD_ANSWERS_RESPONSE, { {"messageId", form} }).value("error").toString(),
                 QStringLiteral("FORBIDDEN"));

        for (ProtocolClient* reader : { &a, &owner }) {
            const QJsonObject read = ask(*reader, MAGIC_CARD_ANSWERS, MAGIC_CARD_ANSWERS_RESPONSE, { {"messageId", form} });
            QCOMPARE(read.value("total").toInt(), 1);
            QCOMPARE(read.value("responses").toArray().at(0).toObject().value("userId").toString(), bId);
            QCOMPARE(read.value("responses").toArray().at(0).toObject().value("answers").toArray().size(), 2);
        }

        // A poll's id is not a form.
        QCOMPARE(ask(a, MAGIC_CARD_ANSWERS, MAGIC_CARD_ANSWERS_RESPONSE, { {"messageId", poll} }).value("error").toString(),
                 QStringLiteral("MESSAGE_NOT_FOUND"));

        // Hidden: nothing about it reaches whoever may not see the channel.
        QJsonArray hide;
        hide.append(QJsonObject{ {"type", "set_permissions"}, {"id", votes}, {"kind", "channel"},
                                 {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} });

        QVERIFY(channelBatch(owner, hide, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        QCOMPARE(ask(b, MAGIC_CARD_VOTE, MAGIC_CARD_VOTE_RESPONSE, { {"messageId", quiet}, {"picks", QJsonArray{ 0 }} })
                     .value("error").toString(), QStringLiteral("MESSAGE_NOT_FOUND"));
        QCOMPARE(submit(b, answers).value("error").toString(), QStringLiteral("MESSAGE_NOT_FOUND"));
        QCOMPARE(ask(b, MAGIC_CARD_MINE, MAGIC_CARD_MINE_RESPONSE, { {"messageId", form} }).value("error").toString(),
                 QStringLiteral("MESSAGE_NOT_FOUND"));

        // A card that goes takes its votes and answers with it; a channel that goes takes its cards.
        owner.send(MAGIC_MSG_DELETE, { {"messageId", form}, {"channelId", votes} });
        QVERIFY(QTest::qWaitFor([&] { return server_.mongoCount("cards", QStringLiteral("{_id: NumberLong('%1')}").arg(form)) == 0; }, 5000));
        QCOMPARE(server_.mongoCount("card_answers", QStringLiteral("{card: NumberLong('%1')}").arg(form)), 0);

        owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QCOMPARE(server_.mongoCount("cards", QStringLiteral("{_id: {$in: [NumberLong('%1'), NumberLong('%2')]}}").arg(poll, quiet)), 0);
        QCOMPARE(server_.mongoCount("card_answers", QStringLiteral("{card: NumberLong('%1')}").arg(quiet)), 0);
        Q_UNUSED(aId)
    }

    void announcementsArePostedByThoseLetAndRulesHoldBackTheRest() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        const QString ownerId = f.payload.value("user").toObject().value("userId").toString();
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(f.payload.value("rules").isObject());
        for (ProtocolClient* c : { &owner, &a }) { c->collect(400); c->forget(); }

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Notices"}, {"client_id", "temp-nc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "news"}, {"client_id", "temp-nn"}, {"category_id", "temp-nc"},
                                {"channel_type", "announcements"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "talk"}, {"client_id", "temp-nt"}, {"category_id", "temp-nc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "rules"}, {"client_id", "temp-nr"}, {"category_id", "temp-nc"},
                                {"channel_type", "rules"} });

        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-nc").toString(), news = ids.value("temp-nn").toString(),
                      talk = ids.value("temp-nt").toString(), rulesChannel = ids.value("temp-nr").toString();

        // Whatever happens below, the rules go again: nothing after this test is held back by them.
        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t newsKey = keyIn(tree, news);
        auto seal = [](uint32_t key, const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        // One rules channel to a server.
        QJsonArray second;
        second.append(QJsonObject{ {"type", "create_channel"}, {"name", "more rules"}, {"client_id", "temp-n2"}, {"category_id", category},
                                   {"channel_type", "rules"} });

        QVERIFY(channelBatch(owner, second, &f));
        QVERIFY(!f.payload.value("success").toBool());
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RULES_EXISTS"));
        for (ProtocolClient* c : { &owner, &a }) { c->collect(400); c->forget(); }

        // Posted by those let to, which a new announcements channel lets nobody; never written into plainly.
        const QString post = seal(newsKey, QStringLiteral("{\"title\":\"Hello\",\"body\":\"First post\"}"));
        a.send(MAGIC_CHAT_SEND, { {"content", post}, {"channelId", news}, {"kind", "post"} });
        QVERIFY(a.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(MAGIC_CHAT_SEND, { {"content", seal(newsKey, "just chatting")}, {"channelId", news} });
        QVERIFY(owner.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(MAGIC_CHAT_SEND, { {"content", post}, {"channelId", talk}, {"kind", "post"} });
        QVERIFY(owner.await(MAGIC_ERROR, &f));

        owner.send(MAGIC_CARD_CREATE, { {"channelId", news}, {"kind", "poll"}, {"content", post},
                                        {"spec", QJsonObject{ {"options", 2}, {"multiple", false}, {"showVoters", false} }}, {"closesIn", 0} });
        QVERIFY(owner.await(MAGIC_CARD_CREATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(MAGIC_CHAT_SEND, { {"content", post}, {"channelId", news}, {"kind", "post"} });
        QVERIFY(a.await(MAGIC_CHAT_MESSAGE, &f));
        const QJsonObject posted = f.payload.value("message").toObject();
        QCOMPARE(posted.value("kind").toString(), QStringLiteral("post"));
        const QString postId = posted.value("id").toString();

        // Commented on in its thread, by anyone who may write; a thread of no post is no comments.
        a.send(MAGIC_THREAD_CREATE, { {"channelId", news}, {"name", "Loose"} });
        QVERIFY(a.await(MAGIC_THREAD_CREATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(MAGIC_THREAD_CREATE, { {"channelId", news}, {"name", "Hello"}, {"messageId", postId} });
        QVERIFY(a.await(MAGIC_THREAD_CREATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        const QString comments = f.payload.value("thread").toObject().value("id").toString();
        owner.collect(300); owner.forget();
        a.send(MAGIC_CHAT_SEND, { {"content", seal(newsKey, "Nice!")}, {"channelId", comments} });
        QVERIFY(owner.await(MAGIC_CHAT_MESSAGE, &f));
        QCOMPARE(f.payload.value("message").toObject().value("channelId").toString(), comments);

        // Taken back, the post's count goes down with it, for everyone.
        const QString nice = f.payload.value("message").toObject().value("id").toString();
        owner.collect(300); owner.forget();
        a.send(MAGIC_MSG_DELETE, { {"messageId", nice}, {"channelId", comments} });
        QVERIFY2(owner.await(MAGIC_THREAD_UPDATE, &f), "no thread update after a comment was deleted");
        QCOMPARE(f.payload.value("thread").toObject().value("id").toString(), comments);
        QCOMPARE(f.payload.value("thread").toObject().value("messageCount").toInt(), 0);

        // Edited by its author; its archive counts it.
        owner.send(MAGIC_MSG_EDIT, { {"messageId", postId}, {"channelId", news},
                                     {"content", seal(newsKey, "{\"title\":\"Hello again\",\"body\":\"First post\"}")} });
        QVERIFY2(a.await(MAGIC_MSG_EDIT_BROADCAST, &f), "a post could not be edited by its author");

        a.send(MAGIC_POST_ARCHIVE, { {"channelId", news} });
        QVERIFY(a.await(MAGIC_POST_ARCHIVE_RESPONSE, &f));
        const QJsonArray months = f.payload.value("months").toArray();
        QCOMPARE(months.size(), 1);
        QCOMPARE(months.at(0).toObject().value("count").toInt(), 1);
        QCOMPARE(months.at(0).toObject().value("firstId").toString(), postId);

        // Who may post, told to a member who cannot see the overwrites deciding it: the owner, not everyone.
        const QJsonArray posters = f.payload.value("posters").toArray();
        QVERIFY(posters.contains(QString::number(kOwnerRoleId)));
        QVERIFY(!posters.contains(QString::number(kEveryoneRoleId)));

        a.send(MAGIC_POST_ARCHIVE, { {"channelId", talk} });
        QVERIFY(a.await(MAGIC_POST_ARCHIVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        // Rules: saved by whoever manages the channels, each save a version.
        const uint32_t rulesKey = keyIn(tree, rulesChannel);
        const QString words = seal(rulesKey, QStringLiteral("{\"title\":\"House rules\",\"intro\":\"\",\"rules\":[{\"title\":\"Be kind\",\"text\":\"\"}]}"));
        a.send(MAGIC_RULES_SAVE, { {"channelId", rulesChannel}, {"content", words}, {"reagree", true} });
        QVERIFY(a.await(MAGIC_RULES_SAVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(MAGIC_RULES_SAVE, { {"channelId", talk}, {"content", words}, {"reagree", true} });
        QVERIFY(owner.await(MAGIC_RULES_SAVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        owner.send(MAGIC_RULES_SAVE, { {"channelId", rulesChannel}, {"content", words}, {"reagree", "yes"} });
        QVERIFY(owner.await(MAGIC_RULES_SAVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        a.collect(300); a.forget();
        owner.send(MAGIC_RULES_SAVE, { {"channelId", rulesChannel}, {"content", words}, {"reagree", true} });
        QVERIFY(owner.await(MAGIC_RULES_SAVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("version").toInt(), 1);
        QVERIFY(a.await(MAGIC_RULES_UPDATE, &f));
        QCOMPARE(f.payload.value("requiredVersion").toInt(), 1);

        // Until agreed to, nothing is written: the tree says so, and the server holds to it.
        QVERIFY(a.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        QVERIFY2(!hasPermission(permsIn(tree, talk), SendMessages), "the tree let someone write who has not agreed");
        QVERIFY(hasPermission(permsIn(tree, talk), ViewChannel));
        const uint32_t talkKey = keyIn(tree, talk);
        a.send(MAGIC_CHAT_SEND, { {"content", seal(talkKey, "hi")}, {"channelId", talk} });
        QVERIFY(a.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RULES_NOT_AGREED"));

        a.send(MAGIC_REACTION_SET, { {"messageId", postId}, {"key", QStringLiteral("\U0001F44D")}, {"on", true} });
        QVERIFY(a.await(MAGIC_REACTION_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RULES_NOT_AGREED"));

        a.send(MAGIC_CHAT_SEND, { {"content", seal(newsKey, "again")}, {"channelId", comments} });
        QVERIFY(a.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RULES_NOT_AGREED"));

        // The owner is not held back by their own rules.
        a.collect(300); a.forget();
        owner.send(MAGIC_CHAT_SEND, { {"content", seal(talkKey, "owner writes")}, {"channelId", talk} });
        QVERIFY(a.await(MAGIC_CHAT_MESSAGE, &f));

        a.send(MAGIC_RULES_GET, {});
        QVERIFY(a.await(MAGIC_RULES_GET_RESPONSE, &f));
        QVERIFY(f.payload.value("mustAgree").toBool());
        QCOMPARE(f.payload.value("content").toString(), words);
        QCOMPARE(f.payload.value("updatedBy").toString(), ownerId);
        QCOMPARE(f.payload.value("history").toArray().size(), 1);

        // Agreed to as they are, not as they were.
        a.send(MAGIC_RULES_AGREE, { {"version", 0} });
        QVERIFY(a.await(MAGIC_RULES_AGREE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RULES_CHANGED"));

        a.send(MAGIC_RULES_AGREE, { {"version", 1} });
        QVERIFY(a.await(MAGIC_RULES_AGREE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(a.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        QVERIFY(hasPermission(permsIn(tree, talk), SendMessages));
        owner.collect(300); owner.forget();
        a.send(MAGIC_CHAT_SEND, { {"content", seal(talkKey, "agreed")}, {"channelId", talk} });
        QVERIFY(owner.await(MAGIC_CHAT_MESSAGE, &f));

        // A change that does not ask again holds nobody back; one that does, does.
        owner.send(MAGIC_RULES_SAVE, { {"channelId", rulesChannel}, {"content", words}, {"reagree", false} });
        QVERIFY(owner.await(MAGIC_RULES_SAVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("version").toInt(), 2);
        a.collect(400); a.forget();
        owner.collect(300); owner.forget();
        a.send(MAGIC_CHAT_SEND, { {"content", seal(talkKey, "still fine")}, {"channelId", talk} });
        QVERIFY(owner.await(MAGIC_CHAT_MESSAGE, &f));

        owner.send(MAGIC_RULES_SAVE, { {"channelId", rulesChannel}, {"content", words}, {"reagree", true} });
        QVERIFY(owner.await(MAGIC_RULES_SAVE_RESPONSE, &f));
        a.collect(400); a.forget();
        a.send(MAGIC_CHAT_SEND, { {"content", seal(talkKey, "held again")}, {"channelId", talk} });
        QVERIFY(a.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RULES_NOT_AGREED"));

        {
            ProtocolClient again;
            QVERIFY(login(again, userA_, passA_, &f));
            QVERIFY(f.payload.value("rules").toObject().value("mustAgree").toBool());
            QCOMPARE(f.payload.value("rules").toObject().value("requiredVersion").toInt(), 3);
        }

        // The rules go with their channel, and hold nobody back after.
        owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_channel"}, {"id", rulesChannel} } }} });
        QVERIFY(owner.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        a.collect(600); a.forget();
        owner.collect(300); owner.forget();
        a.send(MAGIC_CHAT_SEND, { {"content", seal(talkKey, "free again")}, {"channelId", talk} });
        QVERIFY(owner.await(MAGIC_CHAT_MESSAGE, &f));
        QCOMPARE(server_.mongoCount("rules", QStringLiteral("{}")), 0);
    }

    // --- Forums (0x11) ---
    void scheduledPostsWaitGoOutAsTheirAuthorAndCanBeChangedOrCancelled() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        for (ProtocolClient* c : { &owner, &a }) { c->collect(400); c->forget(); }

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Later"}, {"client_id", "temp-lc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "news"}, {"client_id", "temp-ln"}, {"category_id", "temp-lc"},
                                {"channel_type", "announcements"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "team-news"}, {"client_id", "temp-lt"}, {"category_id", "temp-lc"},
                                {"channel_type", "announcements"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "chat"}, {"client_id", "temp-lx"}, {"category_id", "temp-lc"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-lc").toString(), news = ids.value("temp-ln").toString(),
                      team = ids.value("temp-lt").toString(), chat = ids.value("temp-lx").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t newsKey = keyIn(tree, news), teamKey = keyIn(tree, team);
        auto seal = [](uint32_t key, const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        auto copy = [&](const QString& channel, uint32_t key, const QString& title) {
            return QJsonObject{ {"channelId", channel}, {"content", seal(key, QStringLiteral("{\"title\":\"%1\",\"body\":\"Soon\"}").arg(title))} };
        };
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        auto schedule = [&](ProtocolClient& c, const QJsonArray& posts, qint64 inMs, const QString& group = QString()) {
            QJsonObject body{ {"publishAt", QDateTime::currentMSecsSinceEpoch() + inMs}, {"posts", posts} };
            if (!group.isEmpty()) body["groupId"] = group;
            c.send(MAGIC_POST_SCHEDULE, body);
            Frame r;
            if (!c.await(MAGIC_POST_SCHEDULE_RESPONSE, &r)) return QStringLiteral("!NO_ANSWER");
            return r.status == 0 ? r.payload.value("groupId").toString() : QStringLiteral("!") + r.payload.value("error").toString();
        };
        auto waiting = [&](ProtocolClient& c, const QString& channel) {
            c.send(MAGIC_POST_SCHEDULED, { {"channelId", channel} });
            Frame r;
            return c.await(MAGIC_POST_SCHEDULED_RESPONSE, &r) ? r.payload.value("posts").toArray() : QJsonArray();
        };

        // Within a minute and a year, in announcement channels, by whoever may post there, once per channel.
        QCOMPARE(schedule(owner, { copy(news, newsKey, "Too soon") }, 10 * 1000), QStringLiteral("!INVALID_TIME"));
        QCOMPARE(schedule(owner, { copy(news, newsKey, "Too late") }, 400LL * 24 * 3600 * 1000), QStringLiteral("!INVALID_TIME"));
        QCOMPARE(schedule(a, { copy(news, newsKey, "Not mine") }, 3600 * 1000), QStringLiteral("!FORBIDDEN"));
        QCOMPARE(schedule(owner, { copy(chat, newsKey, "Not here") }, 3600 * 1000), QStringLiteral("!CHANNEL_NOT_FOUND"));
        QCOMPARE(schedule(owner, { copy(news, newsKey, "Twice"), copy(news, newsKey, "Twice") }, 3600 * 1000), QStringLiteral("!INVALID_FORMAT"));
        QCOMPARE(schedule(owner, { QJsonObject{ {"channelId", news}, {"content", seal(newsKey, "x")}, {"attachments", QJsonArray{ "abc" }} } }, 3600 * 1000),
                 QStringLiteral("!INVALID_FORMAT"));

        // Two copies, one group: each channel lists it with both, to its author; not to a member who neither wrote nor manages it.
        const QString later = schedule(owner, { copy(news, newsKey, "Later"), copy(team, teamKey, "Later") }, 3600 * 1000);
        QVERIFY2(!later.startsWith('!'), qPrintable(later));
        QJsonArray listed = waiting(owner, news);
        QCOMPARE(listed.size(), 1);
        QCOMPARE(listed.first().toObject().value("channels").toArray().size(), 2);
        QCOMPARE(waiting(a, news).size(), 0);

        // Changed by its author only, to the same channels.
        QCOMPARE(schedule(a, { copy(news, newsKey, "Mine now"), copy(team, teamKey, "Mine now") }, 7200 * 1000, later), QStringLiteral("!FORBIDDEN"));
        QCOMPARE(schedule(owner, { copy(news, newsKey, "Only one") }, 7200 * 1000, later), QStringLiteral("!INVALID_FORMAT"));
        QCOMPARE(schedule(owner, { copy(news, newsKey, "Later still"), copy(team, teamKey, "Later still") }, 7200 * 1000, later), later);
        QCOMPARE(waiting(owner, team).first().toObject().value("publishAt").toInteger() > QDateTime::currentMSecsSinceEpoch() + 3700 * 1000, true);

        // Cancelled by a member who may not: no; by its author: every copy goes.
        a.send(MAGIC_POST_SCHEDULE_CANCEL, { {"groupId", later} });
        QVERIFY(a.await(MAGIC_POST_SCHEDULE_CANCEL_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        owner.send(MAGIC_POST_SCHEDULE_CANCEL, { {"groupId", later} });
        QVERIFY(owner.await(MAGIC_POST_SCHEDULE_CANCEL_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(waiting(owner, news).size(), 0);
        QCOMPARE(waiting(owner, team).size(), 0);

        // One a minute away goes out by itself, as a post of its author's, in both channels.
        const QString soon = schedule(owner, { copy(news, newsKey, "Now it is"), copy(team, teamKey, "Now it is") }, 61 * 1000);
        QVERIFY2(!soon.startsWith('!'), qPrintable(soon));
        a.collect(300); a.forget();
        QSet<QString> arrived;
        const QDateTime until = QDateTime::currentDateTimeUtc().addSecs(80);
        while (arrived.size() < 2 && QDateTime::currentDateTimeUtc() < until)
            for (const Frame& seen : a.collect(1000))
                if (seen.magic == MAGIC_CHAT_MESSAGE) {
                    const QJsonObject m = seen.payload.value("message").toObject();
                    if (m.value("kind").toString() == QLatin1String("post")) arrived.insert(m.value("channelId").toString());
                }
        QCOMPARE(arrived, (QSet<QString>{ news, team }));
        QCOMPARE(waiting(owner, news).size(), 0);
    }

    void postsThatAskAreConfirmedCountedAndRemindedOf() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        const QString aId = f.payload.value("user").toObject().value("userId").toString();
        QVERIFY(login(b, userB_, passB_, &f));
        const QString bId = f.payload.value("user").toObject().value("userId").toString();
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Read me"}, {"client_id", "temp-rc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "notices"}, {"client_id", "temp-rn"}, {"category_id", "temp-rc"},
                                {"channel_type", "announcements"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-rc").toString(), notices = ids.value("temp-rn").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, notices);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        auto post = [&](const QString& title, bool confirm) {
            QJsonObject body{ {"content", seal(QStringLiteral("{\"title\":\"%1\",\"body\":\"Please read\",\"confirm\":true}").arg(title))},
                              {"channelId", notices}, {"kind", "post"} };
            if (confirm) body["confirm"] = true;
            owner.send(MAGIC_CHAT_SEND, body);
            for (int i = 0; i < 20; ++i)
                for (const Frame& seen : owner.collect(250))
                    if (seen.magic == MAGIC_CHAT_MESSAGE && seen.payload.value("message").toObject().value("channelId").toString() == notices)
                        return seen.payload.value("message").toObject().value("id").toString();
            return QString();
        };
        auto ask = [](ProtocolClient& c, quint32 magic, quint32 answer, const QJsonObject& body) {
            c.forget();
            c.send(magic, body);
            Frame r;
            return c.await(answer, &r) ? r.payload : QJsonObject{ {"error", "NO_ANSWER"} };
        };
        const QString asks = post("House rules changed", true);
        const QString plain = post("Just news", false);
        QVERIFY(!asks.isEmpty() && !plain.isEmpty());

        // Only a post that asks takes Got it.
        QCOMPARE(ask(a, MAGIC_POST_ACK, MAGIC_POST_ACK_RESPONSE, { {"messageId", plain} }).value("error").toString(), QStringLiteral("NOT_ASKED"));

        // The count for everyone; who has not, for its author alone.
        QJsonObject counts = ask(owner, MAGIC_POST_ACKS, MAGIC_POST_ACKS_RESPONSE, { {"messageId", asks} });
        QCOMPARE(counts.value("count").toInt(), 0);
        QVERIFY(counts.value("total").toInt() >= 2);
        QVERIFY(counts.value("missing").toArray().contains(aId) && counts.value("missing").toArray().contains(bId));
        counts = ask(a, MAGIC_POST_ACKS, MAGIC_POST_ACKS_RESPONSE, { {"messageId", asks} });
        QVERIFY(!counts.contains("missing"));
        QCOMPARE(counts.value("mine").toBool(), false);

        // Got it, once; everyone who sees the channel is told the count.
        owner.collect(200); owner.forget();
        QCOMPARE(ask(a, MAGIC_POST_ACK, MAGIC_POST_ACK_RESPONSE, { {"messageId", asks} }).value("count").toInt(), 1);
        QVERIFY(owner.await(MAGIC_POST_ACK_UPDATE, &f));
        QCOMPARE(f.payload.value("count").toInt(), 1);
        QCOMPARE(ask(a, MAGIC_POST_ACK, MAGIC_POST_ACK_RESPONSE, { {"messageId", asks} }).value("count").toInt(), 1);
        QCOMPARE(ask(a, MAGIC_POST_ACKS, MAGIC_POST_ACKS_RESPONSE, { {"messageId", asks} }).value("mine").toBool(), true);

        // Reminded by its author, not a reader, once in 12 hours: those who have not are told, and find it in their inbox.
        QCOMPARE(ask(a, MAGIC_POST_REMIND, MAGIC_POST_REMIND_RESPONSE, { {"messageId", asks} }).value("error").toString(), QStringLiteral("FORBIDDEN"));
        b.collect(200); b.forget();
        const QJsonObject reminded = ask(owner, MAGIC_POST_REMIND, MAGIC_POST_REMIND_RESPONSE, { {"messageId", asks} });
        QVERIFY2(reminded.value("reminded").toInt() >= 1, qPrintable(QJsonDocument(reminded).toJson()));
        QVERIFY(b.await(MAGIC_POST_REMINDER, &f));
        QCOMPARE(f.payload.value("messageId").toString(), asks);
        const QJsonObject again = ask(owner, MAGIC_POST_REMIND, MAGIC_POST_REMIND_RESPONSE, { {"messageId", asks} });
        QCOMPARE(again.value("error").toString(), QStringLiteral("REMIND_TOO_SOON"));
        QVERIFY(again.value("retryAfterSeconds").toDouble() > 11 * 3600);

        auto inboxReminders = [&](ProtocolClient& c) {
            const QJsonObject inbox = ask(c, MAGIC_INBOX, MAGIC_INBOX_RESPONSE, { {"requestId", 7}, {"pings", 7} });
            QStringList out;
            for (const QJsonValue& v : inbox.value("reminders").toArray()) out << v.toObject().value("message").toObject().value("id").toString();
            return out;
        };
        QCOMPARE(inboxReminders(b), QStringList{ asks });
        QVERIFY(inboxReminders(a).isEmpty());

        // Pressed: the reminder goes.
        QCOMPARE(ask(b, MAGIC_POST_ACK, MAGIC_POST_ACK_RESPONSE, { {"messageId", asks} }).value("count").toInt(), 2);
        QVERIFY(inboxReminders(b).isEmpty());
    }

    void forumPostsAreTaggedSolvedListedAndTakeTheirRepliesWithThem() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }
        // Nothing is anyone's to post until it is given: here, everyone's.
        QVERIFY(everyoneAlso(owner, CreateForumPosts));
        EveryoneBack everyoneBack{ *this, owner };

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Support"}, {"client_id", "temp-fc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "help"}, {"client_id", "temp-fh"}, {"category_id", "temp-fc"},
                                {"channel_type", "forum"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "chat"}, {"client_id", "temp-ft"}, {"category_id", "temp-fc"} });

        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-fc").toString(), help = ids.value("temp-fh").toString(),
                      chat = ids.value("temp-ft").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, help);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        // Its guidelines and tags, set by those who manage its channels.
        const QString settings = seal(QStringLiteral("{\"guidelines\":\"One question per post.\",\"tags\":[{\"id\":\"setup\",\"name\":\"Setup\"},{\"id\":\"bug\",\"name\":\"Bug\"}]}"));
        a.send(MAGIC_FORUM_SETTINGS_SAVE, { {"channelId", help}, {"content", settings}, {"tagIds", QJsonArray{ "setup", "bug" }}, {"qa", false} });
        QVERIFY(a.await(MAGIC_FORUM_SETTINGS_SAVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(MAGIC_FORUM_SETTINGS_SAVE, { {"channelId", help}, {"content", settings}, {"tagIds", QJsonArray{ "setup", "Bad!" }}, {"qa", false} });
        QVERIFY(owner.await(MAGIC_FORUM_SETTINGS_SAVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        owner.send(MAGIC_FORUM_SETTINGS_SAVE, { {"channelId", help}, {"content", settings}, {"tagIds", QJsonArray{ "setup", "bug" }}, {"qa", false} });
        QVERIFY(a.await(MAGIC_FORUM_SETTINGS_UPDATE, &f));
        QCOMPARE(f.payload.value("channelId").toString(), help);

        a.send(MAGIC_FORUM_SETTINGS_GET, { {"channelId", help} });
        QVERIFY(a.await(MAGIC_FORUM_SETTINGS_GET_RESPONSE, &f));
        QCOMPARE(f.payload.value("tagIds").toArray(), (QJsonArray{ "setup", "bug" }));
        QCOMPARE(f.payload.value("content").toString(), settings);
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // A post: tags the forum has, at least one; never plain words or a thread of its own.
        auto post = [&](ProtocolClient& c, const QString& title, const QString& body, const QJsonArray& tags) {
            c.send(MAGIC_CHAT_SEND, { {"content", seal(QStringLiteral("{\"title\":\"%1\",\"body\":\"%2\"}").arg(title, body))},
                                      {"channelId", help}, {"kind", "forum"}, {"tags", tags}, {"threadName", title} });
        };

        post(a, "Help", "Please", QJsonArray{});
        QVERIFY(a.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TAGS_REQUIRED"));

        post(a, "Help", "Please", QJsonArray{ "server" });
        QVERIFY(a.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TAG_UNKNOWN"));

        a.send(MAGIC_CHAT_SEND, { {"content", seal("just chatting")}, {"channelId", help} });
        QVERIFY(a.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(MAGIC_CHAT_SEND, { {"content", seal("{\"title\":\"x\",\"body\":\"y\"}")}, {"channelId", chat}, {"kind", "forum"},
                                  {"tags", QJsonArray{}}, {"threadName", "x"} });
        QVERIFY(a.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(MAGIC_THREAD_CREATE, { {"channelId", help}, {"name", "Loose"} });
        QVERIFY(a.await(MAGIC_THREAD_CREATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        post(a, "Server will not start", "It stops at once, setup went fine", QJsonArray{ "setup" });
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &f));
        QJsonObject message = f.payload.value("message").toObject();
        QCOMPARE(message.value("kind").toString(), QStringLiteral("forum"));
        const QString first = message.value("id").toString();
        const QString firstThread = message.value("card").toObject().value("threadId").toString();
        QVERIFY(!firstThread.isEmpty());
        QCOMPARE(message.value("card").toObject().value("tags").toArray(), (QJsonArray{ "setup" }));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }
        // Its thread is found in the forum, not in anybody's channel list, its author's either.
        {
            ProtocolClient again;
            Frame login;
            QVERIFY(this->login(again, userA_, passA_, &login));
            QVERIFY(login.payload.value("channels").isArray());

            bool listed = false;
            for (const QJsonValue& cat : login.payload.value("channels").toArray())
                for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                    if (ch.toObject().value("id").toString() == help) listed = !ch.toObject().value("threads").toArray().isEmpty();
            QVERIFY2(!listed, "a forum post's thread was in the channel list");
        }

        post(owner, "Read this first", "How to ask", QJsonArray{ "setup" });
        QVERIFY(a.await(MAGIC_CHAT_MESSAGE, &f));
        const QString guide = f.payload.value("message").toObject().value("id").toString();
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // A reply counts, and makes it active; the unanswered order leaves it out then.
        owner.send(MAGIC_CHAT_SEND, { {"content", seal("Set the shared env key.")}, {"channelId", firstThread} });
        QVERIFY(a.await(MAGIC_FORUM_UPDATE, &f));
        QCOMPARE(f.payload.value("postId").toString(), first);
        QCOMPARE(f.payload.value("card").toObject().value("replies").toInt(), 1);

        a.collect(300);
        a.send(MAGIC_FORUM_LIST, { {"channelId", help}, {"sort", "activity"} });
        QVERIFY(a.await(MAGIC_FORUM_LIST_RESPONSE, &f));
        QJsonArray posts = f.payload.value("posts").toArray();
        QCOMPARE(posts.size(), 2);
        QCOMPARE(posts.at(0).toObject().value("id").toString(), first);
        QCOMPARE(f.payload.value("total").toInt(), 2);

        a.send(MAGIC_FORUM_LIST, { {"channelId", help}, {"sort", "unanswered"} });
        QVERIFY(a.await(MAGIC_FORUM_LIST_RESPONSE, &f));
        posts = f.payload.value("posts").toArray();
        QCOMPARE(posts.size(), 1);
        QCOMPARE(posts.at(0).toObject().value("id").toString(), guide);

        a.send(MAGIC_FORUM_LIST, { {"channelId", help}, {"tag", "bug"} });
        QVERIFY(a.await(MAGIC_FORUM_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("posts").toArray().size(), 0);

        a.send(MAGIC_FORUM_LIST, { {"channelId", chat} });
        QVERIFY(a.await(MAGIC_FORUM_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        // Found by its words; pinned, at the head of every order.
        a.send(MAGIC_FORUM_LIST, { {"channelId", help}, {"query", "start"} });
        QVERIFY(a.await(MAGIC_FORUM_LIST_RESPONSE, &f));
        posts = f.payload.value("posts").toArray();
        QCOMPARE(posts.size(), 1);
        QCOMPARE(posts.at(0).toObject().value("id").toString(), first);

        owner.send(MAGIC_PIN_SET, { {"messageId", guide}, {"pinned", true} });
        QVERIFY(owner.await(MAGIC_PIN_SET_RESPONSE, &f));
        a.collect(300);
        a.send(MAGIC_FORUM_LIST, { {"channelId", help}, {"sort", "activity"} });
        QVERIFY(a.await(MAGIC_FORUM_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("posts").toArray().at(0).toObject().value("id").toString(), guide);
        QVERIFY(f.payload.value("posts").toArray().at(0).toObject().value("card").toObject().value("pinned").toBool());
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // Solved by a reply to it, marked by its author; not by somebody else, nor with the post itself.
        Frame details;
        b.send(MAGIC_FORUM_POST, { {"postId", first} });
        QVERIFY(b.await(MAGIC_FORUM_POST_RESPONSE, &details));
        QCOMPARE(details.payload.value("post").toObject().value("id").toString(), first);
        QCOMPARE(details.payload.value("thread").toObject().value("id").toString(), firstThread);
        QCOMPARE(details.payload.value("participants").toArray().size(), 2);

        b.send(MAGIC_CHANNEL_HISTORY, { {"channelId", firstThread} });
        QVERIFY(b.await(MAGIC_CHANNEL_HISTORY, &f));
        const QString reply = f.payload.value("messages").toArray().last().toObject().value("id").toString();
        QVERIFY(!reply.isEmpty());

        b.send(MAGIC_FORUM_SOLVE, { {"postId", first}, {"solutionId", reply} });
        QVERIFY(b.await(MAGIC_FORUM_SOLVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(MAGIC_FORUM_SOLVE, { {"postId", first}, {"solutionId", first} });
        QVERIFY(a.await(MAGIC_FORUM_SOLVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MESSAGE_NOT_FOUND"));

        a.send(MAGIC_FORUM_SOLVE, { {"postId", first}, {"solutionId", reply} });
        QVERIFY(a.await(MAGIC_FORUM_SOLVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(b.await(MAGIC_FORUM_UPDATE, &f));
        QCOMPARE(f.payload.value("card").toObject().value("solutionId").toString(), reply);
        QCOMPARE(f.payload.value("card").toObject().value("solvedBy").toString(), ownerId_);

        a.send(MAGIC_FORUM_LIST, { {"channelId", help} });
        QVERIFY(a.await(MAGIC_FORUM_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("solved").toInt(), 1);

        // Its tags, changed by its author, to ones the forum has.
        a.send(MAGIC_FORUM_TAGS, { {"postId", first}, {"tags", QJsonArray{ "bug", "nope" }} });
        QVERIFY(a.await(MAGIC_FORUM_TAGS_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TAG_UNKNOWN"));

        a.send(MAGIC_FORUM_TAGS, { {"postId", first}, {"tags", QJsonArray{ "bug" }} });
        QVERIFY(a.await(MAGIC_FORUM_TAGS_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // The reply that solved it, deleted: open again, one reply fewer.
        owner.send(MAGIC_MSG_DELETE, { {"messageId", reply}, {"channelId", firstThread} });
        bool reopened = false;
        for (int i = 0; i < 4 && !reopened; ++i) {
            if (!a.await(MAGIC_FORUM_UPDATE, &f)) break;
            const QJsonObject card = f.payload.value("card").toObject();
            reopened = !card.contains("solutionId") && card.value("replies").toInt() == 0;
        }
        QVERIFY2(reopened, "the post stayed solved after its solution was deleted");

        // A tag the forum drops comes off its posts.
        owner.send(MAGIC_FORUM_SETTINGS_SAVE, { {"channelId", help}, {"content", settings}, {"tagIds", QJsonArray{ "setup" }}, {"qa", false} });
        QVERIFY(owner.await(MAGIC_FORUM_SETTINGS_SAVE_RESPONSE, &f));

        a.send(MAGIC_FORUM_POST, { {"postId", first} });
        QVERIFY(a.await(MAGIC_FORUM_POST_RESPONSE, &f));
        QCOMPARE(f.payload.value("post").toObject().value("card").toObject().value("tags").toArray().size(), 0);

        // Nothing moved in among the posts.
        owner.send(MAGIC_CHAT_SEND, { {"content", seal("said in chat")}, {"channelId", chat} });
        QVERIFY(owner.await(MAGIC_CHAT_MESSAGE, &f));
        const QString said = f.payload.value("message").toObject().value("id").toString();
        owner.collect(300); owner.forget();
        owner.send(MAGIC_MSG_BULK_MOVE, { {"targetChannelId", help}, {"items", QJsonArray{
            QJsonObject{ {"messageId", said}, {"content", seal("said in chat")} } }} });
        QVERIFY(owner.await(MAGIC_MSG_BULK_MOVE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // The post deleted: its replies' thread goes with it, and the list forgets it.
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }
        a.send(MAGIC_MSG_DELETE, { {"messageId", first}, {"channelId", help} });

        bool threadGone = false;
        for (int i = 0; i < 4 && !threadGone; ++i) {
            if (!b.await(MAGIC_THREAD_UPDATE, &f)) break;
            threadGone = f.payload.value("op").toString() == QLatin1String("deleted")
                      && f.payload.value("threadId").toString() == firstThread;
        }
        QVERIFY2(threadGone, "a deleted post left its thread behind");

        a.send(MAGIC_FORUM_LIST, { {"channelId", help} });
        QVERIFY(a.await(MAGIC_FORUM_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("posts").toArray().size(), 1);
        QCOMPARE(f.payload.value("total").toInt(), 1);
    }

    // --- MAGIC_FORUM_VOTE, _LOCK, _DUPLICATE, _MERGE, _SIMILAR: questions and answers, and moderating posts ---

    void forumQuestionsAreVotedLockedClosedAsDuplicatesAndMerged() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }
        QVERIFY(everyoneAlso(owner, CreateForumPosts));
        EveryoneBack everyoneBack{ *this, owner };

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Questions"}, {"client_id", "temp-qc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "ask"}, {"client_id", "temp-qa"}, {"category_id", "temp-qc"},
                                {"channel_type", "forum"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-qc").toString(), ask = ids.value("temp-qa").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, ask);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        // Question and answer mode, set by those who manage its channels, and said to whoever asks.
        const QString settings = seal(QStringLiteral("{\"guidelines\":\"\",\"tags\":[]}"));
        owner.send(MAGIC_FORUM_SETTINGS_SAVE, { {"channelId", ask}, {"content", settings}, {"tagIds", QJsonArray{}} });
        QVERIFY(owner.await(MAGIC_FORUM_SETTINGS_SAVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        owner.send(MAGIC_FORUM_SETTINGS_SAVE, { {"channelId", ask}, {"content", settings}, {"tagIds", QJsonArray{}}, {"qa", true} });
        QVERIFY(owner.await(MAGIC_FORUM_SETTINGS_SAVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        a.send(MAGIC_FORUM_SETTINGS_GET, { {"channelId", ask} });
        QVERIFY(a.await(MAGIC_FORUM_SETTINGS_GET_RESPONSE, &f));
        QVERIFY(f.payload.value("qa").toBool());
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // Three questions, and where their answers go.
        // Each found by what it says: another's post may arrive first.
        auto post = [&](ProtocolClient& c, const QString& title, QString* thread) {
            const QString content = seal(QStringLiteral("{\"title\":\"%1\",\"body\":\"Thanks\"}").arg(title));
            c.send(MAGIC_CHAT_SEND, { {"content", content}, {"channelId", ask}, {"kind", "forum"}, {"tags", QJsonArray{}}, {"threadName", title} });
            Frame m;
            for (int i = 0; i < 6; ++i) {
                if (!c.await(MAGIC_CHAT_MESSAGE, &m)) return QString();
                const QJsonObject message = m.payload.value("message").toObject();
                if (message.value("kind").toString() != QLatin1String("forum") || message.value("content").toString() != content) continue;
                *thread = message.value("card").toObject().value("threadId").toString();
                return message.value("id").toString();
            }
            return QString();
        };
        QString t1, t2, t3;
        const QString q1 = post(a, "How do I recover my account on a new phone", &t1);
        const QString q2 = post(b, "Recover my account on a second device", &t2);
        const QString q3 = post(owner, "Which video formats play here", &t3);
        QVERIFY(!q1.isEmpty() && !q2.isEmpty() && !q3.isEmpty() && !t1.isEmpty() && !t2.isEmpty());
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        auto replyIn = [&](ProtocolClient& c, const QString& thread, const QString& words) {
            const QString content = seal(words);
            c.send(MAGIC_CHAT_SEND, { {"content", content}, {"channelId", thread} });
            Frame m;
            for (int i = 0; i < 6; ++i) {
                if (!c.await(MAGIC_CHAT_MESSAGE, &m)) return QString();
                const QJsonObject message = m.payload.value("message").toObject();
                if (message.value("channelId").toString() == thread && message.value("content").toString() == content)
                    return message.value("id").toString();
            }
            return QString();
        };
        const QString answer = replyIn(b, t1, "Use Recover account with your id and phrase.");
        const QString other = replyIn(owner, t1, "And set a new phrase after.");
        QVERIFY(!answer.isEmpty() && !other.isEmpty());
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // A vote: not on one's own answer; once each, the count told to everyone, who gave it to nobody.
        b.send(MAGIC_FORUM_VOTE, { {"replyId", answer}, {"on", true} });
        QVERIFY(b.await(MAGIC_FORUM_VOTE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("OWN_ANSWER"));

        a.send(MAGIC_FORUM_VOTE, { {"replyId", q1}, {"on", true} });
        QVERIFY(a.await(MAGIC_FORUM_VOTE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MESSAGE_NOT_FOUND"));

        a.send(MAGIC_FORUM_VOTE, { {"replyId", answer}, {"on", true} });
        QVERIFY(a.await(MAGIC_FORUM_VOTE_RESPONSE, &f));
        QCOMPARE(f.payload.value("votes").toInt(), 1);
        QVERIFY(f.payload.value("voted").toBool());
        QVERIFY(owner.await(MAGIC_FORUM_VOTES, &f));
        QCOMPARE(f.payload.value("replyId").toString(), answer);
        QCOMPARE(f.payload.value("votes").toInt(), 1);
        QVERIFY(!f.payload.contains("voterId") && !f.payload.contains("userId"));

        a.send(MAGIC_FORUM_VOTE, { {"replyId", answer}, {"on", true} });
        QVERIFY(a.await(MAGIC_FORUM_VOTE_RESPONSE, &f));
        QCOMPARE(f.payload.value("votes").toInt(), 1);
        owner.send(MAGIC_FORUM_VOTE, { {"replyId", answer}, {"on", true} });
        QVERIFY(owner.await(MAGIC_FORUM_VOTE_RESPONSE, &f));
        QCOMPARE(f.payload.value("votes").toInt(), 2);
        owner.send(MAGIC_FORUM_VOTE, { {"replyId", answer}, {"on", false} });
        QVERIFY(owner.await(MAGIC_FORUM_VOTE_RESPONSE, &f));
        QCOMPARE(f.payload.value("votes").toInt(), 1);
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // The answers carry their votes, each reader told whether theirs is among them.
        auto votesIn = [&](ProtocolClient& c, const QString& thread, const QString& reply, bool* voted) {
            c.send(MAGIC_CHANNEL_HISTORY, { {"channelId", thread} });
            Frame h;
            if (!c.await(MAGIC_CHANNEL_HISTORY, &h)) return -2;
            for (const QJsonValue& v : h.payload.value("messages").toArray()) {
                const QJsonObject m = v.toObject();
                if (m.value("id").toString() != reply) continue;
                if (!m.contains("answer")) return -1;
                *voted = m.value("answer").toObject().value("voted").toBool();
                return m.value("answer").toObject().value("votes").toInt();
            }
            return -3;
        };
        bool voted = false;
        QCOMPARE(votesIn(a, t1, answer, &voted), 1);
        QVERIFY(voted);
        QCOMPARE(votesIn(owner, t1, answer, &voted), 1);
        QVERIFY(!voted);

        // Posts like a title being typed: by its words, the closest first; nothing too short.
        a.send(MAGIC_FORUM_SIMILAR, { {"channelId", ask}, {"title", "recover"} });
        QVERIFY(a.await(MAGIC_FORUM_SIMILAR_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        a.send(MAGIC_FORUM_SIMILAR, { {"channelId", ask}, {"title", "recover account phone"} });
        QVERIFY(a.await(MAGIC_FORUM_SIMILAR_RESPONSE, &f));
        QJsonArray found = f.payload.value("posts").toArray();
        QVERIFY2(found.size() == 2, qPrintable(QString::number(found.size())));
        QCOMPARE(found.at(0).toObject().value("id").toString(), q1);
        QCOMPARE(found.at(1).toObject().value("id").toString(), q2);
        QCOMPARE(f.payload.value("title").toString(), QStringLiteral("recover account phone"));

        // Locked: no new replies, but from whoever manages its posts; only they lock it.
        a.send(MAGIC_FORUM_LOCK, { {"postId", q1}, {"locked", true} });
        QVERIFY(a.await(MAGIC_FORUM_LOCK_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        owner.send(MAGIC_FORUM_LOCK, { {"postId", q1}, {"locked", true} });
        QVERIFY(owner.await(MAGIC_FORUM_LOCK_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(b.await(MAGIC_FORUM_UPDATE, &f));
        QVERIFY(f.payload.value("card").toObject().value("locked").toBool());
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        b.send(MAGIC_CHAT_SEND, { {"content", seal("Me too")}, {"channelId", t1} });
        QVERIFY(b.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("POST_LOCKED"));
        QVERIFY(!replyIn(owner, t1, "Locked while we sort it out.").isEmpty());

        // Reactions and votes stay.
        owner.send(MAGIC_FORUM_VOTE, { {"replyId", answer}, {"on", true} });
        QVERIFY(owner.await(MAGIC_FORUM_VOTE_RESPONSE, &f));
        QCOMPARE(f.payload.value("votes").toInt(), 2);
        owner.send(MAGIC_FORUM_LOCK, { {"postId", q1}, {"locked", false} });
        QVERIFY(owner.await(MAGIC_FORUM_LOCK_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // A duplicate: of another post of the forum that is no duplicate itself; locked until reopened.
        owner.send(MAGIC_FORUM_DUPLICATE, { {"postId", q2}, {"originalId", q2} });
        QVERIFY(owner.await(MAGIC_FORUM_DUPLICATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ORIGINAL_NOT_FOUND"));
        a.send(MAGIC_FORUM_DUPLICATE, { {"postId", q2}, {"originalId", q1} });
        QVERIFY(a.await(MAGIC_FORUM_DUPLICATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        owner.send(MAGIC_FORUM_DUPLICATE, { {"postId", q2}, {"originalId", q1} });
        QVERIFY(owner.await(MAGIC_FORUM_DUPLICATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(a.await(MAGIC_FORUM_UPDATE, &f));
        QCOMPARE(f.payload.value("card").toObject().value("duplicateOf").toString(), q1);
        QVERIFY(f.payload.value("card").toObject().value("locked").toBool());

        owner.send(MAGIC_FORUM_LOCK, { {"postId", q2}, {"locked", false} });
        QVERIFY(owner.await(MAGIC_FORUM_LOCK_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("DUPLICATE"));
        owner.send(MAGIC_FORUM_DUPLICATE, { {"postId", q3}, {"originalId", q2} });
        QVERIFY(owner.await(MAGIC_FORUM_DUPLICATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ORIGINAL_DUPLICATE"));

        // Similar questions leave duplicates out: they point to their originals.
        a.send(MAGIC_FORUM_SIMILAR, { {"channelId", ask}, {"title", "recover account phone"} });
        QVERIFY(a.await(MAGIC_FORUM_SIMILAR_RESPONSE, &f));
        QCOMPARE(f.payload.value("posts").toArray().size(), 1);

        owner.send(MAGIC_FORUM_DUPLICATE, { {"postId", q2}, {"originalId", "0"} });
        QVERIFY(owner.await(MAGIC_FORUM_DUPLICATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(a.await(MAGIC_FORUM_UPDATE, &f));
        QVERIFY(!f.payload.value("card").toObject().contains("duplicateOf"));
        QVERIFY(!f.payload.value("card").toObject().value("locked").toBool());
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // Merged into another post of the forum: its answers move, authors, times and votes kept; it is gone.
        a.send(MAGIC_FORUM_MERGE, { {"postId", q1}, {"intoId", q2} });
        QVERIFY(a.await(MAGIC_FORUM_MERGE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        owner.send(MAGIC_FORUM_MERGE, { {"postId", q1}, {"intoId", answer} });
        QVERIFY(owner.await(MAGIC_FORUM_MERGE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TARGET_NOT_FOUND"));
        owner.send(MAGIC_FORUM_MERGE, { {"postId", q1}, {"intoId", q2} });
        QVERIFY(owner.await(MAGIC_FORUM_MERGE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QCOMPARE(f.payload.value("moved").toInt(), 3);
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        QCOMPARE(votesIn(a, t2, answer, &voted), 2);
        QVERIFY(voted);
        b.send(MAGIC_CHANNEL_HISTORY, { {"channelId", t2} });
        QVERIFY(b.await(MAGIC_CHANNEL_HISTORY, &f));
        bool byB = false;
        for (const QJsonValue& v : f.payload.value("messages").toArray())
            if (v.toObject().value("id").toString() == answer) byB = v.toObject().value("userId").toString() == idB_;
        QVERIFY2(byB, "a merged answer lost its author");

        a.send(MAGIC_FORUM_POST, { {"postId", q1} });
        QVERIFY(a.await(MAGIC_FORUM_POST_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("POST_NOT_FOUND"));
        a.send(MAGIC_FORUM_POST, { {"postId", q2} });
        QVERIFY(a.await(MAGIC_FORUM_POST_RESPONSE, &f));
        QCOMPARE(f.payload.value("post").toObject().value("card").toObject().value("replies").toInt(), 3);

        // Out of question and answer mode, nothing is voted on.
        owner.send(MAGIC_FORUM_SETTINGS_SAVE, { {"channelId", ask}, {"content", settings}, {"tagIds", QJsonArray{}}, {"qa", false} });
        QVERIFY(owner.await(MAGIC_FORUM_SETTINGS_SAVE_RESPONSE, &f));
        a.send(MAGIC_FORUM_VOTE, { {"replyId", answer}, {"on", false} });
        QVERIFY(a.await(MAGIC_FORUM_VOTE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_QA"));
        QCOMPARE(votesIn(a, t2, answer, &voted), -1);
    }

    // --- MAGIC_DOCS_*: pages in a tree, one writer at a time, every version kept ---

    void docsPagesNestKeepTheirVersionsAndHaveOneWriterAtATime() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, other, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(loginOwner(other, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        for (ProtocolClient* c : { &owner, &other, &a }) { c->collect(400); c->forget(); }

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Knowledge"}, {"client_id", "temp-dc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "wiki"}, {"client_id", "temp-dw"}, {"category_id", "temp-dc"},
                                {"channel_type", "docs"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "chat"}, {"client_id", "temp-dt"}, {"category_id", "temp-dc"} });

        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-dc").toString(), wiki = ids.value("temp-dw").toString(),
                      chat = ids.value("temp-dt").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, wiki);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        auto words = [&seal](const QString& body) { return seal(QStringLiteral("{\"body\":\"%1\",\"media\":[]}").arg(body)); };
        for (ProtocolClient* c : { &owner, &other, &a }) { c->collect(500); c->forget(); }

        // Written by those let to, which in a new docs channel is nobody but its managers; read by everyone.
        auto create = [&](ProtocolClient& c, const QString& parent, const QString& title, Frame* answer) {
            c.send(MAGIC_DOCS_CREATE, { {"channelId", wiki}, {"parentId", parent}, {"title", seal(title)}, {"content", words(title)} });
            return c.await(MAGIC_DOCS_CREATE_RESPONSE, answer);
        };

        QVERIFY(create(a, "0", "Mine", &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(MAGIC_DOCS_CREATE, { {"channelId", chat}, {"parentId", "0"}, {"title", seal("x")}, {"content", words("x")} });
        QVERIFY(owner.await(MAGIC_DOCS_CREATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        owner.send(MAGIC_DOCS_CREATE, { {"channelId", wiki}, {"parentId", "0"}, {"title", ""}, {"content", words("x")} });
        QVERIFY(owner.await(MAGIC_DOCS_CREATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        QVERIFY(create(owner, "0", "Getting started", &f));
        const QString start = f.payload.value("pageId").toString();
        QVERIFY(!start.isEmpty());

        QVERIFY(a.await(MAGIC_DOCS_UPDATE, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("created"));
        QCOMPARE(f.payload.value("page").toObject().value("id").toString(), start);

        QVERIFY(create(owner, "0", "Server setup", &f));
        const QString setup = f.payload.value("pageId").toString();
        QVERIFY(create(owner, setup, "Docker", &f));
        const QString docker = f.payload.value("pageId").toString();
        QVERIFY(create(owner, docker, "Compose", &f));
        const QString compose = f.payload.value("pageId").toString();
        QVERIFY(create(owner, compose, "Secrets", &f));
        const QString secrets = f.payload.value("pageId").toString();

        QVERIFY(create(owner, secrets, "Too deep", &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TOO_DEEP"));

        QVERIFY(create(owner, chat, "Nowhere", &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("PARENT_NOT_FOUND"));
        for (ProtocolClient* c : { &owner, &other, &a }) { c->collect(300); c->forget(); }

        a.send(MAGIC_DOCS_LIST, { {"channelId", wiki} });
        QVERIFY(a.await(MAGIC_DOCS_LIST_RESPONSE, &f));
        const QJsonArray pages = f.payload.value("pages").toArray();
        QCOMPARE(pages.size(), 5);

        for (const QJsonValue& v : pages) {
            const QJsonObject p = v.toObject();
            if (p.value("id").toString() == setup) QCOMPARE(p.value("position").toInt(), 1);
            if (p.value("id").toString() == docker) QCOMPARE(p.value("parentId").toString(), setup);
        }
        QVERIFY(!f.payload.value("editors").toArray().contains(QString::number(kEveryoneRoleId)));

        a.send(MAGIC_DOCS_LIST, { {"channelId", chat} });
        QVERIFY(a.await(MAGIC_DOCS_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        // One connection holds a page; another, the same account's too, waits.
        owner.send(MAGIC_DOCS_LOCK, { {"pageId", docker}, {"on", true} });
        QVERIFY(owner.await(MAGIC_DOCS_LOCK_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));
        QVERIFY(a.await(MAGIC_DOCS_UPDATE, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("locked"));
        QCOMPARE(f.payload.value("lockedBy").toString(), ownerId_);

        other.send(MAGIC_DOCS_LOCK, { {"pageId", docker}, {"on", true} });
        QVERIFY(other.await(MAGIC_DOCS_LOCK_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("LOCKED"));
        QCOMPARE(f.payload.value("lockedBy").toString(), ownerId_);

        a.send(MAGIC_DOCS_LOCK, { {"pageId", docker}, {"on", true} });
        QVERIFY(a.await(MAGIC_DOCS_LOCK_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        auto save = [&](ProtocolClient& c, int base, const QString& body, Frame* answer) {
            c.send(MAGIC_DOCS_SAVE, { {"pageId", docker}, {"baseVersion", base}, {"title", seal("Docker")}, {"content", words(body)} });
            return c.await(MAGIC_DOCS_SAVE_RESPONSE, answer);
        };

        QVERIFY(save(other, 1, "Not mine to save", &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_LOCKED"));

        QVERIFY(save(owner, 1, "Run it with compose.", &f));
        QCOMPARE(f.payload.value("version").toInt(), 2);

        QVERIFY(save(owner, 1, "From an old copy", &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("VERSION_CHANGED"));

        QVERIFY(a.await(MAGIC_DOCS_UPDATE, &f));
        while (f.payload.value("change").toString() != QLatin1String("saved")) QVERIFY(a.await(MAGIC_DOCS_UPDATE, &f));
        QCOMPARE(f.payload.value("page").toObject().value("version").toInt(), 2);

        // Read as it is now, and each version as it was.
        a.send(MAGIC_DOCS_PAGE, { {"pageId", docker} });
        QVERIFY(a.await(MAGIC_DOCS_PAGE_RESPONSE, &f));
        QCOMPARE(f.payload.value("content").toString().isEmpty(), false);
        QCOMPARE(QString::fromStdString(NCCrypt(key).msgDecrypt(f.payload.value("content").toString().toStdString())),
                 QStringLiteral("{\"body\":\"Run it with compose.\",\"media\":[]}"));
        QCOMPARE(f.payload.value("versionCount").toInt(), 2);
        QCOMPARE(f.payload.value("page").toObject().value("lockedBy").toString(), ownerId_);

        a.send(MAGIC_DOCS_VERSION, { {"pageId", docker}, {"version", 1} });
        QVERIFY(a.await(MAGIC_DOCS_VERSION_RESPONSE, &f));
        QCOMPARE(QString::fromStdString(NCCrypt(key).msgDecrypt(f.payload.value("content").toString().toStdString())),
                 QStringLiteral("{\"body\":\"Docker\",\"media\":[]}"));

        a.send(MAGIC_DOCS_VERSION, { {"pageId", docker}, {"version", 9} });
        QVERIFY(a.await(MAGIC_DOCS_VERSION_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("VERSION_NOT_FOUND"));

        // Brought back only while nobody else holds it; as a new version, the ones after it kept.
        other.send(MAGIC_DOCS_RESTORE, { {"pageId", docker}, {"version", 1}, {"baseVersion", 2} });
        QVERIFY(other.await(MAGIC_DOCS_RESTORE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("LOCKED"));

        owner.send(MAGIC_DOCS_LOCK, { {"pageId", docker}, {"on", false} });
        QVERIFY(owner.await(MAGIC_DOCS_LOCK_RESPONSE, &f));
        a.collect(300); a.forget();
        other.send(MAGIC_DOCS_RESTORE, { {"pageId", docker}, {"version", 1}, {"baseVersion", 2} });
        QVERIFY(other.await(MAGIC_DOCS_RESTORE_RESPONSE, &f));
        QCOMPARE(f.payload.value("version").toInt(), 3);

        a.send(MAGIC_DOCS_HISTORY, { {"pageId", docker} });
        QVERIFY(a.await(MAGIC_DOCS_HISTORY_RESPONSE, &f));
        const QJsonArray versions = f.payload.value("versions").toArray();
        QCOMPARE(versions.size(), 3);
        QCOMPARE(versions.at(0).toObject().value("version").toInt(), 3);
        QCOMPARE(versions.at(0).toObject().value("restoredFrom").toInt(), 1);
        QCOMPARE(f.payload.value("total").toInt(), 3);

        // A few pages at a time, not a whole channel.
        for (const QString& page : { setup, compose, secrets }) {
            owner.send(MAGIC_DOCS_LOCK, { {"pageId", page}, {"on", true} });
            QVERIFY(owner.await(MAGIC_DOCS_LOCK_RESPONSE, &f));
            QCOMPARE(f.status, quint32(0));
        }

        owner.send(MAGIC_DOCS_LOCK, { {"pageId", start}, {"on", true} });
        QVERIFY(owner.await(MAGIC_DOCS_LOCK_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("HOLD_LIMIT"));
        for (const QString& page : { setup, compose, secrets }) {
            owner.send(MAGIC_DOCS_LOCK, { {"pageId", page}, {"on", false} });
            QVERIFY(owner.await(MAGIC_DOCS_LOCK_RESPONSE, &f));
        }

        // A connection that goes lets go of what it held.
        other.send(MAGIC_DOCS_LOCK, { {"pageId", start}, {"on", true} });
        QVERIFY(other.await(MAGIC_DOCS_LOCK_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));

        a.collect(300); a.forget();
        other.close();

        bool released = false;
        for (int i = 0; i < 6 && !released && a.await(MAGIC_DOCS_UPDATE, &f); ++i)
            released = f.payload.value("change").toString() == QLatin1String("unlocked") && f.payload.value("pageId").toString() == start;
        QVERIFY2(released, "a page stayed held after its connection went");

        // Moved anywhere but inside itself, the rows numbered again.
        owner.send(MAGIC_DOCS_MOVE, { {"pageId", docker}, {"parentId", compose}, {"index", 0} });
        QVERIFY(owner.await(MAGIC_DOCS_MOVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("PARENT_NOT_FOUND"));

        owner.send(MAGIC_DOCS_MOVE, { {"pageId", start}, {"parentId", secrets}, {"index", 0} });
        QVERIFY(owner.await(MAGIC_DOCS_MOVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TOO_DEEP"));

        a.collect(300); a.forget();
        owner.send(MAGIC_DOCS_MOVE, { {"pageId", docker}, {"parentId", "0"}, {"index", 0} });
        QVERIFY(owner.await(MAGIC_DOCS_MOVE_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));

        QVERIFY(a.await(MAGIC_DOCS_UPDATE, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("moved"));

        QHash<QString, QPair<QString, int>> places;
        for (const QJsonValue& v : f.payload.value("places").toArray())
            places.insert(v.toObject().value("id").toString(), { v.toObject().value("parentId").toString(), v.toObject().value("position").toInt() });
        QCOMPARE(places.value(docker), qMakePair(QStringLiteral("0"), 0));
        QCOMPARE(places.value(start), qMakePair(QStringLiteral("0"), 1));
        QCOMPARE(places.value(setup), qMakePair(QStringLiteral("0"), 2));

        // Making pages is not deleting other people's: a page of one's own
        // goes alone, and one with someone else's inside it does not go at all.
        QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "set_permissions"}, {"kind", "channel"}, {"id", wiki},
                                  {"roleId", QString::number(kEveryoneRoleId)}, {"allow", QString::number(CreatePages)}, {"deny", "0"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        for (ProtocolClient* c : { &owner, &other, &a }) { c->collect(500); c->forget(); }

        QVERIFY(create(a, "0", "Mine", &f));
        const QString mine = f.payload.value("pageId").toString();
        QVERIFY2(!mine.isEmpty(), qPrintable(f.payload.value("error").toString()));

        a.send(MAGIC_DOCS_MOVE, { {"pageId", setup}, {"parentId", mine}, {"index", 0} });
        QVERIFY(a.await(MAGIC_DOCS_MOVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        a.send(MAGIC_DOCS_DELETE, { {"pageId", mine} });
        QVERIFY(a.await(MAGIC_DOCS_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        a.send(MAGIC_DOCS_HISTORY, { {"pageId", setup} });
        QVERIFY(a.await(MAGIC_DOCS_HISTORY_RESPONSE, &f));
        QVERIFY2(!f.payload.contains("error"), "someone else's page went with a page it was moved into");

        owner.send(MAGIC_DOCS_MOVE, { {"pageId", setup}, {"parentId", "0"}, {"index", 2} });
        QVERIFY(owner.await(MAGIC_DOCS_MOVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        a.send(MAGIC_DOCS_DELETE, { {"pageId", mine} });
        QVERIFY(a.await(MAGIC_DOCS_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("removed").toInt(), 1);

        QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "clear_permissions"}, {"kind", "channel"}, {"id", wiki},
                                  {"roleId", QString::number(kEveryoneRoleId)} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        for (ProtocolClient* c : { &owner, &other, &a }) { c->collect(500); c->forget(); }

        // A page's files go where the page goes, and with it.
        QString error;
        const QString file = uploadBlob(owner, randomBlob(2048), QString(), &error);
        QVERIFY2(!file.isEmpty(), qPrintable(error));

        owner.send(MAGIC_DOCS_CREATE, { {"channelId", wiki}, {"parentId", "0"}, {"title", seal("Pictures")},
                                         {"content", words("A picture")}, {"attachments", QJsonArray{ file }} });
        QVERIFY(owner.await(MAGIC_DOCS_CREATE_RESPONSE, &f));
        const QString pictures = f.payload.value("pageId").toString();
        QVERIFY(!pictures.isEmpty());
        QVERIFY(!fetchBlob(a, file, &error).isEmpty());

        // Deleted by its creator or a moderator, with what is inside it.
        a.send(MAGIC_DOCS_DELETE, { {"pageId", setup} });
        QVERIFY(a.await(MAGIC_DOCS_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.collect(300); a.forget();
        owner.send(MAGIC_DOCS_DELETE, { {"pageId", docker} });
        QVERIFY(owner.await(MAGIC_DOCS_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("removed").toInt(), 3);

        QVERIFY(a.await(MAGIC_DOCS_UPDATE, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("deleted"));
        QCOMPARE(f.payload.value("pageIds").toArray().size(), 3);

        a.send(MAGIC_DOCS_HISTORY, { {"pageId", compose} });
        QVERIFY(a.await(MAGIC_DOCS_HISTORY_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("PAGE_NOT_FOUND"));

        owner.send(MAGIC_DOCS_DELETE, { {"pageId", pictures} });
        QVERIFY(owner.await(MAGIC_DOCS_DELETE_RESPONSE, &f));
        QVERIFY(fetchBlob(a, file, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("NOT_FOUND"));

        // The channel gone, its pages and versions go too.
        QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "delete_channel"}, {"id", wiki} } }, &f));
        QVERIFY(f.payload.value("success").toBool());
        QCOMPARE(server_.mongoCount("doc_pages", QStringLiteral("{channelId: NumberLong('%1')}").arg(wiki)), 0);
        QCOMPARE(server_.mongoCount("doc_versions", QStringLiteral("{channelId: NumberLong('%1')}").arg(wiki)), 0);
    }

    // --- MAGIC_LIST_*: items in columns, changed by their makers, assignees and moderators ---

    void docsCommentsAndSuggestionsKeepToWhoMayReadAndWrite() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        for (ProtocolClient* c : { &owner, &a }) { c->collect(400); c->forget(); }

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Notes"}, {"client_id", "temp-nc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "notes"}, {"client_id", "temp-nw"}, {"category_id", "temp-nc"},
                                {"channel_type", "docs"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-nc").toString(), wiki = ids.value("temp-nw").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, wiki);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        auto create = [&](const QString& title) {
            owner.send(MAGIC_DOCS_CREATE, { {"channelId", wiki}, {"parentId", "0"}, {"title", seal(title)},
                                            {"content", seal(QStringLiteral("{\"body\":\"%1\",\"media\":[]}").arg(title))} });
            Frame made;
            return owner.await(MAGIC_DOCS_CREATE_RESPONSE, &made) ? made.payload.value("pageId").toString() : QString();
        };
        const QString page = create("Open"), hidden = create("Hidden");
        QVERIFY(!page.isEmpty() && !hidden.isEmpty());
        owner.send(MAGIC_DOCS_ACCESS, { {"pageId", hidden}, {"rows", QJsonArray{ QJsonObject{
            {"roleId", QString::number(kEveryoneRoleId)}, {"read", 2}, {"edit", 0} } }} });
        QVERIFY(owner.await(MAGIC_DOCS_ACCESS_RESPONSE, &f));
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        auto add = [&](ProtocolClient& c, const QString& pageId, const QString& thread, int kind, const QString& content) {
            c.send(MAGIC_DOCS_COMMENT_ADD, { {"pageId", pageId}, {"threadId", thread}, {"kind", kind}, {"content", content} });
            Frame r;
            if (!c.await(MAGIC_DOCS_COMMENT_ADD_RESPONSE, &r)) return QStringLiteral("NO_ANSWER");
            return r.status == 0 ? r.payload.value("commentId").toString() : QStringLiteral("!") + r.payload.value("error").toString();
        };
        auto request = [&](ProtocolClient& c, quint32 magic, quint32 answer, const QJsonObject& body) {
            c.send(magic, body);
            Frame r;
            if (!c.await(answer, &r)) return QStringLiteral("NO_ANSWER");
            return r.status == 0 ? QStringLiteral("ok") : r.payload.value("error").toString();
        };

        // A reader with Send Messages comments and suggests; readers are told.
        const QString note = add(a, page, "0", 0, seal("{\"text\":\"Why?\",\"quote\":\"Open\",\"block\":0,\"from\":0}"));
        QVERIFY2(!note.startsWith('!'), qPrintable(note));
        QVERIFY(owner.await(MAGIC_DOCS_UPDATE, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("comments"));
        QCOMPARE(f.payload.value("pageId").toString(), page);
        const QString suggestion = add(a, page, "0", 1, seal("{\"text\":\"\",\"quote\":\"Open\",\"block\":0,\"from\":0,\"replacement\":\"Opened\"}"));
        QVERIFY2(!suggestion.startsWith('!'), qPrintable(suggestion));

        // Replies: to a thread of that page, never as a suggestion; nothing malformed or too long.
        const QString reply = add(owner, page, note, 0, seal("{\"text\":\"Because.\"}"));
        QVERIFY2(!reply.startsWith('!'), qPrintable(reply));
        QCOMPARE(add(a, page, note, 1, seal("x")), QStringLiteral("!INVALID_FORMAT"));
        QCOMPARE(add(a, page, "424242", 0, seal("x")), QStringLiteral("!COMMENT_NOT_FOUND"));
        QCOMPARE(add(a, hidden, note, 0, seal("x")), QStringLiteral("!PAGE_NOT_FOUND"));
        QCOMPARE(add(a, page, "0", 2, seal("x")), QStringLiteral("!INVALID_FORMAT"));
        QCOMPARE(add(a, page, "0", 0, QString(docs::kMaxSealedCommentChars + 1, QLatin1Char('a'))), QStringLiteral("!INVALID_FORMAT"));

        // A page hidden from the member: nothing said about it reaches them, nor can they say anything.
        QCOMPARE(request(a, MAGIC_DOCS_COMMENTS, MAGIC_DOCS_COMMENTS_RESPONSE, { {"pageId", hidden} }), QStringLiteral("PAGE_NOT_FOUND"));
        QCOMPARE(add(a, hidden, "0", 0, seal("x")), QStringLiteral("!PAGE_NOT_FOUND"));
        const QString secret = add(owner, hidden, "0", 0, seal("{\"text\":\"secret\"}"));
        QVERIFY2(!secret.startsWith('!'), qPrintable(secret));
        for (const Frame& seen : a.collect(800))
            if (seen.magic == MAGIC_DOCS_UPDATE) QVERIFY2(seen.payload.value("pageId").toString() != hidden, "a member heard of a hidden page's comments");

        a.send(MAGIC_DOCS_COMMENTS, { {"pageId", page} });
        QVERIFY(a.await(MAGIC_DOCS_COMMENTS_RESPONSE, &f));
        QCOMPARE(f.payload.value("comments").toArray().size(), 3);

        // Settling is the page's editors'; once. A suggestion is settled, not resolved.
        QCOMPARE(request(a, MAGIC_DOCS_SUGGESTION_SETTLE, MAGIC_DOCS_SUGGESTION_SETTLE_RESPONSE, { {"commentId", suggestion}, {"accepted", true} }),
                 QStringLiteral("FORBIDDEN"));
        QCOMPARE(request(owner, MAGIC_DOCS_SUGGESTION_SETTLE, MAGIC_DOCS_SUGGESTION_SETTLE_RESPONSE, { {"commentId", note}, {"accepted", true} }),
                 QStringLiteral("COMMENT_NOT_FOUND"));
        QCOMPARE(request(owner, MAGIC_DOCS_SUGGESTION_SETTLE, MAGIC_DOCS_SUGGESTION_SETTLE_RESPONSE, { {"commentId", suggestion}, {"accepted", true} }),
                 QStringLiteral("ok"));
        QCOMPARE(request(owner, MAGIC_DOCS_SUGGESTION_SETTLE, MAGIC_DOCS_SUGGESTION_SETTLE_RESPONSE, { {"commentId", suggestion}, {"accepted", false} }),
                 QStringLiteral("SUGGESTION_SETTLED"));
        QCOMPARE(request(a, MAGIC_DOCS_COMMENT_RESOLVE, MAGIC_DOCS_COMMENT_RESOLVE_RESPONSE, { {"commentId", suggestion}, {"resolved", true} }),
                 QStringLiteral("INVALID_FORMAT"));

        // Resolving: its author, or an editor; a resolved thread takes no replies.
        QCOMPARE(request(a, MAGIC_DOCS_COMMENT_RESOLVE, MAGIC_DOCS_COMMENT_RESOLVE_RESPONSE, { {"commentId", secret}, {"resolved", true} }),
                 QStringLiteral("COMMENT_NOT_FOUND"));
        QCOMPARE(request(a, MAGIC_DOCS_COMMENT_RESOLVE, MAGIC_DOCS_COMMENT_RESOLVE_RESPONSE, { {"commentId", note}, {"resolved", true} }),
                 QStringLiteral("ok"));
        QCOMPARE(add(owner, page, note, 0, seal("x")), QStringLiteral("!COMMENT_NOT_FOUND"));
        QCOMPARE(request(owner, MAGIC_DOCS_COMMENT_RESOLVE, MAGIC_DOCS_COMMENT_RESOLVE_RESPONSE, { {"commentId", note}, {"resolved", false} }),
                 QStringLiteral("ok"));

        // Deleting: its author, or whoever manages pages over them; a thread takes its replies with it, so its author
        // may not once someone they do not outrank replied, and a manager over everyone in it may.
        QCOMPARE(request(a, MAGIC_DOCS_COMMENT_DELETE, MAGIC_DOCS_COMMENT_DELETE_RESPONSE, { {"commentId", reply} }), QStringLiteral("FORBIDDEN"));
        QCOMPARE(request(a, MAGIC_DOCS_COMMENT_DELETE, MAGIC_DOCS_COMMENT_DELETE_RESPONSE, { {"commentId", note} }), QStringLiteral("FORBIDDEN"));
        QCOMPARE(request(owner, MAGIC_DOCS_COMMENT_DELETE, MAGIC_DOCS_COMMENT_DELETE_RESPONSE, { {"commentId", note} }), QStringLiteral("ok"));
        owner.collect(400); owner.forget();
        owner.send(MAGIC_DOCS_COMMENTS, { {"pageId", page} });
        QVERIFY(owner.await(MAGIC_DOCS_COMMENTS_RESPONSE, &f));
        QCOMPARE(f.payload.value("comments").toArray().size(), 1);

        // A page deleted: what was said about it with it.
        QCOMPARE(request(owner, MAGIC_DOCS_DELETE, MAGIC_DOCS_DELETE_RESPONSE, { {"pageId", page} }), QStringLiteral("ok"));
        QCOMPARE(request(owner, MAGIC_DOCS_COMMENTS, MAGIC_DOCS_COMMENTS_RESPONSE, { {"pageId", page} }), QStringLiteral("PAGE_NOT_FOUND"));
        QCOMPARE(request(owner, MAGIC_DOCS_COMMENT_DELETE, MAGIC_DOCS_COMMENT_DELETE_RESPONSE, { {"commentId", suggestion} }),
                 QStringLiteral("COMMENT_NOT_FOUND"));
    }

    void docsPagesNarrowWhoSeesThemLinkBackAndKeepTemplates() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        for (ProtocolClient* c : { &owner, &a }) { c->collect(400); c->forget(); }

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Handbook"}, {"client_id", "temp-hc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "handbook"}, {"client_id", "temp-hw"}, {"category_id", "temp-hc"},
                                {"channel_type", "docs"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-hc").toString(), wiki = ids.value("temp-hw").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, wiki);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        auto words = [&seal](const QString& body) { return seal(QStringLiteral("{\"body\":\"%1\",\"media\":[]}").arg(body)); };
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        auto create = [&](const QString& parent, const QString& title, const QJsonArray& links) {
            QJsonObject req{ {"channelId", wiki}, {"parentId", parent}, {"title", seal(title)}, {"content", words(title)} };
            if (!links.isEmpty()) req["links"] = links;
            owner.send(MAGIC_DOCS_CREATE, req);
            Frame made;
            return owner.await(MAGIC_DOCS_CREATE_RESPONSE, &made) ? made.payload.value("pageId").toString() : QString();
        };
        const QString staff = create("0", "Staff", {});
        const QString inside = create(staff, "Pay", {});
        const QString open = create("0", "Welcome", QJsonArray{ staff, "999999", staff });
        QVERIFY(!staff.isEmpty() && !inside.isEmpty() && !open.isEmpty());
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        auto listed = [&](ProtocolClient& c) {
            c.send(MAGIC_DOCS_LIST, { {"channelId", wiki} });
            Frame list;
            QSet<QString> out;
            if (c.await(MAGIC_DOCS_LIST_RESPONSE, &list))
                for (const QJsonValue& v : list.payload.value("pages").toArray()) out.insert(v.toObject().value("id").toString());
            return out;
        };
        QCOMPARE(listed(a), (QSet<QString>{ staff, inside, open }));

        // Backlinks, of real pages, once each; the rows only for whoever may change them.
        owner.send(MAGIC_DOCS_PAGE, { {"pageId", staff} });
        QVERIFY(owner.await(MAGIC_DOCS_PAGE_RESPONSE, &f));
        QCOMPARE(f.payload.value("backlinks").toArray(), (QJsonArray{ open }));
        QVERIFY(f.payload.contains("access"));
        a.send(MAGIC_DOCS_PAGE, { {"pageId", staff} });
        QVERIFY(a.await(MAGIC_DOCS_PAGE_RESPONSE, &f));
        QVERIFY(!f.payload.contains("access"));

        // Rows: only from a manager, well formed, naming roles there are and never the owner's.
        a.send(MAGIC_DOCS_ACCESS, { {"pageId", staff}, {"rows", QJsonArray{}} });
        QVERIFY(a.await(MAGIC_DOCS_ACCESS_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        const QJsonObject hide{ {"roleId", QString::number(kEveryoneRoleId)}, {"read", 2}, {"edit", 0} };
        owner.send(MAGIC_DOCS_ACCESS, { {"pageId", staff}, {"rows", QJsonArray{ hide, hide }} });
        QVERIFY(owner.await(MAGIC_DOCS_ACCESS_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        owner.send(MAGIC_DOCS_ACCESS, { {"pageId", staff}, {"rows", QJsonArray{ QJsonObject{ {"roleId", QString::number(kOwnerRoleId)}, {"read", 1} } }} });
        QVERIFY(owner.await(MAGIC_DOCS_ACCESS_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ROLE_NOT_FOUND"));

        // Hidden from everyone: gone for a member, with what is below it, everywhere it could be read.
        owner.send(MAGIC_DOCS_ACCESS, { {"pageId", staff}, {"rows", QJsonArray{ hide }} });
        QVERIFY(owner.await(MAGIC_DOCS_ACCESS_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(a.await(MAGIC_DOCS_UPDATE, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("access"));
        a.collect(300); a.forget();

        QCOMPARE(listed(a), (QSet<QString>{ open }));
        QCOMPARE(listed(owner), (QSet<QString>{ staff, inside, open }));
        for (const QString& hidden : { staff, inside }) {
            a.send(MAGIC_DOCS_PAGE, { {"pageId", hidden} });
            QVERIFY(a.await(MAGIC_DOCS_PAGE_RESPONSE, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("PAGE_NOT_FOUND"));
            a.send(MAGIC_DOCS_HISTORY, { {"pageId", hidden} });
            QVERIFY(a.await(MAGIC_DOCS_HISTORY_RESPONSE, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("PAGE_NOT_FOUND"));
        }

        // A save of a hidden page reaches the manager, not the member.
        owner.send(MAGIC_DOCS_LOCK, { {"pageId", inside}, {"on", true} });
        QVERIFY(owner.await(MAGIC_DOCS_LOCK_RESPONSE, &f));
        owner.send(MAGIC_DOCS_SAVE, { {"pageId", inside}, {"baseVersion", 1}, {"title", seal("Pay")}, {"content", words("Pay, again")} });
        QVERIFY(owner.await(MAGIC_DOCS_SAVE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        for (const Frame& seen : a.collect(800))
            if (seen.magic == MAGIC_DOCS_UPDATE)
                QVERIFY2(seen.payload.value("page").toObject().value("id").toString() != inside
                         && seen.payload.value("pageId").toString() != inside, "a member was told of a page hidden from them");
        owner.send(MAGIC_DOCS_LOCK, { {"pageId", inside}, {"on", false} });
        owner.collect(400); owner.forget();

        // Templates: for those who write pages; kept and removed by managers.
        a.send(MAGIC_DOCS_TEMPLATES, { {"channelId", wiki} });
        QVERIFY(a.await(MAGIC_DOCS_TEMPLATES_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        a.send(MAGIC_DOCS_TEMPLATE_SAVE, { {"channelId", wiki}, {"title", seal("Mine")}, {"content", words("x")} });
        QVERIFY(a.await(MAGIC_DOCS_TEMPLATE_SAVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(MAGIC_DOCS_TEMPLATE_SAVE, { {"channelId", wiki}, {"title", seal("Release notes")}, {"content", words("## New")} });
        QVERIFY(owner.await(MAGIC_DOCS_TEMPLATE_SAVE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        const QString templateId = f.payload.value("templateId").toString();
        owner.send(MAGIC_DOCS_TEMPLATES, { {"channelId", wiki} });
        QVERIFY(owner.await(MAGIC_DOCS_TEMPLATES_RESPONSE, &f));
        QCOMPARE(f.payload.value("templates").toArray().size(), 1);
        QCOMPARE(f.payload.value("templates").toArray().first().toObject().value("id").toString(), templateId);

        owner.send(MAGIC_DOCS_TEMPLATE_DELETE, { {"templateId", templateId} });
        QVERIFY(owner.await(MAGIC_DOCS_TEMPLATE_DELETE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        owner.send(MAGIC_DOCS_TEMPLATE_DELETE, { {"templateId", templateId} });
        QVERIFY(owner.await(MAGIC_DOCS_TEMPLATE_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TEMPLATE_NOT_FOUND"));
    }

    void listItemsRepeatOnceAndListsStartFromTemplates() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        for (ProtocolClient* c : { &owner, &a }) { c->collect(400); c->forget(); }
        QVERIFY(everyoneAlso(owner, CreateListItems));
        EveryoneBack everyoneBack{ *this, owner };

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Chores"}, {"client_id", "temp-rc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "chores"}, {"client_id", "temp-rl"}, {"category_id", "temp-rc"},
                                {"channel_type", "list"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-rc").toString(), list = ids.value("temp-rl").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category; QString list; QStringList templates;
            ~Cleanup() {
                Frame done;
                for (const QString& t : templates) {
                    owner.send(MAGIC_LIST_TEMPLATE_DELETE, { {"channelId", list}, {"templateId", t} });
                    owner.collect(200);
                }
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category, list, {} };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, list);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        const QString words = seal("{\"body\":\"\",\"checklist\":[\"bins\",\"floor\"]}");
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        auto create = [&](const QJsonObject& extra) {
            QJsonObject request{ {"channelId", list}, {"column", "planned"}, {"title", seal("Clean")}, {"content", words},
                                 {"checks", QJsonArray{ true, false }} };
            for (auto it = extra.begin(); it != extra.end(); ++it) request[it.key()] = it.value();
            a.send(MAGIC_LIST_CREATE, request);
            Frame r;
            if (!a.await(MAGIC_LIST_CREATE_RESPONSE, &r)) return QStringLiteral("NO_ANSWER");
            return r.status == 0 ? r.payload.value("itemId").toString() : QStringLiteral("!") + r.payload.value("error").toString();
        };
        auto items = [&] {
            a.send(MAGIC_LIST_GET, { {"channelId", list} });
            Frame r;
            QHash<QString, lists::ItemInfo> out;
            if (a.await(MAGIC_LIST_GET_RESPONSE, &r))
                for (const QJsonValue& v : r.payload.value("items").toArray()) {
                    const auto i = lists::ItemInfo::fromJson(v.toObject());
                    out.insert(QString::number(i.id), i);
                }
            return out;
        };

        // A repeat counts from a due date: none without one, nothing out of range.
        QCOMPARE(create({ {"repeat", lists::Weekly} }), QStringLiteral("!DUE_REQUIRED"));
        QCOMPARE(create({ {"repeat", 9}, {"due", "2026-11-10"} }), QStringLiteral("!INVALID_FORMAT"));
        const QString weekly = create({ {"repeat", lists::Weekly}, {"due", "2026-11-10"} });
        QVERIFY2(!weekly.startsWith('!'), qPrintable(weekly));
        QCOMPARE(items().value(weekly).repeat, int(lists::Weekly));

        // Done: its next copy, in the first column, due again, nothing ticked; the repeat goes with it.
        a.collect(400); a.forget();
        a.send(MAGIC_LIST_MOVE, { {"itemId", weekly}, {"column", "done"}, {"index", 0} });
        QVERIFY(a.await(MAGIC_LIST_MOVE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        a.collect(600);
        auto now = items();
        QCOMPARE(now.size(), 2);
        QCOMPARE(now.value(weekly).repeat, 0);
        lists::ItemInfo next;
        for (const auto& i : std::as_const(now)) if (QString::number(i.id) != weekly) next = i;
        QCOMPARE(next.column, QStringLiteral("ideas"));
        QCOMPARE(next.repeat, int(lists::Weekly));
        QCOMPARE(next.checks, (QVector<bool>{ false, false }));
        QCOMPARE(next.due, lists::nextDue("2026-11-10", lists::Weekly, QDateTime::currentDateTimeUtc().date()));

        // Back out and in again: no second copy.
        for (const char* column : { "progress", "done" }) {
            a.send(MAGIC_LIST_MOVE, { {"itemId", weekly}, {"column", column}, {"index", 0} });
            QVERIFY(a.await(MAGIC_LIST_MOVE_RESPONSE, &f));
        }
        a.collect(400);
        QCOMPARE(items().size(), 2);

        // A due date taken away takes the repeat with it.
        a.send(MAGIC_LIST_EDIT, { {"itemId", QString::number(next.id)}, {"due", ""} });
        QVERIFY(a.await(MAGIC_LIST_EDIT_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(items().value(QString::number(next.id)).repeat, 0);
        a.send(MAGIC_LIST_EDIT, { {"itemId", QString::number(next.id)}, {"repeat", lists::Daily} });
        QVERIFY(a.await(MAGIC_LIST_EDIT_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("DUE_REQUIRED"));

        // Templates: for list managers only, well formed, kept for the server.
        const QJsonObject chores{ {"name", "Chores"}, {"columns", QJsonArray{ QJsonObject{ {"name", "To do"}, {"colour", 0} },
                                                                              QJsonObject{ {"name", "Done"}, {"colour", 3} } }},
                                  {"labels", QJsonArray{}},
                                  {"items", QJsonArray{ QJsonObject{ {"title", "Bins"}, {"column", 0}, {"label", -1}, {"checklist", QJsonArray()} } }} };
        a.send(MAGIC_LIST_TEMPLATES, { {"channelId", list} });
        QVERIFY(a.await(MAGIC_LIST_TEMPLATES_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        a.send(MAGIC_LIST_TEMPLATE_SAVE, { {"channelId", list}, {"template", chores} });
        QVERIFY(a.await(MAGIC_LIST_TEMPLATE_SAVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        QJsonObject broken = chores;
        broken["columns"] = QJsonArray();
        owner.send(MAGIC_LIST_TEMPLATE_SAVE, { {"channelId", list}, {"template", broken} });
        QVERIFY(owner.await(MAGIC_LIST_TEMPLATE_SAVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        owner.send(MAGIC_LIST_TEMPLATE_SAVE, { {"channelId", list}, {"template", chores} });
        QVERIFY(owner.await(MAGIC_LIST_TEMPLATE_SAVE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        const QString kept = f.payload.value("templateId").toString();
        cleanup.templates << kept;
        owner.send(MAGIC_LIST_TEMPLATES, { {"channelId", list} });
        QVERIFY(owner.await(MAGIC_LIST_TEMPLATES_RESPONSE, &f));
        bool found = false;
        for (const QJsonValue& v : f.payload.value("templates").toArray())
            found = found || (v.toObject().value("id").toString() == kept && v.toObject().value("template").toObject() == *lists::templateFrom(chores));
        QVERIFY(found);

        // Applied: the columns and samples, all or nothing, and only by a manager who adds items.
        const QString settings = seal("{\"columns\":[{\"id\":\"ideas\",\"name\":\"To do\",\"colour\":0},{\"id\":\"fin\",\"name\":\"Done\",\"colour\":3}],\"labels\":[]}");
        const QJsonObject sample{ {"column", "ideas"}, {"title", seal("Bins")}, {"content", seal("{\"body\":\"\",\"checklist\":[]}")}, {"checks", QJsonArray()} };
        auto apply = [&](ProtocolClient& c, const QJsonArray& samples) {
            c.send(MAGIC_LIST_TEMPLATE_APPLY, { {"channelId", list}, {"content", settings}, {"columnIds", QJsonArray{ "ideas", "fin" }},
                                                {"labelIds", QJsonArray()}, {"items", samples} });
            Frame r;
            if (!c.await(MAGIC_LIST_TEMPLATE_APPLY_RESPONSE, &r)) return QStringLiteral("NO_ANSWER");
            return r.status == 0 ? QStringLiteral("ok") : r.payload.value("error").toString();
        };
        QCOMPARE(apply(a, QJsonArray{ sample }), QStringLiteral("FORBIDDEN"));
        QJsonObject stray = sample;
        stray["column"] = "planned";
        QCOMPARE(apply(owner, QJsonArray{ stray }), QStringLiteral("COLUMN_NOT_FOUND"));
        QCOMPARE(items().size(), 2);
        QCOMPARE(apply(owner, QJsonArray{ sample }), QStringLiteral("ok"));
        a.collect(600);
        now = items();
        QCOMPARE(now.size(), 3);
        for (const auto& i : std::as_const(now)) QVERIFY2(i.column == "ideas" || i.column == "fin", qPrintable(i.column));

        // Removed by its maker; then gone.
        owner.send(MAGIC_LIST_TEMPLATE_DELETE, { {"channelId", list}, {"templateId", kept} });
        QVERIFY(owner.await(MAGIC_LIST_TEMPLATE_DELETE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        cleanup.templates.clear();
        owner.send(MAGIC_LIST_TEMPLATE_DELETE, { {"channelId", list}, {"templateId", kept} });
        QVERIFY(owner.await(MAGIC_LIST_TEMPLATE_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TEMPLATE_NOT_FOUND"));
    }

    void listItemsMoveBetweenColumnsAndKeepTheirVotesChecksAndComments() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }
        // Nothing is anyone's to add until it is given: here, everyone's.
        QVERIFY(everyoneAlso(owner, CreateListItems));
        EveryoneBack everyoneBack{ *this, owner };

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Planning"}, {"client_id", "temp-lc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "roadmap"}, {"client_id", "temp-lr"}, {"category_id", "temp-lc"},
                                {"channel_type", "list"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "chat"}, {"client_id", "temp-lt"}, {"category_id", "temp-lc"} });

        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-lc").toString(), roadmap = ids.value("temp-lr").toString(),
                      chat = ids.value("temp-lt").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, roadmap);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        auto words = [&seal](const QString& body) { return seal(QStringLiteral("{\"body\":\"%1\",\"checklist\":[\"one\",\"two\"]}").arg(body)); };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        // A new list: the columns every list starts with, nothing in them.
        a.send(MAGIC_LIST_GET, { {"channelId", roadmap} });
        QVERIFY(a.await(MAGIC_LIST_GET_RESPONSE, &f));
        QCOMPARE(f.payload.value("columnIds").toArray(), (QJsonArray{ "ideas", "planned", "progress", "done" }));
        QCOMPARE(f.payload.value("items").toArray().size(), 0);
        QCOMPARE(f.payload.value("settings").toString(), QString());

        a.send(MAGIC_LIST_GET, { {"channelId", chat} });
        QVERIFY(a.await(MAGIC_LIST_GET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        // Added by anyone who may post: in a column it has, with a label it has, for someone who can see it.
        auto create = [&](ProtocolClient& c, const QJsonObject& extra, Frame* answer) {
            QJsonObject request{ {"channelId", roadmap}, {"column", "ideas"}, {"title", seal("Threads")}, {"content", words("Branching")},
                                 {"checks", QJsonArray{ false, false }} };
            for (auto it = extra.begin(); it != extra.end(); ++it) request[it.key()] = it.value();
            c.send(MAGIC_LIST_CREATE, request);
            return c.await(MAGIC_LIST_CREATE_RESPONSE, answer);
        };

        QVERIFY(create(a, { {"column", "nope"} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("COLUMN_NOT_FOUND"));
        QVERIFY(create(a, { {"label", "bug"} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("LABEL_NOT_FOUND"));
        QVERIFY(create(a, { {"assignee", "999999999"} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ASSIGNEE_INVALID"));
        QVERIFY(create(a, { {"due", "2026-02-30"} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        QVERIFY(create(a, {}, &f));
        const QString first = f.payload.value("itemId").toString();
        QVERIFY(!first.isEmpty());

        QVERIFY(b.await(MAGIC_LIST_UPDATE, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("item"));
        QCOMPARE(f.payload.value("item").toObject().value("id").toString(), first);
        QVERIFY(!f.payload.value("item").toObject().contains("voted"));

        QVERIFY(create(a, { {"assignee", idB_}, {"due", "2026-10-24"} }, &f));
        const QString second = f.payload.value("itemId").toString();
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // Moved by the one it is assigned to; not changed by somebody it is nothing to.
        b.send(MAGIC_LIST_MOVE, { {"itemId", second}, {"column", "progress"}, {"index", 0} });
        QVERIFY(b.await(MAGIC_LIST_MOVE_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));
        QVERIFY(a.await(MAGIC_LIST_UPDATE, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("moved"));
        QCOMPARE(f.payload.value("places").toArray().at(0).toObject().value("column").toString(), QStringLiteral("progress"));

        b.send(MAGIC_LIST_EDIT, { {"itemId", first}, {"due", "2026-11-01"} });
        QVERIFY(b.await(MAGIC_LIST_EDIT_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        b.send(MAGIC_LIST_MOVE, { {"itemId", first}, {"column", "done"}, {"index", 0} });
        QVERIFY(b.await(MAGIC_LIST_MOVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Checked off by its maker, an entry it has; voted for once by anyone.
        a.send(MAGIC_LIST_CHECK, { {"itemId", first}, {"index", 1}, {"done", true} });
        QVERIFY(a.await(MAGIC_LIST_CHECK_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));

        a.send(MAGIC_LIST_CHECK, { {"itemId", first}, {"index", 5}, {"done", true} });
        QVERIFY(a.await(MAGIC_LIST_CHECK_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        for (bool on : { true, true }) {
            b.send(MAGIC_LIST_VOTE, { {"itemId", first}, {"on", on} });
            QVERIFY(b.await(MAGIC_LIST_VOTE_RESPONSE, &f));
        }

        QVERIFY(a.await(MAGIC_LIST_UPDATE, &f));
        while (f.payload.value("change").toString() != QLatin1String("vote")) QVERIFY(a.await(MAGIC_LIST_UPDATE, &f));

        a.collect(300);
        b.send(MAGIC_LIST_GET, { {"channelId", roadmap} });
        QVERIFY(b.await(MAGIC_LIST_GET_RESPONSE, &f));

        for (const QJsonValue& v : f.payload.value("items").toArray()) {
            const QJsonObject item = v.toObject();
            if (item.value("id").toString() != first) continue;
            QCOMPARE(item.value("votes").toInt(), 1);
            QVERIFY(item.value("voted").toBool());
            QCOMPARE(item.value("checks").toArray(), (QJsonArray{ false, true }));
        }

        // Columns and labels, by whoever manages the list's channels; what sat in a column that went, in the first.
        const QString settings = seal(QStringLiteral("{\"columns\":[{\"id\":\"ideas\",\"name\":\"Ideas\",\"colour\":0},"
                                                     "{\"id\":\"shipped\",\"name\":\"Shipped\",\"colour\":3}],"
                                                     "\"labels\":[{\"id\":\"bug\",\"name\":\"Bug\",\"colour\":4}]}"));
        a.send(MAGIC_LIST_SETTINGS_SAVE, { {"channelId", roadmap}, {"content", settings}, {"columnIds", QJsonArray{ "ideas", "shipped" }},
                                           {"labelIds", QJsonArray{ "bug" }} });
        QVERIFY(a.await(MAGIC_LIST_SETTINGS_SAVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(MAGIC_LIST_SETTINGS_SAVE, { {"channelId", roadmap}, {"content", settings}, {"columnIds", QJsonArray{}},
                                               {"labelIds", QJsonArray{}} });
        QVERIFY(owner.await(MAGIC_LIST_SETTINGS_SAVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        owner.send(MAGIC_LIST_SETTINGS_SAVE, { {"channelId", roadmap}, {"content", settings}, {"columnIds", QJsonArray{ "ideas", "shipped" }},
                                               {"labelIds", QJsonArray{ "bug" }} });
        QVERIFY(owner.await(MAGIC_LIST_SETTINGS_SAVE_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));

        a.collect(400);
        a.send(MAGIC_LIST_GET, { {"channelId", roadmap} });
        QVERIFY(a.await(MAGIC_LIST_GET_RESPONSE, &f));
        QCOMPARE(f.payload.value("columnIds").toArray(), (QJsonArray{ "ideas", "shipped" }));
        QCOMPARE(f.payload.value("settings").toString(), settings);
        for (const QJsonValue& v : f.payload.value("items").toArray())
            QCOMPARE(v.toObject().value("column").toString(), QStringLiteral("ideas"));

        // Its label, and everything that happened to it, newest first.
        a.send(MAGIC_LIST_EDIT, { {"itemId", first}, {"label", "bug"} });
        QVERIFY(a.await(MAGIC_LIST_EDIT_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));

        a.send(MAGIC_LIST_ITEM, { {"itemId", first} });
        QVERIFY(a.await(MAGIC_LIST_ITEM_RESPONSE, &f));
        QCOMPARE(f.payload.value("item").toObject().value("label").toString(), QStringLiteral("bug"));
        const QJsonArray activity = f.payload.value("activity").toArray();
        QStringList kinds;
        for (const QJsonValue& v : activity) kinds << v.toObject().value("kind").toString();
        QCOMPARE(kinds, QStringList({ "label", "checked", "created" }));
        QCOMPARE(QString::fromStdString(NCCrypt(key).msgDecrypt(f.payload.value("content").toString().toStdString())),
                 QStringLiteral("{\"body\":\"Branching\",\"checklist\":[\"one\",\"two\"]}"));

        // Comments: a thread of the list's, made with the first, kept out of the channel tree, gone with its item.
        b.send(MAGIC_LIST_THREAD, { {"itemId", first}, {"name", "Threads"} });
        QVERIFY(b.await(MAGIC_LIST_THREAD_RESPONSE, &f));
        QString thread = f.payload.value("threadId").toString();
        QVERIFY(!thread.isEmpty());

        b.send(MAGIC_LIST_THREAD, { {"itemId", first}, {"name", "Again"} });
        QVERIFY(b.await(MAGIC_LIST_THREAD_RESPONSE, &f));
        QCOMPARE(f.payload.value("threadId").toString(), thread);

        b.send(MAGIC_CHAT_SEND, { {"content", seal("Looks good")}, {"channelId", thread} });
        QVERIFY(a.await(MAGIC_CHAT_MESSAGE, &f));
        QCOMPARE(f.payload.value("message").toObject().value("channelId").toString(), thread);
        a.collect(400);
        a.send(MAGIC_LIST_ITEM, { {"itemId", first} });
        QVERIFY(a.await(MAGIC_LIST_ITEM_RESPONSE, &f));
        QCOMPARE(f.payload.value("item").toObject().value("comments").toInt(), 1);

        a.send(MAGIC_CHAT_SEND, { {"content", seal("Not here")}, {"channelId", roadmap} });
        QVERIFY(a.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        {
            ProtocolClient again;
            Frame login;
            QVERIFY(this->login(again, userB_, passB_, &login));

            bool listed = false;
            for (const QJsonValue& cat : login.payload.value("channels").toArray())
                for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                    if (ch.toObject().value("id").toString() == roadmap) listed = !ch.toObject().value("threads").toArray().isEmpty();
            QVERIFY2(!listed, "a list item's comments were in the channel list");
        }

        // Its comments deleted by a moderator: the item stays, and asking again starts a new thread.
        owner.send(MAGIC_THREAD_DELETE, { {"threadId", thread} });
        QVERIFY(owner.await(MAGIC_THREAD_DELETE_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));
        a.collect(400);
        a.send(MAGIC_LIST_ITEM, { {"itemId", first} });
        QVERIFY(a.await(MAGIC_LIST_ITEM_RESPONSE, &f));
        QCOMPARE(f.payload.value("item").toObject().value("comments").toInt(), 0);
        QVERIFY(!f.payload.value("item").toObject().contains("threadId"));

        b.send(MAGIC_LIST_THREAD, { {"itemId", first}, {"name", "Threads"} });
        QVERIFY(b.await(MAGIC_LIST_THREAD_RESPONSE, &f));
        const QString fresh = f.payload.value("threadId").toString();
        QVERIFY(!fresh.isEmpty() && fresh != thread);
        thread = fresh;

        // Deleted by its maker, comments and all; not by somebody it is nothing to.
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }
        b.send(MAGIC_LIST_DELETE, { {"itemId", first} });
        QVERIFY(b.await(MAGIC_LIST_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(MAGIC_LIST_DELETE, { {"itemId", first} });
        QVERIFY(a.await(MAGIC_LIST_DELETE_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));
        bool threadGone = false;
        for (int i = 0; i < 6 && !threadGone && b.await(MAGIC_THREAD_UPDATE, &f); ++i)
            threadGone = f.payload.value("op").toString() == QLatin1String("deleted") && f.payload.value("threadId").toString() == thread;
        QVERIFY2(threadGone, "a deleted item left its comments behind");

        // The channel gone, its items and settings go too.
        QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "delete_channel"}, {"id", roadmap} } }, &f));
        QVERIFY(f.payload.value("success").toBool());
        QCOMPARE(server_.mongoCount("list_items", QStringLiteral("{channelId: NumberLong('%1')}").arg(roadmap)), 0);
        QCOMPARE(server_.mongoCount("list_settings", QStringLiteral("{_id: NumberLong('%1')}").arg(roadmap)), 0);
    }

    void calendarEventsRepeatInTheirZoneAndAreAnsweredPerOccurrence() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;
        namespace ev = synapsys::model::events;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Happenings"}, {"client_id", "temp-ec"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "events"}, {"client_id", "temp-ee"}, {"category_id", "temp-ec"},
                                {"channel_type", "calendar"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "lounge"}, {"client_id", "temp-el"}, {"category_id", "temp-ec"} });

        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-ec").toString(), calendar = ids.value("temp-ee").toString(),
                      lounge = ids.value("temp-el").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, calendar);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        // A weekly game night at 19:00 in Berlin, from Tuesday 6 October 2026, asking one thing of whoever comes.
        const QTimeZone berlin("Europe/Berlin");
        const qint64 start = QDateTime(QDate(2026, 10, 6), QTime(19, 0), berlin).toMSecsSinceEpoch();
        const qint64 hours3 = 3ll * 3600 * 1000;
        const QJsonObject spec{ {"questions", QJsonArray{ QJsonObject{ {"type", "short"}, {"required", true} } }} };

        auto event = [&](const QJsonObject& extra) {
            QJsonObject o{ {"channelId", calendar}, {"title", seal("Game night")}, {"content", seal("{\"description\":\"Co-op\"}")},
                           {"start", start}, {"end", start + hours3}, {"allDay", false}, {"repeat", "weekly"},
                           {"zone", "Europe/Berlin"}, {"colour", 4}, {"spec", spec} };
            for (auto it = extra.begin(); it != extra.end(); ++it) o[it.key()] = it.value();
            return o;
        };

        auto create = [&](ProtocolClient& c, const QJsonObject& request, Frame* answer) {
            c.send(MAGIC_EVENT_CREATE, request);
            return c.await(MAGIC_EVENT_CREATE_RESPONSE, answer);
        };

        // Nobody's to add until it is given.
        QVERIFY(create(a, event({}), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        QVERIFY(everyoneAlso(owner, CreateEvents));
        EveryoneBack everyoneBack{ *this, owner };

        // Only what an event can be.
        for (const QJsonObject& bad : { event({ {"end", start - 1} }), event({ {"end", start + ev::kMaxDurationMs + 1} }),
                                        event({ {"zone", "Mars/Olympus"} }), event({ {"repeat", "hourly"} }),
                                        event({ {"repeat", "none"}, {"until", start + hours3} }), event({ {"until", start - 1} }),
                                        event({ {"colour", 9} }), event({ {"start", 1.5} }), event({ {"title", ""} }),
                                        event({ {"spec", QJsonObject{ {"questions", QJsonArray{}} }} }) }) {
            QVERIFY(create(a, bad, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        }

        QVERIFY(create(a, event({ {"placeChannelId", "123456"} }), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("PLACE_NOT_FOUND"));
        QVERIFY(create(a, event({ {"channelId", lounge} }), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        QVERIFY(create(a, event({ {"placeChannelId", lounge} }), &f));
        QCOMPARE(f.status, quint32(0));
        const QString id = f.payload.value("eventId").toString();
        QVERIFY(b.await(MAGIC_EVENT_UPDATE, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("event"));
        QCOMPARE(f.payload.value("event").toObject().value("id").toString(), id);

        // October as a month view asks for it: four of its weeks there, the last after the clocks change and still at 19:00.
        const qint64 from = QDateTime(QDate(2026, 9, 28), QTime(0, 0), berlin).toMSecsSinceEpoch();
        const qint64 to = QDateTime(QDate(2026, 11, 2), QTime(0, 0), berlin).toMSecsSinceEpoch();
        b.send(MAGIC_EVENT_LIST, { {"channelId", calendar}, {"from", from}, {"to", to} });
        QVERIFY(b.await(MAGIC_EVENT_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("events").toArray().size(), 1);

        const ev::EventInfo info = ev::EventInfo::fromJson(f.payload.value("events").toArray().first().toObject());
        const QVector<qint64> nights = ev::occurrences(info, from, to);
        QCOMPARE(nights.size(), 4);

        const qint64 afterChange = QDateTime(QDate(2026, 10, 27), QTime(19, 0), berlin).toMSecsSinceEpoch();
        QCOMPARE(nights.last(), afterChange);
        QCOMPARE(afterChange - nights[2], 7ll * 24 * 3600 * 1000 + 3600 * 1000);

        b.send(MAGIC_EVENT_LIST, { {"channelId", calendar}, {"from", from}, {"to", from + ev::kMaxRangeMs + 1} });
        QVERIFY(b.await(MAGIC_EVENT_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        b.send(MAGIC_EVENT_LIST, { {"channelId", lounge}, {"from", from}, {"to", to} });
        QVERIFY(b.await(MAGIC_EVENT_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        // Answered per night: that one is a night of it, and what it asks is answered.
        auto rsvp = [&](ProtocolClient& c, qint64 at, const QString& status, const QJsonArray& answers, Frame* answer) {
            QJsonObject request{ {"eventId", id}, {"occurrence", at}, {"status", status} };
            if (!answers.isEmpty()) request["answers"] = answers;
            c.send(MAGIC_EVENT_RSVP, request);
            return c.await(MAGIC_EVENT_RSVP_RESPONSE, answer);
        };

        const QJsonArray said{ QJsonObject{ {"q", 0}, {"text", seal("Factory builder")} } };
        QVERIFY(rsvp(b, afterChange, "going", {}, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ANSWER_REQUIRED"));
        QVERIFY(rsvp(b, afterChange + 3600 * 1000, "going", said, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("EVENT_NOT_FOUND"));
        QVERIFY(rsvp(b, afterChange, "cant", said, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        a.collect(300); a.forget();
        QVERIFY(rsvp(b, afterChange, "going", said, &f));
        QCOMPARE(f.status, quint32(0));

        QVERIFY(a.await(MAGIC_EVENT_UPDATE, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("rsvp"));
        QCOMPARE(f.payload.value("going").toInt(), 1);
        QCOMPARE(f.payload.value("occurrence").toInteger(), afterChange);

        // Who said what, and their own answer back; the answers themselves are the organiser's.
        b.send(MAGIC_EVENT_GET, { {"eventId", id}, {"occurrence", afterChange} });
        QVERIFY(b.await(MAGIC_EVENT_GET_RESPONSE, &f));
        QCOMPARE(f.payload.value("going").toArray(), (QJsonArray{ idB_ }));
        QCOMPARE(f.payload.value("mine").toObject().value("status").toString(), QStringLiteral("going"));
        QCOMPARE(f.payload.value("mayReadAnswers").toBool(), false);

        b.send(MAGIC_EVENT_GET, { {"eventId", id}, {"occurrence", nights[2]} });
        QVERIFY(b.await(MAGIC_EVENT_GET_RESPONSE, &f));
        QCOMPARE(f.payload.value("counts").toObject().value("going").toInt(), 0);

        b.send(MAGIC_EVENT_ANSWERS, { {"eventId", id}, {"occurrence", afterChange} });
        QVERIFY(b.await(MAGIC_EVENT_ANSWERS_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(MAGIC_EVENT_ANSWERS, { {"eventId", id}, {"occurrence", afterChange} });
        QVERIFY(a.await(MAGIC_EVENT_ANSWERS_RESPONSE, &f));
        QCOMPARE(f.payload.value("total").toInt(), 1);
        QCOMPARE(f.payload.value("responses").toArray().first().toObject().value("answers").toArray(), said);

        // Changed by its organiser or whoever manages events; not by somebody it is nothing to.
        QJsonObject moved = event({ {"start", start + 3600 * 1000}, {"end", start + 3600 * 1000 + hours3} });
        moved.remove("channelId");
        moved["eventId"] = id;
        b.send(MAGIC_EVENT_EDIT, moved);
        QVERIFY(b.await(MAGIC_EVENT_EDIT_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(MAGIC_EVENT_EDIT, moved);
        QVERIFY(owner.await(MAGIC_EVENT_EDIT_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));
        QVERIFY(auditPage(owner, { {"action", "event.edit"} }, &f));
        QVERIFY(!aboutTarget(f, calendar).isEmpty());

        // Cancelled by its organiser, and what was said about it with it.
        b.send(MAGIC_EVENT_DELETE, { {"eventId", id} });
        QVERIFY(b.await(MAGIC_EVENT_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        b.collect(300); b.forget();
        a.send(MAGIC_EVENT_DELETE, { {"eventId", id} });
        QVERIFY(a.await(MAGIC_EVENT_DELETE_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));

        QVERIFY(b.await(MAGIC_EVENT_UPDATE, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("deleted"));
        QCOMPARE(server_.mongoCount("event_rsvps", QStringLiteral("{eventId: NumberLong('%1')}").arg(id)), 0);

        // The calendar gone, its events go too.
        QVERIFY(create(a, event({}), &f));
        QCOMPARE(f.status, quint32(0));

        QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "delete_channel"}, {"id", calendar} } }, &f));
        QVERIFY(f.payload.value("success").toBool());
        QCOMPARE(server_.mongoCount("events", QStringLiteral("{channelId: NumberLong('%1')}").arg(calendar)), 0);
    }

    void schedulingPollsAreAnsweredBySlotAndRemindOnceInTwelveHours() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;
        namespace sc = synapsys::model::scheduling;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Planning"}, {"client_id", "temp-sc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "game-night"}, {"client_id", "temp-sg"}, {"category_id", "temp-sc"},
                                {"channel_type", "scheduling"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "lounge"}, {"client_id", "temp-sl"}, {"category_id", "temp-sc"} });

        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-sc").toString(), channel = ids.value("temp-sg").toString(),
                      lounge = ids.value("temp-sl").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, channel);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        // A week of evenings from tomorrow, 17:00 to 23:00 in Berlin: twelve half hours a day.
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const QString tomorrow = QDateTime::currentDateTimeUtc().date().addDays(1).toString(Qt::ISODate);
        auto pollRequest = [&](const QJsonObject& extra) {
            QJsonObject o{ {"channelId", channel}, {"title", seal("When are you free next week?")}, {"zone", "Europe/Berlin"},
                           {"firstDay", tomorrow}, {"days", 7}, {"from", 17 * 60}, {"to", 23 * 60}, {"closesAt", now + 3 * 86400000ll} };
            for (auto it = extra.begin(); it != extra.end(); ++it) o[it.key()] = it.value();
            return o;
        };

        auto create = [&](ProtocolClient& c, const QJsonObject& request, Frame* answer) {
            c.send(MAGIC_SCHED_CREATE, request);
            return c.await(MAGIC_SCHED_CREATE_RESPONSE, answer);
        };

        auto get = [&](ProtocolClient& c, Frame* answer) {
            c.send(MAGIC_SCHED_GET, { {"channelId", channel} });
            return c.await(MAGIC_SCHED_GET_RESPONSE, answer);
        };

        // Nobody's to start until it is given; then only a poll that is one.
        QVERIFY(create(a, pollRequest({}), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        QVERIFY(everyoneAlso(owner, CreateEvents));
        EveryoneBack everyoneBack{ *this, owner };

        for (const QJsonObject& bad : { pollRequest({ {"days", 0} }), pollRequest({ {"days", 15} }), pollRequest({ {"from", 1000} }),
                                        pollRequest({ {"from", 23 * 60} }), pollRequest({ {"to", 24 * 60 + 30} }),
                                        pollRequest({ {"zone", "Mars/Olympus"} }), pollRequest({ {"firstDay", "2026-13-01"} }),
                                        pollRequest({ {"firstDay", "1999-01-01"} }), pollRequest({ {"closesAt", now - 1} }),
                                        pollRequest({ {"closesAt", now + sc::kMaxOpenMs + 60000} }), pollRequest({ {"title", ""} }),
                                        pollRequest({ {"days", 2.5} }) }) {
            QVERIFY(create(a, bad, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        }

        QVERIFY(create(a, pollRequest({ {"channelId", lounge} }), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        QVERIFY(create(a, pollRequest({}), &f));
        QCOMPARE(f.status, quint32(0));
        const QString pollId = f.payload.value("pollId").toString();
        QVERIFY(b.await(MAGIC_SCHED_UPDATE, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("poll"));

        // Its slots as the server worked them out; everyone who sees it not yet answered.
        QVERIFY(get(b, &f));
        const sc::PollInfo poll = sc::PollInfo::fromJson(f.payload.value("poll").toObject());
        QCOMPARE(poll.id, pollId.toULongLong());

        const int total = sc::slotCount(poll.runs);
        QCOMPARE(total, 7 * 12);
        QCOMPARE(poll.runs.size(), 7);
        QCOMPARE(QDateTime::fromMSecsSinceEpoch(poll.runs.first().startMs, QTimeZone("Europe/Berlin")).time(), QTime(17, 0));

        const QJsonArray notYet = f.payload.value("notYet").toArray();
        QVERIFY(notYet.contains(idB_) && notYet.contains(idA_));
        QCOMPARE(f.payload.value("answered").toInt(), 0);
        QCOMPARE(f.payload.value("mayChange").toBool(), false);

        // Answered as a bitmap of the poll's own size, nothing past its last slot.
        auto answer = [&](ProtocolClient& c, const QString& free, Frame* reply) {
            c.send(MAGIC_SCHED_ANSWER, { {"pollId", pollId}, {"free", free} });
            return c.await(MAGIC_SCHED_ANSWER_RESPONSE, reply);
        };

        auto bitmap = [total](int day, int from, int to) {
            QByteArray bits(sc::bitmapBytes(total), '\0');
            for (int i = from; i < to; ++i) sc::setBit(bits, day * 12 + i, true);
            return sc::bitmapToString(bits);
        };

        QVERIFY(answer(b, sc::bitmapToString(QByteArray(sc::bitmapBytes(total) + 1, '\0')), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QVERIFY(total % 8 != 0);
        QByteArray past(sc::bitmapBytes(total), '\0');
        past[past.size() - 1] = char(0x80);
        QVERIFY(answer(b, sc::bitmapToString(past), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QVERIFY(answer(b, QStringLiteral("not base64!"), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // Saturday-ish: b free 19:00-22:00 on the sixth evening, a 20:00-23:00.
        a.collect(300); a.forget();
        QVERIFY(answer(b, bitmap(5, 4, 10), &f));
        QCOMPARE(f.status, quint32(0));
        QVERIFY(a.await(MAGIC_SCHED_UPDATE, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("answer"));
        QCOMPARE(f.payload.value("userId").toString(), idB_);
        QVERIFY(answer(a, bitmap(5, 6, 12), &f));
        QCOMPARE(f.status, quint32(0));

        QVERIFY(get(owner, &f));
        QCOMPARE(f.payload.value("answered").toInt(), 2);
        QVERIFY(!f.payload.contains("mine"));
        QVERIFY(f.payload.value("answersComplete").toBool());
        QVERIFY(!f.payload.value("notYet").toArray().contains(idB_));
        QVERIFY(f.payload.value("mayChange").toBool());

        QVector<int> counts;
        for (const QJsonValue& v : f.payload.value("counts").toArray()) counts.append(v.toInt());
        QCOMPARE(counts.size(), total);
        QCOMPARE(counts[5 * 12 + 4], 1);
        QCOMPARE(counts[5 * 12 + 7], 2);

        const QVector<sc::Best> best = sc::bestTimes(poll.runs, counts);
        QVERIFY(!best.isEmpty());
        QCOMPARE(best.first().free, 2);
        QCOMPARE(best.first().startMs, sc::slotStart(poll.runs, 5 * 12 + 6));
        QCOMPARE(best.first().endMs, sc::slotStart(poll.runs, 5 * 12 + 9) + sc::kSlotMs);

        // Reminding is its asker's, once in twelve hours; those who answered are left alone.
        b.send(MAGIC_SCHED_REMIND, { {"pollId", pollId} });
        QVERIFY(b.await(MAGIC_SCHED_REMIND_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        for (ProtocolClient* c : { &owner, &b }) { c->collect(300); c->forget(); }
        a.send(MAGIC_SCHED_REMIND, { {"pollId", pollId} });
        QVERIFY(a.await(MAGIC_SCHED_REMIND_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));

        QVERIFY(owner.await(MAGIC_SCHED_REMINDED, &f));
        QCOMPARE(f.payload.value("pollId").toString(), pollId);
        QCOMPARE(f.payload.value("askedBy").toString(), idA_);

        b.collect(500);
        QVERIFY(!b.sawAny(MAGIC_SCHED_REMINDED));

        a.send(MAGIC_SCHED_REMIND, { {"pollId", pollId} });
        QVERIFY(a.await(MAGIC_SCHED_REMIND_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TOO_SOON"));
        QVERIFY(f.payload.value("retryAt").toInteger() > now + sc::kRemindEveryMs - 60000);

        // Open and somebody else's: not b's to replace; closed by whoever manages events, then anyone's.
        QVERIFY(create(b, pollRequest({}), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        b.send(MAGIC_SCHED_CLOSE, { {"pollId", pollId} });
        QVERIFY(b.await(MAGIC_SCHED_CLOSE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(MAGIC_SCHED_CLOSE, { {"pollId", pollId} });
        QVERIFY(owner.await(MAGIC_SCHED_CLOSE_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));
        QVERIFY(auditPage(owner, { {"action", "event.poll_close"} }, &f));
        QVERIFY(!aboutTarget(f, channel).isEmpty());
        QVERIFY(answer(b, bitmap(0, 0, 2), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("POLL_CLOSED"));

        // A new one in its place: the old one remembered by its best times, its answers gone.
        QVERIFY(create(b, pollRequest({ {"days", 2} }), &f));
        QCOMPARE(f.status, quint32(0));

        QVERIFY(get(a, &f));
        QCOMPARE(f.payload.value("poll").toObject().value("createdBy").toString(), idB_);

        const QJsonArray history = f.payload.value("history").toArray();
        QCOMPARE(history.size(), 1);
        const sc::PastPoll past1 = sc::PastPoll::fromJson(history.first().toObject());
        QCOMPARE(past1.answered, 2);
        QVERIFY(!past1.best.isEmpty());
        QCOMPARE(past1.best.first().free, 2);
        QCOMPARE(server_.mongoCount("sched_answers", QStringLiteral("{pollId: NumberLong('%1')}").arg(pollId)), 0);

        QVERIFY(create(a, pollRequest({}), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // The channel gone, its polls go too.
        QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "delete_channel"}, {"id", channel} } }, &f));
        QVERIFY(f.payload.value("success").toBool());
        QCOMPARE(server_.mongoCount("sched_polls", QStringLiteral("{channelId: NumberLong('%1')}").arg(channel)), 0);
    }

    // --- Server templates ---------------------------------------------------------------

    void templateImportIsTheOwnersAndCheckedWhole() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        for (ProtocolClient* c : { &owner, &a }) { c->collect(400); c->forget(); }

        // Nobody else asks, or imports.
        a.send(MAGIC_TEMPLATE_STATE, QJsonObject());
        QVERIFY(a.await(MAGIC_TEMPLATE_STATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        QVERIFY(importPlan(a, smallPlan("T"), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(MAGIC_TEMPLATE_STATE, QJsonObject());
        QVERIFY(owner.await(MAGIC_TEMPLATE_STATE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(f.payload.value("replaceAllowed").isBool());

        // Refused whole: what @everyone may never hold, a name that is taken here or twice in
        // the plan, a reference that leads nowhere.
        QJsonObject bad = smallPlan("T");
        bad["everyone"] = QString::number(ViewChannel | Administrator);
        QVERIFY(importPlan(owner, bad, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        QVERIFY(importPlan(owner, renamedRole(smallPlan("T"), 0, "owner"), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NAME_TAKEN"));
        QCOMPARE(f.payload.value("name").toString(), QStringLiteral("owner"));

        QVERIFY(importPlan(owner, renamedRole(smallPlan("T"), 1, "t member"), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NAME_TAKEN"));

        bad = smallPlan("T");
        QJsonArray channels = bad["channels"].toArray();
        QJsonObject stray = channels[0].toObject();
        stray["category"] = "k9";
        channels[0] = stray;
        bad["channels"] = channels;
        QVERIFY(importPlan(owner, bad, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        for (ProtocolClient* c : { &owner, &a }) { c->collect(300); c->forget(); }

        // Applied: every reference gets an id.
        QVERIFY(importPlan(owner, smallPlan("T"), &f));
        QVERIFY2(f.status == 0, qPrintable(f.payload.value("error").toString()));
        const QJsonObject roleIds = f.payload.value("roles").toObject();
        const QString member = roleIds.value("r0").toString(), mod = roleIds.value("r1").toString();
        const QString category = f.payload.value("categories").toObject().value("k2").toString();
        const QJsonObject channelIds = f.payload.value("channels").toObject();
        const QString help = channelIds.value("c3").toString(), talk = channelIds.value("c5").toString();
        QVERIFY(!member.isEmpty() && !mod.isEmpty() && !category.isEmpty() && !help.isEmpty() && !talk.isEmpty());
        QCOMPARE(f.payload.value("replaced").toInt(), 0);

        struct Cleanup {
            ProtocolClient& owner; QString category; QStringList roles;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                for (const QString& role : roles) {
                    owner.send(MAGIC_ROLE_MANAGE, { {"action", "delete"}, {"roleId", role} });
                    owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &done);
                }
                owner.collect(500);
            }
        } cleanup{ owner, category, { member, mod } };

        // The new roles stand above every other but the owner's, in the plan's order.
        Frame list;
        QVERIFY(owner.await(MAGIC_ROLE_LIST, &list));
        QStringList order;
        for (const QJsonValue& v : list.payload.value("roles").toArray()) order << v.toObject().value("id").toString();
        order.removeAll(QString::number(kOwnerRoleId));
        QCOMPARE(order.value(0), mod);
        QCOMPARE(order.value(1), member);

        // The tree carries the overwrites; someone holding neither role does not see the category.
        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const QJsonObject made = categoryIn(tree.payload.value("channels").toArray(), category);
        QCOMPARE(made.value("overwrites").toArray().size(), 3);
        QCOMPARE(made.value("channels").toArray().size(), 3);
        QCOMPARE(made.value("channels").toArray()[0].toObject().value("type").toString(), QStringLiteral("forum"));
        // The forum holds a set of its own, exactly as the plan lists it; the others follow the category.
        const QJsonObject forum = made.value("channels").toArray()[0].toObject();
        QVERIFY(!forum.value("synced").toBool(true));
        QCOMPARE(forum.value("overwrites").toArray().size(), 3);
        QVERIFY(made.value("channels").toArray()[1].toObject().value("synced").toBool());

        Frame theirs;
        QVERIFY(a.await(MAGIC_CHANNEL_STRUCTURE, &theirs));
        QVERIFY(categoryIn(theirs.payload.value("channels").toArray(), category).isEmpty());

        // One entry for the whole import.
        QVERIFY(auditPage(owner, { {"action", "settings.template_import"} }, &f));
        const QJsonArray entries = f.payload.value("entries").toArray();
        QVERIFY(!entries.isEmpty());
        const QJsonObject details = entries[0].toObject().value("details").toObject();
        QCOMPARE(details.value("template").toString(), QStringLiteral("Club"));
        QCOMPARE(details.value("roles").toInt(), 2);
        QCOMPARE(details.value("categories").toInt(), 1);
        QCOMPARE(details.value("channels").toInt(), 3);
        QCOMPARE(details.value("mode").toString(), QStringLiteral("add"));

        // Once something is said in a channel, the channels are no longer replaced.
        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("first words")}, {"channelId", talk} });
        owner.collect(500);
        owner.forget();
        owner.send(MAGIC_TEMPLATE_STATE, QJsonObject());
        QVERIFY(owner.await(MAGIC_TEMPLATE_STATE_RESPONSE, &f));
        QVERIFY(!f.payload.value("replaceAllowed").toBool());

        // A category's name is its own: adding one by a name in use is refused before anything is made.
        QJsonObject clash = smallPlan("V");
        QJsonArray categories = clash["categories"].toArray();
        QJsonObject named = categories[0].toObject();
        named["name"] = QStringLiteral("T Club");
        categories[0] = named;
        clash["categories"] = categories;
        QVERIFY(importPlan(owner, clash, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NAME_TAKEN"));
        QCOMPARE(f.payload.value("kind").toString(), QStringLiteral("category"));

        QJsonObject replacing = smallPlan("U");
        replacing["mode"] = "replace";
        QVERIFY(importPlan(owner, replacing, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("REPLACE_NOT_ALLOWED"));

        // And a second import waits a little after the first.
        QVERIFY(importPlan(owner, smallPlan("U"), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("IMPORT_TOO_SOON"));
        QVERIFY(f.payload.value("retryAfterSeconds").toInt() > 0);
    }

    void replacingAFreshServerSwapsItsChannels() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        namespace tmpl = synapsys::model::tmpl;

        // A server of its own, as on its first day: nothing said anywhere yet.
        ServerFixture fresh;
        QString why;
        if (!fresh.start(&why)) QSKIP(qPrintable(why));
        struct Stop { ServerFixture& server; ~Stop() { server.stop(); } } stop{ fresh };

        // Written once the server is up, which may be a moment after it listens.
        static const QRegularExpression pattern(QStringLiteral("one-time password: ([A-Z2-7-]+)"));
        QTRY_VERIFY_WITH_TIMEOUT(pattern.match(fresh.operatorSecrets()).hasMatch(), 10000);
        const QRegularExpressionMatch m = pattern.match(fresh.operatorSecrets());

        ProtocolClient owner;
        QString error;
        QVERIFY2(owner.open(fresh.port(), &error), qPrintable(error));
        const QString salt = loginSaltOf(owner, QStringLiteral("admin"));
        const QString credential = synapsys::auth::loginCredential(m.captured(1), salt, owner.serverIdentityKey());
        owner.send(MAGIC_LOGIN, { {"username", QStringLiteral("admin")}, {"password", credential} });
        Frame login;
        QVERIFY(owner.await(MAGIC_LOGIN_RESPONSE, &login));
        QCOMPARE(login.status, quint8(0));
        owner.send(MAGIC_UPDATE, { {"current", credential}, {"new", sha256Hex("fresh-owner")} });
        Frame f;
        QVERIFY(owner.await(MAGIC_UPDATE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        QStringList firstRun;
        for (const QJsonValue& v : login.payload.value("channels").toArray()) firstRun << v.toObject().value("id").toString();
        QVERIFY(!firstRun.isEmpty());
        owner.collect(400);
        owner.forget();

        owner.send(MAGIC_TEMPLATE_STATE, QJsonObject());
        QVERIFY(owner.await(MAGIC_TEMPLATE_STATE_RESPONSE, &f));
        QVERIFY(f.payload.value("replaceAllowed").toBool());

        // A real template, read as the client reads it, one of its channels made the Rules channel.
        QFile file(QFINDTESTDATA("data/template-sample.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto read = synapsys::templates::read(file.readAll(), { "Owner" }, "General");
        QVERIFY(read.draft);
        synapsys::templates::Draft draft = *read.draft;
        for (auto& item : draft.items)
            if (item.name == QStringLiteral("🧾-rules-info")) item.type = ChannelType::Rules;

        const tmpl::Plan plan = synapsys::templates::plan(draft, { tmpl::Mode::Replace, true, 0 });
        QVERIFY(importPlan(owner, plan.toJson(), &f));
        QVERIFY2(f.status == 0, qPrintable(f.payload.value("error").toString() + "\n" + fresh.serverOutput().right(3000)));
        QCOMPARE(f.payload.value("replaced").toInt(), firstRun.size());
        QCOMPARE(f.payload.value("roles").toObject().size(), 59);
        QCOMPARE(f.payload.value("categories").toObject().size(), 6);
        QCOMPARE(f.payload.value("channels").toObject().size(), 37);
        const QString general = f.payload.value("channels").toObject().value(plan.channels[1].ref).toString();

        // Only the template's categories are left, in its order, with the kinds it was given.
        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        QStringList names;
        QStringList kinds;
        for (const QJsonValue& v : tree.payload.value("channels").toArray()) {
            QVERIFY(!firstRun.contains(v.toObject().value("id").toString()));
            names << v.toObject().value("name").toString();
            for (const QJsonValue& c : v.toObject().value("channels").toArray()) kinds << c.toObject().value("type").toString();
        }
        QCOMPARE(names, (QStringList{ "Syntagma", "Entries", "Info", "Text Channels", "Christianity", "Voice Channels" }));
        QCOMPARE(kinds.count("rules"), 1);
        QCOMPARE(kinds.count("forum"), 2);
        QCOMPARE(kinds.count("voice"), 9);

        // @everyone took the plan's permissions.
        Frame list;
        QVERIFY(owner.await(MAGIC_ROLE_LIST, &list) || owner.sawAny(MAGIC_ROLE_LIST));
        bool found = false;
        for (const QJsonValue& v : list.payload.value("roles").toArray()) {
            const RoleDef r = RoleDef::fromJson(v.toObject());
            if (!r.isEveryone()) continue;
            found = true;
            QCOMPARE(r.permissions, *plan.everyone);
        }
        QVERIFY(found);

        // The first words end the offer.
        owner.collect(400);
        owner.forget();
        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("hello")}, {"channelId", general} });
        owner.collect(500);
        owner.forget();
        owner.send(MAGIC_TEMPLATE_STATE, QJsonObject());
        QVERIFY(owner.await(MAGIC_TEMPLATE_STATE_RESPONSE, &f));
        QVERIFY(!f.payload.value("replaceAllowed").toBool());
    }

    // --- Calls (0x19), against FakeLiveKit -----------------------------------

    void aCallTicketIsForACallChannelAndSaysWhatItAllows() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        const auto place = makeCallPlace(owner, "tickets");
        QVERIFY(place);
        a.collect(400); a.forget();

        // Not a call channel, no channel at all, not an id: one answer each way.
        QCOMPARE(callTicket(a, place->text).value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
        QCOMPARE(callTicket(a, "99999999999").value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
        QCOMPARE(callTicket(a, "x").value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // A voice channel's ticket: signed, for this room and account, the microphone only, no name.
        const QJsonObject ticket = callTicket(a, place->voice);
        QVERIFY2(!ticket.contains("error"), qPrintable(ticket.value("error").toString()));
        QCOMPARE(ticket.value("url").toString(), liveKit_.url());
        QVERIFY(!ticket.contains("tlsPins"));  // Only with LIVEKIT_TLS_PIN.
        QVERIFY(ticket.value("expiresAt").toInteger() > QDateTime::currentMSecsSinceEpoch());

        const QJsonObject claims = FakeLiveKit::verified(ticket.value("token").toString());
        QVERIFY(!claims.isEmpty());
        QCOMPARE(claims.value("sub").toString(), "u" + idA_);
        QVERIFY(!claims.contains("name"));
        const QJsonObject video = claims.value("video").toObject();
        QCOMPARE(video.value("room").toString(), "c" + place->voice);
        QCOMPARE(video.value("canPublishSources").toArray(), QJsonArray{ "microphone" });
        QVERIFY(!video.value("canPublishData").toBool());
        QVERIFY(!video.value("roomAdmin").toBool());

        // A streaming channel's: screens and cameras only for whom a role gives them.
        QCOMPARE(FakeLiveKit::verified(callTicket(a, place->streaming).value("token").toString())
                     .value("video").toObject().value("canPublishSources").toArray(), QJsonArray{ "microphone" });
        {
            EveryoneBack back{ *this, owner };
            QVERIFY(everyoneAlso(owner, synapsys::model::ShareScreen | synapsys::model::Camera));
            a.collect(300); a.forget();
            // Even then the ticket carries the voice only: a stream is granted when it starts (CALL_STREAM).
            QCOMPARE(FakeLiveKit::verified(callTicket(a, place->streaming).value("token").toString())
                         .value("video").toObject().value("canPublishSources").toArray(), QJsonArray{ "microphone" });

            // Only watching: nothing to send at all.
            a.send(MAGIC_CALL_TICKET, { {"channelId", place->streaming}, {"voice", false} });
            Frame watch;
            QVERIFY(a.await(MAGIC_CALL_TICKET_RESPONSE, &watch));
            QCOMPARE(FakeLiveKit::verified(watch.payload.value("token").toString()).value("video").toObject().value("canPublish").toBool(true),
                     false);

            // Never in a voice channel, which is sound only.
            QCOMPARE(FakeLiveKit::verified(callTicket(a, place->voice).value("token").toString())
                         .value("video").toObject().value("canPublishSources").toArray(), QJsonArray{ "microphone" });
        }

        // Without Connect there, no ticket.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "set_permissions"}, {"id", place->voice}, {"kind", "channel"},
            {"roleId", QString::number(synapsys::model::kEveryoneRoleId)}, {"allow", "0"},
            {"deny", QString::number(synapsys::model::Connect)} } }, &f));
        a.collect(400); a.forget();
        QCOMPARE(callTicket(a, place->voice).value("error").toString(), QStringLiteral("FORBIDDEN"));
    }

    // Protocol 29: a DM call's ticket, for the two of an accepted conversation only.
    void aDmCallTicketIsForTheTwoOfAnAcceptedConversation() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        const QString ownerId = f.payload.value("user").toObject().value("userId").toString();
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        QVERIFY(establishDmSession(a, b, idA_, idB_));
        a.collect(400); a.forget();
        b.collect(300); b.forget();

        auto ticket = [](ProtocolClient& c, const QString& peer) {
            c.send(MAGIC_CALL_DM_TICKET, { {"peerId", peer} });
            Frame g;
            return c.await(MAGIC_CALL_DM_TICKET_RESPONSE, &g) ? g.payload : QJsonObject{ {"error", "NO_ANSWER"} };
        };

        // Nonsense, oneself, and someone without an accepted conversation: refused.
        QCOMPARE(ticket(a, "x").value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(ticket(a, idA_).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        if (!ownerId.isEmpty()) QCOMPARE(ticket(a, ownerId).value("error").toString(), QStringLiteral("NO_DM_SESSION"));

        // The two of them: one room for both, whoever asks, with the microphone, screen and camera; no name.
        const QJsonObject mine = ticket(a, idB_);
        QVERIFY2(!mine.contains("error"), qPrintable(mine.value("error").toString()));
        QCOMPARE(mine.value("peerId").toString(), idB_);
        QCOMPARE(mine.value("url").toString(), liveKit_.url());
        const QJsonObject claims = FakeLiveKit::verified(mine.value("token").toString());
        QCOMPARE(claims.value("sub").toString(), "u" + idA_);
        QVERIFY(!claims.contains("name"));
        const QJsonObject video = claims.value("video").toObject();
        const quint64 lo = std::min(idA_.toULongLong(), idB_.toULongLong());
        const quint64 hi = std::max(idA_.toULongLong(), idB_.toULongLong());
        const QString room = QStringLiteral("d%1_%2").arg(lo).arg(hi);
        QCOMPARE(video.value("room").toString(), room);
        QCOMPARE(video.value("canPublishSources").toArray(),
                 (QJsonArray{ "microphone", "screen_share", "screen_share_audio", "camera" }));
        QVERIFY(!video.value("roomAdmin").toBool());
        const QJsonObject theirs = ticket(b, idA_);
        QCOMPARE(FakeLiveKit::verified(theirs.value("token").toString()).value("video").toObject().value("room").toString(), room);

        // A block, either way, refuses both.
        struct Unblock {
            TestProtocol& t;
            ~Unblock() {
                ProtocolClient c;
                Frame g;
                if (!t.login(c, t.userA_, t.passA_, &g)) return;
                c.send(MAGIC_BLOCK_SET, { {"userId", t.idB_}, {"blocked", false} });
                c.await(MAGIC_BLOCK_SET_RESPONSE, &g);
            }
        } unblock{ *this };
        a.send(MAGIC_BLOCK_SET, { {"userId", idB_}, {"blocked", true} });
        QVERIFY(a.await(MAGIC_BLOCK_SET_RESPONSE, &f));
        a.collect(200); a.forget();
        b.collect(200); b.forget();
        QCOMPARE(ticket(a, idB_).value("error").toString(), QStringLiteral("BLOCKED_BY_YOU"));
        QCOMPARE(ticket(b, idA_).value("error").toString(), QStringLiteral("BLOCKED"));
    }

    void joiningTakesATicketAndLiveKitsWord() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        const auto place = makeCallPlace(owner, "joins");
        QVERIFY(place);
        for (ProtocolClient* c : { &a, &b }) { c->collect(400); c->forget(); }

        // No ticket; a ticket but not in at LiveKit; then that ticket is spent.
        QCOMPARE(callJoined(a, place->voice).value("error").toString(), QStringLiteral("NO_TICKET"));
        QVERIFY(!callTicket(a, place->voice).contains("error"));
        QCOMPARE(callJoined(a, place->voice).value("error").toString(), QStringLiteral("NOT_IN_CALL"));
        QCOMPARE(callJoined(a, place->voice).value("error").toString(), QStringLiteral("NO_TICKET"));

        // A ticket for one channel does not open another.
        QVERIFY(!callTicket(a, place->streaming).contains("error"));
        liveKit_.admit("c" + place->voice, "u" + idA_);
        QCOMPARE(callJoined(a, place->voice).value("error").toString(), QStringLiteral("NO_TICKET"));

        // In: the call's key, and who is there.
        const QJsonObject joinedA = joinCall(a, place->voice, idA_);
        QVERIFY2(!joinedA.contains("error"), qPrintable(joinedA.value("error").toString()));
        const QByteArray key = QByteArray::fromBase64(joinedA.value("key").toString().toLatin1());
        QCOMPARE(key.size(), 32);
        QCOMPARE(joinedA.value("keyIndex").toInt(), 0);
        QCOMPARE(memberIds(joinedA.value("members").toArray()), QStringList{ idA_ });

        // Whoever sees the channel learns who is in its call.
        QVERIFY(owner.await(MAGIC_CALL_UPDATE, &f));
        QCOMPARE(f.payload.value("channelId").toString(), place->voice);
        QCOMPARE(memberIds(f.payload.value("members").toArray()), QStringList{ idA_ });

        // A second member gets the same key; nobody's key changes when someone comes.
        const QJsonObject joinedB = joinCall(b, place->voice, idB_);
        QVERIFY2(!joinedB.contains("error"), qPrintable(joinedB.value("error").toString()));
        QCOMPARE(QByteArray::fromBase64(joinedB.value("key").toString().toLatin1()), key);
        QCOMPARE(memberIds(joinedB.value("members").toArray()), (QStringList{ idA_, idB_ }));

        owner.send(MAGIC_CALL_LIST, {});
        QVERIFY(owner.await(MAGIC_CALL_LIST_RESPONSE, &f));
        bool listed = false;
        for (const QJsonValue& c : f.payload.value("calls").toArray())
            if (c.toObject().value("channelId").toString() == place->voice) listed = memberIds(c.toObject().value("members").toArray()).size() == 2;
        QVERIFY(listed);

        // Their own mute is shown to the rest; it must be two booleans.
        a.send(MAGIC_CALL_SELF, { {"muted", "yes"}, {"deafened", false} });
        QVERIFY(a.await(MAGIC_CALL_SELF_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        b.collect(300); b.forget();
        a.send(MAGIC_CALL_SELF, { {"muted", true}, {"deafened", false} });
        QVERIFY(a.await(MAGIC_CALL_SELF_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(b.await(MAGIC_CALL_UPDATE, &f));
        QVERIFY(f.payload.value("members").toArray().at(0).toObject().value("muted").toBool());

        // Leaving: out at LiveKit, and the one left gets a new key at the next index.
        liveKit_.forget();
        b.forget();
        a.send(MAGIC_CALL_LEAVE, {});
        QVERIFY(a.await(MAGIC_CALL_LEAVE_RESPONSE, &f));
        QVERIFY(b.await(MAGIC_CALL_KEY, &f));
        QCOMPARE(f.payload.value("keyIndex").toInt(), 1);
        const QByteArray next = QByteArray::fromBase64(f.payload.value("key").toString().toLatin1());
        QVERIFY(next.size() == 32 && next != key);
        const auto removed = liveKit_.callsOf("RemoveParticipant", "u" + idA_);
        QCOMPARE(removed.size(), 1);
        QVERIFY(removed.first().authorized);
        QVERIFY(!liveKit_.isIn("c" + place->voice, "u" + idA_));

        // A dropped connection leaves too.
        b.close();
        QVERIFY(awaitLiveKitCall("RemoveParticipant", "u" + idB_));
        owner.send(MAGIC_CALL_LIST, {});
        QVERIFY(owner.await(MAGIC_CALL_LIST_RESPONSE, &f));
        for (const QJsonValue& c : f.payload.value("calls").toArray())
            QVERIFY(c.toObject().value("channelId").toString() != place->voice);
    }

    void oneCallAtATimeAndLosingConnectEndsIt() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        const auto place = makeCallPlace(owner, "moves");
        QVERIFY(place);
        for (ProtocolClient* c : { &a, &b }) { c->collect(400); c->forget(); }

        QVERIFY(!joinCall(a, place->voice, idA_).contains("error"));
        QVERIFY(!joinCall(b, place->voice, idB_).contains("error"));
        b.collect(300); b.forget();

        // Joining the streaming channel takes a out of the voice channel's call.
        liveKit_.forget();
        QVERIFY(!joinCall(a, place->streaming, idA_).contains("error"));
        QVERIFY(b.await(MAGIC_CALL_KEY, &f));
        QCOMPARE(f.payload.value("channelId").toString(), place->voice);
        QCOMPARE(liveKit_.callsOf("RemoveParticipant", "u" + idA_).size(), 1);
        QCOMPARE(liveKit_.callsOf("RemoveParticipant", "u" + idA_).first().room, "c" + place->voice);

        // Connect taken away where b is: the sweep takes b out within moments.
        b.forget();
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "set_permissions"}, {"id", place->voice}, {"kind", "channel"},
            {"roleId", QString::number(synapsys::model::kEveryoneRoleId)}, {"allow", "0"},
            {"deny", QString::number(synapsys::model::Connect)} } }, &f));
        QVERIFY(b.await(MAGIC_CALL_ENDED, &f, 8000));
        QCOMPARE(f.payload.value("channelId").toString(), place->voice);
        QCOMPARE(f.payload.value("reason").toString(), QStringLiteral("permissions"));
        QVERIFY(!liveKit_.isIn("c" + place->voice, "u" + idB_));

        // Speak taken away: LiveKit is told a may send nothing more.
        liveKit_.forget();
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "set_permissions"}, {"id", place->streaming}, {"kind", "channel"},
            {"roleId", QString::number(synapsys::model::kEveryoneRoleId)}, {"allow", "0"},
            {"deny", QString::number(synapsys::model::Speak)} } }, &f));
        QVERIFY(awaitLiveKitCall("UpdateParticipant", "u" + idA_, 8000));
        const QJsonObject permission = liveKit_.callsOf("UpdateParticipant", "u" + idA_).first().body.value("permission").toObject();
        QVERIFY(!permission.value("canPublish").toBool());
        QVERIFY(permission.value("canSubscribe").toBool());

        a.send(MAGIC_CALL_LEAVE, {});
        QVERIFY(a.await(MAGIC_CALL_LEAVE_RESPONSE, &f));
    }

    void aStreamingChannelIsWatchedAndStreamedAsAllowed() {
        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        auto place = makeCallPlace(owner, QStringLiteral("stream"));
        QVERIFY(place);
        EveryoneBack back{ *this, owner };

        // The last members list a's call was shown with.
        auto lastMembers = [&](ProtocolClient& c) {
            QJsonArray members;
            for (const Frame& fr : c.collect(600))
                if (fr.magic == MAGIC_CALL_UPDATE && fr.payload.value("channelId").toString() == place->streaming)
                    members = fr.payload.value("members").toArray();
            return members;
        };
        auto memberOf = [](const QJsonArray& members, const QString& id) {
            for (const QJsonValue& m : members)
                if (m.toObject().value("id").toString() == id) return m.toObject();
            return QJsonObject();
        };

        // a only watches: in the call, not in its talk.
        a.send(MAGIC_CALL_TICKET, { {"channelId", place->streaming}, {"voice", false} });
        QVERIFY(a.await(MAGIC_CALL_TICKET_RESPONSE, &f));
        liveKit_.admit("c" + place->streaming, "u" + idA_);
        const QJsonObject joined = callJoined(a, place->streaming);
        QVERIFY2(!joined.contains("error"), qPrintable(joined.value("error").toString()));
        QCOMPARE(memberOf(joined.value("members").toArray(), idA_).value("voice").toBool(true), false);

        // Going live needs Share screen (or Camera) in the channel.
        QCOMPARE(callAsk(a, MAGIC_CALL_STREAM, MAGIC_CALL_STREAM_RESPONSE, { {"screen", true}, {"camera", false} })
                     .value("error").toString(), QStringLiteral("FORBIDDEN"));
        QVERIFY(everyoneAlso(owner, synapsys::model::ShareScreen | synapsys::model::Camera));
        a.collect(300); a.forget();

        // A title too long is refused; a fitting one is shown with the stream.
        QCOMPARE(callAsk(a, MAGIC_CALL_STREAM, MAGIC_CALL_STREAM_RESPONSE, { {"screen", true}, {"camera", false}, {"title", QString(65, 'x')} })
                     .value("error").toString(), QStringLiteral("INVALID_NAME"));
        const QJsonObject live = callAsk(a, MAGIC_CALL_STREAM, MAGIC_CALL_STREAM_RESPONSE,
                                         { {"screen", true}, {"camera", false}, {"title", "Patch review"} });
        QVERIFY2(!live.contains("error"), qPrintable(live.value("error").toString()));
        QVERIFY(awaitLiveKitCall(QStringLiteral("UpdateParticipant"), "u" + idA_));
        const QJsonObject aLive = memberOf(lastMembers(a), idA_);
        QVERIFY(aLive.value("screen").toBool());
        QCOMPARE(aLive.value("title").toString(), QStringLiteral("Patch review"));
        QVERIFY(aLive.value("liveSince").toInteger() > 0);

        // One live at a time in this channel: b is refused until a stops.
        QVERIFY(callAsk(owner, MAGIC_CALL_VOICE_SETTINGS, MAGIC_CALL_VOICE_SETTINGS_RESPONSE,
                        { {"channelId", place->streaming}, {"bitrate", 96}, {"tempRooms", true}, {"maxRooms", 25},
                          {"defaultLimit", 0}, {"videoCap", 1}, {"maxStreams", 1} }).value("status").toString() == "success");
        QCOMPARE(callAsk(owner, MAGIC_CALL_VOICE_SETTINGS, MAGIC_CALL_VOICE_SETTINGS_RESPONSE,
                         { {"channelId", place->streaming}, {"bitrate", 96}, {"tempRooms", true}, {"maxRooms", 25},
                           {"defaultLimit", 0}, {"videoCap", 3}, {"maxStreams", 1} }).value("error").toString(),
                 QStringLiteral("INVALID_SETTINGS"));
        const QJsonObject bIn = joinCall(b, place->streaming, idB_);
        QVERIFY2(!bIn.contains("error"), qPrintable(bIn.value("error").toString()));
        QCOMPARE(callAsk(b, MAGIC_CALL_STREAM, MAGIC_CALL_STREAM_RESPONSE, { {"screen", false}, {"camera", true} })
                     .value("error").toString(), QStringLiteral("STREAMS_FULL"));

        // A moderator stops a's stream; then b may go live.
        const QJsonObject stopped = callAsk(owner, MAGIC_CALL_MODERATE, MAGIC_CALL_MODERATE_RESPONSE,
                                            { {"channelId", place->streaming}, {"userId", idA_}, {"action", "stopstream"} });
        QVERIFY2(!stopped.contains("error"), qPrintable(stopped.value("error").toString()));
        QVERIFY(!memberOf(lastMembers(a), idA_).value("screen").toBool());
        QVERIFY(!callAsk(b, MAGIC_CALL_STREAM, MAGIC_CALL_STREAM_RESPONSE, { {"screen", false}, {"camera", true} }).contains("error"));

        // a joins the talk after all; a voice channel's call has no watching.
        QVERIFY(!callAsk(a, MAGIC_CALL_VOICE, MAGIC_CALL_VOICE_RESPONSE, { {"on", true} }).contains("error"));
        QVERIFY(memberOf(lastMembers(a), idA_).value("voice").toBool(true));
        QVERIFY(!joinCall(a, place->voice, idA_).contains("error"));
        QCOMPARE(callAsk(a, MAGIC_CALL_VOICE, MAGIC_CALL_VOICE_RESPONSE, { {"on", false} }).value("error").toString(),
                 QStringLiteral("FORBIDDEN"));
        QCOMPARE(callAsk(a, MAGIC_CALL_STREAM, MAGIC_CALL_STREAM_RESPONSE, { {"screen", true}, {"camera", false} })
                     .value("error").toString(), QStringLiteral("FORBIDDEN"));

        callAsk(a, MAGIC_CALL_LEAVE, MAGIC_CALL_LEAVE_RESPONSE, {});
        callAsk(b, MAGIC_CALL_LEAVE, MAGIC_CALL_LEAVE_RESPONSE, {});
    }

    void aVoiceChannelKeepsAChatAndATextChannelNoCall() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        const auto place = makeCallPlace(owner, "chat");
        QVERIFY(place);
        b.collect(400); b.forget();

        // Written to below the rooms, and read by whoever sees the channel, in a call or not.
        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("lobby is open")}, {"channelId", place->voice} });
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &f));
        QCOMPARE(f.payload.value("message").toObject().value("channelId").toString(), place->voice);

        // A streaming channel keeps one too, beside its streams.
        owner.collect(300); owner.forget();
        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("stream is up")}, {"channelId", place->streaming} });
        bool delivered = false;
        for (const Frame& seen : b.collect(800))
            if (seen.magic == MAGIC_CHAT_MESSAGE && seen.payload.value("message").toObject().value("channelId").toString() == place->streaming)
                delivered = true;
        QVERIFY(delivered);
    }

    void moderatorsMuteDeafenAndDisconnectBelowThem() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        const auto place = makeCallPlace(owner, "moderation");
        QVERIFY(place);
        for (ProtocolClient* c : { &a, &b }) { c->collect(400); c->forget(); }

        QVERIFY(!joinCall(a, place->voice, idA_).contains("error"));
        QVERIFY(!joinCall(b, place->voice, idB_).contains("error"));

        auto moderate = [&f](ProtocolClient& c, const QString& channel, const QString& target, const QString& action) {
            c.send(MAGIC_CALL_MODERATE, { {"channelId", channel}, {"userId", target}, {"action", action} });
            if (!c.await(MAGIC_CALL_MODERATE_RESPONSE, &f)) return QStringLiteral("no answer");
            return f.payload.contains("error") ? f.payload.value("error").toString() : f.payload.value("status").toString();
        };

        // Without Mute Members, nothing; nor oneself, nor an unknown action.
        QCOMPARE(moderate(b, place->voice, idA_, "mute"), QStringLiteral("FORBIDDEN"));
        QCOMPARE(moderate(owner, place->voice, ownerId_, "mute"), QStringLiteral("CANNOT_TARGET_SELF"));
        QCOMPARE(moderate(owner, place->voice, idA_, "silence"), QStringLiteral("INVALID_FORMAT"));

        // A role that may mute still cannot reach the owner above it.
        const QString role = makeRole(owner, "Call moderators", MuteMembers);
        QVERIFY(!role.isEmpty());
        QVERIFY(changeRole(idB_, "Call moderators", true));
        b.collect(400); b.forget();
        QCOMPARE(moderate(b, place->voice, ownerId_, "mute"), QStringLiteral("INSUFFICIENT_RANK"));

        // The owner mutes a: LiveKit stops a's microphone, everyone sees it, and it holds for later tickets.
        liveKit_.forget();
        a.forget();
        QCOMPARE(moderate(owner, place->voice, idA_, "mute"), QStringLiteral("success"));
        QVERIFY(awaitLiveKitCall("UpdateParticipant", "u" + idA_));
        QVERIFY(!liveKit_.callsOf("UpdateParticipant", "u" + idA_).first().body.value("permission").toObject().value("canPublish").toBool());
        bool shown = false;
        for (const Frame& update : a.collect(800)) {
            if (update.magic != MAGIC_CALL_UPDATE) continue;
            for (const QJsonValue& m : update.payload.value("members").toArray())
                if (m.toObject().value("id").toString() == idA_) shown = shown || m.toObject().value("serverMuted").toBool();
        }
        QVERIFY(shown);
        QVERIFY(!FakeLiveKit::verified(callTicket(a, place->streaming).value("token").toString())
                     .value("video").toObject().value("canPublish").toBool());

        // Deafened: nothing to hear either.
        QCOMPARE(moderate(owner, place->voice, idA_, "deafen"), QStringLiteral("success"));
        QVERIFY(!FakeLiveKit::verified(callTicket(a, place->streaming).value("token").toString())
                     .value("video").toObject().value("canSubscribe").toBool());

        // Lifted, both, from anywhere; asking again changes nothing.
        QCOMPARE(moderate(owner, place->streaming, idA_, "unmute"), QStringLiteral("success"));
        QCOMPARE(moderate(owner, place->streaming, idA_, "undeafen"), QStringLiteral("success"));
        QCOMPARE(moderate(owner, place->streaming, idA_, "undeafen"), QStringLiteral("success"));
        const QJsonObject video = FakeLiveKit::verified(callTicket(a, place->streaming).value("token").toString()).value("video").toObject();
        QVERIFY(video.value("canPublish").toBool() && video.value("canSubscribe").toBool());

        // Disconnecting needs Move Members, and ends the call for them.
        QCOMPARE(moderate(b, place->voice, idA_, "disconnect"), QStringLiteral("FORBIDDEN"));
        a.forget();
        QCOMPARE(moderate(owner, place->voice, idA_, "disconnect"), QStringLiteral("success"));
        QVERIFY(a.await(MAGIC_CALL_ENDED, &f));
        QCOMPARE(f.payload.value("reason").toString(), QStringLiteral("disconnected"));
        QCOMPARE(moderate(owner, place->voice, idA_, "disconnect"), QStringLiteral("NOT_IN_CALL"));

        // Each change is in the audit log, against the member.
        for (const char* action : { "member.call_mute", "member.call_deafen", "member.call_unmute", "member.call_undeafen",
                                    "member.call_disconnect" }) {
            QVERIFY(auditPage(owner, { {"action", action} }, &f));
            const QList<QJsonObject> entries = aboutTarget(f, idA_);
            QVERIFY2(!entries.isEmpty(), action);
        }
        QVERIFY(auditPage(owner, { {"action", "member.call_disconnect"} }, &f));
        QCOMPARE(aboutTarget(f, idA_).first().value("details").toObject().value("inChannel").toObject().value("name").toString(),
                 QStringLiteral("talk"));
        // Asked twice, recorded once.
        QVERIFY(auditPage(owner, { {"action", "member.call_undeafen"} }, &f));
        QCOMPARE(aboutTarget(f, idA_).size(), 1);

        b.send(MAGIC_CALL_LEAVE, {});
        QVERIFY(b.await(MAGIC_CALL_LEAVE_RESPONSE, &f));
        dropRoles(owner, { role });
    }

    void threadsLockArchiveAndBecomeForumPosts() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }

        // Managing threads is a permission of its own, nobody's by default.
        QVERIFY(!(kEveryoneDefault & ManagePublicThreads));
        QCOMPARE(permissionKey(ManagePublicThreads), QStringLiteral("manage_public_threads"));

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Threads kept"}, {"client_id", "temp-tk"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "chatter"}, {"client_id", "temp-tc"}, {"category_id", "temp-tk"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "help"}, {"client_id", "temp-th"}, {"category_id", "temp-tk"},
                                {"channel_type", "forum"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-tk").toString(), chatter = ids.value("temp-tc").toString(),
                      help = ids.value("temp-th").toString();
        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t chatterKey = keyIn(tree, chatter), helpKey = keyIn(tree, help);
        QVERIFY(chatterKey != 0 && helpKey != 0);
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        // Said somewhere: its id, or the error it met.
        auto say = [&](ProtocolClient& who, const QString& channel, const QString& text) {
            const QString sealed = QString::fromStdString(NCCrypt(chatterKey).msgEncrypt(text.toStdString()));
            who.forget();
            who.send(MAGIC_CHAT_SEND, { {"content", sealed}, {"channelId", channel} });
            for (const Frame& fr : who.collect(1500)) {
                if (fr.magic == MAGIC_ERROR) return QStringLiteral("error:") + fr.payload.value("error").toString();
                const QJsonObject m = fr.payload.value("message").toObject();
                if (fr.magic == MAGIC_CHAT_MESSAGE && m.value("content").toString() == sealed) return m.value("id").toString();
            }
            return QString();
        };
        auto ask = [&](ProtocolClient& who, quint32 magic, quint32 answer, const QJsonObject& body) {
            who.send(magic, body);
            Frame got;
            who.await(answer, &got);
            return got.payload;
        };
        auto lock = [&](ProtocolClient& who, const QString& thread, bool on) {
            return ask(who, MAGIC_THREAD_LOCK, MAGIC_THREAD_LOCK_RESPONSE, { {"threadId", thread}, {"on", on} }).value("error").toString();
        };
        auto archive = [&](ProtocolClient& who, const QString& thread, bool on) {
            return ask(who, MAGIC_THREAD_ARCHIVE, MAGIC_THREAD_ARCHIVE_RESPONSE, { {"threadId", thread}, {"on", on} }).value("error").toString();
        };

        // a's question, its thread, and an answer.
        const QString question = say(a, chatter, "Can someone explain the new rooms?");
        QVERIFY(!question.startsWith("error") && !question.isEmpty());
        const QString tid = ask(a, MAGIC_THREAD_CREATE, MAGIC_THREAD_CREATE_RESPONSE,
                                { {"channelId", chatter}, {"name", "Rooms question"}, {"messageId", question} })
                                .value("thread").toObject().value("id").toString();
        QVERIFY(!tid.isEmpty());
        QVERIFY(!say(b, tid, "Sure, they live under the voice channel.").startsWith("error"));

        // Locked by its starter: others stop writing, a manager still can, and only the manager undoes their own lock.
        QCOMPARE(lock(b, tid, true), QStringLiteral("FORBIDDEN"));
        QCOMPARE(lock(a, tid, true), QString());
        QCOMPARE(say(b, tid, "One more thing"), QStringLiteral("error:THREAD_LOCKED"));
        QVERIFY(!say(owner, tid, "Pinned for the FAQ.").startsWith("error"));
        QCOMPARE(lock(owner, tid, true), QString());
        QCOMPARE(lock(a, tid, false), QStringLiteral("FORBIDDEN"));
        QCOMPARE(lock(owner, tid, false), QString());

        // Archived: nobody writes, the manager neither; its starter brings it back.
        QCOMPARE(archive(a, tid, true), QString());
        QCOMPARE(say(owner, tid, "Still there?"), QStringLiteral("error:THREAD_ARCHIVED"));
        Frame listed;
        owner.send(MAGIC_THREAD_LIST, { {"channelId", chatter}, {"ids", QJsonArray{ tid }} });
        QVERIFY(owner.await(MAGIC_THREAD_LIST_RESPONSE, &listed));
        QVERIFY(Thread::fromJson(listed.payload.value("threads").toArray().at(0).toObject()).archived);
        QCOMPARE(archive(a, tid, false), QString());

        // Renaming somebody else's is the new permission's now.
        QCOMPARE(ask(b, MAGIC_THREAD_RENAME, MAGIC_THREAD_RENAME_RESPONSE, { {"threadId", tid}, {"name", "Mine now"} })
                     .value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Into a forum post: a manager's, into a forum, once.
        auto toForum = [&](ProtocolClient& who, const QString& forum) {
            return ask(who, MAGIC_THREAD_TO_FORUM, MAGIC_THREAD_TO_FORUM_RESPONSE,
                       { {"threadId", tid}, {"forumId", forum}, {"tags", QJsonArray{}} });
        };
        QCOMPARE(toForum(b, help).value("error").toString(), QStringLiteral("FORBIDDEN"));
        QCOMPARE(toForum(owner, chatter).value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
        owner.forget();
        const QString post = toForum(owner, help).value("postId").toString();
        QVERIFY(!post.isEmpty());
        QCOMPARE(toForum(owner, help).value("error").toString(), QStringLiteral("ALREADY_MOVED"));
        QCOMPARE(lock(owner, tid, false), QStringLiteral("FORBIDDEN"));

        owner.send(MAGIC_THREAD_LIST, { {"channelId", chatter}, {"ids", QJsonArray{ tid }} });
        QVERIFY(owner.await(MAGIC_THREAD_LIST_RESPONSE, &listed));
        const Thread moved = Thread::fromJson(listed.payload.value("threads").toArray().at(0).toObject());
        QVERIFY(moved.locked && moved.lockedByManager);
        QCOMPARE(QString::number(moved.movedToPost), post);

        // The post: a's question by a, named as the thread, saying where it came from.
        owner.send(MAGIC_CHANNEL_HISTORY, { {"channelId", help} });
        QVERIFY(owner.await(MAGIC_CHANNEL_HISTORY, &f));
        QJsonObject made;
        for (const QJsonValue& v : f.payload.value("messages").toArray())
            if (v.toObject().value("id").toString() == post) made = v.toObject();
        QVERIFY(!made.isEmpty());
        QCOMPARE(made.value("userId").toVariant().toString(), idA_);
        QCOMPARE(made.value("moved").toObject().value("threadId").toString(), tid);
        QCOMPARE(made.value("moved").toObject().value("by").toString(), ownerId_);
        const QJsonObject words = QJsonDocument::fromJson(QByteArray::fromStdString(
            NCCrypt(helpKey).msgDecrypt(made.value("content").toString().toStdString()))).object();
        QCOMPARE(words.value("title").toString(), QStringLiteral("Rooms question"));
        QCOMPARE(words.value("body").toString(), QStringLiteral("Can someone explain the new rooms?"));

        // Its replies: b's answer and the owner's note, each by its author.
        const QString replies = made.value("threadId").toString();
        QVERIFY(!replies.isEmpty());
        owner.send(MAGIC_CHANNEL_HISTORY, { {"channelId", replies} });
        QVERIFY(owner.await(MAGIC_CHANNEL_HISTORY, &f));
        QStringList said;
        for (const QJsonValue& v : f.payload.value("messages").toArray()) {
            const QJsonObject m = v.toObject();
            said << m.value("userId").toVariant().toString() + QLatin1Char(':')
                    + QString::fromStdString(NCCrypt(helpKey).msgDecrypt(m.value("content").toString().toStdString()));
        }
        said.sort();
        QStringList wanted{ idB_ + QStringLiteral(":Sure, they live under the voice channel."), ownerId_ + QStringLiteral(":Pinned for the FAQ.") };
        wanted.sort();
        QCOMPARE(said, wanted);

        // A reflex archives the thread "solved" is said in; only a thread's step of the right shape is kept.
        QJsonObject solved{
            {"name", "Solved"}, {"persona", "Helper"},
            {"trigger", QJsonObject{ {"kind", "message"}, {"channels", QJsonArray{ chatter }}, {"words", QJsonArray{ "solved" }},
                                     {"match", "word"} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "archive_thread"}, {"archived", "yes"} } }} };
        QVERIFY(!saveReflex(owner, solved).value("error").toString().isEmpty());
        solved["steps"] = QJsonArray{ QJsonObject{ {"kind", "archive_thread"}, {"archived", true} } };
        const QJsonObject kept = saveReflex(owner, solved);
        QVERIFY2(!kept.value("id").toString().isEmpty(), qPrintable(kept.value("error").toString() + " " + kept.value("where").toString()));

        const QString other = ask(a, MAGIC_THREAD_CREATE, MAGIC_THREAD_CREATE_RESPONSE, { {"channelId", chatter}, {"name", "Printer jam"} })
                                  .value("thread").toObject().value("id").toString();
        QVERIFY(!other.isEmpty());
        QVERIFY(!say(a, other, "It works now, solved").startsWith("error"));
        QElapsedTimer clock;
        clock.start();
        bool archived = false;
        while (!archived && clock.elapsed() < 8000) {
            owner.collect(300); owner.forget();
            owner.send(MAGIC_THREAD_LIST, { {"channelId", chatter}, {"ids", QJsonArray{ other }} });
            if (owner.await(MAGIC_THREAD_LIST_RESPONSE, &listed))
                archived = Thread::fromJson(listed.payload.value("threads").toArray().at(0).toObject()).archived;
        }
        QVERIFY2(archived, "the reflex did not archive the thread it happened in");
        reflexAsk(owner, MAGIC_REFLEX_DELETE, MAGIC_REFLEX_DELETE_RESPONSE, { {"id", kept.value("id").toString()} });
    }

    void privateThreadsAreSeenOnlyByThoseLetIn() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }

        // Seeing every private thread is a permission of its own, nobody's by default.
        QVERIFY(!(kEveryoneDefault & ManagePrivateThreads));
        QCOMPARE(permissionKey(ManagePrivateThreads), QStringLiteral("manage_private_threads"));

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Threads private"}, {"client_id", "temp-pk"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "hall"}, {"client_id", "temp-ph"}, {"category_id", "temp-pk"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-pk").toString(), hall = ids.value("temp-ph").toString();
        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t hallKey = keyIn(tree, hall);
        QVERIFY(hallKey != 0);
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        auto seal = [&](const QString& text) { return QString::fromStdString(NCCrypt(hallKey).msgEncrypt(text.toStdString())); };
        auto say = [&](ProtocolClient& who, const QString& channel, const QString& text) {
            const QString sealed = seal(text);
            who.forget();
            who.send(MAGIC_CHAT_SEND, { {"content", sealed}, {"channelId", channel} });
            for (const Frame& fr : who.collect(1500)) {
                if (fr.magic == MAGIC_ERROR) return QStringLiteral("error:") + fr.payload.value("error").toString();
                const QJsonObject m = fr.payload.value("message").toObject();
                if (fr.magic == MAGIC_CHAT_MESSAGE && m.value("content").toString() == sealed) return m.value("id").toString();
            }
            return QString();
        };
        auto ask = [&](ProtocolClient& who, quint32 magic, quint32 answer, const QJsonObject& body) {
            who.send(magic, body);
            Frame got;
            who.await(answer, &got);
            return got.payload;
        };
        auto people = [&](ProtocolClient& who, const QString& thread, const QJsonObject& body) {
            QJsonObject o = body;
            o["threadId"] = thread;
            return ask(who, MAGIC_THREAD_AUDIENCE, MAGIC_THREAD_AUDIENCE_RESPONSE, o).value("error").toString();
        };
        auto reads = [&](ProtocolClient& who, const QString& thread) {
            who.collect(200); who.forget();
            who.send(MAGIC_CHANNEL_HISTORY, { {"channelId", thread} });
            for (const Frame& fr : who.collect(1500))
                if (fr.magic == MAGIC_CHANNEL_HISTORY && !fr.payload.value("messages").toArray().isEmpty()) return true;
            return false;
        };
        auto heardIn = [&](const QVector<Frame>& frames, const QString& thread) {
            for (const Frame& fr : frames)
                if (fr.magic == MAGIC_CHAT_MESSAGE && fr.payload.value("message").toObject().value("channelId").toString() == thread)
                    return true;
            return false;
        };

        // Only in a chat channel, with roles there are and never @everyone, and people who are not its starter.
        const QString starter = say(a, hall, "Planning the surprise");
        QVERIFY(!starter.startsWith("error") && !starter.isEmpty());
        auto create = [&](const QJsonObject& extra) {
            QJsonObject o{ {"channelId", hall}, {"name", "Surprise"}, {"messageId", starter}, {"private", true} };
            for (auto it = extra.begin(); it != extra.end(); ++it) o[it.key()] = it.value();
            return ask(a, MAGIC_THREAD_CREATE, MAGIC_THREAD_CREATE_RESPONSE, o);
        };
        QCOMPARE(create({ {"roles", QJsonArray{ QString::number(kEveryoneRoleId) }} }).value("error").toString(),
                 QStringLiteral("ROLE_NOT_FOUND"));
        QCOMPARE(create({ {"members", QJsonArray{ idA_ }} }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(create({ {"members", QJsonArray{ "123456789" }} }).value("error").toString(), QStringLiteral("USER_NOT_FOUND"));

        b.collect(300); b.forget();
        const QJsonObject made = create({});
        const QString tid = made.value("thread").toObject().value("id").toString();
        QVERIFY2(!tid.isEmpty(), qPrintable(made.value("error").toString()));
        QVERIFY(made.value("thread").toObject().value("private").toBool());

        // b, outside it, learns only that the message started a thread: no name.
        bool toldHidden = false;
        for (const Frame& fr : b.collect(800)) {
            if (fr.magic != MAGIC_THREAD_UPDATE) continue;
            const QJsonObject t = fr.payload.value("thread").toObject();
            QVERIFY(!t.contains("name"));
            toldHidden |= t.value("id").toString() == tid && t.value("hidden").toBool();
        }
        QVERIFY2(toldHidden, "the channel's other viewers were not told a thread started from the message");

        Frame listed;
        b.send(MAGIC_THREAD_LIST, { {"channelId", hall}, {"ids", QJsonArray{ tid }} });
        QVERIFY(b.await(MAGIC_THREAD_LIST_RESPONSE, &listed));
        const QJsonObject seen = listed.payload.value("threads").toArray().at(0).toObject();
        QVERIFY(seen.value("hidden").toBool() && !seen.contains("name"));
        b.send(MAGIC_THREAD_LIST, { {"channelId", hall}, {"offset", 0} });
        QVERIFY(b.await(MAGIC_THREAD_LIST_RESPONSE, &listed));
        for (const QJsonValue& v : listed.payload.value("threads").toArray()) QVERIFY(v.toObject().value("id").toString() != tid);

        // What is said in it reaches a and the owner, who manages private threads, never b.
        b.forget();
        QVERIFY(!say(a, tid, "Cake on Friday").startsWith("error"));
        QVERIFY(!heardIn(b.collect(800), tid));
        QVERIFY(reads(owner, tid));
        QVERIFY(!reads(b, tid));
        QVERIFY(say(b, tid, "What surprise?").startsWith("error"));
        QCOMPARE(ask(b, MAGIC_THREAD_FOLLOW, MAGIC_THREAD_FOLLOW_RESPONSE, { {"threadId", tid}, {"on", true} }).value("error").toString(),
                 QStringLiteral("THREAD_NOT_FOUND"));
        QCOMPARE(people(b, tid, { {"roles", QJsonArray{}}, {"members", QJsonArray{ idB_ }} }), QStringLiteral("THREAD_NOT_FOUND"));

        // A mention of b reaches nobody, and the sender is told whom.
        const QString mention = seal(QStringLiteral("Should we ask <@%1>?").arg(idB_));
        a.forget();
        a.send(MAGIC_CHAT_SEND, { {"content", mention}, {"channelId", tid} });
        QStringList unreached;
        for (const Frame& fr : a.collect(1500))
            if (fr.magic == MAGIC_THREAD_UPDATE && fr.payload.value("op").toString() == QLatin1String("unreached"))
                for (const QJsonValue& v : fr.payload.value("userIds").toArray()) unreached << v.toString();
        QCOMPARE(unreached, QStringList{ idB_ });

        // Search finds it for a, never for b.
        auto finds = [&](ProtocolClient& who) {
            Frame found;
            QElapsedTimer clock;
            clock.start();
            for (;;) {
                who.collect(100); who.forget();
                who.send(MAGIC_SEARCH, { {"requestId", 7801}, {"text", QStringLiteral("cake")} });
                if (!who.await(MAGIC_SEARCH_RESPONSE, &found)) return false;
                if (found.payload.value("error").toString() != QLatin1String("INDEXING")) break;
                if (clock.elapsed() > 15000) return false;
                QTest::qWait(200);
            }
            for (const QJsonValue& v : found.payload.value("messages").toArray())
                if (v.toObject().value("channelId").toString() == tid) return true;
            return false;
        };
        QVERIFY(finds(a));
        QVERIFY(!finds(b));

        // Its starter puts b in: b gets it whole and may write; only its starter or a manager changes who.
        b.collect(200); b.forget();
        QCOMPARE(people(a, tid, { {"roles", QJsonArray{}}, {"members", QJsonArray{ idB_ }} }), QString());
        bool toldWhole = false;
        for (const Frame& fr : b.collect(1000))
            if (fr.magic == MAGIC_THREAD_UPDATE && fr.payload.value("thread").toObject().value("name").toString() == QLatin1String("Surprise"))
                toldWhole = true;
        QVERIFY2(toldWhole, "the one put in was not told the thread");
        QVERIFY(reads(b, tid));
        QVERIFY(!say(b, tid, "Count me in").startsWith("error"));
        QCOMPARE(people(b, tid, { {"roles", QJsonArray{}}, {"members", QJsonArray{}} }), QStringLiteral("FORBIDDEN"));

        // Never a forum post; renaming and deleting it are the private permission's.
        QCOMPARE(ask(owner, MAGIC_THREAD_TO_FORUM, MAGIC_THREAD_TO_FORUM_RESPONSE,
                     { {"threadId", tid}, {"forumId", hall}, {"tags", QJsonArray{}} }).value("error").toString(),
                 QStringLiteral("PRIVATE_THREAD"));
        QCOMPARE(ask(b, MAGIC_THREAD_RENAME, MAGIC_THREAD_RENAME_RESPONSE, { {"threadId", tid}, {"name", "Not a surprise"} })
                     .value("error").toString(), QStringLiteral("FORBIDDEN"));

        // b leaves, and is told it is gone for them; leaving twice is not theirs.
        b.collect(200); b.forget();
        QCOMPARE(people(b, tid, { {"leave", true} }), QString());
        bool toldGone = false;
        for (const Frame& fr : b.collect(1000))
            if (fr.magic == MAGIC_THREAD_UPDATE && fr.payload.value("op").toString() == QLatin1String("removed")) toldGone = true;
        QVERIFY2(toldGone, "the one who left was not told");
        QVERIFY(!reads(b, tid));
        QCOMPARE(people(b, tid, { {"leave", true} }), QStringLiteral("THREAD_NOT_FOUND"));

        // A manager changing somebody else's is on the record, without its name.
        QCOMPARE(people(owner, tid, { {"roles", QJsonArray{}}, {"members", QJsonArray{ idB_ }} }), QString());
        QVERIFY(auditPage(owner, { {"limit", 5}, {"action", "thread.audience"} }, &f));
        bool audited = false;
        for (const QJsonValue& v : f.payload.value("entries").toArray()) {
            const QJsonObject e = v.toObject();
            if (e.value("action").toString() != QLatin1String("thread.audience")) continue;
            const QJsonObject d = e.value("details").toObject();
            audited = d.value("private").toBool() && !d.contains("thread") && d.value("added").toInt() == 1;
        }
        QVERIFY2(audited, "the change of who is in it was not audited as a private thread's");

        // A reflex makes one only for a saver who manages private threads where it is.
        QJsonObject ticket{
            {"name", "Ticket"}, {"persona", "Helper"},
            {"trigger", QJsonObject{ {"kind", "message"}, {"channels", QJsonArray{ hall }}, {"words", QJsonArray{ "ticket" }},
                                     {"match", "word"} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "create_thread"}, {"title", "Ticket"}, {"private", true},
                                               {"roles", QJsonArray{ QString::number(kEveryoneRoleId) }} } }} };
        QVERIFY(!saveReflex(owner, ticket).value("error").toString().isEmpty());
        ticket["steps"] = QJsonArray{ QJsonObject{ {"kind", "create_thread"}, {"title", "Ticket"}, {"private", true}, {"member", true} } };
        const QJsonObject kept = saveReflex(owner, ticket);
        QVERIFY2(!kept.value("id").toString().isEmpty(), qPrintable(kept.value("error").toString() + " " + kept.value("where").toString()));

        b.collect(200); b.forget();
        a.collect(200); a.forget();
        // Sent here, not by say(): the thread is news while the message is still being collected.
        b.send(MAGIC_CHAT_SEND, { {"content", seal(QStringLiteral("I need a ticket please"))}, {"channelId", hall} });
        QString ticketId;
        QElapsedTimer clock;
        clock.start();
        while (ticketId.isEmpty() && clock.elapsed() < 8000)
            for (const Frame& fr : b.collect(300)) {
                const QJsonObject t = fr.payload.value("thread").toObject();
                if (fr.magic == MAGIC_THREAD_UPDATE && t.value("name").toString() == QLatin1String("Ticket")) ticketId = t.value("id").toString();
            }
        QVERIFY2(!ticketId.isEmpty(), "the member the reflex was about was not put in its private thread");
        QVERIFY(!reads(a, ticketId));
        reflexAsk(owner, MAGIC_REFLEX_DELETE, MAGIC_REFLEX_DELETE_RESPONSE, { {"id", kept.value("id").toString()} });
    }

    void eventsMeetInARoomAndHaveOneDiscussion() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        const auto place = makeCallPlace(owner, "meet");
        QVERIFY(place);
        a.collect(400); a.forget();

        // A calendar beside the voice channel, which has one permanent room.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "create_channel"}, {"name", "plans"}, {"client_id", "temp-pc"},
                                                   {"category_id", place->category}, {"channel_type", "calendar"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString calendar = f.payload.value("mappings").toObject().value("temp-pc").toString();
        owner.send(MAGIC_CALL_ROOM_SAVE, { {"channelId", place->voice}, {"roomId", "0"}, {"name", "Raid team"}, {"limit", 0},
                                           {"roles", QJsonArray{}}, {"pttOnly", false}, {"temporary", false} });
        QVERIFY(owner.await(MAGIC_CALL_ROOM_SAVE_RESPONSE, &f));
        const QString raid = f.payload.value("roomId").toString();
        QVERIFY2(!raid.isEmpty(), qPrintable(f.payload.value("error").toString()));
        owner.collect(400); owner.forget(); a.collect(400); a.forget();

        const qint64 start = QDateTime::currentMSecsSinceEpoch() + 3600000;
        auto event = [&](const QJsonObject& extra) {
            QJsonObject o{ {"channelId", calendar}, {"title", "sealed-title"}, {"content", "sealed-words"}, {"start", start},
                           {"end", start + 7200000}, {"allDay", false}, {"repeat", "none"}, {"zone", "Europe/Berlin"}, {"colour", 1} };
            for (auto it = extra.begin(); it != extra.end(); ++it) o[it.key()] = it.value();
            return o;
        };

        // A room only of a voice channel named with it, and only one that stays.
        for (const QJsonObject& bad : { event({ {"placeRoomId", raid} }),
                                        event({ {"placeChannelId", place->streaming}, {"placeRoomId", raid} }),
                                        event({ {"placeChannelId", place->voice}, {"placeRoomId", "123456"} }) }) {
            owner.send(MAGIC_EVENT_CREATE, bad);
            QVERIFY(owner.await(MAGIC_EVENT_CREATE_RESPONSE, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("PLACE_NOT_FOUND"));
        }
        owner.send(MAGIC_EVENT_CREATE, event({ {"placeChannelId", place->voice}, {"placeRoomId", raid} }));
        QVERIFY(owner.await(MAGIC_EVENT_CREATE_RESPONSE, &f));
        const QString id = f.payload.value("eventId").toString();
        QVERIFY2(!id.isEmpty(), qPrintable(f.payload.value("error").toString()));

        auto get = [&](ProtocolClient& c) {
            c.send(MAGIC_EVENT_GET, { {"eventId", id}, {"occurrence", start} });
            Frame got;
            c.await(MAGIC_EVENT_GET_RESPONSE, &got);
            return got.payload;
        };
        QJsonObject got = get(a);
        QCOMPARE(got.value("event").toObject().value("placeRoomId").toString(), raid);
        QVERIFY(!got.value("event").toObject().contains("threadId"));
        QVERIFY(!got.contains("threadReplies"));

        // Its discussion: started by the first to ask, the same thread for everyone after.
        auto discuss = [&](ProtocolClient& c, const QString& event, const QString& name) {
            c.send(MAGIC_EVENT_THREAD, { {"eventId", event}, {"name", name} });
            Frame answer;
            c.await(MAGIC_EVENT_THREAD_RESPONSE, &answer);
            return answer.payload;
        };
        QCOMPARE(discuss(a, id, QString()).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(discuss(a, "123456", "Raid night").value("error").toString(), QStringLiteral("EVENT_NOT_FOUND"));
        owner.forget();
        const QString thread = discuss(a, id, "Raid night").value("threadId").toString();
        QVERIFY(!thread.isEmpty());
        bool told = false;
        for (int i = 0; i < 4 && !told && owner.await(MAGIC_EVENT_UPDATE, &f); ++i)
            told = f.payload.value("event").toObject().value("threadId").toString() == thread;
        QVERIFY(told);
        QCOMPARE(discuss(owner, id, "Another name").value("threadId").toString(), thread);
        got = get(owner);
        QCOMPARE(got.value("event").toObject().value("threadId").toString(), thread);
        QCOMPARE(got.value("threadReplies").toInt(-1), 0);

        // Changed without a room, it keeps its discussion.
        QJsonObject edit = event({ {"placeChannelId", place->voice} });
        edit.remove("channelId");
        edit["eventId"] = id;
        owner.send(MAGIC_EVENT_EDIT, edit);
        QVERIFY(owner.await(MAGIC_EVENT_EDIT_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));
        got = get(owner);
        QVERIFY(!got.value("event").toObject().contains("placeRoomId"));
        QCOMPARE(got.value("event").toObject().value("threadId").toString(), thread);

        // Deleted, its discussion goes with it.
        owner.send(MAGIC_EVENT_DELETE, { {"eventId", id} });
        QVERIFY(owner.await(MAGIC_EVENT_DELETE_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));
        owner.send(MAGIC_THREAD_LIST, { {"channelId", calendar}, {"ids", QJsonArray{ thread }} });
        QVERIFY(owner.await(MAGIC_THREAD_LIST_RESPONSE, &f));
        QVERIFY(f.payload.value("threads").toArray().isEmpty());
    }

    void voiceRoomsAreTheChannelsAndKeptToWhoMayChangeThem() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        const auto place = makeCallPlace(owner, "rooms");
        QVERIFY(place);
        EveryoneBack restore{ *this, owner };
        a.collect(400); a.forget();

        auto rooms = [](ProtocolClient& c, const QString& channel) {
            return callAsk(c, MAGIC_CALL_ROOMS, MAGIC_CALL_ROOMS_RESPONSE, { {"channelId", channel} });
        };
        auto save = [](ProtocolClient& c, const QString& channel, const QJsonObject& room) {
            QJsonObject body = room;
            body["channelId"] = channel;
            return callAsk(c, MAGIC_CALL_ROOM_SAVE, MAGIC_CALL_ROOM_SAVE_RESPONSE, body);
        };
        auto room = [](const QString& id, const QString& name, int limit, bool temporary = false) {
            return QJsonObject{ {"roomId", id}, {"name", name}, {"limit", limit}, {"roles", QJsonArray{}},
                                {"pttOnly", false}, {"temporary", temporary} };
        };

        // Readable by whoever sees a voice or streaming channel; only a voice channel has rooms.
        QJsonObject got = rooms(a, place->voice);
        QCOMPARE(got.value("status").toString(), QStringLiteral("success"));
        QVERIFY(got.value("rooms").toArray().isEmpty());
        QCOMPARE(got.value("settings").toObject().value("bitrate").toInt(), 96);
        QCOMPARE(rooms(a, place->text).value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
        got = rooms(a, place->streaming);
        QCOMPARE(got.value("status").toString(), QStringLiteral("success"));
        QVERIFY(got.value("rooms").toArray().isEmpty());
        QCOMPARE(got.value("settings").toObject().value("maxStreams").toInt(), 16);

        // A permanent room is Manage Channels'; what is wrong is refused.
        QCOMPARE(save(a, place->voice, room("0", "Mine", 0)).value("error").toString(), QStringLiteral("FORBIDDEN"));
        QCOMPARE(save(owner, place->voice, room("0", "Too many", 100)).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(save(owner, place->voice, room("0", "  ​ ", 2)).value("error").toString(), QStringLiteral("INVALID_NAME"));
        QJsonObject everyone = room("0", "Everyone", 2);
        everyone["roles"] = QJsonArray{ QString::number(kEveryoneRoleId) };
        QCOMPARE(save(owner, place->voice, everyone).value("error").toString(), QStringLiteral("ROLE_NOT_FOUND"));

        a.forget();
        const QJsonObject made = save(owner, place->voice, room("0", "Raid team", 2));
        QVERIFY2(!made.contains("error"), qPrintable(made.value("error").toString()));
        const QString raid = made.value("roomId").toString();
        QVERIFY(a.await(MAGIC_CALL_ROOMS_UPDATE, &f));
        QCOMPARE(f.payload.value("rooms").toArray().size(), 1);
        QCOMPARE(f.payload.value("rooms").toArray().at(0).toObject().value("name").toString(), QStringLiteral("Raid team"));
        QVERIFY(!f.payload.value("rooms").toArray().at(0).toObject().value("temporary").toBool());

        // Temporary rooms: Create rooms, one each, and only while the channel allows them.
        QCOMPARE(save(a, place->voice, room("0", "pop-up", 0, true)).value("error").toString(), QStringLiteral("FORBIDDEN"));
        QVERIFY(everyoneAlso(owner, CreateRooms));
        const QJsonObject temp = save(a, place->voice, room("0", "pop-up", 0, true));
        QVERIFY2(!temp.contains("error"), qPrintable(temp.value("error").toString()));
        QCOMPARE(save(a, place->voice, room("0", "another", 0, true)).value("error").toString(), QStringLiteral("TOO_MANY_ROOMS"));
        QCOMPARE(save(a, place->voice, room(raid, "Taken over", 9)).value("error").toString(), QStringLiteral("FORBIDDEN"));
        QVERIFY(!save(a, place->voice, room(temp.value("roomId").toString(), "renamed", 3)).contains("error"));

        // The channel's settings: Manage Channels, and only what may be.
        auto settings = [&place](ProtocolClient& c, int bitrate, bool tempRooms, int maxRooms) {
            return callAsk(c, MAGIC_CALL_VOICE_SETTINGS, MAGIC_CALL_VOICE_SETTINGS_RESPONSE,
                           { {"channelId", place->voice}, {"bitrate", bitrate}, {"tempRooms", tempRooms},
                             {"maxRooms", maxRooms}, {"defaultLimit", 0} });
        };
        QCOMPARE(settings(a, 128, true, 25).value("error").toString(), QStringLiteral("FORBIDDEN"));
        QCOMPARE(settings(owner, 100, true, 25).value("error").toString(), QStringLiteral("INVALID_SETTINGS"));
        QCOMPARE(settings(owner, 128, true, 26).value("error").toString(), QStringLiteral("INVALID_SETTINGS"));
        a.forget();
        QCOMPARE(settings(owner, 128, false, 2).value("status").toString(), QStringLiteral("success"));
        QVERIFY(a.await(MAGIC_CALL_ROOMS_UPDATE, &f));
        QCOMPARE(f.payload.value("settings").toObject().value("bitrate").toInt(), 128);
        QCOMPARE(save(owner, place->voice, room("0", "Third", 0)).value("error").toString(), QStringLiteral("TOO_MANY_ROOMS"));

        // Deleting: one's own temporary room, or with Manage Channels any.
        auto drop = [&place](ProtocolClient& c, const QString& id) {
            return callAsk(c, MAGIC_CALL_ROOM_DELETE, MAGIC_CALL_ROOM_DELETE_RESPONSE, { {"channelId", place->voice}, {"roomId", id} });
        };
        QCOMPARE(drop(a, raid).value("error").toString(), QStringLiteral("FORBIDDEN"));
        QCOMPARE(drop(a, temp.value("roomId").toString()).value("status").toString(), QStringLiteral("success"));
        QCOMPARE(save(a, place->voice, room("0", "again", 0, true)).value("error").toString(), QStringLiteral("TEMPORARY_ROOMS_OFF"));
        QCOMPARE(drop(owner, raid).value("status").toString(), QStringLiteral("success"));
        QCOMPARE(drop(owner, raid).value("error").toString(), QStringLiteral("ROOM_NOT_FOUND"));
        QVERIFY(rooms(a, place->voice).value("rooms").toArray().isEmpty());

        // Permanent rooms and the settings are in the audit log, under the channel; temporary ones are not.
        QVERIFY(auditPage(owner, { {"limit", 50} }, &f));
        QStringList actions;
        for (const QJsonObject& e : aboutTarget(f, place->voice)) actions << e.value("action").toString();
        QVERIFY(actions.contains("channel.room_create"));
        QVERIFY(actions.contains("channel.room_delete"));
        QVERIFY(actions.contains("channel.voice_settings"));
        QCOMPARE(actions.count("channel.room_update"), 0);
    }

    void roomsSplitACallAndAWhisperReachesOnlyItsTargets() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        const auto place = makeCallPlace(owner, "whispers");
        QVERIFY(place);
        EveryoneBack restore{ *this, owner };
        for (ProtocolClient* c : { &a, &b }) { c->collect(400); c->forget(); }

        const QJsonObject made = callAsk(owner, MAGIC_CALL_ROOM_SAVE, MAGIC_CALL_ROOM_SAVE_RESPONSE, {
            {"channelId", place->voice}, {"roomId", "0"}, {"name", "Two of us"}, {"limit", 1}, {"roles", QJsonArray{}},
            {"pttOnly", false} });
        const QString room = made.value("roomId").toString();
        QVERIFY(!room.isEmpty());

        QVERIFY(!joinCall(owner, place->voice, ownerId_).contains("error"));
        QVERIFY(!joinCall(a, place->voice, idA_).contains("error"));
        QVERIFY(!joinCall(b, place->voice, idB_).contains("error"));

        // All in the lobby: each hears the other two.
        QStringList others{ idB_, ownerId_ };
        others.sort();
        QCOMPARE(idsIn(lastRoute(a), "sources"), others);
        lastRoute(b);
        lastRoute(owner);

        auto move = [&place](ProtocolClient& c, const QString& roomId, const QString& who = QStringLiteral("0")) {
            const QJsonObject answer = callAsk(c, MAGIC_CALL_MOVE, MAGIC_CALL_MOVE_RESPONSE,
                                               { {"channelId", place->voice}, {"roomId", roomId}, {"userId", who} });
            return answer.contains("error") ? answer.value("error").toString() : answer.value("status").toString();
        };

        // a goes into the room: a and the lobby no longer hear each other, and everyone sees where a is.
        QCOMPARE(move(a, "424242"), QStringLiteral("ROOM_NOT_FOUND"));
        QCOMPARE(move(a, room), QStringLiteral("success"));
        QVERIFY(owner.await(MAGIC_CALL_UPDATE, &f));
        QCOMPARE(roomOf(f.payload.value("members").toArray(), idA_), room);
        QVERIFY(idsIn(lastRoute(a), "sources").isEmpty());
        QCOMPARE(idsIn(lastRoute(b), "sources"), QStringList{ ownerId_ });

        // Full for b by themselves; a moderator moves past the limit, and b hears a again.
        QCOMPARE(move(b, room), QStringLiteral("ROOM_FULL"));
        QCOMPARE(move(a, "0", idB_), QStringLiteral("FORBIDDEN"));
        QCOMPARE(move(owner, room, idB_), QStringLiteral("success"));
        QCOMPARE(idsIn(lastRoute(b), "sources"), QStringList{ idA_ });
        lastRoute(a);
        lastRoute(owner);

        auto talk = [](ProtocolClient& c, const QString& mode, const QStringList& users = {}, const QStringList& rooms = {}) {
            const QJsonObject answer = callAsk(c, MAGIC_CALL_TALK, MAGIC_CALL_TALK_RESPONSE,
                                               { {"mode", mode}, {"users", QJsonArray::fromStringList(users)},
                                                 {"rooms", QJsonArray::fromStringList(rooms)} });
            return answer.contains("error") ? answer.value("error").toString() : answer.value("status").toString();
        };

        // A whisper needs Whisper, and reaches its target alone: not the whisperer's own room.
        QCOMPARE(talk(a, "whisper", { ownerId_ }), QStringLiteral("FORBIDDEN"));
        QCOMPARE(talk(a, "whisper"), QStringLiteral("INVALID_FORMAT"));
        QVERIFY(everyoneAlso(owner, Whisper | Broadcast | PrioritySpeaker));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }
        QCOMPARE(talk(a, "whisper", { ownerId_ }), QStringLiteral("success"));
        const QJsonObject heard = lastRoute(owner);
        QVERIFY(idsIn(heard, "sources").contains(idA_));
        QCOMPARE(idsIn(heard, "whisperers"), QStringList{ idA_ });
        QVERIFY(!idsIn(lastRoute(b), "sources").contains(idA_));
        QCOMPARE(idsIn(lastRoute(a), "audience"), QStringList{ ownerId_ });

        // Letting go: back to the room.
        QCOMPARE(talk(a, "normal"), QStringLiteral("success"));
        QVERIFY(idsIn(lastRoute(owner), "whisperers").isEmpty());
        QCOMPARE(idsIn(lastRoute(b), "sources"), QStringList{ idA_ });

        // A broadcast reaches every room, and shows to everyone.
        QCOMPARE(talk(owner, "broadcast"), QStringLiteral("success"));
        QVERIFY(idsIn(lastRoute(a), "sources").contains(ownerId_));
        bool shown = false;
        for (const Frame& u : b.collect(400))
            if (u.magic == MAGIC_CALL_UPDATE)
                for (const QJsonValue& m : u.payload.value("members").toArray())
                    shown = shown || (m.toObject().value("id").toString() == ownerId_ && m.toObject().value("broadcasting").toBool());
        QVERIFY(shown || idsIn(lastRoute(b), "sources").contains(ownerId_));
        QCOMPARE(talk(owner, "normal"), QStringLiteral("success"));

        // The room goes: its people are back in the lobby.
        owner.forget();
        QCOMPARE(callAsk(owner, MAGIC_CALL_ROOM_DELETE, MAGIC_CALL_ROOM_DELETE_RESPONSE,
                         { {"channelId", place->voice}, {"roomId", room} }).value("status").toString(), QStringLiteral("success"));
        QVERIFY(owner.await(MAGIC_CALL_UPDATE, &f));
        QCOMPARE(roomOf(f.payload.value("members").toArray(), idA_), QStringLiteral("0"));
        QCOMPARE(roomOf(f.payload.value("members").toArray(), idB_), QStringLiteral("0"));

        for (ProtocolClient* c : { &owner, &a, &b }) {
            c->send(MAGIC_CALL_LEAVE, {});
            c->await(MAGIC_CALL_LEAVE_RESPONSE, &f);
        }
    }

    void mediaItemsFillAGalleryByKindAndTakeTheirCommentsWithThem() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Showcase"}, {"client_id", "temp-mc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "showcase"}, {"client_id", "temp-mm"}, {"category_id", "temp-mc"},
                                {"channel_type", "media"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "chat"}, {"client_id", "temp-mt"}, {"category_id", "temp-mc"} });

        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-mc").toString(), showcase = ids.value("temp-mm").toString(),
                      chat = ids.value("temp-mt").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, showcase);
        auto seal = [key](const QString& title) {
            return QString::fromStdString(NCCrypt(key).msgEncrypt(QStringLiteral("{\"title\":\"%1\",\"body\":\"\"}").arg(title).toStdString()));
        };

        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        // An item, by anyone who may post: what it is in clear, as many files as its kind carries.
        auto post = [&](ProtocolClient& c, const QString& channel, const QString& kind, const QStringList& files, Frame* answer) {
            QJsonObject request{ {"content", seal(kind)}, {"channelId", channel}, {"kind", "media"},
                                 {"attachments", QJsonArray::fromStringList(files)} };
            if (!kind.isEmpty()) request["media"] = kind;
            c.send(MAGIC_CHAT_SEND, request);
            return c.await(MAGIC_ERROR, answer, 1500);
        };

        QString error;
        auto upload = [&](const QByteArray& bytes) {
            const QString id = uploadBlob(a, bytes, QString(), &error);
            return id;
        };

        // Nobody's to add to until it is given: here, then, everyone's.
        QVERIFY(post(a, showcase, QStringLiteral("link"), {}, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        QVERIFY(everyoneAlso(owner, CreateMedia));
        EveryoneBack everyoneBack{ *this, owner };

        QVERIFY(post(a, showcase, QString(), {}, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QVERIFY(post(a, showcase, QStringLiteral("picture"), {}, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ATTACHMENT_INVALID"));
        const QString loose = upload(QByteArray(900, 'x'));
        QVERIFY2(!loose.isEmpty(), qPrintable(error));
        QVERIFY(post(a, chat, QStringLiteral("picture"), { loose }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(MAGIC_CHAT_SEND, { {"content", seal("plain")}, {"channelId", showcase} });
        QVERIFY(a.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // A picture, a video with its poster, and a link; each reaching whoever sees the channel.
        QVERIFY(!post(a, showcase, QStringLiteral("picture"), { loose }, &f));
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &f));
        QJsonObject message = f.payload.value("message").toObject();
        QCOMPARE(message.value("kind").toString(), QStringLiteral("media"));
        QCOMPARE(message.value("target").toString(), QStringLiteral("picture"));
        const QString picture = message.value("id").toString();
        QByteArray fetched = fetchBlob(b, loose, &error);
        QVERIFY2(fetched == QByteArray(900, 'x'), qPrintable(error));

        const QString video = upload(QByteArray(700, 'v'));
        const QString poster = upload(QByteArray(300, 'p'));
        QVERIFY(!video.isEmpty() && !poster.isEmpty());

        QVERIFY(post(a, showcase, QStringLiteral("video"), { video, poster, upload(QByteArray(10, 'z')) }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ATTACHMENT_INVALID"));

        QVERIFY(!post(a, showcase, QStringLiteral("video"), { video, poster }, &f));
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &f));

        QVERIFY(!post(a, showcase, QStringLiteral("link"), {}, &f));
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &f));
        const QString link = f.payload.value("message").toObject().value("id").toString();

        // The gallery: newest first, all of it or one kind, a page from an item on.
        auto gallery = [&](const QJsonObject& request, QStringList* kinds) {
            b.send(MAGIC_MEDIA_LIST, request);
            if (!b.await(MAGIC_MEDIA_LIST_RESPONSE, &f)) return false;
            kinds->clear();
            for (const QJsonValue& v : f.payload.value("items").toArray()) kinds->append(v.toObject().value("target").toString());
            return true;
        };

        QStringList kinds;
        QVERIFY(gallery({ {"channelId", showcase}, {"filter", "all"} }, &kinds));
        QCOMPARE(kinds, QStringList({ "link", "video", "picture" }));
        QCOMPARE(f.payload.value("more").toBool(), false);

        QVERIFY(gallery({ {"channelId", showcase}, {"filter", "video"} }, &kinds));
        QCOMPARE(kinds, QStringList({ "video" }));
        QVERIFY(gallery({ {"channelId", showcase}, {"filter", "all"}, {"before", link} }, &kinds));
        QCOMPARE(kinds, QStringList({ "video", "picture" }));

        QVERIFY(gallery({ {"channelId", showcase}, {"filter", "sticker"} }, &kinds));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QVERIFY(gallery({ {"channelId", chat}, {"filter", "all"} }, &kinds));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        // Somebody else's item is deleted by whoever manages media here; managing messages is not that.
        const QString keepers = makeRole(owner, QStringLiteral("Gallery keepers"), ManageMessages);
        QString why;
        QVERIFY(!keepers.isEmpty());
        QVERIFY2(changeRole(idB_, QStringLiteral("Gallery keepers"), true, &why), qPrintable(why));
        b.collect(300); b.forget();
        b.send(MAGIC_MSG_DELETE, { {"messageId", link}, {"channelId", showcase} });
        QVERIFY(b.await(MAGIC_MSG_DELETE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("update")}, {"roleId", keepers},
                                        {"permissions", QString::number(ManageMedia)} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));

        b.collect(300); b.forget();
        b.send(MAGIC_MSG_DELETE, { {"messageId", link}, {"channelId", showcase} });
        QVERIFY2(b.await(MAGIC_MSG_DELETE_BROADCAST, &f), "a media manager could not delete an item");
        QCOMPARE(f.payload.value("messageId").toString(), link);

        QVERIFY2(changeRole(idB_, QStringLiteral("Gallery keepers"), false, &why), qPrintable(why));
        dropRoles(owner, { keepers });

        QVERIFY(gallery({ {"channelId", showcase}, {"filter", "all"} }, &kinds));
        QCOMPARE(kinds, QStringList({ "video", "picture" }));

        // Comments: a thread started from an item, never from nothing, kept out of the channel tree.
        b.send(MAGIC_THREAD_CREATE, { {"channelId", showcase}, {"name", "Loose talk"} });
        QVERIFY(b.await(MAGIC_THREAD_CREATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        b.send(MAGIC_THREAD_CREATE, { {"channelId", showcase}, {"name", "Comments"}, {"messageId", picture} });
        QVERIFY(b.await(MAGIC_THREAD_CREATE_RESPONSE, &f));
        QCOMPARE(f.status, quint32(0));
        const QString thread = f.payload.value("thread").toObject().value("id").toString();
        QVERIFY(!thread.isEmpty());

        {
            ProtocolClient again;
            Frame login;
            QVERIFY(this->login(again, userB_, passB_, &login));
            bool listed = false;
            for (const QJsonValue& cat : login.payload.value("channels").toArray())
                for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                    if (ch.toObject().value("id").toString() == showcase) listed = !ch.toObject().value("threads").toArray().isEmpty();
            QVERIFY2(!listed, "a media item's comments were in the channel list");
        }

        // Deleted by its maker, comments and all.
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }
        a.send(MAGIC_MSG_DELETE, { {"messageId", picture}, {"channelId", showcase} });

        bool threadGone = false;
        for (int i = 0; i < 6 && !threadGone && b.await(MAGIC_THREAD_UPDATE, &f); ++i)
            threadGone = f.payload.value("op").toString() == QLatin1String("deleted") && f.payload.value("threadId").toString() == thread;
        QVERIFY2(threadGone, "a deleted item left its comments behind");

        b.collect(300);
        QVERIFY(gallery({ {"channelId", showcase}, {"filter", "all"} }, &kinds));
        QCOMPARE(kinds, QStringList({ "video" }));
    }

    void soundsAndAlbumsKeepToTheirChannelAndTheirMakers() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Albums"}, {"client_id", "temp-ac"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "albums"}, {"client_id", "temp-am"}, {"category_id", "temp-ac"},
                                {"channel_type", "media"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "other-media"}, {"client_id", "temp-ao"}, {"category_id", "temp-ac"},
                                {"channel_type", "media"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-ac").toString(), gallery = ids.value("temp-am").toString(),
                      other = ids.value("temp-ao").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, gallery);
        auto seal = [key](const QString& words) { return QString::fromStdString(NCCrypt(key).msgEncrypt(words.toStdString())); };
        QVERIFY(everyoneAlso(owner, CreateMedia));
        EveryoneBack everyoneBack{ *this, owner };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        QString error;
        auto upload = [&](const QByteArray& bytes) { return uploadBlob(a, bytes, QString(), &error); };
        auto post = [&](const QString& channel, const QString& kind, const QStringList& files) {
            a.send(MAGIC_CHAT_SEND, { {"content", seal(QStringLiteral("{\"title\":\"t\",\"body\":\"\"}"))}, {"channelId", channel},
                                      {"kind", "media"}, {"media", kind}, {"attachments", QJsonArray::fromStringList(files)} });
            Frame refused;
            if (a.await(MAGIC_ERROR, &refused, 1500)) return QStringLiteral("!") + refused.payload.value("error").toString();
            Frame seen;
            if (!b.await(MAGIC_CHAT_MESSAGE, &seen)) return QString();
            return seen.payload.value("message").toObject().value("id").toString();
        };

        // A sound: itself and a cover at most, and a kind of its own in the gallery.
        const QString soundFile = upload(QByteArray(800, 's')), cover = upload(QByteArray(200, 'c'));
        QCOMPARE(post(gallery, QStringLiteral("audio"), {}), QStringLiteral("!ATTACHMENT_INVALID"));
        QCOMPARE(post(gallery, QStringLiteral("audio"), { soundFile, cover, upload(QByteArray(10, 'z')) }), QStringLiteral("!ATTACHMENT_INVALID"));
        const QString sound = post(gallery, QStringLiteral("audio"), { soundFile, cover });
        QVERIFY2(!sound.isEmpty() && !sound.startsWith('!'), qPrintable(sound));
        const QString picture = post(gallery, QStringLiteral("picture"), { upload(QByteArray(300, 'p')) });
        const QString link = post(gallery, QStringLiteral("link"), {});
        const QString elsewhere = post(other, QStringLiteral("audio"), { upload(QByteArray(700, 'e')) });
        const QString second = post(gallery, QStringLiteral("audio"), { upload(QByteArray(600, 'd')) });
        const QString third = post(gallery, QStringLiteral("audio"), { upload(QByteArray(500, 't')) });
        QVERIFY(!picture.startsWith('!') && !link.startsWith('!') && !elsewhere.startsWith('!') && !second.startsWith('!') && !third.startsWith('!'));

        b.send(MAGIC_MEDIA_LIST, { {"channelId", gallery}, {"filter", "audio"}, {"ref", "picker"} });
        QVERIFY(b.await(MAGIC_MEDIA_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("items").toArray().size(), 3);
        QCOMPARE(f.payload.value("ref").toString(), QStringLiteral("picker"));

        // An album: a sealed name, the channel's own sounds only, by whoever may add items.
        auto edit = [&](ProtocolClient& c, const QJsonObject& request) {
            c.send(MAGIC_MEDIA_ALBUM_EDIT, request);
            return c.await(MAGIC_MEDIA_ALBUM_EDIT_RESPONSE, &f) && f.status == 0 ? QString() : f.payload.value("error").toString(QStringLiteral("?"));
        };
        const QString name = seal(QStringLiteral("Launch week"));
        QCOMPARE(edit(a, { {"op", "create"}, {"channelId", gallery}, {"name", ""} }), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(edit(a, { {"op", "create"}, {"channelId", gallery}, {"name", name}, {"itemIds", QJsonArray{ elsewhere }} }),
                 QStringLiteral("ITEM_NOT_FOUND"));
        QJsonArray tooMany;
        for (int i = 0; i <= media::kMaxAlbumItems; ++i) tooMany.append(QString::number(1000 + i));
        QCOMPARE(edit(a, { {"op", "create"}, {"channelId", gallery}, {"name", name}, {"itemIds", tooMany} }), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(edit(a, { {"op", "create"}, {"channelId", gallery}, {"name", QString(media::kMaxSealedAlbumName + 1, QLatin1Char('n'))} }),
                 QStringLiteral("INVALID_FORMAT"));

        QCOMPARE(edit(a, { {"op", "create"}, {"channelId", gallery}, {"name", name}, {"itemIds", QJsonArray{ picture, sound }} }),
                 QStringLiteral("AUDIO_ONLY"));

        b.collect(200); b.forget();
        QCOMPARE(edit(a, { {"op", "create"}, {"channelId", gallery}, {"name", name}, {"itemIds", QJsonArray{ second, sound }} }), QString());
        const QString album = f.payload.value("albumId").toString();
        QVERIFY(!album.isEmpty());
        QVERIFY2(b.await(MAGIC_MEDIA_ALBUM_UPDATE, &f), "a new album was not told");
        QCOMPARE(f.payload.value("albumId").toString(), album);

        b.send(MAGIC_MEDIA_ALBUMS, { {"channelId", gallery} });
        QVERIFY(b.await(MAGIC_MEDIA_ALBUMS_RESPONSE, &f));
        QCOMPARE(f.payload.value("albums").toArray().size(), 1);
        QJsonObject listed = f.payload.value("albums").toArray().at(0).toObject();
        QCOMPARE(listed.value("name").toString(), name);
        QCOMPARE(listed.value("count").toInt(), 2);
        QCOMPARE(listed.value("counts").toObject().value("audio").toInt(), 2);
        QCOMPARE(listed.value("counts").toObject().value("picture").toInt(), 0);

        // Its maker orders it and picks its cover, from what is in it; only sounds go in.
        QCOMPARE(edit(a, { {"op", "cover"}, {"albumId", album}, {"itemId", link} }), QStringLiteral("ITEM_NOT_FOUND"));
        QCOMPARE(edit(a, { {"op", "move"}, {"albumId", album}, {"itemId", sound}, {"to", 2} }), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(edit(a, { {"op", "move"}, {"albumId", album}, {"itemId", sound}, {"to", 0} }), QString());
        QCOMPARE(edit(a, { {"op", "add"}, {"albumId", album}, {"itemIds", QJsonArray{ link }} }), QStringLiteral("AUDIO_ONLY"));
        QCOMPARE(edit(a, { {"op", "add"}, {"albumId", album}, {"itemIds", QJsonArray{ third, sound }} }), QString());
        QCOMPARE(edit(a, { {"op", "cover"}, {"albumId", album}, {"itemId", third} }), QString());

        b.send(MAGIC_MEDIA_ALBUM, { {"albumId", album} });
        QVERIFY(b.await(MAGIC_MEDIA_ALBUM_RESPONSE, &f));
        QCOMPARE(f.payload.value("album").toObject().value("items").toArray(), (QJsonArray{ sound, second, third }));
        QCOMPARE(f.payload.value("album").toObject().value("coverId").toString(), third);
        QCOMPARE(f.payload.value("items").toArray().size(), 3);
        QCOMPARE(f.payload.value("mayEdit").toBool(), false);

        // Not hers to change, until she manages media; then it is on the record.
        QCOMPARE(edit(b, { {"op", "rename"}, {"albumId", album}, {"name", seal(QStringLiteral("Mine now"))} }), QStringLiteral("FORBIDDEN"));
        QCOMPARE(edit(b, { {"op", "delete"}, {"albumId", album} }), QStringLiteral("FORBIDDEN"));
        const QString keepers = makeRole(owner, QStringLiteral("Album keepers"), ManageMedia);
        QString why;
        QVERIFY(!keepers.isEmpty());
        QVERIFY2(changeRole(idB_, QStringLiteral("Album keepers"), true, &why), qPrintable(why));
        b.collect(300); b.forget();
        QCOMPARE(edit(b, { {"op", "rename"}, {"albumId", album}, {"name", seal(QStringLiteral("Launch week, kept"))} }), QString());
        QVERIFY(auditPage(owner, { {"action", "message.album_edit"} }, &f));
        QVERIFY2(!aboutTarget(f, gallery).isEmpty(), "a manager's change to somebody's album was not on the record");

        // A deleted item leaves it, and its cover with it.
        for (ProtocolClient* c : { &a, &b }) { c->collect(200); c->forget(); }
        a.send(MAGIC_MSG_DELETE, { {"messageId", third}, {"channelId", gallery} });
        QVERIFY2(b.await(MAGIC_MEDIA_ALBUM_UPDATE, &f), "an album that lost an item was not told");
        b.collect(300); b.forget();
        b.send(MAGIC_MEDIA_ALBUM, { {"albumId", album} });
        QVERIFY(b.await(MAGIC_MEDIA_ALBUM_RESPONSE, &f));
        QCOMPARE(f.payload.value("album").toObject().value("items").toArray(), (QJsonArray{ sound, second }));
        QCOMPARE(f.payload.value("album").toObject().value("coverId").toString(), QString());
        QCOMPARE(f.payload.value("mayEdit").toBool(), true);

        // Deleted by the manager; its items stay where they are.
        QCOMPARE(edit(b, { {"op", "delete"}, {"albumId", album} }), QString());
        QVERIFY(auditPage(owner, { {"action", "message.album_delete"} }, &f));
        QVERIFY(!aboutTarget(f, gallery).isEmpty());
        b.send(MAGIC_MEDIA_ALBUM, { {"albumId", album} });
        QVERIFY(b.await(MAGIC_MEDIA_ALBUM_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ALBUM_NOT_FOUND"));
        b.send(MAGIC_MEDIA_LIST, { {"channelId", gallery}, {"filter", "all"} });
        QVERIFY(b.await(MAGIC_MEDIA_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("items").toArray().size(), 4);

        QVERIFY2(changeRole(idB_, QStringLiteral("Album keepers"), false, &why), qPrintable(why));
        dropRoles(owner, { keepers });

        // An album in a channel she cannot see is not there for her.
        QCOMPARE(edit(a, { {"op", "create"}, {"channelId", other}, {"name", name}, {"itemIds", QJsonArray{ elsewhere }} }), QString());
        const QString hidden = f.payload.value("albumId").toString();
        QJsonArray hide;
        hide.append(QJsonObject{ {"type", "set_permissions"}, {"id", other}, {"kind", "channel"},
                                 {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} });
        QVERIFY(channelBatch(owner, hide, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        b.collect(300); b.forget();
        b.send(MAGIC_MEDIA_ALBUM, { {"albumId", hidden} });
        QVERIFY(b.await(MAGIC_MEDIA_ALBUM_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ALBUM_NOT_FOUND"));
        b.send(MAGIC_MEDIA_ALBUMS, { {"channelId", other} });
        QVERIFY(b.await(MAGIC_MEDIA_ALBUMS_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
    }

    // --- Covers: an album's from its items, the channel's pictures or its own file; a sound's, changed after it went up ---

    void albumAndSoundCoversComeFromAnywhereAndGoWithThem() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Covers"}, {"client_id", "temp-cc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "covers"}, {"client_id", "temp-cm"}, {"category_id", "temp-cc"},
                                {"channel_type", "media"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "talk"}, {"client_id", "temp-ct"}, {"category_id", "temp-cc"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-cc").toString(), gallery = ids.value("temp-cm").toString(),
                      talk = ids.value("temp-ct").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, gallery);
        auto seal = [key](const QString& words) { return QString::fromStdString(NCCrypt(key).msgEncrypt(words.toStdString())); };
        QVERIFY(everyoneAlso(owner, CreateMedia));
        EveryoneBack everyoneBack{ *this, owner };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        QString error;
        auto upload = [&](const QByteArray& bytes) { return uploadBlob(a, bytes, QString(), &error); };
        auto post = [&](const QString& kind, const QStringList& files) {
            a.send(MAGIC_CHAT_SEND, { {"content", seal(QStringLiteral("{\"title\":\"t\",\"body\":\"\"}"))}, {"channelId", gallery},
                                      {"kind", "media"}, {"media", kind}, {"attachments", QJsonArray::fromStringList(files)} });
            Frame seen;
            if (!b.await(MAGIC_CHAT_MESSAGE, &seen)) return QString();
            return seen.payload.value("message").toObject().value("id").toString();
        };
        auto edit = [&](ProtocolClient& c, const QJsonObject& request) {
            c.send(MAGIC_MEDIA_ALBUM_EDIT, request);
            return c.await(MAGIC_MEDIA_ALBUM_EDIT_RESPONSE, &f) && f.status == 0 ? QString() : f.payload.value("error").toString(QStringLiteral("?"));
        };
        auto fetches = [&](ProtocolClient& c, const QString& id) {
            QString why;
            return !fetchBlob(c, id, &why).isEmpty();
        };
        auto summary = [&]() {
            b.send(MAGIC_MEDIA_ALBUMS, { {"channelId", gallery} });
            return b.await(MAGIC_MEDIA_ALBUMS_RESPONSE, &f) ? f.payload.value("albums").toArray().at(0).toObject() : QJsonObject();
        };

        const QString soundFile = upload(QByteArray(800, 's')), soundCover = upload(QByteArray(200, 'c'));
        const QString sound = post(QStringLiteral("audio"), { soundFile, soundCover });
        const QString picture = post(QStringLiteral("picture"), { upload(QByteArray(300, 'p')) });
        QVERIFY(!sound.isEmpty() && !picture.isEmpty());
        QCOMPARE(edit(a, { {"op", "create"}, {"channelId", gallery}, {"name", seal(QStringLiteral("Mixes"))}, {"itemIds", QJsonArray{ sound }} }),
                 QString());
        const QString album = f.payload.value("albumId").toString();
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // A picture of the channel, not in the album: its item comes with the album, to draw it from.
        QCOMPARE(edit(a, { {"op", "cover"}, {"albumId", album}, {"itemId", picture} }), QString());
        QJsonObject listed = summary();
        QCOMPARE(listed.value("coverId").toString(), picture);
        QCOMPARE(listed.value("cover").toObject().value("id").toString(), picture);

        // A picture of its own: the uploader's file, the album's from then on, fetched by whoever sees the channel.
        const QString own = upload(QByteArray(500, 'o'));
        const QString token = seal(QStringLiteral("<img:%1:key:10:10>").arg(own));
        QCOMPARE(edit(a, { {"op", "cover"}, {"albumId", album}, {"attachmentId", "nothex"}, {"picture", token} }), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(edit(a, { {"op", "cover"}, {"albumId", album}, {"attachmentId", own},
                           {"picture", QString(media::kMaxSealedAlbumCover + 1, QLatin1Char('x'))} }), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(edit(a, { {"op", "cover"}, {"albumId", album}, {"attachmentId", soundFile}, {"picture", token} }),
                 QStringLiteral("ATTACHMENT_INVALID"));
        QCOMPARE(edit(a, { {"op", "cover"}, {"albumId", album}, {"attachmentId", own}, {"picture", token} }), QString());
        listed = summary();
        QCOMPARE(listed.value("coverPicture").toString(), token);
        QCOMPARE(listed.value("coverId").toString(), QString());
        QVERIFY2(fetches(b, own), "an album's own cover could not be fetched by someone who sees the channel");
        QCOMPARE(edit(a, { {"op", "cover"}, {"albumId", album}, {"attachmentId", own}, {"picture", token} }), QStringLiteral("ATTACHMENT_INVALID"));

        // Let go of, for none: its file goes.
        QCOMPARE(edit(a, { {"op", "cover"}, {"albumId", album}, {"itemId", "0"} }), QString());
        listed = summary();
        QVERIFY(listed.value("coverPicture").toString().isEmpty() && listed.value("coverId").toString().isEmpty());
        QVERIFY2(!fetches(b, own), "a cover the album let go of was still there");

        // A picture of the channel as its cover, deleted: the album has none.
        QCOMPARE(edit(a, { {"op", "cover"}, {"albumId", album}, {"itemId", picture} }), QString());
        for (ProtocolClient* c : { &a, &b }) { c->collect(200); c->forget(); }
        a.send(MAGIC_MSG_DELETE, { {"messageId", picture}, {"channelId", gallery} });
        QVERIFY2(b.await(MAGIC_MEDIA_ALBUM_UPDATE, &f), "an album whose cover went was not told");
        b.collect(300); b.forget();
        QCOMPARE(summary().value("coverId").toString(), QString());

        // Deleted with its own cover: the file goes too.
        const QString second = upload(QByteArray(400, 'q'));
        QCOMPARE(edit(a, { {"op", "cover"}, {"albumId", album}, {"attachmentId", second}, {"picture", token} }), QString());
        QVERIFY(fetches(b, second));
        QCOMPARE(edit(a, { {"op", "delete"}, {"albumId", album} }), QString());
        QVERIFY2(!fetches(b, second), "a deleted album's cover was still there");
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // A sound's cover, changed by its author after it went up: the new picture its file, the old one gone.
        const QString fresh = upload(QByteArray(250, 'f'));
        b.send(MAGIC_MSG_EDIT, { {"messageId", sound}, {"channelId", gallery}, {"content", seal("{\"title\":\"t\",\"body\":\"\"}")},
                                 {"attachments", QJsonArray{ fresh }} });
        QVERIFY(b.await(MAGIC_MSG_EDIT, &f));
        QVERIFY(f.status != 0);
        a.send(MAGIC_MSG_EDIT, { {"messageId", sound}, {"channelId", gallery}, {"content", seal("{\"title\":\"t\",\"body\":\"\"}")},
                                 {"attachments", QJsonArray{ "nothex" }} });
        QVERIFY(a.await(MAGIC_MSG_EDIT, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        a.send(MAGIC_MSG_EDIT, { {"messageId", sound}, {"channelId", gallery}, {"content", seal("{\"title\":\"t\",\"body\":\"\"}")},
                                 {"attachments", QJsonArray{ fresh }}, {"dropAttachments", QJsonArray{ soundCover }} });
        QVERIFY2(b.await(MAGIC_MSG_EDIT_BROADCAST, &f), "a sound's new cover was refused");
        QVERIFY2(fetches(b, fresh), "a sound's new cover could not be fetched");
        QVERIFY2(!fetches(b, soundCover), "a sound's old cover was kept");
        QVERIFY2(fetches(b, soundFile), "the sound itself went with its old cover");

        // Only a media item's own pictures: never with a plain message.
        a.send(MAGIC_CHAT_SEND, { {"content", seal("hello")}, {"channelId", talk} });
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &f));
        const QString said = f.payload.value("message").toObject().value("id").toString();
        a.collect(300); a.forget();
        a.send(MAGIC_MSG_EDIT, { {"messageId", said}, {"channelId", talk}, {"content", seal("hello again")},
                                 {"attachments", QJsonArray{ upload(QByteArray(100, 'h')) }} });
        QVERIFY(a.await(MAGIC_MSG_EDIT, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
    }

    // --- MAGIC_CHAT_SEND / MAGIC_CHAT_MESSAGE / MAGIC_CHANNEL_HISTORY ---

    void chatMessageReachesTheOtherClient() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("hello from the test")},
                                  {"channelId", channelId_} });

        Frame relayed;
        QVERIFY2(b.await(MAGIC_CHAT_MESSAGE, &relayed), "the message never reached the other client");

        const QJsonObject msg = relayed.payload.value("message").toObject();
        QCOMPARE(msg.value("channelId").toString(), channelId_);
        messageId_ = msg.value("id").toString();

        // An instant, not a wall-clock time: UTC, marked as such, and now.
        const QString stamp = msg.value("timestamp").toString();
        QVERIFY2(stamp.endsWith(QLatin1Char('Z')), qPrintable(QStringLiteral("no zone on the timestamp: ") + stamp));
        const QDateTime sent = QDateTime::fromString(stamp, Qt::ISODateWithMs);
        QVERIFY(sent.isValid());
        QVERIFY2(qAbs(sent.secsTo(QDateTime::currentDateTimeUtc())) < 120, qPrintable(stamp));
        QVERIFY(!messageId_.isEmpty());
    }

    // --- MAGIC_PIN_SET / MAGIC_PIN_LIST / MAGIC_SETTINGS_* ---


    void storedMessagesAreSealed() {
        REQUIRE_SERVER();
        QVERIFY2(!messageId_.isEmpty(), "the chat case must run first");
        if (server_.mongoCount(server_.messageCollection(), "{}") < 0) QSKIP("mongosh is not available to look");

        // What people wrote is binary on disk, never a string; the empty content of a tombstone may stay one.
        QCOMPARE(server_.mongoCount(server_.messageCollection(), "{content: {$type: 'string', $ne: ''}}"), qint64(0));
        QVERIFY(server_.mongoCount(server_.messageCollection(),
                                   QStringLiteral("{_id: NumberLong('%1'), content: {$type: 'binData'}}").arg(messageId_)) == 1);
        // The sealing at start found nothing to do on a new database, and said so once.
        QCOMPARE(server_.mongoCount("meta", "{_id: 'sealed-text-v2'}"), qint64(1));
        QCOMPARE(server_.mongoEval(QStringLiteral("print(d.getCollection('%1').findOne({_id: NumberLong('%2')}).content.buffer[0])")
                                       .arg(server_.messageCollection(), messageId_)), QStringLiteral("2"));
    }

    void aSealedValueMovedToAnotherDocumentReadsEmpty() {
        REQUIRE_SERVER();
        QVERIFY2(!messageId_.isEmpty(), "the chat case must run first");
        if (server_.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");

        // Someone with the database but not the key: the sealed words of one message copied
        // into another, and plain words written where sealed ones belong.
        const QString coll = server_.messageCollection();
        const qint64 moved = messageId_.toLongLong() + 1000003;
        const qint64 forged = messageId_.toLongLong() + 1000004;
        QCOMPARE(server_.mongoEval(QStringLiteral(
            "const c = d.getCollection('%1'); const m = c.findOne({_id: NumberLong('%2')});"
            "const a = Object.assign({}, m, {_id: NumberLong('%3'), timestamp: new Date()});"
            "const b = Object.assign({}, m, {_id: NumberLong('%4'), timestamp: new Date(), content: 'forged plain words'});"
            "c.insertMany([a, b]); print('ok')").arg(coll, messageId_).arg(moved).arg(forged)), QStringLiteral("ok"));

        ProtocolClient a;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        a.collect(400); a.forget();
        a.send(MAGIC_CHANNEL_HISTORY, { {"channelId", channelId_} });
        QVERIFY(a.await(MAGIC_CHANNEL_HISTORY, &f));

        QString original, movedText = QStringLiteral("absent"), forgedText = QStringLiteral("absent");
        for (const QJsonValue& v : f.payload.value("messages").toArray()) {
            const QJsonObject m = v.toObject();
            const QString id = m.value("id").toString();
            if (id == messageId_) original = m.value("content").toString();
            else if (id == QString::number(moved)) movedText = m.value("content").toString();
            else if (id == QString::number(forged)) forgedText = m.value("content").toString();
        }
        server_.mongoEval(QStringLiteral("d.getCollection('%1').deleteMany({_id: {$in: [NumberLong('%2'), NumberLong('%3')]}}); print('ok')")
                              .arg(coll).arg(moved).arg(forged));

        QVERIFY2(!original.isEmpty(), "the original message lost its words");
        QVERIFY2(movedText.isEmpty(), qPrintable(QStringLiteral("a moved value opened: ") + movedText));
        QVERIFY2(forgedText.isEmpty(), qPrintable(QStringLiteral("plain words were served: ") + forgedText));
    }
    void pinsAreKeptOnTheMessageForEveryoneWhoMayPin() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        const QString ownerId = f.payload.value("user").toObject().value("userId").toString();
        QVERIFY(login(a, userA_, passA_, &f));

        // A channel may pin as many as it likes: there is no limit to tell.
        QVERIFY(!f.payload.value("limits").toObject().contains("maxPinsPerChannel"));
        QVERIFY(login(b, userB_, passB_, &f));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        QStringList ids;
        for (int i = 0; i < 3; ++i) {
            a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("pin me %1").arg(i)}, {"channelId", channelId_} });
            QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &f));
            ids << f.payload.value("message").toObject().value("id").toString();
        }

        a.collect(300); a.forget();

        // Not everyone may pin; and a request has to say what it means.
        a.send(MAGIC_PIN_SET, { {"messageId", ids[0]}, {"pinned", true} });
        QVERIFY(a.await(MAGIC_PIN_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(MAGIC_PIN_SET, { {"messageId", QStringLiteral("abc")}, {"pinned", true} });
        QVERIFY(owner.await(MAGIC_PIN_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        owner.send(MAGIC_PIN_SET, { {"messageId", ids[0]}, {"pinned", QStringLiteral("yes")} });
        QVERIFY(owner.await(MAGIC_PIN_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        owner.send(MAGIC_PIN_SET, { {"messageId", QStringLiteral("999999999999")}, {"pinned", true} });
        QVERIFY(owner.await(MAGIC_PIN_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MESSAGE_NOT_FOUND"));

        owner.send(MAGIC_PIN_SET, { {"messageId", ids[0]}, {"pinned", true} });
        QVERIFY(owner.await(MAGIC_PIN_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        QVERIFY2(b.await(MAGIC_PIN_BROADCAST, &f), "the pin was not told to the channel");
        QCOMPARE(f.payload.value("messageId").toString(), ids[0]);
        QVERIFY(f.payload.value("pinned").toBool());
        QCOMPARE(f.payload.value("pinnedBy").toString(), ownerId);

        QVERIFY2(b.await(MAGIC_CHAT_MESSAGE, &f), "no notice of the pin");
        const QJsonObject notice = f.payload.value("message").toObject();
        QCOMPARE(notice.value("kind").toString(), QStringLiteral("pin"));
        QCOMPARE(notice.value("target").toString(), ids[0]);
        QCOMPARE(notice.value("content").toString(), QString());

        const QString noticeId = notice.value("id").toString();

        owner.send(MAGIC_PIN_SET, { {"messageId", ids[1]}, {"pinned", true} });
        QVERIFY(owner.await(MAGIC_PIN_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        owner.send(MAGIC_PIN_SET, { {"messageId", ids[2]}, {"pinned", true} });
        QVERIFY(owner.await(MAGIC_PIN_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        // A notice is nobody's message to pin.
        owner.send(MAGIC_PIN_SET, { {"messageId", noticeId}, {"pinned", true} });
        QVERIFY(owner.await(MAGIC_PIN_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MESSAGE_NOT_FOUND"));
        b.collect(800); b.forget();

        // Pinning what is pinned changes nothing, and tells nobody.
        owner.send(MAGIC_PIN_SET, { {"messageId", ids[0]}, {"pinned", true} });
        QVERIFY(owner.await(MAGIC_PIN_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        for (const Frame& fr : b.collect(800)) {
            QVERIFY2(fr.magic != MAGIC_PIN_BROADCAST, "an unchanged pin was told to the channel");
            QVERIFY2(fr.magic != MAGIC_CHAT_MESSAGE, "an unchanged pin wrote a notice");
        }

        // Listed a page at a time, newest pin first, and carried by the messages themselves.
        b.send(MAGIC_PIN_LIST, { {"channelId", channelId_} });
        QVERIFY(b.await(MAGIC_PIN_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(!f.payload.contains("max"));
        QCOMPARE(f.payload.value("total").toInt(), 3);
        QVERIFY(f.payload.value("first").toBool());
        QVERIFY(!f.payload.value("more").toBool());

        const QJsonArray pins = f.payload.value("messages").toArray();
        QCOMPARE(pins.size(), 3);
        QCOMPARE(pins.at(0).toObject().value("id").toString(), ids[2]);
        QCOMPARE(pins.at(1).toObject().value("id").toString(), ids[1]);
        QCOMPARE(pins.at(2).toObject().value("id").toString(), ids[0]);
        QVERIFY(!pins.at(0).toObject().value("pinnedAt").toString().isEmpty());

        // The next page starts after the last one shown.
        b.send(MAGIC_PIN_LIST, { {"channelId", channelId_}, {"beforeAt", pins.at(0).toObject().value("pinnedAt").toString()},
                                 {"beforeId", ids[2]} });
        QVERIFY(b.await(MAGIC_PIN_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("messages").toArray().size(), 2);
        QCOMPARE(f.payload.value("messages").toArray().at(0).toObject().value("id").toString(), ids[1]);
        QVERIFY(!f.payload.value("first").toBool());
        QVERIFY(!f.payload.contains("total"));

        // A cursor is both halves, well formed, or nothing.
        for (const QJsonObject& bad : { QJsonObject{ {"channelId", channelId_}, {"beforeAt", "yesterday"}, {"beforeId", ids[2]} },
                                        QJsonObject{ {"channelId", channelId_}, {"beforeAt", pins.at(0).toObject().value("pinnedAt").toString()} },
                                        QJsonObject{ {"channelId", channelId_}, {"beforeId", ids[2]} } }) {
            b.send(MAGIC_PIN_LIST, bad);
            QVERIFY(b.await(MAGIC_PIN_LIST_RESPONSE, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        }

        b.send(MAGIC_CHANNEL_HISTORY, { {"channelId", channelId_} });
        QVERIFY(b.await(MAGIC_CHANNEL_HISTORY, &f));

        bool sawPinned = false, sawNotice = false;
        for (const QJsonValue& v : f.payload.value("messages").toArray()) {
            const QJsonObject m = v.toObject();
            if (m.value("id").toString() == ids[0]) sawPinned = m.contains("pinnedAt");
            if (m.value("id").toString() == noticeId) sawNotice = m.value("kind").toString() == QLatin1String("pin");
        }
        QVERIFY2(sawPinned, "history did not say the message is pinned");
        QVERIFY2(sawNotice, "history did not keep the notice");

        // The notice has no text for its author to give it.
        owner.send(MAGIC_MSG_EDIT, { {"messageId", noticeId}, {"channelId", channelId_}, {"content", QStringLiteral("now with words")} });
        QVERIFY(owner.await(MAGIC_MSG_EDIT, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("EDIT_FAILED"));

        // Unpinned: told. Deleted: the pin and its notice go with it.
        owner.send(MAGIC_PIN_SET, { {"messageId", ids[1]}, {"pinned", false} });
        QVERIFY(owner.await(MAGIC_PIN_SET_RESPONSE, &f));

        QVERIFY(b.await(MAGIC_PIN_BROADCAST, &f));
        QCOMPARE(f.payload.value("messageId").toString(), ids[1]);
        QVERIFY(!f.payload.value("pinned").toBool());

        b.collect(500); b.forget();
        owner.send(MAGIC_PIN_SET, { {"messageId", ids[2]}, {"pinned", false} });
        QVERIFY(owner.await(MAGIC_PIN_SET_RESPONSE, &f));

        b.collect(500); b.forget();
        a.send(MAGIC_MSG_DELETE, { {"messageId", ids[0]}, {"channelId", channelId_} });
        QSet<QString> gone;
        for (const Frame& fr : b.collect(1500))
            if (fr.magic == MAGIC_MSG_DELETE_BROADCAST) gone.insert(fr.payload.value("messageId").toString());
        QVERIFY2(gone.contains(ids[0]), "the deletion was not told");
        QVERIFY2(gone.contains(noticeId), "the notice of a deleted message stayed");

        b.send(MAGIC_PIN_LIST, { {"channelId", channelId_} });
        QVERIFY(b.await(MAGIC_PIN_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("messages").toArray().size(), 0);

        // Both in the audit log, by the one who did them, and nothing of what the message said.
        Frame page;
        QVERIFY(auditPage(owner, { {"group", "messages"} }, &page));

        int pinsLogged = 0;
        for (const QJsonValue& v : page.payload.value("entries").toArray()) {
            const QJsonObject e = v.toObject();
            const QString action = e.value("action").toString();
            if (action != QLatin1String("message.pin") && action != QLatin1String("message.unpin")) continue;
            ++pinsLogged;
            QVERIFY(!QJsonDocument(e).toJson().contains("pin me"));
        }
        QVERIFY2(pinsLogged >= 5, qPrintable(QStringLiteral("%1 pin entries in the log").arg(pinsLogged)));
    }

    void serverSettingsAreForAdministratorsAndChecked() {
        REQUIRE_SERVER();

        ProtocolClient owner, a;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        a.collect(300); a.forget();
        a.send(MAGIC_SETTINGS_REQUEST, {});
        QVERIFY(a.await(MAGIC_SETTINGS_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(MAGIC_SETTINGS_UPDATE, { {"name", "maxStickers"}, {"value", 3} });
        QVERIFY(a.await(MAGIC_SETTINGS_UPDATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        owner.send(MAGIC_SETTINGS_REQUEST, {});
        QVERIFY(owner.await(MAGIC_SETTINGS_RESPONSE, &f));

        // There is no pin limit to set any more.
        QVERIFY(!f.payload.value("settings").toObject().contains("maxPinsPerChannel"));
        const QJsonObject stickers = f.payload.value("settings").toObject().value("maxStickers").toObject();
        QCOMPARE(stickers.value("min").toInt(), 0);
        QCOMPARE(stickers.value("max").toInt(), 500);
        QVERIFY(stickers.value("default").toInt() >= 0);

        // Only a whole number in range, of a setting there is.
        for (const QJsonObject& bad : { QJsonObject{ {"name", "maxStickers"}, {"value", -1} },
                                        QJsonObject{ {"name", "maxStickers"}, {"value", 501} },
                                        QJsonObject{ {"name", "maxStickers"}, {"value", 2.5} },
                                        QJsonObject{ {"name", "maxStickers"}, {"value", "5"} },
                                        QJsonObject{ {"name", "maxPinsPerChannel"}, {"value", 5} },
                                        QJsonObject{ {"name", "noSuchSetting"}, {"value", 5} },
                                        QJsonObject{} }) {
            owner.send(MAGIC_SETTINGS_UPDATE, bad);
            QVERIFY(owner.await(MAGIC_SETTINGS_UPDATE_RESPONSE, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        }

        // Kept in the database, so a value set from the app outlives the session that set it.
        owner.send(MAGIC_SETTINGS_UPDATE, { {"name", "maxStickers"}, {"value", 7} });
        QVERIFY(owner.await(MAGIC_SETTINGS_UPDATE_RESPONSE, &f));

        QString why;
        const auto rows = server_.query(QStringLiteral("SELECT value FROM server_settings WHERE name = 'maxStickers'"), &why);
        QVERIFY2(rows.size() == 1, qPrintable(why));
        QCOMPARE(rows.first().at(0).toString(), QStringLiteral("7"));

        ProtocolClient again;
        QVERIFY(login(again, userB_, passB_, &f));
        QCOMPARE(f.payload.value("limits").toObject().value("maxStickers").toInt(), 7);

        owner.send(MAGIC_SETTINGS_UPDATE, { {"name", "maxStickers"}, {"value", 30} });
        QVERIFY(owner.await(MAGIC_SETTINGS_UPDATE_RESPONSE, &f));
    }

    void serverProfileIsTheOwnersAndReachesEveryone() {
        REQUIRE_SERVER();

        // A one-pixel PNG, and a one-pixel GIF: real files, which the server makes again.
        const QString png = QStringLiteral("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg==");
        const QString gif = QString::fromLatin1(QByteArray::fromHex(
            "47494638396101000100800000000000ffffff21f90401000000002c00000000010001000002024401003b").toBase64());

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        a.collect(300); a.forget();
        b.collect(300); b.forget();

        // Not an administrator's: the owner's alone.
        a.send(MAGIC_SERVER_PROFILE_UPDATE, { {"name", "Taken over"} });
        QVERIFY(a.await(MAGIC_SERVER_PROFILE_UPDATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        const auto refused = [&](const QJsonObject& body) {
            owner.send(MAGIC_SERVER_PROFILE_UPDATE, body);
            Frame answer;
            return owner.await(MAGIC_SERVER_PROFILE_UPDATE_RESPONSE, &answer) ? answer.payload.value("error").toString() : QStringLiteral("NO ANSWER");
        };
        QCOMPARE(refused({ {"name", 5} }), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(refused({ {"name", "x"} }), QStringLiteral("NAME_INVALID"));
        QCOMPARE(refused({ {"name", QString(41, QLatin1Char('n'))} }), QStringLiteral("NAME_INVALID"));
        // Only invisible characters: nothing left once they are taken out.
        QCOMPARE(refused({ {"name", QStringLiteral("‮​​")} }), QStringLiteral("NAME_INVALID"));
        QCOMPARE(refused({ {"motd", QString(201, QLatin1Char('m'))} }), QStringLiteral("MOTD_TOO_LONG"));
        QCOMPARE(refused({ {"picture", "not a picture"} }), QStringLiteral("PICTURE_INVALID"));
        // A GIF goes only with the still frame shown before sign-in, and that frame is no GIF.
        QCOMPARE(refused({ {"picture", gif} }), QStringLiteral("PICTURE_INVALID"));
        QCOMPARE(refused({ {"picture", gif}, {"still", gif} }), QStringLiteral("PICTURE_INVALID"));
        b.collect(200);
        b.forget();

        // Cleaned, saved and told to everyone online: one line, nothing invisible.
        owner.send(MAGIC_SERVER_PROFILE_UPDATE, { {"name", QStringLiteral("  New ‮name  ")}, {"motd", QStringLiteral("Hello\nthere")},
                                                  {"picture", png} });
        QVERIFY(owner.await(MAGIC_SERVER_PROFILE_UPDATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(b.await(MAGIC_SERVER_PROFILE_CHANGED, &f));
        QCOMPARE(f.payload.value("name").toString(), QStringLiteral("New name"));
        QCOMPARE(f.payload.value("motd").toString(), QStringLiteral("Hello there"));
        QVERIFY(QByteArray::fromBase64(f.payload.value("icon").toString().toLatin1()).startsWith("\x89PNG"));
        QVERIFY(f.payload.value("animated").toString().isEmpty());

        QString why;
        const auto rows = server_.query(QStringLiteral("SELECT name, motd FROM server_profile WHERE id = 1"), &why);
        QVERIFY2(rows.size() == 1, qPrintable(why));
        QCOMPARE(rows.first().at(0).toString(), QStringLiteral("New name"));

        // Whoever connects next is told the new name before signing in, signed; and the line at login.
        ProtocolClient fresh;
        QVERIFY(login(fresh, userB_, passB_, &f));
        QCOMPARE(fresh.serverName(), QStringLiteral("New name"));
        QCOMPARE(f.payload.value("motd").toString(), QStringLiteral("Hello there"));
        QVERIFY(f.payload.value("serverPicture").toObject().value("animated").toString().isEmpty());

        // An animated picture: its still frame for everyone, the GIF itself by its hash, to those signed in.
        b.forget();
        owner.send(MAGIC_SERVER_PROFILE_UPDATE, { {"picture", gif}, {"still", png} });
        QVERIFY(owner.await(MAGIC_SERVER_PROFILE_UPDATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(b.await(MAGIC_SERVER_PROFILE_CHANGED, &f));
        const QString hash = f.payload.value("animated").toString();
        QCOMPARE(hash.size(), 64);
        b.send(MAGIC_SERVER_PICTURE_REQUEST, { {"hash", hash} });
        QVERIFY(b.await(MAGIC_SERVER_PICTURE_RESPONSE, &f));
        QVERIFY(QByteArray::fromBase64(f.payload.value("gif").toString().toLatin1()).startsWith("GIF89a"));
        b.send(MAGIC_SERVER_PICTURE_REQUEST, { {"hash", QString(64, QLatin1Char('0'))} });
        QVERIFY(b.await(MAGIC_SERVER_PICTURE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_FOUND"));

        // Taken away: no picture at all, still or moving.
        b.forget();
        owner.send(MAGIC_SERVER_PROFILE_UPDATE, { {"picture", QString()} });
        QVERIFY(owner.await(MAGIC_SERVER_PROFILE_UPDATE_RESPONSE, &f));
        QVERIFY(b.await(MAGIC_SERVER_PROFILE_CHANGED, &f));
        QVERIFY(f.payload.value("icon").toString().isEmpty());
        QVERIFY(f.payload.value("animated").toString().isEmpty());

        // In the audit log as the owner's.
        owner.send(MAGIC_AUDIT_LOG_REQUEST, { {"action", "settings.server_profile"} });
        QVERIFY(owner.await(MAGIC_AUDIT_LOG_RESPONSE, &f));
        QVERIFY(!f.payload.value("entries").toArray().isEmpty());

        // As it was, for the cases after this one.
        owner.send(MAGIC_SERVER_PROFILE_UPDATE, { {"name", "TestServer"}, {"motd", "Welcome!"} });
        QVERIFY(owner.await(MAGIC_SERVER_PROFILE_UPDATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
    }

    void broadcastsNeverReachAConnectionThatHasNotLoggedIn() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        // Connected first, so the logins below would reach it if anything did.
        ProtocolClient stranger;
        QString error;
        QVERIFY2(stranger.open(server_.port(), &error), qPrintable(error));
        stranger.collect(200); stranger.forget();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("members only")}, {"channelId", channelId_} });
        Frame relayed;
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &relayed));

        a.send(MAGIC_TYPING_START, { {"channelId", channelId_} });

        const auto frames = stranger.collect(1500);
        for (const Frame& f : frames)
            QVERIFY2(false, qPrintable(QStringLiteral("a connection that never logged in received magic 0x%1")
                                           .arg(f.magic, 8, 16, QLatin1Char('0'))));
    }

    void channelHistoryReturnsWhatWasSent() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(400); client.forget();

        client.send(MAGIC_CHANNEL_HISTORY, { {"channelId", channelId_}, {"limit", 50} });

        Frame f;
        QVERIFY(client.await(MAGIC_CHANNEL_HISTORY, &f));
        QCOMPARE(f.payload.value("channelId").toString(), channelId_);
        QVERIFY(f.payload.contains("messages"));
    }

    void channelHistoryReturnsTheNewestPageInOrder() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        QStringList ids;
        for (int i = 0; i < 3; ++i) {
            a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("order %1").arg(i)}, {"channelId", channelId_} });
            Frame relayed;
            QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &relayed));
            ids << relayed.payload.value("message").toObject().value("id").toString();
        }

        // The page nearest the cursor, oldest first: not the channel's first messages.
        a.send(MAGIC_CHANNEL_HISTORY, { {"channelId", channelId_}, {"limit", 2} });
        Frame latest;
        QVERIFY(a.await(MAGIC_CHANNEL_HISTORY, &latest));
        const QJsonArray page = latest.payload.value("messages").toArray();
        QCOMPARE(page.size(), 2);
        QCOMPARE(page.at(0).toObject().value("id").toString(), ids.at(1));
        QCOMPARE(page.at(1).toObject().value("id").toString(), ids.at(2));

        a.send(MAGIC_CHANNEL_HISTORY, { {"channelId", channelId_}, {"limit", 2}, {"before", ids.at(2)} });
        Frame older;
        QVERIFY(a.await(MAGIC_CHANNEL_HISTORY, &older));
        const QJsonArray olderPage = older.payload.value("messages").toArray();
        QCOMPARE(olderPage.size(), 2);
        QCOMPARE(olderPage.at(1).toObject().value("id").toString(), ids.at(1));
    }

    // --- MAGIC_CHANNEL_UNREAD_QUERY / MAGIC_MSG_LOOKUP ---

    void accountChangesReachHistoryAndTheRosterAtOnce() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("named"), &name, &pass, &id));

        ProtocolClient watcher, x;
        Frame f;
        QVERIFY(login(watcher, userB_, passB_, &f));
        QVERIFY(login(x, name, pass, &f));
        QVERIFY(awaitRosterShowing(watcher, name, QStringLiteral("online")));
        x.collect(400); x.forget();

        x.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("said before the rename")}, {"channelId", channelId_} });
        QVERIFY(x.await(MAGIC_CHAT_MESSAGE, &f));
        const QString said = f.payload.value("message").toObject().value("id").toString();

        // Renamed: history and the roster both say the new name straight away,
        // read from memory that the rename kept up.
        const QString renamed = name + QStringLiteral("_r");
        x.send(MAGIC_UPDATE, { {"username", renamed} });
        QVERIFY(x.await(MAGIC_UPDATE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        watcher.collect(200); watcher.forget();
        watcher.send(MAGIC_CHANNEL_HISTORY, { {"channelId", channelId_}, {"limit", 100} });
        QVERIFY(watcher.await(MAGIC_CHANNEL_HISTORY, &f));
        QString shownAs;
        for (const QJsonValue& v : f.payload.value("messages").toArray())
            if (v.toObject().value("id").toString() == said) shownAs = v.toObject().value("username").toString();
        QCOMPARE(shownAs, renamed);
        QVERIFY(awaitRosterShowing(watcher, renamed, QStringLiteral("online")));

        // Deleted: it leaves the roster altogether.
        x.send(MAGIC_ACCOUNT_DELETE, { {"current", pass} });
        QVERIFY(x.await(MAGIC_ACCOUNT_DELETE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY2(awaitRosterWhere(watcher, [&](const QJsonObject& r) {
                     for (const char* key : { "activeUsers", "inactiveUsers" })
                         for (const QJsonValue& v : r.value(QLatin1String(key)).toArray())
                             if (v.toObject().value("userId").toString() == id) return false;
                     return true;
                 }, nullptr), "a deleted account stayed in the roster");
    }

    void aSpentBudgetNamesTheRequestAndRefillsSoon() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        // An account of its own: spending a budget is per account.
        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("budget"), &name, &pass, &id));
        ProtocolClient c;
        QVERIFY(loginAs(c, name, pass));

        // Asked for far faster than anyone reads, until one is refused.
        QJsonObject refusal;
        for (int i = 0; i < 600 && refusal.isEmpty(); ++i) {
            c.send(MAGIC_CHANNEL_HISTORY, { {"channelId", channelId_}, {"limit", 1} });
            if (i % 50 == 49)
                for (const Frame& fr : c.collect(50))
                    if (fr.magic == MAGIC_CHANNEL_HISTORY && fr.payload.value("error").toString() == QLatin1String("RATE_LIMITED"))
                        refusal = fr.payload;
        }
        for (const Frame& fr : c.collect(1500))
            if (refusal.isEmpty() && fr.magic == MAGIC_CHANNEL_HISTORY && fr.payload.value("error").toString() == QLatin1String("RATE_LIMITED"))
                refusal = fr.payload;
        QVERIFY2(!refusal.isEmpty(), "six hundred history pages at once were never refused");

        // It says which request it refuses, and how soon to ask again: the
        // next one back, not a window's worth.
        QCOMPARE(refusal.value("channelId").toString(), channelId_);
        const int wait = refusal.value("retryAfterSeconds").toInt();
        QVERIFY2(wait >= 1 && wait <= 2, qPrintable(QString::number(wait)));

        QTest::qWait(wait * 1000 + 300);
        c.forget();
        c.send(MAGIC_CHANNEL_HISTORY, { {"channelId", channelId_}, {"limit", 1} });
        Frame f;
        QVERIFY(c.await(MAGIC_CHANNEL_HISTORY, &f));
        QVERIFY2(!f.payload.contains("error"), qPrintable(f.payload.value("error").toString()));
    }

    void aRoleTakenAwayStopsTheNextMessageAtOnce() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        // A channel only a role sees.
        const QString roleId = makeRole(owner, QStringLiteral("Insiders"), 0);
        QVERIFY(!roleId.isEmpty());
        QVERIFY(channelBatch(owner, {
            QJsonObject{ {"type", "create_category"}, {"name", "Inside"}, {"client_id", "temp-in"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "inner"}, {"client_id", "temp-inc"}, {"category_id", "temp-in"} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-inc"}, {"kind", "channel"},
                         {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-inc"}, {"kind", "channel"},
                         {"roleId", roleId}, {"allow", QString::number(ViewChannel)}, {"deny", "0"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString category = f.payload.value("mappings").toObject().value("temp-in").toString();
        const QString inner = f.payload.value("mappings").toObject().value("temp-inc").toString();
        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, inner);

        QString why;
        ProtocolClient b;
        QVERIFY(login(b, userB_, passB_, &f));
        QVERIFY2(changeRole(idB_, QStringLiteral("Insiders"), true, &why), qPrintable(why));
        for (ProtocolClient* c : { &owner, &b }) { c->collect(600); c->forget(); }

        auto say = [&](const char* text) {
            owner.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(text))}, {"channelId", inner} });
            QVERIFY(owner.await(MAGIC_CHAT_MESSAGE, &f));
        };

        // Holding the role, it is heard.
        say("while inside");
        QVERIFY2(b.await(MAGIC_CHAT_MESSAGE, &f), "a member holding the role was not sent the message");

        // The role taken away, the very next message is not: nothing remembered from before counts.
        QVERIFY2(changeRole(idB_, QStringLiteral("Insiders"), false, &why), qPrintable(why));
        b.forget();
        say("once outside");
        for (const Frame& fr : b.collect(1000))
            QVERIFY2(fr.magic != MAGIC_CHAT_MESSAGE, "a member was sent a message in a channel they no longer see");

        // And given back, the next one is.
        QVERIFY2(changeRole(idB_, QStringLiteral("Insiders"), true, &why), qPrintable(why));
        b.forget();
        say("inside again");
        QVERIFY2(b.await(MAGIC_CHAT_MESSAGE, &f), "a member given the role back was not sent the message");

        QVERIFY2(changeRole(idB_, QStringLiteral("Insiders"), false, &why), qPrintable(why));
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }, &f));
    }

    void unreadQueryReturnsWhatCameAfterThePosition() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        QStringList ids;
        for (int i = 0; i < 2; ++i) {
            a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("unread %1").arg(i)}, {"channelId", channelId_} });
            Frame relayed;
            QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &relayed));
            ids << relayed.payload.value("message").toObject().value("id").toString();
        }

        // The same channel twice is answered once, as first asked.
        const QString nowhere = QStringLiteral("999999999999");
        b.send(MAGIC_CHANNEL_UNREAD_QUERY, { {"channels", QJsonArray{
            QJsonObject{ {"channelId", channelId_}, {"after", ids.at(0)} },
            QJsonObject{ {"channelId", channelId_}, {"after", QString()} },
            QJsonObject{ {"channelId", nowhere},    {"after", ids.at(0)} },
        }} });

        Frame f;
        QVERIFY(b.await(MAGIC_CHANNEL_UNREAD_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QJsonArray channels = f.payload.value("channels").toArray();
        QCOMPARE(channels.size(), 2);

        const QJsonObject afterFirst = channels.at(0).toObject();
        QCOMPARE(afterFirst.value("newestId").toString(), ids.at(1));
        const QJsonArray arrived = afterFirst.value("messages").toArray();
        QCOMPARE(arrived.size(), 1);
        QCOMPARE(arrived.at(0).toObject().value("id").toString(), ids.at(1));
        QCOMPARE(afterFirst.value("more").toBool(), false);

        const QJsonObject empty = channels.at(1).toObject();
        QVERIFY(empty.value("newestId").toString().isEmpty());
        QVERIFY(empty.value("messages").toArray().isEmpty());

        // Never read: only where to start from.
        b.send(MAGIC_CHANNEL_UNREAD_QUERY, { {"channels", QJsonArray{ QJsonObject{ {"channelId", channelId_}, {"after", QString()} } }} });
        QVERIFY(b.await(MAGIC_CHANNEL_UNREAD_RESPONSE, &f));
        channels = f.payload.value("channels").toArray();
        QCOMPARE(channels.size(), 1);
        const QJsonObject neverRead = channels.at(0).toObject();
        QCOMPARE(neverRead.value("newestId").toString(), ids.at(1));
        QVERIFY(neverRead.value("messages").toArray().isEmpty());
    }

    void unreadFollowsWritesMovesAndDeletions() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(400); owner.forget();

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Newest"}, {"client_id", "temp-nw"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "fresh"}, {"client_id", "temp-fr"}, {"category_id", "temp-nw"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "elsewhere"}, {"client_id", "temp-el"}, {"category_id", "temp-nw"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-nw").toString(), fresh = ids.value("temp-fr").toString(),
                      elsewhere = ids.value("temp-el").toString();

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t freshKey = keyIn(tree, fresh);
        QVERIFY(freshKey != 0);
        owner.collect(400); owner.forget();

        // One channel's answer, from where the asker read up to.
        auto ask = [&](const QString& channel, const QString& after) {
            owner.collect(200); owner.forget();
            owner.send(MAGIC_CHANNEL_UNREAD_QUERY, { {"channels", QJsonArray{ QJsonObject{ {"channelId", channel}, {"after", after} } }} });
            Frame answer;
            if (!owner.await(MAGIC_CHANNEL_UNREAD_RESPONSE, &answer)) return QJsonObject();
            return answer.payload.value("channels").toArray().at(0).toObject();
        };
        auto say = [&](const char* text) {
            owner.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(freshKey).msgEncrypt(text))}, {"channelId", fresh} });
            Frame said;
            return owner.await(MAGIC_CHAT_MESSAGE, &said) ? said.payload.value("message").toObject().value("id").toString() : QString();
        };

        // Nothing written yet; then the newest moves on with every message.
        QVERIFY(ask(fresh, QString()).value("newestId").toString().isEmpty());
        const QString one = say("one");
        QVERIFY(!one.isEmpty());
        QCOMPARE(ask(fresh, QString()).value("newestId").toString(), one);
        const QString two = say("two");
        QVERIFY(!two.isEmpty());

        QJsonObject answer = ask(fresh, one);
        QCOMPARE(answer.value("newestId").toString(), two);
        QCOMPARE(answer.value("messages").toArray().size(), 1);
        QCOMPARE(answer.value("messages").toArray().at(0).toObject().value("id").toString(), two);

        // Read up to the newest: nothing to hand back.
        answer = ask(fresh, two);
        QCOMPARE(answer.value("newestId").toString(), two);
        QVERIFY(answer.value("messages").toArray().isEmpty());

        // Moved away, the newest is the one before it, and the other channel's is it.
        owner.send(MAGIC_MSG_BULK_MOVE, { {"targetChannelId", elsewhere}, {"items", QJsonArray{
            QJsonObject{ {"messageId", two}, {"content", QStringLiteral("x")} } }} });
        QVERIFY(owner.await(MAGIC_MSG_BULK_MOVE_BROADCAST, &f));
        QCOMPARE(ask(fresh, QString()).value("newestId").toString(), one);
        QCOMPARE(ask(elsewhere, QString()).value("newestId").toString(), two);

        // Written again after the move: still kept up.
        const QString three = say("three");
        QVERIFY(!three.isEmpty());
        answer = ask(fresh, one);
        QCOMPARE(answer.value("newestId").toString(), three);
        QCOMPARE(answer.value("messages").toArray().size(), 1);

        owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        // Gone with its channel: an answer like a channel that never was.
        answer = ask(fresh, QString());
        QVERIFY(answer.value("newestId").toString().isEmpty());
    }

    void aBurstOfChangesEndsOnTheLastTree() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Burst"}, {"client_id", "temp-bu"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "burst"}, {"client_id", "temp-bc"}, {"category_id", "temp-bu"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString category = f.payload.value("mappings").toObject().value("temp-bu").toString();
        const QString channel = f.payload.value("mappings").toObject().value("temp-bc").toString();
        for (ProtocolClient* c : { &owner, &a }) { c->collect(600); c->forget(); }

        // Renamed eight times without waiting: folded or not, the last tree a
        // member gets names it as the last change left it.
        constexpr int kChanges = 8;
        for (int i = 0; i < kChanges; ++i)
            owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "update_channel"}, {"id", channel},
                                                                                 {"name", QStringLiteral("burst-%1").arg(i)} } }} });
        for (int i = 0; i < kChanges; ++i) QVERIFY(owner.await(MAGIC_CHANNEL_RESPONSE, &f));

        QString lastName;
        int trees = 0;
        for (const Frame& fr : a.collect(2500)) {
            if (fr.magic != MAGIC_CHANNEL_STRUCTURE) continue;
            ++trees;
            for (const QJsonValue& cat : fr.payload.value("channels").toArray())
                for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                    if (ch.toObject().value("id").toString() == channel) lastName = ch.toObject().value("name").toString();
        }
        qInfo("a burst of %d changes reached a member as %d trees", kChanges, trees);
        QVERIFY(trees >= 1 && trees <= kChanges);
        QCOMPARE(lastName, QStringLiteral("burst-%1").arg(kChanges - 1));

        owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(MAGIC_CHANNEL_RESPONSE, &f));
    }

    void unreadQueryRefusesTooManyChannels() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        a.collect(400); a.forget();

        QJsonArray tooMany;
        for (int i = 0; i < 201; ++i)
            tooMany.append(QJsonObject{ {"channelId", QString::number(1000 + i)}, {"after", QStringLiteral("1")} });
        a.send(MAGIC_CHANNEL_UNREAD_QUERY, { {"channels", tooMany} });

        Frame f;
        QVERIFY(a.await(MAGIC_CHANNEL_UNREAD_RESPONSE, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TOO_MANY_CHANNELS"));
    }

    void messageLookupReturnsWhatExistsAndNamesWhatDoesNot() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("look me up")}, {"channelId", channelId_} });
        Frame relayed;
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &relayed));
        const QString id = relayed.payload.value("message").toObject().value("id").toString();

        const QString bogus = QStringLiteral("123");
        b.send(MAGIC_MSG_LOOKUP, { {"ids", QJsonArray{ id, bogus, QStringLiteral("not a number") }} });

        Frame f;
        QVERIFY(b.await(MAGIC_MSG_LOOKUP_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        const QJsonArray found = f.payload.value("messages").toArray();
        QCOMPARE(found.size(), 1);

        const QJsonObject msg = found.at(0).toObject();
        QCOMPARE(msg.value("id").toString(), id);
        QCOMPARE(msg.value("channelId").toString(), channelId_);
        QCOMPARE(msg.value("content").toString(), QStringLiteral("look me up"));
        QCOMPARE(msg.value("username").toString(), userA_);
        QCOMPARE(f.payload.value("missing").toArray(), QJsonArray{ bogus });

        QJsonArray tooMany;
        for (int i = 0; i < 51; ++i) tooMany.append(QString::number(1000 + i));
        b.send(MAGIC_MSG_LOOKUP, { {"ids", tooMany} });
        Frame refused;
        QVERIFY(b.await(MAGIC_MSG_LOOKUP_RESPONSE, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("TOO_MANY_IDS"));
    }

    // --- MAGIC_MSG_EDIT / MAGIC_MSG_DELETE and their broadcasts ---

    void editingAMessageIsBroadcast() {
        REQUIRE_SERVER();
        if (messageId_.isEmpty()) QSKIP("chat case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        a.send(MAGIC_MSG_EDIT, { {"messageId", messageId_},
                                 {"content", QStringLiteral("edited by the test")},
                                 {"channelId", channelId_} });

        Frame f;
        QVERIFY2(b.await(MAGIC_MSG_EDIT_BROADCAST, &f), "the edit was never broadcast");
        QCOMPARE(f.payload.value("messageId").toString(), messageId_);
    }

    void deletingSomebodyElsesMessageIsRefused() {
        REQUIRE_SERVER();
        if (messageId_.isEmpty()) QSKIP("chat case did not run");

        // B is a plain member and did not write it.
        ProtocolClient b;
        Frame ignored;
        QVERIFY(login(b, userB_, passB_, &ignored));
        b.collect(400); b.forget();

        b.send(MAGIC_MSG_DELETE, { {"messageId", messageId_}, {"channelId", channelId_} });

        Frame f;
        QVERIFY(b.await(MAGIC_MSG_DELETE, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
    }

    void deletingYourOwnMessageIsBroadcast() {
        REQUIRE_SERVER();
        if (messageId_.isEmpty()) QSKIP("chat case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        a.send(MAGIC_MSG_DELETE, { {"messageId", messageId_}, {"channelId", channelId_} });

        Frame f;
        QVERIFY2(b.await(MAGIC_MSG_DELETE_BROADCAST, &f), "the deletion was never broadcast");
        QCOMPARE(f.payload.value("messageId").toString(), messageId_);
    }

    void bulkDeleteAndBulkMoveAreAnswered() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        QStringList ids;
        for (int i = 0; i < 3; ++i) {
            a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("bulk %1").arg(i)},
                                      {"channelId", channelId_} });
            Frame relayed;
            QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &relayed));
            ids << relayed.payload.value("message").toObject().value("id").toString();
        }

        QJsonArray toDelete;
        for (const QString& id : ids) toDelete.append(id);

        a.send(MAGIC_MSG_BULK_DELETE, { {"channelId", channelId_}, {"messageIds", toDelete} });

        Frame f;
        QVERIFY2(b.await(MAGIC_MSG_BULK_DELETE_BROADCAST, &f), "bulk delete was never broadcast");
        QCOMPARE(f.payload.value("channelId").toString(), channelId_);
    }

    // --- MAGIC_TYPING_START / MAGIC_TYPING_STOP / MAGIC_TYPING_INDICATOR ---

    void typingIsRelayedToOthersAndNotToYourself() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b, elsewhere;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        QVERIFY(login(elsewhere, userB_, passB_, &ignored));

        // Typing reaches the sessions showing the channel, and no other.
        a.send(MAGIC_VIEWING, { {"channelId", channelId_} });
        b.send(MAGIC_VIEWING, { {"channelId", channelId_} });
        elsewhere.send(MAGIC_VIEWING, { {"channelId", "0"} });
        for (ProtocolClient* c : { &a, &b, &elsewhere }) { c->collect(400); c->forget(); }

        a.send(MAGIC_TYPING_START, { {"channelId", channelId_} });

        Frame f;
        QVERIFY2(b.await(MAGIC_TYPING_INDICATOR, &f), "typing was not relayed");
        QCOMPARE(f.payload.value("isTyping").toBool(), true);

        a.collect(300);
        QVERIFY2(!a.sawAny(MAGIC_TYPING_INDICATOR), "the sender was told about their own typing");
        elsewhere.collect(300);
        QVERIFY2(!elsewhere.sawAny(MAGIC_TYPING_INDICATOR), "typing reached a session showing another channel");

        a.send(MAGIC_TYPING_STOP, { {"channelId", channelId_} });
        Frame stop;
        QVERIFY(b.await(MAGIC_TYPING_INDICATOR, &stop));
        QCOMPARE(stop.payload.value("isTyping").toBool(), false);
    }


    // -----------------------------------------------------------------------
    // Roles and permissions: MAGIC_ROLE_MANAGE, MAGIC_ROLE_LIST, overwrites,
    // MAGIC_USER_MGMT_ACTION rank rules, MAGIC_INVITE_CREATE
    // -----------------------------------------------------------------------

    void aliceIsAnAdministratorForTheRoleCases() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        QString why;
        QVERIFY2(changeRole(idA_, QStringLiteral("Administrator"), true, &why), qPrintable(why));
    }

    void loginCarriesTheRolesAndTheirPermissions() {
        REQUIRE_SERVER();
        using namespace synapsys::model;

        ProtocolClient b;
        Frame login;
        QVERIFY(this->login(b, userB_, passB_, &login));
        QCOMPARE(login.status, quint8(0));

        // The seeded roles, and what a plain member is left with.
        QCOMPARE(roleIdNamed(login.payload, QStringLiteral("@everyone")), QString::number(kEveryoneRoleId));
        QCOMPARE(roleIdNamed(login.payload, QStringLiteral("Owner")), QString::number(kOwnerRoleId));
        QVERIFY(!roleIdNamed(login.payload, QStringLiteral("Administrator")).isEmpty());
        QVERIFY(!roleIdNamed(login.payload, QStringLiteral("Moderator")).isEmpty());
        QCOMPARE(login.payload.value("permissions").toString(), QString::number(kEveryoneDefault));
        QVERIFY(login.payload.value("user").toObject().value("roles").toArray().isEmpty());
        QCOMPARE(login.payload.value("user").toObject().value("role").toString(), QStringLiteral("@everyone"));

        // Every channel in the tree says what this account may do there.
        for (const QJsonValue& cat : login.payload.value("channels").toArray())
            for (const QJsonValue& ch : cat.toObject().value("channels").toArray()) {
                const quint64 perms = ch.toObject().value("permissions").toString().toULongLong();
                QVERIFY(hasPermission(perms, ViewChannel));
                QVERIFY(!hasPermission(perms, ManageMessages));
            }
    }

    void aMemberCannotCreateRolesOrInvites() {
        REQUIRE_SERVER();

        ProtocolClient b;
        Frame ignored;
        QVERIFY(login(b, userB_, passB_, &ignored));
        b.collect(400); b.forget();

        b.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Sneaky")},
                                    {"permissions", QString::number(synapsys::model::Administrator)} });
        Frame f;
        QVERIFY(b.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        b.send(MAGIC_INVITE_CREATE, { {"hours", 24} });
        QVERIFY(b.await(MAGIC_INVITE_CREATE_RESPONSE, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
    }

    void rolesAreBoundedByWhatTheActorHoldsAndOutranks() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner, b;
        Frame login, ignored;
        QVERIFY(loginOwner(owner, &login));
        QVERIFY(this->login(b, userB_, passB_, &ignored));
        owner.collect(400); owner.forget();
        b.collect(400); b.forget();

        // The owner creates a staff role and a lower crew role; every logged-in
        // client hears about both.
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Staff")},
                                        {"permissions", QString::number(ManageRoles | KickMembers)}, {"hoist", true} });
        Frame made;
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &made));
        QCOMPARE(made.status, quint8(0));
        const QString staffId = made.payload.value("roleId").toString();
        QVERIFY(!staffId.isEmpty());

        Frame list;
        QVERIFY2(b.await(MAGIC_ROLE_LIST, &list), "a member never heard of the new role");
        QCOMPARE(roleIdNamed(list.payload, QStringLiteral("Staff")), staffId);
        b.collect(300); b.forget();

        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Crew")},
                                        {"permissions", QString::number(0)} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &made));
        QCOMPARE(made.status, quint8(0));
        const QString crewId = made.payload.value("roleId").toString();
        owner.collect(300); owner.forget();
        b.collect(300); b.forget();

        // A role with the same name, in any case, is refused.
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("staff")}, {"permissions", "0"} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &made));
        QCOMPARE(made.payload.value("error").toString(), QStringLiteral("NAME_TAKEN"));

        // Nor one that only looks the same, in another script's letters.
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("St\u0430ff")}, {"permissions", "0"} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &made));
        QCOMPARE(made.payload.value("error").toString(), QStringLiteral("NAME_TAKEN"));

        // Bob becomes staff and is told so on his live connection.
        QString why;
        QVERIFY2(changeRole(idB_, QStringLiteral("Staff"), true, &why), qPrintable(why));
        QVERIFY(awaitRosterWhere(b, [&](const QJsonObject& r) { return activeEntry(r, idB_).value("roles").toArray().contains(staffId); },
                                 nullptr));
        b.collect(300); b.forget();

        // Staff may create roles, but only out of what staff holds.
        b.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Bouncers")},
                                    {"permissions", QString::number(BanMembers)} });
        Frame f;
        QVERIFY(b.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CANNOT_GRANT"));

        b.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("update")}, {"roleId", crewId},
                                    {"permissions", QString::number(Administrator)} });
        QVERIFY(b.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CANNOT_GRANT"));
        b.collect(200); b.forget();

        // Nor may staff touch a role at or above their own, the owner role least of all.
        const QString adminId = roleIdNamed(login.payload, QStringLiteral("Administrator"));
        b.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("add_role")}, {"userId", idB_}, {"roleId", adminId} });
        QVERIFY(b.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Giving a role is targeting someone: the owner outranks staff, so
        // the answer is about rank before it is about the role.
        b.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("add_role")}, {"userId", idA_}, {"roleId", staffId} });
        QVERIFY(b.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INSUFFICIENT_RANK"));

        b.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("add_role")}, {"userId", idB_}, {"roleId", QString::number(kOwnerRoleId)} });
        QVERIFY(b.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
        QVERIFY(f.status != 0);

        b.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("delete")}, {"roleId", QString::number(kOwnerRoleId)} });
        QVERIFY(b.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QVERIFY(f.status != 0);

        b.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("update")}, {"roleId", staffId},
                                    {"permissions", QString::number(ManageRoles | KickMembers | BanMembers)} });
        QVERIFY(b.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        b.collect(200); b.forget();

        // Reordering trades slots among the roles listed; listing only the
        // crew role cannot lift it past staff, let alone the administrators.
        b.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("reorder")}, {"order", QJsonArray{ crewId }} });
        QVERIFY(b.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(b.await(MAGIC_ROLE_LIST, &list));

        {
            int crewPos = -1, staffPos = -1;
            for (const QJsonValue& v : list.payload.value("roles").toArray()) {
                const QJsonObject r = v.toObject();
                if (r.value("id").toString() == crewId)  crewPos  = r.value("position").toInt();
                if (r.value("id").toString() == staffId) staffPos = r.value("position").toInt();
            }
            QVERIFY2(crewPos >= 0 && staffPos >= 0 && crewPos < staffPos, "a reorder lifted a role above the one who moved it");
        }

        b.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("reorder")}, {"order", QJsonArray{ crewId, adminId }} });
        QVERIFY(b.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        b.collect(300); b.forget();

        // The crew role is below staff, so staff may hand it out and take it back.
        b.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("add_role")}, {"userId", idB_}, {"roleId", crewId} });
        QVERIFY(b.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        b.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("remove_role")}, {"userId", idB_}, {"roleId", crewId} });
        QVERIFY(b.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        b.collect(300); b.forget();

        // A role that keeps its holders out of somewhere is not staff's to
        // drop, from themselves or by deleting it: that lets them in.
        if (!channelId_.isEmpty()) {
            QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "set_permissions"}, {"kind", "channel"}, {"id", channelId_},
                                      {"roleId", crewId}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} } }, &f));
            QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
            QVERIFY2(changeRole(idB_, QStringLiteral("Crew"), true, &why), qPrintable(why));
            b.collect(500); b.forget(); owner.collect(300); owner.forget();

            b.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("remove_role")}, {"userId", idB_}, {"roleId", crewId} });
            QVERIFY(b.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CANNOT_GRANT"));

            b.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("delete")}, {"roleId", crewId} });
            QVERIFY(b.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CANNOT_GRANT"));

            QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "clear_permissions"}, {"kind", "channel"}, {"id", channelId_},
                                      {"roleId", crewId} } }, &f));
            QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
            QVERIFY2(changeRole(idB_, QStringLiteral("Crew"), false, &why), qPrintable(why));
            b.collect(500); b.forget(); owner.collect(300); owner.forget();
        }

        // Kicking needs the permission and the rank: an administrator is above
        // staff, and nobody is above the owner.
        b.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("kick")}, {"userId", idA_} });
        QVERIFY(b.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INSUFFICIENT_RANK"));

        b.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("kick")}, {"userId", ownerId_} });
        QVERIFY(b.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INSUFFICIENT_RANK"));

        b.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("ban")}, {"userId", idA_} });
        QVERIFY(b.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Even an administrator cannot act on the owner.
        ProtocolClient a;
        QVERIFY(this->login(a, userA_, passA_, &ignored));
        a.collect(400); a.forget();
        a.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("ban")}, {"userId", ownerId_} });
        QVERIFY(a.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INSUFFICIENT_RANK"));

        // Back to a plain member; the roles go with their holders' rights.
        QVERIFY2(changeRole(idB_, QStringLiteral("Staff"), false, &why), qPrintable(why));
        owner.collect(300); owner.forget();
        for (const QString& id : { staffId, crewId }) {
            owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("delete")}, {"roleId", id} });
            QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
            QCOMPARE(f.status, quint8(0));
        }

        b.collect(300); b.forget();
        b.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Again")}, {"permissions", "0"} });
        QVERIFY(b.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
    }

    void dividersHeadRolesAndHoldNothing() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, b;
        Frame f, login;
        QVERIFY(loginOwner(owner, &login));
        QVERIFY(this->login(b, userB_, passB_, &f));
        for (ProtocolClient* c : { &owner, &b }) { c->collect(300); c->forget(); }

        const auto roleIn = [](const Frame& list, const QString& id) {
            for (const QJsonValue& v : list.payload.value("roles").toArray())
                if (v.toObject().value("id").toString() == id) return RoleDef::fromJson(v.toObject());
            return RoleDef{};
        };
        const auto refused = [&](ProtocolClient& c, quint32 answer, const char* code) {
            Frame r;
            return c.await(answer, &r) && r.status != 0 && r.payload.value("error").toString() == QLatin1String(code);
        };

        // Made with a name only: whatever else is asked for, a divider gives nothing.
        owner.send(MAGIC_ROLE_MANAGE, { {"action", "create"}, {"name", "Ranks"}, {"divider", true},
                                        {"permissions", QString::number(Administrator)}, {"color", 0xff0000}, {"hoist", true} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        const QString dividerId = f.payload.value("roleId").toString();

        Frame list;
        QVERIFY(b.await(MAGIC_ROLE_LIST, &list));
        RoleDef divider = roleIn(list, dividerId);
        QVERIFY(divider.divider);
        QCOMPARE(divider.permissions, quint64(0));
        QCOMPARE(divider.color, quint32(0));
        QVERIFY(!divider.hoist);
        for (ProtocolClient* c : { &owner, &b }) { c->collect(300); c->forget(); }

        // Nobody can be given one, and no channel can say anything about it.
        owner.send(MAGIC_USER_MGMT_ACTION, { {"action", "add_role"}, {"userId", idB_}, {"roleId", dividerId} });
        QVERIFY(refused(owner, MAGIC_USER_MGMT_ACTION_RESPONSE, "DIVIDER"));

        const QString category = login.payload.value("channels").toArray().first().toObject().value("id").toString();
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "set_permissions"}, {"id", category}, {"kind", "category"},
                                                   {"roleId", dividerId}, {"allow", QString::number(ViewChannel)}, {"deny", "0"} } }, &f));
        QVERIFY(!f.payload.value("success").toBool());
        owner.collect(300); owner.forget();

        // Renamed, it takes the name and nothing else.
        owner.send(MAGIC_ROLE_MANAGE, { {"action", "update"}, {"roleId", dividerId}, {"name", "Rank"},
                                        {"permissions", QString::number(Administrator)}, {"color", 0x00ff00} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(owner.await(MAGIC_ROLE_LIST, &list));
        divider = roleIn(list, dividerId);
        QCOMPARE(divider.name, QStringLiteral("Rank"));
        QCOMPARE(divider.permissions, quint64(0));
        QCOMPARE(divider.color, quint32(0));
        owner.collect(300); owner.forget();

        // A role drawn as one becomes one: its holders stop holding it, and it keeps its place.
        const QString drawnName = QStringLiteral("-----| ABOUT |-----");
        const QString drawn = makeRole(owner, drawnName, 0);
        QVERIFY(!drawn.isEmpty());
        QString why;
        QVERIFY2(changeRole(idB_, drawnName, true, &why), qPrintable(why));
        owner.collect(300); owner.forget();

        owner.send(MAGIC_ROLE_MANAGE, { {"action", "to_divider"}, {"roleId", drawn}, {"name", "About"} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(owner.await(MAGIC_ROLE_LIST, &list));
        QVERIFY(roleIn(list, drawn).divider);
        QCOMPARE(roleIn(list, drawn).name, QStringLiteral("About"));

        ProtocolClient again;
        QVERIFY(this->login(again, userB_, passB_, &f));
        QVERIFY(!f.payload.value("user").toObject().value("roles").toArray().contains(QJsonValue(drawn)));

        // But not a role that gives something, and never for someone without the right.
        const QString staff = makeRole(owner, QStringLiteral("== Staff =="), KickMembers);
        owner.send(MAGIC_ROLE_MANAGE, { {"action", "to_divider"}, {"roleId", staff}, {"name", "Staff"} });
        QVERIFY(refused(owner, MAGIC_ROLE_MANAGE_RESPONSE, "HAS_PERMISSIONS"));

        b.collect(300); b.forget();
        b.send(MAGIC_ROLE_MANAGE, { {"action", "create"}, {"name", "Sneaky"}, {"divider", true} });
        QVERIFY(refused(b, MAGIC_ROLE_MANAGE_RESPONSE, "FORBIDDEN"));

        dropRoles(owner, { dividerId, drawn, staff });
    }

    void aHiddenChannelIsNeitherListedNorHeard() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        auto listed = [this](const Frame& tree) {
            for (const QJsonValue& cat : tree.payload.value("channels").toArray())
                for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                    if (ch.toObject().value("id").toString() == channelId_) return true;
            return false;
        };

        // Alice, an administrator, hides the channel from @everyone.
        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "set_permissions"}, {"id", channelId_}, {"kind", "channel"},
                                {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} });
        a.send(MAGIC_CHANNEL_UPDATE, { {"ops", ops} });
        Frame f;
        QVERIFY(a.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        Frame bobTree, aliceTree;
        QVERIFY2(b.await(MAGIC_CHANNEL_STRUCTURE, &bobTree), "Bob never got a new tree");
        QVERIFY2(!listed(bobTree), "the hidden channel is still in Bob's tree");
        QVERIFY(a.await(MAGIC_CHANNEL_STRUCTURE, &aliceTree));
        QVERIFY2(listed(aliceTree), "an administrator lost sight of the channel");
        a.collect(300); a.forget();
        b.collect(300); b.forget();

        // What is said there stays there.
        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("not for bob")}, {"channelId", channelId_} });
        for (const Frame& heard : b.collect(1200))
            QVERIFY2(!(heard.magic == MAGIC_CHAT_MESSAGE
                       && heard.payload.value("message").toObject().value("channelId").toString() == channelId_),
                     "a message from a hidden channel reached someone who cannot see it");
        b.forget();

        b.send(MAGIC_CHANNEL_HISTORY, { {"channelId", channelId_}, {"limit", 10} });
        QVERIFY(b.await(MAGIC_CHANNEL_HISTORY, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        b.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("let me in")}, {"channelId", channelId_} });
        QVERIFY(b.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        b.collect(200); b.forget();

        // A member cannot lift what was set, and the setting itself is bounded
        // by what the setter holds.
        QJsonArray lift;
        lift.append(QJsonObject{ {"type", "clear_permissions"}, {"id", channelId_}, {"kind", "channel"},
                                 {"roleId", QString::number(kEveryoneRoleId)} });
        b.send(MAGIC_CHANNEL_UPDATE, { {"ops", lift} });
        QVERIFY(b.await(MAGIC_CHANNEL_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(MAGIC_CHANNEL_UPDATE, { {"ops", lift} });
        QVERIFY(a.await(MAGIC_CHANNEL_RESPONSE, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QVERIFY(b.await(MAGIC_CHANNEL_STRUCTURE, &bobTree));
        QVERIFY2(listed(bobTree), "the channel did not come back once the overwrite was cleared");
    }

    void channelsAreArrangedByALayout() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner, b;
        Frame login, ignored, f, tree;
        QVERIFY(loginOwner(owner, &login));
        QVERIFY(this->login(b, userB_, passB_, &ignored));
        owner.collect(400); owner.forget();
        b.collect(400); b.forget();

        QJsonArray make;
        make.append(QJsonObject{ {"type", "create_category"}, {"name", "Layout A"}, {"client_id", "temp-la"} });
        make.append(QJsonObject{ {"type", "create_category"}, {"name", "Layout B"}, {"client_id", "temp-lb"} });
        make.append(QJsonObject{ {"type", "create_category"}, {"name", "Layout Empty"}, {"client_id", "temp-le"} });
        make.append(QJsonObject{ {"type", "create_channel"}, {"name", "a1"}, {"client_id", "temp-a1"}, {"category_id", "temp-la"} });
        make.append(QJsonObject{ {"type", "create_channel"}, {"name", "a2"}, {"client_id", "temp-a2"}, {"category_id", "temp-la"} });
        make.append(QJsonObject{ {"type", "create_channel"}, {"name", "b1"}, {"client_id", "temp-b1"}, {"category_id", "temp-lb"} });

        QVERIFY(channelBatch(owner, make, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString la = ids.value("temp-la").toString(), lb = ids.value("temp-lb").toString(), le = ids.value("temp-le").toString();
        const QString a1 = ids.value("temp-a1").toString(), a2 = ids.value("temp-a2").toString(), b1 = ids.value("temp-b1").toString();
        const QStringList mine{ "Layout A", "Layout B", "Layout Empty" };

        // Made in order, and kept in it. An empty category is shown to
        // whoever may fill it, and to nobody else.
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        QCOMPARE(only(treeLayout(tree), mine), (QStringList{ "Layout A:a1,a2", "Layout B:b1", "Layout Empty:" }));
        QVERIFY(b.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        QCOMPARE(only(treeLayout(tree), mine), (QStringList{ "Layout A:a1,a2", "Layout B:b1" }));
        owner.collect(300); owner.forget();
        b.collect(300); b.forget();

        // B first, a2 moved into it ahead of b1, and a channel made in the
        // same batch placed by the id it was made under. What the layout
        // leaves out keeps its order, after what it names.
        QJsonArray arrange;
        arrange.append(QJsonObject{ {"type", "create_channel"}, {"name", "a0"}, {"client_id", "temp-a0"}, {"category_id", la} });
        arrange.append(QJsonObject{ {"type", "set_layout"}, {"layout", QJsonArray{ laid(lb, { a2, b1 }), laid(la, { "temp-a0", a1 }) }} });

        QVERIFY(channelBatch(owner, arrange, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        QCOMPARE(treeLayout(tree).mid(0, 2), (QStringList{ "Layout B:a2,b1", "Layout A:a0,a1" }));
        QCOMPARE(only(treeLayout(tree), { "Layout Empty" }), (QStringList{ "Layout Empty:" }));
        owner.collect(300); owner.forget();

        // A layout that names a channel twice, one that does not exist, a
        // second layout, or no layout at all is refused, and nothing moves.
        const QList<QJsonArray> refused = {
            { QJsonObject{ {"type", "set_layout"}, {"layout", QJsonArray{ laid(la, { a1, a1 }) }} } },
            { QJsonObject{ {"type", "set_layout"}, {"layout", QJsonArray{ laid(la, { "1234567" }) }} } },
            { QJsonObject{ {"type", "set_layout"}, {"layout", QJsonArray{ laid("7654321", { a1 }) }} } },
            { QJsonObject{ {"type", "set_layout"}, {"layout", QJsonArray{ laid(la, { a1 }) }} },
              QJsonObject{ {"type", "set_layout"}, {"layout", QJsonArray{ laid(lb, { b1 }) }} } },
            { QJsonObject{ {"type", "set_layout"}, {"layout", "everything"} } },
            { QJsonObject{ {"type", "set_layout"}, {"layout", QJsonArray{ QJsonObject{ {"category", la}, {"channels", QJsonArray{ 5 }} } }} } },
        };

        for (const QJsonArray& ops : refused) {
            QVERIFY(channelBatch(owner, ops, &f));
            QVERIFY2(!f.payload.value("success").toBool(), qPrintable(QJsonDocument(ops).toJson(QJsonDocument::Compact)));
        }

        owner.collect(400); owner.forget();

        // As a login that comes later sees it.
        ProtocolClient check;
        QVERIFY(loginOwner(check, &tree));
        QCOMPARE(treeLayout(tree).mid(0, 2), (QStringList{ "Layout B:a2,b1", "Layout A:a0,a1" }));
        QVERIFY(!le.isEmpty());
    }

    void movingAChannelKeepsWhatAppliedUnlessItFollows() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner;
        Frame login, ignored, f, tree;
        QVERIFY(loginOwner(owner, &login));
        owner.collect(400); owner.forget();

        // Where the last case left things, by id.
        auto idOf = [](const Frame& t, const QString& category, const QString& channel) {
            for (const QJsonValue& cat : t.payload.value("channels").toArray()) {
                if (cat.toObject().value("name").toString() != category) continue;
                if (channel.isEmpty()) return cat.toObject().value("id").toString();
                for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                    if (ch.toObject().value("name").toString() == channel) return ch.toObject().value("id").toString();
            }
            return QString();
        };

        // The tree comes with the login.
        ProtocolClient look;
        QVERIFY(loginOwner(look, &tree));
        const QString la = idOf(tree, "Layout A", {}), lb = idOf(tree, "Layout B", {});
        const QString a0 = idOf(tree, "Layout A", "a0"), a1 = idOf(tree, "Layout A", "a1");
        const QString a2 = idOf(tree, "Layout B", "a2"), b1 = idOf(tree, "Layout B", "b1");
        if (la.isEmpty() || a2.isEmpty()) QSKIP("layout case did not run");

        // A private category with a channel in it, and a category where
        // @everyone may ping everyone, which a member cannot.
        QJsonArray make;
        make.append(QJsonObject{ {"type", "create_category"}, {"name", "Layout Private"}, {"client_id", "temp-lp"} });
        make.append(QJsonObject{ {"type", "create_channel"}, {"name", "p1"}, {"client_id", "temp-p1"}, {"category_id", "temp-lp"} });
        make.append(QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-lp"}, {"kind", "category"},
                                 {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} });
        make.append(QJsonObject{ {"type", "create_category"}, {"name", "Layout Loud"}, {"client_id", "temp-ll"} });
        make.append(QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-ll"}, {"kind", "category"},
                                 {"roleId", QString::number(kEveryoneRoleId)}, {"allow", QString::number(MentionEveryone)}, {"deny", "0"} });

        QVERIFY(channelBatch(owner, make, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString lp = ids.value("temp-lp").toString(), p1 = ids.value("temp-p1").toString(), ll = ids.value("temp-ll").toString();
        owner.collect(400); owner.forget();

        // Bob may arrange channels, and nothing more.
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Arranger")},
                                        {"permissions", QString::number(ManageChannels)} });
        Frame made;
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &made));
        QCOMPARE(made.status, quint8(0));
        const QString arrangerId = made.payload.value("roleId").toString();
        QString why;
        QVERIFY2(changeRole(idB_, QStringLiteral("Arranger"), true, &why), qPrintable(why));

        ProtocolClient b;
        QVERIFY(this->login(b, userB_, passB_, &ignored));
        b.collect(400); b.forget();

        // Within a category is an order, and that is his to set.
        QVERIFY(channelBatch(b, { QJsonObject{ {"type", "set_layout"}, {"layout", QJsonArray{ laid(lb, { b1, a2 }) }} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        b.collect(300); b.forget();

        // Into another category, a channel keeps what applied to it: a move like any other.
        auto layout = [](const QJsonArray& entries, const QStringList& sync = {}) {
            QJsonObject op{ {"type", "set_layout"}, {"layout", entries} };
            if (!sync.isEmpty()) op["sync"] = QJsonArray::fromStringList(sync);
            return QJsonArray{ op };
        };
        QVERIFY(channelBatch(b, layout({ laid(la, { a2, a0, a1 }) }), &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        b.collect(300); b.forget();

        // Following the category it went to is a change of who may do what there.
        QVERIFY(channelBatch(b, layout({ laid(lb, { a2, b1 }) }, { a2 }), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // And only a channel the layout moves may be told to follow.
        QVERIFY(channelBatch(b, layout({ laid(la, { a2, a0, a1 }) }, { a0 }), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // He arranges nothing he cannot see, not even in place.
        QVERIFY(channelBatch(b, layout({ laid(lp, { p1 }) }), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Nor a category of which he sees nothing, even to put it first.
        QVERIFY(channelBatch(b, layout({ laid(lp, {}) }), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        b.collect(300); b.forget();

        // With Manage Permissions as well, following is held to what he holds.
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("update")}, {"roleId", arrangerId},
                                        {"permissions", QString::number(ManageChannels | ManagePermissions)} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        b.collect(400); b.forget();

        // Following the loud category, a2 would let @everyone ping, which Bob cannot.
        QVERIFY(channelBatch(b, layout({ laid(ll, { a2 }) }, { a2 }), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CANNOT_GRANT"));

        // Kept as it was, it goes, and nobody may ping there.
        QVERIFY(channelBatch(b, layout({ laid(ll, { a2 }) }), &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QVERIFY(b.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        QVERIFY(permsIn(tree, a2) != 0);
        QVERIFY(!(permsIn(tree, a2) & MentionEveryone));
        b.collect(300); b.forget();

        // Out of the private category would show p1 to everyone; Bob cannot see it to move it.
        QVERIFY(channelBatch(b, layout({ laid(lb, { p1, b1 }) }), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Nor into a category made in the same batch.
        QJsonArray sneaky;
        sneaky.append(QJsonObject{ {"type", "create_category"}, {"name", "Layout Sneaky"}, {"client_id", "temp-ls"} });
        sneaky.append(layout({ laid("temp-ls", { p1 }) }).first());

        QVERIFY(channelBatch(b, sneaky, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Between two plain categories following is no change at all, and goes through.
        QVERIFY(channelBatch(b, layout({ laid(la, { a2, a0, a1 }) }, { a2 }), &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        b.collect(400); b.forget();

        // The owner moves p1 out, keeping it: still private, Bob does not see it.
        owner.collect(300); owner.forget();

        QVERIFY(channelBatch(owner, layout({ laid(lb, { p1, b1 }) }), &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QVERIFY(b.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        QVERIFY2(idOf(tree, "Layout B", "p1").isEmpty(), "a private channel moved out of its category was shown to everyone");
        b.forget();

        // Synced with where it is now, Bob sees it.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "sync_permissions"}, {"id", p1} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QVERIFY(b.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        QVERIFY(!idOf(tree, "Layout B", "p1").isEmpty());

        // The log says which it was.
        QVERIFY(auditPage(owner, { {"action", "channel.move"} }, &f));
        QStringList kept;
        for (const QJsonObject& e : aboutTarget(f, p1)) kept << e.value("details").toObject().value("permissions").toString();
        QVERIFY(kept.contains(QStringLiteral("kept")));

        // Back as it was: Bob a plain member, and the categories gone.
        QVERIFY2(changeRole(idB_, QStringLiteral("Arranger"), false, &why), qPrintable(why));

        owner.collect(300); owner.forget();
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("delete")}, {"roleId", arrangerId} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));

        QJsonArray gone;
        ProtocolClient last;
        QVERIFY(loginOwner(last, &tree));

        for (const QString& name : QStringList{ "Layout A", "Layout B", "Layout Empty", "Layout Private", "Layout Loud" }) {
            const QString id = idOf(tree, name, {});
            if (!id.isEmpty()) gone.append(QJsonObject{ {"type", "delete_category"}, {"id", id} });
        }

        owner.collect(300); owner.forget();

        QVERIFY(channelBatch(owner, gone, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
    }

    void theAuditLogIsReadOnlyWithThePermissionAndOnlyAsFarAsOneMaySee() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner, b;
        Frame login, ignored, f;
        QVERIFY(loginOwner(owner, &login));
        QVERIFY(this->login(b, userB_, passB_, &ignored));
        owner.collect(400); owner.forget();
        b.collect(400); b.forget();

        // A member without View Audit Log reads nothing, and is told so.
        QVERIFY(auditPage(b, { {"ref", "member"} }, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        QCOMPARE(f.payload.value("ref").toString(), QStringLiteral("member"));

        // The owner reads it newest first, with people named as they are now.
        QVERIFY(auditPage(owner, { {"ref", "all"}, {"action", "member.register"}, {"limit", 100} }, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("ref").toString(), QStringLiteral("all"));

        const QJsonArray registered = f.payload.value("entries").toArray();
        QVERIFY(registered.size() >= 2);

        quint64 previous = std::numeric_limits<quint64>::max();
        bool sawB = false;
        for (const QJsonValue& v : registered) {
            const QJsonObject e = v.toObject();
            QCOMPARE(e.value("action").toString(), QStringLiteral("member.register"));
            const quint64 id = e.value("id").toString().toULongLong();
            QVERIFY2(id < previous, "entries are not newest first");
            previous = id;
            if (e.value("actor").toObject().value("id").toString() == idB_) {
                sawB = true;
                QCOMPARE(e.value("actor").toObject().value("name").toString(), userB_);
            }
        }
        QVERIFY2(sawB, "Bob's registration is not in the log");

        // The filters: by group, by who, and a page at a time.
        QVERIFY(auditPage(owner, { {"group", "roles"}, {"limit", 100} }, &f));
        QVERIFY(!f.payload.value("entries").toArray().isEmpty());
        for (const QJsonValue& v : f.payload.value("entries").toArray())
            QVERIFY(v.toObject().value("action").toString().startsWith(QLatin1String("role.")));

        QVERIFY(auditPage(owner, { {"actorId", ownerId_}, {"limit", 100} }, &f));
        QVERIFY(!f.payload.value("entries").toArray().isEmpty());
        for (const QJsonValue& v : f.payload.value("entries").toArray())
            QCOMPARE(v.toObject().value("actor").toObject().value("id").toString(), ownerId_);

        QVERIFY(auditPage(owner, { {"limit", 2} }, &f));
        QCOMPARE(f.payload.value("entries").toArray().size(), 2);
        QVERIFY(f.payload.value("hasMore").toBool());

        const QString last = f.payload.value("entries").toArray().at(1).toObject().value("id").toString();
        QVERIFY(auditPage(owner, { {"limit", 2}, {"before", last} }, &f));
        for (const QJsonValue& v : f.payload.value("entries").toArray())
            QVERIFY(v.toObject().value("id").toString().toULongLong() < last.toULongLong());

        // A filter that is not one there is goes no further.
        const QList<QJsonObject> junk = {
            { {"group", "everything"} },
            { {"action", "member.drop_table"} },
            { {"group", "roles"}, {"action", "member.kick"} },
            { {"before", "1; DELETE FROM audit_log"} },
            { {"actorId", 42} },
            { {"actorId", "-1"} },
        };

        for (const QJsonObject& query : junk) {
            QVERIFY(auditPage(owner, query, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        }

        // An invite is logged by how long it lasts, never by its code.
        owner.send(MAGIC_INVITE_CREATE, { {"hours", 5} });
        QVERIFY(owner.await(MAGIC_INVITE_CREATE_RESPONSE, &f));
        const QString code = f.payload.value("code").toString();
        QVERIFY(!code.isEmpty());

        QVERIFY(auditPage(owner, { {"group", "invites"}, {"limit", 100} }, &f));
        const QJsonObject newest = f.payload.value("entries").toArray().first().toObject();
        QCOMPARE(newest.value("action").toString(), QStringLiteral("invite.create"));
        QCOMPARE(newest.value("details").toObject().value("hours").toInt(), 5);
        QVERIFY2(!QJsonDocument(f.payload).toJson().contains(code.toUtf8()), "an invite code is in the audit log");

        // Bob may read the log now, and a private channel is made and renamed.
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Auditor")},
                                        {"permissions", QString::number(ViewAuditLog)} });
        Frame made;
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &made));
        QCOMPARE(made.status, quint8(0));
        const QString auditorId = made.payload.value("roleId").toString();

        QString why;
        QVERIFY2(changeRole(idB_, QStringLiteral("Auditor"), true, &why), qPrintable(why));
        owner.collect(300); owner.forget();

        QJsonArray secret;
        secret.append(QJsonObject{ {"type", "create_category"}, {"name", "Audit Private"}, {"client_id", "temp-ap"} });
        secret.append(QJsonObject{ {"type", "create_channel"}, {"name", "plans"}, {"client_id", "temp-plans"}, {"category_id", "temp-ap"} });
        secret.append(QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-ap"}, {"kind", "category"},
                                   {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} });

        QVERIFY(channelBatch(owner, secret, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString privateCat = f.payload.value("mappings").toObject().value("temp-ap").toString();
        const QString plans = f.payload.value("mappings").toObject().value("temp-plans").toString();
        owner.collect(300); owner.forget();

        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "update_channel"}, {"id", plans}, {"name", "plans-v2"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        owner.collect(300); owner.forget();

        // The owner sees what happened there; Bob that something did, and nothing more.
        QVERIFY(auditPage(owner, { {"group", "channels"}, {"limit", 100} }, &f));
        const QList<QJsonObject> ownersView = aboutTarget(f, plans);
        QVERIFY(!ownersView.isEmpty());
        QCOMPARE(ownersView.first().value("action").toString(), QStringLiteral("channel.rename"));
        QCOMPARE(ownersView.first().value("target").toObject().value("name").toString(), QStringLiteral("plans-v2"));
        QCOMPARE(ownersView.first().value("details").toObject().value("from").toString(), QStringLiteral("plans"));

        b.collect(400); b.forget();
        QVERIFY(auditPage(b, { {"group", "channels"}, {"limit", 100} }, &f));
        QCOMPARE(f.status, quint8(0));

        // Bob is told that something happened somewhere hidden, and nothing
        // that names it, not even its id, which is all it takes to act on it.
        int hiddenSeen = 0;
        for (const QJsonValue& v : f.payload.value("entries").toArray()) {
            const QJsonObject target = v.toObject().value("target").toObject();
            if (!target.value("hidden").toBool()) continue;
            ++hiddenSeen;
            QVERIFY(!target.contains("id"));
            QVERIFY(!target.contains("name"));
            QVERIFY(v.toObject().value("details").toObject().isEmpty());
        }
        QVERIFY(hiddenSeen >= 2);
        QVERIFY2(!QJsonDocument(f.payload).toJson().contains(plans.toUtf8()), "a hidden channel's id reached someone who cannot see it");
        QVERIFY2(!QJsonDocument(f.payload).toJson().contains(privateCat.toUtf8()), "a hidden category's id reached someone who cannot see it");
        QVERIFY2(!QJsonDocument(f.payload).toJson().contains("plans"), "a hidden channel's name reached someone who cannot see it");
        QVERIFY2(!QJsonDocument(f.payload).toJson().contains("Audit Private"), "a hidden category's name reached someone who cannot see it");

        // Once it is gone, its old name is for administrators only.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", privateCat} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        owner.collect(300); owner.forget();
        b.collect(400); b.forget();
        QVERIFY(auditPage(b, { {"group", "channels"}, {"limit", 100} }, &f));
        for (const QJsonObject& e : aboutTarget(f, plans)) {
            QVERIFY(e.value("target").toObject().value("deleted").toBool());
            QVERIFY(!e.value("target").toObject().contains("name"));
        }
        QVERIFY2(!QJsonDocument(f.payload).toJson().contains("plans"), "a deleted hidden channel's name reached a non-administrator");

        QVERIFY(auditPage(owner, { {"group", "channels"}, {"limit", 100} }, &f));
        const QList<QJsonObject> gone = aboutTarget(f, privateCat);
        QVERIFY(!gone.isEmpty());
        QCOMPARE(gone.first().value("action").toString(), QStringLiteral("category.delete"));
        QCOMPARE(gone.first().value("target").toObject().value("name").toString(), QStringLiteral("Audit Private"));

        // Back as it was.
        QVERIFY2(changeRole(idB_, QStringLiteral("Auditor"), false, &why), qPrintable(why));
        owner.collect(300); owner.forget();
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("delete")}, {"roleId", auditorId} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
    }

    void aBatchDoesExactlyWhatWasChecked() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        // A category nobody but administrators sees, with a channel in it.
        QJsonArray make;
        make.append(QJsonObject{ {"type", "create_category"}, {"name", "Z Secret"}, {"client_id", "temp-zs"} });
        make.append(QJsonObject{ {"type", "create_channel"}, {"name", "zsecret"}, {"client_id", "temp-zc"}, {"category_id", "temp-zs"} });
        make.append(QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-zs"}, {"kind", "category"},
                                 {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} });

        QVERIFY(channelBatch(owner, make, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString secretCat = f.payload.value("mappings").toObject().value("temp-zs").toString();
        const QString secret = f.payload.value("mappings").toObject().value("temp-zc").toString();
        owner.collect(300); owner.forget();

        // Someone who may set permissions, and nothing else.
        const QString permsRole = makeRole(owner, QStringLiteral("Perms Only"), ManagePermissions);
        QVERIFY(!permsRole.isEmpty());
        QString name, pass, id, why;
        QVERIFY(registerThrowaway(QStringLiteral("perms"), &name, &pass, &id));
        QVERIFY2(changeRole(id, QStringLiteral("Perms Only"), true, &why), qPrintable(why));
        ProtocolClient p;
        QVERIFY(loginAs(p, name, pass));

        // An operation names its item one way, by an id or by a client id
        // made in the same batch: never both, never an empty one, never one
        // that was not made. Each of these used to reach the hidden channel.
        const QJsonObject open{ {"type", "set_permissions"}, {"kind", "channel"},
                                {"roleId", QString::number(kEveryoneRoleId)},
                                {"allow", QString::number(ViewChannel)}, {"deny", "0"} };
        QJsonObject emptyClient = open;  emptyClient["id"] = secret; emptyClient["client_id"] = "";
        QJsonObject both = open;         both["id"] = secret;        both["client_id"] = "temp-zc";
        QJsonObject unmade = open;       unmade["client_id"] = "temp-never-made";
        QJsonObject numeric = open;      numeric["id"] = secret;     numeric["client_id"] = 5;

        for (const QJsonObject& op : { emptyClient, both, unmade, numeric }) {
            QVERIFY(channelBatch(p, { op }, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        }

        // And named properly, it is somewhere they cannot see.
        QJsonObject plain = open; plain["id"] = secret;

        QVERIFY(channelBatch(p, { plain }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Still hidden from a member.
        ProtocolClient b;
        QVERIFY(this->login(b, userB_, passB_, &f));
        QVERIFY(!QJsonDocument(f.payload).toJson().contains(secret.toUtf8()));

        // Structure needs sight too: someone who may manage channels, and
        // nothing else, cannot rename, delete or add to what they cannot see.
        const QString channelsRole = makeRole(owner, QStringLiteral("Channels Only"), ManageChannels);

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("chans"), &mName, &mPass, &mId));
        QVERIFY2(changeRole(mId, QStringLiteral("Channels Only"), true, &why), qPrintable(why));

        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));

        const QList<QJsonObject> blind = {
            { {"type", "update_channel"}, {"id", secret}, {"name", "renamed"} },
            { {"type", "delete_channel"}, {"id", secret} },
            { {"type", "update_category"}, {"id", secretCat}, {"name", "renamed"} },
            { {"type", "delete_category"}, {"id", secretCat} },
            { {"type", "create_channel"}, {"name", "planted"}, {"client_id", "temp-pl"}, {"category_id", secretCat} },
        };

        for (const QJsonObject& op : blind) {
            QVERIFY(channelBatch(m, { op }, &f));
            QVERIFY2(f.payload.value("error").toString() == QStringLiteral("FORBIDDEN"),
                     qPrintable(QJsonDocument(op).toJson(QJsonDocument::Compact)));
        }

        // A category they see is deleted only with every channel in it seen too.
        QJsonArray mixed;
        mixed.append(QJsonObject{ {"type", "create_category"}, {"name", "Z Mixed"}, {"client_id", "temp-zm"} });
        mixed.append(QJsonObject{ {"type", "create_channel"}, {"name", "zopen"}, {"client_id", "temp-zo"}, {"category_id", "temp-zm"} });
        mixed.append(QJsonObject{ {"type", "create_channel"}, {"name", "zclosed"}, {"client_id", "temp-zx"}, {"category_id", "temp-zm"} });
        mixed.append(QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-zx"}, {"kind", "channel"},
                                  {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} });

        QVERIFY(channelBatch(owner, mixed, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString mixedCat = f.payload.value("mappings").toObject().value("temp-zm").toString();
        owner.collect(300); owner.forget();
        m.collect(300); m.forget();

        QVERIFY(channelBatch(m, { QJsonObject{ {"type", "delete_category"}, {"id", mixedCat} } }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Back as it was.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", secretCat} },
                                      QJsonObject{ {"type", "delete_category"}, {"id", mixedCat} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        owner.collect(300); owner.forget();
        dropRoles(owner, { permsRole, channelsRole });
    }

    void aRoleIsHandedOnWithWhatItsOverwritesAllow() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        // An insider role that sees a hidden channel, and a lead above it who
        // may hand roles out but cannot see that channel.
        const QString insider = makeRole(owner, QStringLiteral("Insider"), 0);
        const QString plainRole = makeRole(owner, QStringLiteral("Plain"), 0);
        const QString lead = makeRole(owner, QStringLiteral("Lead"), ManageRoles);

        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("reorder")}, {"order", QJsonArray{ lead, insider, plainRole }} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        owner.collect(300); owner.forget();

        QJsonArray make;
        make.append(QJsonObject{ {"type", "create_category"}, {"name", "Z Inner"}, {"client_id", "temp-zi"} });
        make.append(QJsonObject{ {"type", "create_channel"}, {"name", "zinner"}, {"client_id", "temp-zn"}, {"category_id", "temp-zi"} });
        make.append(QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-zi"}, {"kind", "category"},
                                 {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} });
        make.append(QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-zi"}, {"kind", "category"},
                                 {"roleId", insider}, {"allow", QString::number(ViewChannel)}, {"deny", "0"} });

        QVERIFY(channelBatch(owner, make, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString innerCat = f.payload.value("mappings").toObject().value("temp-zi").toString();
        owner.collect(300); owner.forget();

        QString name, pass, id, why;
        QVERIFY(registerThrowaway(QStringLiteral("lead"), &name, &pass, &id));
        QVERIFY2(changeRole(id, QStringLiteral("Lead"), true, &why), qPrintable(why));
        QString pName, pPass, pId;
        QVERIFY(registerThrowaway(QStringLiteral("pleb"), &pName, &pPass, &pId));
        ProtocolClient l;
        QVERIFY(loginAs(l, name, pass));

        // The insider role would hand on sight of the hidden channel, which
        // the lead does not have: not to themselves, not to anyone.
        for (const QString& target : { id, pId }) {
            l.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("add_role")}, {"userId", target}, {"roleId", insider} });
            QVERIFY(l.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CANNOT_GRANT"));
        }

        // A role that carries nothing they lack goes through.
        l.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("add_role")}, {"userId", pId}, {"roleId", plainRole} });
        QVERIFY(l.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
        QVERIFY2(f.status == 0, qPrintable(f.payload.value("error").toString()));

        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", innerCat} } }, &f));
        owner.collect(300); owner.forget();
        dropRoles(owner, { lead, insider, plainRole });
    }

    void movingOrDeletingSomeoneElsesMessageNeedsRankAndKeepsTheirWords() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty() || channelId_.isEmpty()) QSKIP("owner or channel case did not run");

        ProtocolClient owner;
        Frame tree, f;
        QVERIFY(loginOwner(owner, &tree));
        owner.collect(300); owner.forget();

        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "create_category"}, {"name", "Z Dest"}, {"client_id", "temp-zd"} },
                                      QJsonObject{ {"type", "create_channel"}, {"name", "zdest"}, {"client_id", "temp-zdc"}, {"category_id", "temp-zd"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QString destCat = f.payload.value("mappings").toObject().value("temp-zd").toString();
        const QString dest = f.payload.value("mappings").toObject().value("temp-zdc").toString();

        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t sourceKey = keyIn(tree, channelId_);
        const uint32_t destKey = keyIn(tree, dest);
        QVERIFY(sourceKey != 0 && destKey != 0);
        owner.collect(300); owner.forget();

        const QString moversRole = makeRole(owner, QStringLiteral("Movers"), ManageMessages);
        QString modName, modPass, modId, why;
        QVERIFY(registerThrowaway(QStringLiteral("mover"), &modName, &modPass, &modId));
        QVERIFY2(changeRole(modId, QStringLiteral("Movers"), true, &why), qPrintable(why));
        QString pName, pPass, pId;
        QVERIFY(registerThrowaway(QStringLiteral("author"), &pName, &pPass, &pId));
        ProtocolClient mod, pleb;
        QVERIFY(loginAs(mod, modName, modPass));
        QVERIFY(loginAs(pleb, pName, pPass));

        // A member's message and the owner's, in the source channel, as the client encodes them.
        const QString plebText = QStringLiteral("what the author really said");
        const QString plebMsg = sendAndHear(pleb, mod, QString::fromStdString(NCCrypt(sourceKey).msgEncrypt(plebText.toStdString())));
        const QString ownerMsg = sendAndHear(owner, mod, QString::fromStdString(NCCrypt(sourceKey).msgEncrypt("the owner's words")));
        QVERIFY(!plebMsg.isEmpty() && !ownerMsg.isEmpty());

        // The mover sends both, with words of their own: those are not used.
        const QString forged = QString::fromStdString(NCCrypt(destKey).msgEncrypt("words nobody said"));
        mod.forget();
        mod.send(MAGIC_MSG_BULK_MOVE, { {"targetChannelId", dest}, {"items", QJsonArray{
            QJsonObject{ {"messageId", plebMsg}, {"content", forged} },
            QJsonObject{ {"messageId", ownerMsg}, {"content", forged} } }} });
        QVERIFY(mod.await(MAGIC_MSG_BULK_MOVE_BROADCAST, &f));
        mod.collect(400); mod.forget();

        const QJsonObject moved = messageById(historyOf(mod, dest), plebMsg);
        QVERIFY2(!moved.isEmpty(), "the member's message did not move");
        QCOMPARE(QString::fromStdString(NCCrypt(destKey).msgDecrypt(moved.value("content").toString().toStdString())), plebText);
        QVERIFY(moved.value("content").toString() != forged);

        // The owner outranks the mover: theirs stays where it was.
        QVERIFY(messageById(historyOf(mod, dest), ownerMsg).isEmpty());
        QVERIFY(!messageById(historyOf(mod, channelId_), ownerMsg).isEmpty());

        // Nor may the mover delete it.
        mod.send(MAGIC_MSG_DELETE, { {"messageId", ownerMsg}, {"channelId", channelId_} });
        QVERIFY(mod.await(MAGIC_MSG_DELETE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", destCat} } }, &f));
        owner.collect(300); owner.forget();
        dropRoles(owner, { moversRole });
    }

    void typingIsOnlyWhereOneCanSee() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "create_category"}, {"name", "Z Quiet"}, {"client_id", "temp-zq"} },
                                      QJsonObject{ {"type", "create_channel"}, {"name", "zquiet"}, {"client_id", "temp-zqc"}, {"category_id", "temp-zq"} },
                                      QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-zqc"}, {"kind", "channel"},
                                                   {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"},
                                                   {"deny", QString::number(ViewChannel)} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString quietCat = f.payload.value("mappings").toObject().value("temp-zq").toString();
        const QString quiet = f.payload.value("mappings").toObject().value("temp-zqc").toString();
        owner.collect(300); owner.forget();

        // A member who may send messages but not see the channel types into it: nobody hears,
        // not even the owner showing it.
        owner.send(MAGIC_VIEWING, { {"channelId", quiet} });
        ProtocolClient b;
        QVERIFY(this->login(b, userB_, passB_, &f));
        b.collect(300); b.forget();
        b.send(MAGIC_TYPING_START, { {"channelId", quiet} });
        for (const Frame& heard : owner.collect(800))
            QVERIFY2(heard.magic != MAGIC_TYPING_INDICATOR, "a member's typing reached a channel they cannot see");

        // Nor does saying it shows the channel make it hear what is typed there.
        b.send(MAGIC_VIEWING, { {"channelId", quiet} });
        owner.send(MAGIC_TYPING_START, { {"channelId", quiet} });
        for (const Frame& heard : b.collect(800))
            QVERIFY2(heard.magic != MAGIC_TYPING_INDICATOR, "typing reached a member who cannot see the channel");

        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", quietCat} } }, &f));
    }

    void loginIsByNameAndNamesThatLookAlikeAreTaken() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        // Not by account id, in any spelling.
        for (const QString& who : { accountA_, accountA_.toLower() }) {
            ProtocolClient c;
            QString error;
            QVERIFY2(c.open(server_.port(), &error), qPrintable(error));

            c.send(MAGIC_LOGIN, { {"username", who}, {"password", passA_} });
            Frame f;
            QVERIFY(c.await(MAGIC_LOGIN_RESPONSE, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
        }

        // A name that passes for one taken is taken: 0 for o, 1 and i for l.
        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("lookalike"), &name, &pass, &id));

        QString twin = name;
        twin.replace(QLatin1Char('o'), QLatin1Char('0'));
        twin.replace(QLatin1Char('l'), QLatin1Char('1'));
        QVERIFY(twin != name);

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));

        owner.collect(300); owner.forget();
        owner.send(MAGIC_INVITE_CREATE, { {"hours", 1} });
        QVERIFY(owner.await(MAGIC_INVITE_CREATE_RESPONSE, &f));
        const QString invite = f.payload.value("code").toString();

        ProtocolClient c;
        QString error;
        QVERIFY2(c.open(server_.port(), &error), qPrintable(error));

        c.send(MAGIC_REGISTER, registration(twin, pass, invite));
        QVERIFY(c.await(MAGIC_REGISTER_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("USER_EXISTS"));

        // Nor can an account rename itself into one.
        ProtocolClient b;
        QVERIFY(this->login(b, userB_, passB_, &f));
        b.collect(300); b.forget();
        b.send(MAGIC_UPDATE, { {"username", twin} });
        QVERIFY(b.await(MAGIC_UPDATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("USER_EXISTS"));
    }

    void anAccountHasOnlySoManySessions() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("many"), &name, &pass, &id));

        // Twelve here, as the fixture sets it; the thirteenth is refused.
        std::vector<std::unique_ptr<ProtocolClient>> sessions;
        for (int i = 0; i < 12; ++i) {
            sessions.push_back(std::make_unique<ProtocolClient>());
            QVERIFY2(loginAs(*sessions.back(), name, pass), qPrintable(QStringLiteral("session %1").arg(i + 1)));
        }

        ProtocolClient one;
        Frame f;
        QVERIFY(this->login(one, name, pass, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TOO_MANY_SESSIONS"));
    }

    void everyoneMentionsAreStampedByPermission() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        // A plain member's @everyone is just a word; an administrator's pings.
        b.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("@everyone look")}, {"channelId", channelId_} });
        Frame fromBob;
        QVERIFY(a.await(MAGIC_CHAT_MESSAGE, &fromBob));
        QVERIFY(!fromBob.payload.value("message").toObject().value("mentionEveryone").toBool());

        // Bob's own echo, out of the way before Alice's message is waited for.
        b.collect(400); b.forget();

        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("@everyone look")}, {"channelId", channelId_} });
        Frame fromAlice;
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &fromAlice));
        QVERIFY(fromAlice.payload.value("message").toObject().value("mentionEveryone").toBool());
        QCOMPARE(fromAlice.payload.value("message").toObject().value("authorRole").toString(), QStringLiteral("Administrator"));
    }

    void roleMentionsAreStampedByTheRoleAndThePermission() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (channelId_.isEmpty() || ownerPass_.isEmpty()) QSKIP("channel or owner case did not run");

        ProtocolClient owner, a, b;
        Frame login, ignored;
        QVERIFY(loginOwner(owner, &login));
        owner.collect(400); owner.forget();

        // One role anybody may ping, and one only those who may ping everyone may.
        auto create = [&](const QString& name, bool mentionable) {
            owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("create")}, {"name", name},
                                            {"permissions", "0"}, {"mentionable", mentionable} });
            Frame made;
            return owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &made) && made.status == 0 ? made.payload.value("roleId").toString() : QString();
        };

        const QString open = create(QStringLiteral("Pingable"), true);
        const QString closed = create(QStringLiteral("Quiet"), false);
        QVERIFY(!open.isEmpty() && !closed.isEmpty());

        QVERIFY(this->login(a, userA_, passA_, &ignored));
        QVERIFY(this->login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        const QJsonArray named{ open, closed, QString::number(kEveryoneRoleId), QStringLiteral("999999999999"), open };
        auto stampOf = [](const Frame& f) {
            QStringList ids;
            for (const QJsonValue& v : f.payload.value("message").toObject().value("mentionRoles").toArray()) ids << v.toString();
            return ids;
        };

        // A plain member: only the mentionable role survives, once.
        b.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("roles")}, {"channelId", channelId_}, {"mentionRoles", named} });
        Frame fromBob;
        QVERIFY(a.await(MAGIC_CHAT_MESSAGE, &fromBob));
        QCOMPARE(stampOf(fromBob), QStringList{ open });
        b.collect(400); b.forget();

        // An administrator may ping every role that exists; @everyone and
        // unknown ids never count. Alice already is one here; asking again is harmless.
        QString why;
        QVERIFY2(changeRole(idA_, QStringLiteral("Administrator"), true, &why), qPrintable(why));
        a.collect(400); a.forget();
        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("roles")}, {"channelId", channelId_}, {"mentionRoles", named} });
        Frame fromAlice;
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &fromAlice));
        QCOMPARE(stampOf(fromAlice), (QStringList{ open, closed }));

        // Stored with the message: history carries the same stamp.
        b.send(MAGIC_CHANNEL_HISTORY, { {"channelId", channelId_}, {"limit", 1} });
        Frame history;
        QVERIFY(b.await(MAGIC_CHANNEL_HISTORY, &history));
        const QJsonArray page = history.payload.value("messages").toArray();
        QVERIFY(!page.isEmpty());
        QStringList stored;
        for (const QJsonValue& v : page.last().toObject().value("mentionRoles").toArray()) stored << v.toString();
        QCOMPARE(stored, (QStringList{ open, closed }));

        // Alice stays an administrator: the role cases after this one expect it.
        owner.collect(300); owner.forget();
        for (const QString& id : { open, closed }) {
            owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("delete")}, {"roleId", id} });
            Frame gone;
            QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &gone));
        }
    }

    void theOwnerMayNameAndColourItsOwnRole() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner, a;
        Frame ignored;
        QVERIFY(loginOwner(owner, &ignored));
        QVERIFY(this->login(a, userA_, passA_, &ignored));
        owner.collect(400); owner.forget();
        a.collect(400); a.forget();

        // Even an administrator cannot touch it.
        const QString ownerRole = QString::number(kOwnerRoleId);
        a.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("update")}, {"roleId", ownerRole}, {"name", QStringLiteral("Pwned")} });
        Frame f;
        QVERIFY(a.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // The owner may, but the name and colour are all that change.
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("update")}, {"roleId", ownerRole},
                                        {"name", QStringLiteral("Captain")}, {"color", 0x123456},
                                        {"permissions", QString::number(0)}, {"hoist", false} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        Frame list;
        QVERIFY(a.await(MAGIC_ROLE_LIST, &list));

        bool seen = false;
        for (const QJsonValue& v : list.payload.value("roles").toArray()) {
            const QJsonObject r = v.toObject();
            if (r.value("id").toString() != ownerRole) continue;
            seen = true;
            QCOMPARE(r.value("name").toString(), QStringLiteral("Captain"));
            QCOMPARE(r.value("color").toInt(), 0x123456);
            QCOMPARE(r.value("permissions").toString(), QString::number(kAllPermissions));
            QCOMPARE(r.value("position").toInt(), kOwnerPosition);
            QVERIFY(r.value("hoist").toBool());
        }
        QVERIFY(seen);

        // A taken name is still a taken name; then back to what it was.
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("update")}, {"roleId", ownerRole}, {"name", QStringLiteral("administrator")} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NAME_TAKEN"));

        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("update")}, {"roleId", ownerRole}, {"name", QStringLiteral("Owner")} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
    }

    void aliceIsAMemberAgain() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        QString why;
        QVERIFY2(changeRole(idA_, QStringLiteral("Administrator"), false, &why), qPrintable(why));
    }

    void invitesAreMintedByWhoeverMayCreateThem() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner;
        Frame ignored;
        QVERIFY(loginOwner(owner, &ignored));
        owner.collect(400); owner.forget();

        owner.send(MAGIC_INVITE_CREATE, { {"hours", 100000} });
        Frame f;
        QVERIFY(owner.await(MAGIC_INVITE_CREATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        owner.send(MAGIC_INVITE_CREATE, { {"hours", 2} });
        QVERIFY(owner.await(MAGIC_INVITE_CREATE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(!f.payload.value("code").toString().isEmpty());
        const QDateTime expires = QDateTime::fromString(f.payload.value("expiresAt").toString(), Qt::ISODate);
        QVERIFY(expires.isValid());
        QVERIFY(qAbs(expires.secsTo(QDateTime::currentDateTimeUtc().addSecs(2 * 3600))) < 120);
    }

    void invitesAreListedToInvitersAndRevoked() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner, other, b;
        Frame ignored;
        QVERIFY(loginOwner(owner, &ignored));
        QVERIFY(loginOwner(other, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        owner.collect(400); owner.forget();
        other.collect(400); other.forget();
        b.collect(400); b.forget();

        const auto lists = [](const QJsonArray& invites, const QString& code) {
            for (const QJsonValue& v : invites)
                if (v.toObject().value("code").toString() == code) return v.toObject();
            return QJsonObject();
        };

        // A new code reaches every inviter's list at once, with who made it.
        owner.send(MAGIC_INVITE_CREATE, { {"hours", 3} });
        Frame f;
        QVERIFY(owner.await(MAGIC_INVITE_CREATE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        const QString code = f.payload.value("code").toString();
        QVERIFY2(owner.await(MAGIC_INVITES_CHANGED, &f), "the maker's own list did not follow");

        QVERIFY2(other.await(MAGIC_INVITES_CHANGED, &f), "another inviter was not told of the new code");
        const QJsonObject shown = lists(f.payload.value("invites").toArray(), code);
        QCOMPARE(shown.value("by").toString(), ownerId_);
        QVERIFY(QDateTime::fromString(shown.value("expiresAt").toString(), Qt::ISODate).isValid());

        other.send(MAGIC_INVITE_LIST, {});
        QVERIFY(other.await(MAGIC_INVITE_LIST_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(!lists(f.payload.value("invites").toArray(), code).isEmpty());

        // A member who may not make codes neither sees nor revokes them.
        for (const Frame& seen : b.collect(800))
            QVERIFY2(seen.magic != MAGIC_INVITES_CHANGED, "a member without Create Invites was sent the codes");
        b.send(MAGIC_INVITE_LIST, {});
        QVERIFY(b.await(MAGIC_INVITE_LIST_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        b.send(MAGIC_INVITE_REVOKE, { {"code", code} });
        QVERIFY(b.await(MAGIC_INVITE_REVOKE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Revoked by another inviter: gone from the list, and only once.
        other.send(MAGIC_INVITE_REVOKE, { {"code", QStringLiteral("not a code")} });
        QVERIFY(other.await(MAGIC_INVITE_REVOKE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        owner.forget();
        other.send(MAGIC_INVITE_REVOKE, { {"code", code} });
        QVERIFY(other.await(MAGIC_INVITE_REVOKE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY2(owner.await(MAGIC_INVITES_CHANGED, &f), "the maker was not told the code was revoked");
        QVERIFY(lists(f.payload.value("invites").toArray(), code).isEmpty());

        other.send(MAGIC_INVITE_REVOKE, { {"code", code} });
        QVERIFY(other.await(MAGIC_INVITE_REVOKE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVITE_INVALID"));
    }

    // -----------------------------------------------------------------------
    // DM key material: MAGIC_DM_KEY_UPLOAD, MAGIC_PREKEY_UPLOAD,
    // MAGIC_PREKEY_COUNT, MAGIC_DM_IDENTITY_REQUEST, MAGIC_PREKEY_BUNDLE_REQUEST
    // -----------------------------------------------------------------------

    void prekeyCountArrivesAfterLogin() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));

        Frame f;
        QVERIFY2(client.await(MAGIC_PREKEY_COUNT, &f), "the server never reported the one-time prekey count");
        QVERIFY(f.payload.contains("count"));
    }

    void dmKeysUploadAndComeBack() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        const QString dhPub   = randomHexKey();
        const QString signPub = randomB64Key(crypto_sign_PUBLICKEYBYTES);

        a.send(MAGIC_DM_KEY_UPLOAD, { {"publicKey", dhPub}, {"signPublicKey", signPub} });

        // Prekeys travel as base64, as SocketManager sends them; the identity
        // key alone is hex, for historical reasons.
        QJsonArray opks;
        for (int i = 1; i <= 5; ++i)
            opks.append(QJsonObject{ {"keyId", QString::number(1000 + i)},
                                      {"publicKey", randomB64Key(crypto_scalarmult_BYTES)} });

        a.send(MAGIC_PREKEY_UPLOAD, {
            {"spk", QJsonObject{ {"keyId", QStringLiteral("42")},
                                  {"publicKey", randomB64Key(crypto_scalarmult_BYTES)},
                                  {"signature", randomB64Key(crypto_sign_BYTES)},
                                  {"createdAtMs", QString::number(QDateTime::currentMSecsSinceEpoch())} }},
            {"opks", opks}
        });

        // B asks for A's identity, which is what the client does before a DM.
        // The upload went out on A's connection and this goes out on B's, with
        // nothing ordering the two, so a first answer of NO_DM_IDENTITY only
        // means the write has not landed yet.
        Frame f;
        bool got = false;

        for (int attempt = 0; attempt < 10 && !got; ++attempt) {
            b.send(MAGIC_DM_IDENTITY_REQUEST, { {"userId", idA_} });
            QVERIFY(b.await(MAGIC_DM_IDENTITY_RESPONSE, &f));
            if (f.status == 0) { got = true; break; }
            QTest::qWait(200);
        }

        QVERIFY2(got, qPrintable(QStringLiteral("identity never became available: %1")
                                     .arg(f.payload.value("error").toString())));
        QCOMPARE(f.payload.value("dhPublicKey").toString(), dhPub);
        QCOMPARE(f.payload.value("signPublicKey").toString(), signPub);
    }

    void dmIdentityRequestRejectsAJunkUserId() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userB_, passB_, &ignored));
        client.collect(500); client.forget();

        client.send(MAGIC_DM_IDENTITY_REQUEST, { {"userId", QStringLiteral("not-a-number")} });

        Frame f;
        QVERIFY(client.await(MAGIC_DM_IDENTITY_RESPONSE, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_USER_ID"));
    }

    void prekeyBundleIsSignedByTheServer() {
        REQUIRE_SERVER();

        ProtocolClient b;
        Frame ignored;
        QVERIFY(login(b, userB_, passB_, &ignored));
        b.collect(500); b.forget();

        b.send(MAGIC_PREKEY_BUNDLE_REQUEST, { {"userId", idA_} });

        Frame f;
        QVERIFY(b.await(MAGIC_PREKEY_BUNDLE_RESPONSE, &f));
        if (f.status != 0) QSKIP("no bundle available; the key upload case did not run");

        // Without the server's signature over the bundle, a network attacker
        // could substitute keys outright. Its presence is the property.
        QVERIFY(f.payload.contains("serverSignature"));
        QVERIFY(!f.payload.value("serverSignature").toString().isEmpty());

        QVERIFY(f.payload.contains("dhPublicKey"));
        QVERIFY(f.payload.contains("signPublicKey"));

        const QJsonObject spk = f.payload.value("spk").toObject();
        QVERIFY2(!spk.isEmpty(), "the bundle carried no signed prekey");
        QVERIFY(!spk.value("publicKey").toString().isEmpty());
        QVERIFY(!spk.value("signature").toString().isEmpty());
    }

    void replacedPrekeysLeaveNoneBehind() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        const QJsonObject spk{ {"keyId", QStringLiteral("43")},
                               {"publicKey", randomB64Key(crypto_scalarmult_BYTES)},
                               {"signature", randomB64Key(crypto_sign_BYTES)},
                               {"createdAtMs", QString::number(QDateTime::currentMSecsSinceEpoch())} };
        const auto upload = [&](int from, int count, bool replace) {
            QJsonArray opks;
            for (int i = 0; i < count; ++i)
                opks.append(QJsonObject{ {"keyId", QString::number(from + i)}, {"publicKey", randomB64Key(crypto_scalarmult_BYTES)} });
            QJsonObject body{ {"spk", spk}, {"opks", opks} };
            if (replace) body["replace"] = true;
            a.send(MAGIC_PREKEY_UPLOAD, body);
        };

        // A device's keys made anew: the ones on file before are dropped, never handed out.
        upload(3001, 3, false);
        upload(4001, 2, true);

        // A's frames are handled in order: once this is answered, both uploads are in.
        a.send(MAGIC_INVITE_PAUSE_GET, {});
        Frame f;
        QVERIFY(a.await(MAGIC_INVITE_PAUSE_GET_RESPONSE, &f));

        QSet<QString> handedOut;
        for (int i = 0; i < 3; ++i) {
            b.send(MAGIC_PREKEY_BUNDLE_REQUEST, { {"userId", idA_} });
            QVERIFY(b.await(MAGIC_PREKEY_BUNDLE_RESPONSE, &f));
            QCOMPARE(f.status, quint8(0));
            const QString opk = f.payload.value("opk").toObject().value("keyId").toString();
            if (!opk.isEmpty()) handedOut.insert(opk);
        }
        QCOMPARE(handedOut, (QSet<QString>{ QStringLiteral("4001"), QStringLiteral("4002") }));
    }

    // -----------------------------------------------------------------------
    // DM session and messages: MAGIC_DM_REQUEST, _ACCEPT, _REJECT,
    // _SESSION_END, MAGIC_DM_MESSAGE_SEND / _RECEIVE / _EDIT / _DELETE
    // -----------------------------------------------------------------------

    void dmRequestAndAcceptAreRelayed() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        a.send(MAGIC_DM_REQUEST, {
            {"toUserId", idB_},
            {"ephemeralPublicKey", randomB64Key(crypto_scalarmult_BYTES)},
            {"spkKeyId", QStringLiteral("42")},
            {"ephemeral", false}
        });

        Frame req;
        QVERIFY2(b.await(MAGIC_DM_REQUEST, &req), "the DM request never reached the other side");
        QCOMPARE(req.payload.value("fromUserId").toString(), idA_);

        b.send(MAGIC_DM_REQUEST_ACCEPT, { {"toUserId", idA_} });

        Frame accept;
        QVERIFY2(a.await(MAGIC_DM_REQUEST_ACCEPT, &accept), "the acceptance never came back");
        QCOMPARE(accept.payload.value("fromUserId").toString(), idB_);
    }

    void dmMessageCarriesTheRatchetHeaderThrough() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        const QString ratchetKey = randomB64Key(crypto_scalarmult_BYTES);
        const QString timestamp  = QString::number(QDateTime::currentMSecsSinceEpoch());

        a.send(MAGIC_DM_MESSAGE_SEND, {
            {"toUserId", idB_},
            {"ciphertext", QStringLiteral("bm90IHJlYWxseSBlbmNyeXB0ZWQ=")},
            {"nonce", randomB64Key(24)},
            {"timestamp", timestamp},
            {"ratchetKey", ratchetKey},
            {"prevChain", QStringLiteral("3")},
            {"msgNum", QStringLiteral("7")}
        });

        Frame f;
        QVERIFY2(b.await(MAGIC_DM_MESSAGE_RECEIVE, &f), "the direct message was never relayed");

        // The server cannot read the message, but it has to hand every header
        // field back unchanged or the recipient cannot decrypt it.
        QCOMPARE(f.payload.value("fromUserId").toString(), idA_);
        QCOMPARE(f.payload.value("ratchetKey").toString(), ratchetKey);
        QCOMPARE(f.payload.value("prevChain").toString(), QStringLiteral("3"));
        QCOMPARE(f.payload.value("msgNum").toString(), QStringLiteral("7"));
        QCOMPARE(f.payload.value("timestamp").toString(), timestamp);
    }

    void dmReachesEverySessionOfItsRecipient() {
        REQUIRE_SERVER();

        ProtocolClient a, b1, b2;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b1, userB_, passB_, &ignored));
        QVERIFY(login(b2, userB_, passB_, &ignored));
        for (ProtocolClient* c : { &a, &b1, &b2 }) { c->collect(500); c->forget(); }

        // A request, which is held for nobody, and a message.
        a.send(MAGIC_DM_REQUEST, {
            {"toUserId", idB_},
            {"ephemeralPublicKey", randomB64Key(crypto_scalarmult_BYTES)},
            {"spkKeyId", QStringLiteral("42")},
            {"ephemeral", false}
        });
        Frame f;
        QVERIFY2(b1.await(MAGIC_DM_REQUEST, &f), "the request missed the first session");
        QVERIFY2(b2.await(MAGIC_DM_REQUEST, &f), "the request missed the second session");

        b1.send(MAGIC_DM_REQUEST_ACCEPT, { {"toUserId", idA_} });
        QVERIFY(a.await(MAGIC_DM_REQUEST_ACCEPT, &f));
        for (ProtocolClient* c : { &a, &b1, &b2 }) { c->collect(300); c->forget(); }

        a.send(MAGIC_DM_MESSAGE_SEND, {
            {"toUserId", idB_},
            {"ciphertext", QStringLiteral("bm90IHJlYWxseSBlbmNyeXB0ZWQ=")},
            {"nonce", randomB64Key(24)},
            {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())},
            {"ratchetKey", randomB64Key(crypto_scalarmult_BYTES)},
            {"prevChain", QStringLiteral("0")},
            {"msgNum", QStringLiteral("1")}
        });
        QVERIFY2(b1.await(MAGIC_DM_MESSAGE_RECEIVE, &f), "the message missed the first session");
        QVERIFY2(b2.await(MAGIC_DM_MESSAGE_RECEIVE, &f), "the message missed the second session");

        // Once each.
        int copies = 0;
        for (const Frame& fr : b2.collect(700)) copies += fr.magic == MAGIC_DM_MESSAGE_RECEIVE;
        QCOMPARE(copies, 0);
    }

    void dmMessageWithoutARatchetHeaderIsDropped() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        a.send(MAGIC_DM_MESSAGE_SEND, {
            {"toUserId", idB_},
            {"ciphertext", QStringLiteral("c29tZXRoaW5n")},
            {"nonce", randomB64Key(24)},
            {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())}
        });

        b.collect(600);
        QVERIFY2(!b.sawAny(MAGIC_DM_MESSAGE_RECEIVE),
                 "a message with no ratchet header was relayed; the recipient could never decrypt it");
    }

    void dmEditIsRelayed() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        a.send(MAGIC_DM_MESSAGE_EDIT, {
            {"toUserId", idB_},
            {"messageId", QStringLiteral("12345")},
            {"ciphertext", QStringLiteral("ZWRpdGVk")},
            {"nonce", randomB64Key(24)},
            {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())},
            {"ratchetKey", randomB64Key(crypto_scalarmult_BYTES)},
            {"prevChain", QStringLiteral("0")},
            {"msgNum", QStringLiteral("1")}
        });

        Frame edit;
        QVERIFY2(b.await(MAGIC_DM_MESSAGE_EDIT_RECEIVE, &edit), "the DM edit was never relayed");
        QCOMPARE(edit.payload.value("messageId").toString(), QStringLiteral("12345"));
        QVERIFY(!edit.payload.value("ratchetKey").toString().isEmpty());
    }

    void dmSessionEndAndRejectAreRelayed() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        // Nothing is pending, so there is nothing to reject and nothing is relayed.
        b.send(MAGIC_DM_REQUEST_REJECT, { {"toUserId", idA_} });
        Frame stray;
        QVERIFY2(!a.await(MAGIC_DM_REQUEST_REJECT, &stray, 1500), "a rejection with no request was relayed");

        a.send(MAGIC_DM_REQUEST, {
            {"toUserId", idB_},
            {"ephemeralPublicKey", randomB64Key(crypto_scalarmult_BYTES)},
            {"spkKeyId", QStringLiteral("42")},
            {"ephemeral", false}
        });
        Frame req;
        QVERIFY(b.await(MAGIC_DM_REQUEST, &req));

        b.send(MAGIC_DM_REQUEST_REJECT, { {"toUserId", idA_} });
        Frame reject;
        QVERIFY2(a.await(MAGIC_DM_REQUEST_REJECT, &reject), "rejection was never relayed");
        QCOMPARE(reject.payload.value("fromUserId").toString(), idB_);

        QVERIFY(establishDmSession(a, b, idA_, idB_));

        a.send(MAGIC_DM_SESSION_END, { {"toUserId", idB_} });
        Frame end;
        QVERIFY2(b.await(MAGIC_DM_SESSION_END, &end), "session end was never relayed");
        QCOMPARE(end.payload.value("fromUserId").toString(), idA_);
    }

    // -----------------------------------------------------------------------
    // Blocking: MAGIC_BLOCK_SET, MAGIC_BLOCKS_CHANGED, the login's "blocks",
    // and the DM guard both ways
    // -----------------------------------------------------------------------

    void blockingGuardsDirectMessagesBothWays() {
        REQUIRE_SERVER();

        ProtocolClient a1, a2, b;
        Frame f;
        QVERIFY(login(a1, userA_, passA_, &f));
        QVERIFY(login(a2, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        QVERIFY(establishDmSession(a1, b, idA_, idB_));
        a1.collect(500); a1.forget();
        a2.collect(300); a2.forget();
        b.collect(300); b.forget();

        // Lifted however the test ends, so the DM tests after it are not refused.
        struct Unblock {
            TestProtocol& t;
            ~Unblock() {
                ProtocolClient c;
                Frame g;
                if (!t.login(c, t.userA_, t.passA_, &g)) return;
                c.send(MAGIC_BLOCK_SET, { {"userId", t.idB_}, {"blocked", false} });
                c.await(MAGIC_BLOCK_SET_RESPONSE, &g);
            }
        } unblock{ *this };

        a1.send(MAGIC_BLOCK_SET, { {"userId", idB_}, {"blocked", true} });
        QVERIFY(a1.await(MAGIC_BLOCK_SET_RESPONSE, &f));
        QCOMPARE(f.status, 0);
        QCOMPARE(f.payload.value("userId").toString(), idB_);

        // Every session of the blocker hears of it; the blocked person does not.
        for (ProtocolClient* c : { &a1, &a2 }) {
            QVERIFY2(c->await(MAGIC_BLOCKS_CHANGED, &f), "a session of the blocker was not told");
            QCOMPARE(f.payload.value("userId").toString(), idB_);
            QVERIFY(f.payload.value("blocked").toBool());
            QVERIFY(f.payload.value("at").toString().toLongLong() > 0);
        }
        b.collect(300);
        QVERIFY2(!b.sawAny(MAGIC_BLOCKS_CHANGED), "the blocked person was told of the block");

        const auto dm = [](const QString& to) {
            return QJsonObject{ {"toUserId", to}, {"ciphertext", QStringLiteral("c29tZXRoaW5n")},
                                {"nonce", randomB64Key(24)}, {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())},
                                {"ratchetKey", randomB64Key(crypto_scalarmult_BYTES)},
                                {"prevChain", QStringLiteral("0")}, {"msgNum", QStringLiteral("0")} };
        };

        // The blocked person is told why; the blocker is reminded.
        b.send(MAGIC_DM_MESSAGE_SEND, dm(idA_));
        QVERIFY(b.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BLOCKED"));
        a1.send(MAGIC_DM_MESSAGE_SEND, dm(idB_));
        QVERIFY(a1.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BLOCKED_BY_YOU"));

        // Nor can either start a conversation again, or spend the other's keys.
        b.send(MAGIC_DM_REQUEST, { {"toUserId", idA_}, {"ephemeralPublicKey", randomB64Key(crypto_scalarmult_BYTES)},
                                   {"spkKeyId", QStringLiteral("42")}, {"ephemeral", false} });
        QVERIFY(b.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BLOCKED"));
        b.send(MAGIC_PREKEY_BUNDLE_REQUEST, { {"userId", idA_} });
        QVERIFY(b.await(MAGIC_PREKEY_BUNDLE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BLOCKED"));

        a1.collect(400);
        QVERIFY2(!a1.sawAny(MAGIC_DM_MESSAGE_RECEIVE) && !a1.sawAny(MAGIC_DM_REQUEST),
                 "something from the blocked person reached the blocker");

        // A new login carries the list before anything else is shown.
        ProtocolClient a3;
        QVERIFY(login(a3, userA_, passA_, &f));
        const QJsonArray blocks = f.payload.value("blocks").toArray();
        QVERIFY2(std::any_of(blocks.begin(), blocks.end(), [&](const QJsonValue& v) {
                     return v.toObject().value("userId").toString() == idB_;
                 }), "the login did not carry the block");

        // Unblocked, messages flow again.
        a1.forget(); a2.forget();
        a1.send(MAGIC_BLOCK_SET, { {"userId", idB_}, {"blocked", false} });
        QVERIFY(a1.await(MAGIC_BLOCK_SET_RESPONSE, &f));
        QCOMPARE(f.status, 0);
        QVERIFY(a2.await(MAGIC_BLOCKS_CHANGED, &f));
        QVERIFY(!f.payload.value("blocked").toBool(true));

        b.send(MAGIC_DM_MESSAGE_SEND, dm(idA_));
        QVERIFY2(a1.await(MAGIC_DM_MESSAGE_RECEIVE, &f), "a message after the unblock was not relayed");
    }

    void blockingRefusesWhatItShould() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        a.collect(400); a.forget();

        const auto refusal = [&](const QJsonObject& body) {
            a.send(MAGIC_BLOCK_SET, body);
            return a.await(MAGIC_BLOCK_SET_RESPONSE, &f) && f.status != 0 ? f.payload.value("error").toString() : QString();
        };

        QCOMPARE(refusal({ {"userId", idA_}, {"blocked", true} }), QStringLiteral("CANNOT_BLOCK_SELF"));
        QCOMPARE(refusal({ {"userId", "0"}, {"blocked", true} }), QStringLiteral("INVALID_USER_ID"));
        QCOMPARE(refusal({ {"userId", "not a number"}, {"blocked", true} }), QStringLiteral("INVALID_USER_ID"));
        QCOMPARE(refusal({ {"userId", "18446744073709551615"}, {"blocked", true} }), QStringLiteral("INVALID_USER_ID"));
        QCOMPARE(refusal({ {"userId", idB_}, {"blocked", "yes"} }), QStringLiteral("INVALID_JSON"));
        QCOMPARE(refusal({ {"userId", idB_} }), QStringLiteral("INVALID_JSON"));

        // Unblocking someone never blocked is no error and tells no session anything.
        a.forget();
        a.send(MAGIC_BLOCK_SET, { {"userId", "123456789"}, {"blocked", false} });
        QVERIFY(a.await(MAGIC_BLOCK_SET_RESPONSE, &f));
        QCOMPARE(f.status, 0);
    }

    // --- The Phase 12 frames under hostile input: blocks, the inbox, forwards ---

    void newFramesSurviveHostileInput() {
        REQUIRE_SERVER();

        // Seeded, so a failure can be run again: SYNAPSYS_FUZZ_SEED and SYNAPSYS_FUZZ_ROUNDS.
        const quint32 seed = qEnvironmentVariableIsSet("SYNAPSYS_FUZZ_SEED") ? qEnvironmentVariableIntValue("SYNAPSYS_FUZZ_SEED") : 1212;
        const int rounds = qEnvironmentVariableIsSet("SYNAPSYS_FUZZ_ROUNDS") ? qEnvironmentVariableIntValue("SYNAPSYS_FUZZ_ROUNDS") : 150;
        QRandomGenerator random(seed);

        // Any JSON value, of any type and size, nested a few levels.
        std::function<QJsonValue(int)> value = [&](int depth) -> QJsonValue {
            switch (random.bounded(depth > 3 ? 6 : 8)) {
                case 0: return QJsonValue();
                case 1: return random.bounded(2) == 0;
                case 2: {
                    static const qint64 edges[] = { 0, -1, 1, INT_MAX, INT_MIN, std::numeric_limits<qint64>::max(), -999999999999LL };
                    return double(edges[random.bounded(7)]);
                }
                case 3: return random.generateDouble() * 1e18 - 5e17;
                case 4: return QString(random.bounded(2) ? random.bounded(20000) : random.bounded(40), QChar(0x20 + random.bounded(0x2000)));
                case 5: return QString::number(random.generate64());
                case 6: {
                    QJsonArray list;
                    for (int i = random.bounded(60); i > 0; --i) list.append(value(depth + 1));
                    return list;
                }
                default: {
                    QJsonObject object;
                    for (int i = random.bounded(6); i > 0; --i) object[QString::number(random.bounded(5))] = value(depth + 1);
                    if (random.bounded(2)) object["messageId"] = value(depth + 1);
                    return object;
                }
            }
        };
        static const char* keys[] = { "userId", "blocked", "requestId", "pings", "skipChannelIds", "olderThan", "channelId",
                                      "forward", "content", "messageId", "attachments", "query", "limit", "x" };

        ProtocolClient a;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        a.collect(400); a.forget();

        // Each new way in, over and over, with whatever: never more than an error back.
        for (const quint32 magic : { quint32(MAGIC_BLOCK_SET), quint32(MAGIC_INBOX), quint32(MAGIC_CHAT_SEND) }) {
            for (int round = 0; round < rounds; ++round) {
                QJsonObject body;
                for (int i = random.bounded(8); i > 0; --i) body[QLatin1String(keys[random.bounded(14)])] = value(0);

                // Past a frame's limit the test client itself refuses to send it; the server never sees those.
                if (QJsonDocument(body).toJson(QJsonDocument::Compact).size() > 4 * 1024 * 1024) continue;
                a.send(magic, body);
                if (round % 10 == 9) a.collect(30);
            }
            a.collect(300);
            a.forget();
        }

        // The server is still there and still right: a new session logs in and is answered.
        ProtocolClient b;
        QVERIFY(login(b, userB_, passB_, &f));
        b.collect(300); b.forget();
        b.send(MAGIC_BLOCK_SET, { {"userId", "123456789"}, {"blocked", false} });
        QVERIFY(b.await(MAGIC_BLOCK_SET_RESPONSE, &f));
        QCOMPARE(f.status, 0);
    }

    // --- MAGIC_DM_MAILBOX_PREF_UPDATE, and offline delivery through the mailbox ---

    void mailboxHoldsAMessageForAnOfflineUser() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();

        // The mailbox only holds messages for an accepted session.
        QVERIFY(establishDmSession(a, b, idA_, idB_));

        b.send(MAGIC_DM_MAILBOX_PREF_UPDATE, { {"enabled", true} });
        b.collect(300);
        b.close();

        const QString ratchetKey = randomB64Key(crypto_scalarmult_BYTES);
        a.send(MAGIC_DM_MESSAGE_SEND, {
            {"toUserId", idB_},
            {"ciphertext", QStringLiteral("bWFpbGJveGVk")},
            {"nonce", randomB64Key(24)},
            {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())},
            {"ratchetKey", ratchetKey},
            {"prevChain", QStringLiteral("0")},
            {"msgNum", QStringLiteral("0")}
        });
        a.collect(400);

        // B comes back and the message is delivered on login, header intact.
        ProtocolClient bAgain;
        QVERIFY(login(bAgain, userB_, passB_, &ignored));

        Frame f;
        QVERIFY2(bAgain.await(MAGIC_DM_MESSAGE_RECEIVE, &f), "the mailboxed message was never delivered");
        QCOMPARE(f.payload.value("ratchetKey").toString(), ratchetKey);
    }

    // --- Transport: a bad peer is disconnected, never tolerated ---

    // -----------------------------------------------------------------------
    // Attachments: MAGIC_ATTACH_BEGIN / _CHUNK / _FETCH / _RELEASE, and
    // MAGIC_CHAT_SEND naming them
    // -----------------------------------------------------------------------

    void aChannelFileIsTheUploadersUntilAMessageNamesIt() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        // Three chunks, the last one short.
        const QByteArray blob = randomBlob(2 * 256 * 1024 + 1000);
        QString error;
        const QString id = uploadBlob(a, blob, QString(), &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));
        QCOMPARE(id.size(), 32);

        QCOMPARE(fetchBlob(a, id, &error), blob);
        QVERIFY(fetchBlob(b, id, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("NOT_FOUND"));

        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("<img:...>look")}, {"channelId", channelId_},
                                  {"attachments", QJsonArray{ id }} });
        Frame relayed;
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &relayed));
        const QString messageId = relayed.payload.value("message").toObject().value("id").toString();
        QCOMPARE(fetchBlob(b, id, &error), blob);

        // Named once; a second message cannot claim it too, and nobody else ever could.
        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("again")}, {"channelId", channelId_},
                                  {"attachments", QJsonArray{ id }} });
        Frame refused;
        QVERIFY(a.await(MAGIC_ERROR, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("ATTACHMENT_INVALID"));

        // Deleting the message takes the file with it.
        a.send(MAGIC_MSG_DELETE, { {"messageId", messageId}, {"channelId", channelId_} });
        QVERIFY(b.await(MAGIC_MSG_DELETE_BROADCAST, &ignored));
        QVERIFY(fetchBlob(b, id, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("NOT_FOUND"));
    }

    void aMessageCannotNameSomebodyElsesUpload() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        QString error;
        const QString id = uploadBlob(a, randomBlob(1000), QString(), &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));

        for (const QJsonArray& named : { QJsonArray{ id }, QJsonArray{ QStringLiteral("not an id") },
                                         QJsonArray{ QString(32, QLatin1Char('0')) } }) {
            b.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("mine now")}, {"channelId", channelId_},
                                      {"attachments", named} });
            Frame f;
            QVERIFY(b.await(MAGIC_ERROR, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ATTACHMENT_INVALID"));
        }

        // Its uploader can still take it back before sending.
        a.send(MAGIC_ATTACH_RELEASE, { {"attachmentId", id} });
        a.collect(200);
        QVERIFY(fetchBlob(a, id, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("NOT_FOUND"));
    }

    void uploadsThatBreakTheRulesAreRefused() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        a.collect(400); a.forget();

        // 25 MB unless the .env says otherwise, with room for what encryption adds.
        a.send(MAGIC_ATTACH_BEGIN, { {"ref", "big"}, {"size", 26 * 1024 * 1024}, {"scope", "channel"} });
        Frame f;
        QVERIFY(a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ATTACHMENT_TOO_LARGE"));
        QCOMPARE(f.payload.value("ref").toString(), QStringLiteral("big"));

        a.send(MAGIC_ATTACH_BEGIN, { {"ref", "full"}, {"size", 25 * 1024 * 1024 + 20000}, {"scope", "channel"} });
        QVERIFY(a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        a.send(MAGIC_ATTACH_RELEASE, { {"attachmentId", f.payload.value("attachmentId").toString()} });

        a.send(MAGIC_ATTACH_BEGIN, { {"ref", "odd"}, {"size", 10}, {"scope", "everywhere"} });
        QVERIFY(a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // A chunk of the wrong size ends the upload.
        a.send(MAGIC_ATTACH_BEGIN, { {"ref", "r"}, {"size", 5000}, {"scope", "channel"} });
        QVERIFY(a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
        const QString id = f.payload.value("attachmentId").toString();
        a.send(MAGIC_ATTACH_CHUNK, { {"attachmentId", id}, {"index", 0},
                                      {"data", QString::fromLatin1(randomBlob(4000).toBase64())} });
        QVERIFY(a.await(MAGIC_ATTACH_CHUNK_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BAD_CHUNK"));

        a.send(MAGIC_ATTACH_CHUNK, { {"attachmentId", id}, {"index", 0},
                                      {"data", QString::fromLatin1(randomBlob(5000).toBase64())} });
        QVERIFY(a.await(MAGIC_ATTACH_CHUNK_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_FOUND"));

        // A DM file needs an accepted session with its recipient.
        a.send(MAGIC_ATTACH_BEGIN, { {"ref", "dm"}, {"size", 10}, {"scope", "dm"}, {"toUserId", "123456789"} });
        QVERIFY(a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NO_DM_SESSION"));

        a.send(MAGIC_ATTACH_FETCH, { {"attachmentId", "../../etc/passwd"}, {"index", 0} });
        QVERIFY(a.await(MAGIC_ATTACH_FETCH_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_FOUND"));
    }

    void aSealedFileGoesThroughTheServerAndOpensOnTheOtherSide() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        // Sealed the way the client seals a file: segments that do not line
        // up with the server's chunks, which it must not care about.
        const QByteArray file = randomBlob(3 * 256 * 1024 + 12345);
        const QByteArray key = synapsys::crypto::FileCrypto::newKey();

        QBuffer in;
        in.setData(file);
        in.open(QIODevice::ReadOnly);
        QBuffer sealed;
        sealed.open(QIODevice::WriteOnly);

        QVERIFY(synapsys::crypto::FileCrypto::seal(in, file.size(), sealed, key));

        QString error;
        const QString id = uploadBlob(a, sealed.data(), QString(), &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));

        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("a file")}, {"channelId", channelId_},
                                  {"attachments", QJsonArray{ id }} });
        Frame relayed;
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &relayed));

        const QByteArray fetched = fetchBlob(b, id, &error);
        QCOMPARE(fetched, sealed.data());

        QBuffer back;
        back.setData(fetched);
        back.open(QIODevice::ReadOnly);
        QBuffer opened;
        opened.open(QIODevice::WriteOnly);

        QVERIFY(synapsys::crypto::FileCrypto::open(back, opened, key));
        QCOMPARE(opened.data(), file);
    }

    void loginSaysHowLargeAFileMayBe() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        QCOMPARE(f.payload.value("attachmentMaxBytes").toInteger(), qint64(25) * 1024 * 1024);
    }

    void anUploadIsStoredAsItArrivesAndFetchableOnlyWhole() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        a.collect(400); a.forget();

        const QByteArray blob = randomBlob(2 * 256 * 1024 + 77);
        a.send(MAGIC_ATTACH_BEGIN, { {"ref", "s"}, {"size", blob.size()}, {"scope", "channel"} });
        QVERIFY(a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
        const QString id = f.payload.value("attachmentId").toString();
        const int chunk = f.payload.value("chunkSize").toInt();

        auto send = [&](int i) {
            a.send(MAGIC_ATTACH_CHUNK, { {"attachmentId", id}, {"index", i},
                                          {"data", QString::fromLatin1(blob.mid(qsizetype(i) * chunk, chunk).toBase64())} });
            return a.await(MAGIC_ATTACH_CHUNK_RESPONSE, &f) && f.status == 0;
        };

        // The first chunk is in the database already, and still nothing can be fetched.
        QVERIFY(send(0));
        const QString chunksOf = QStringLiteral("{attachmentId: '%1'}").arg(id);
        QCOMPARE(server_.mongoCount("attachment_chunks", chunksOf), 1);
        QCOMPARE(server_.mongoCount("attachments", QStringLiteral("{_id: '%1'}").arg(id)), 0);
        QString error;
        QVERIFY(fetchBlob(a, id, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("NOT_FOUND"));

        QVERIFY(send(1));
        QVERIFY(send(2));
        QVERIFY(f.payload.value("stored").toBool());
        QCOMPARE(fetchBlob(a, id, &error), blob);

        a.send(MAGIC_ATTACH_RELEASE, { {"attachmentId", id} });
        a.collect(200);
        QCOMPARE(server_.mongoCount("attachment_chunks", chunksOf), 0);

        // An upload given up halfway leaves nothing behind.
        a.send(MAGIC_ATTACH_BEGIN, { {"ref", "t"}, {"size", blob.size()}, {"scope", "channel"} });
        QVERIFY(a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
        const QString halfway = f.payload.value("attachmentId").toString();
        a.send(MAGIC_ATTACH_CHUNK, { {"attachmentId", halfway}, {"index", 0},
                                      {"data", QString::fromLatin1(blob.left(chunk).toBase64())} });
        QVERIFY(a.await(MAGIC_ATTACH_CHUNK_RESPONSE, &f));
        const QString halfwayChunks = QStringLiteral("{attachmentId: '%1'}").arg(halfway);
        QCOMPARE(server_.mongoCount("attachment_chunks", halfwayChunks), 1);

        a.send(MAGIC_ATTACH_RELEASE, { {"attachmentId", halfway} });
        a.collect(200);
        QCOMPARE(server_.mongoCount("attachment_chunks", halfwayChunks), 0);

        // And so does one whose connection goes.
        {
            ProtocolClient gone;
            QVERIFY(login(gone, userA_, passA_, &f));
            gone.collect(300); gone.forget();

            gone.send(MAGIC_ATTACH_BEGIN, { {"ref", "u"}, {"size", blob.size()}, {"scope", "channel"} });
            QVERIFY(gone.await(MAGIC_ATTACH_BEGIN_RESPONSE, &f));
            const QString dropped = f.payload.value("attachmentId").toString();

            gone.send(MAGIC_ATTACH_CHUNK, { {"attachmentId", dropped}, {"index", 0},
                                             {"data", QString::fromLatin1(blob.left(chunk).toBase64())} });
            QVERIFY(gone.await(MAGIC_ATTACH_CHUNK_RESPONSE, &f));

            gone.close();
            const QString droppedChunks = QStringLiteral("{attachmentId: '%1'}").arg(dropped);
            QTRY_COMPARE_WITH_TIMEOUT(server_.mongoCount("attachment_chunks", droppedChunks), 0, 5000);
        }
    }

    void aDmFileIsOnlyForItsRecipientAndGoesOnceCollected() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(500); a.forget();
        b.collect(500); b.forget();
        QVERIFY(establishDmSession(a, b, idA_, idB_));

        const QByteArray blob = randomBlob(300 * 1024);
        QString error;
        const QString id = uploadBlob(a, blob, idB_, &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));

        // Not even its sender can fetch it: it holds its own copy.
        QVERIFY(fetchBlob(a, id, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("NOT_FOUND"));
        QCOMPARE(fetchBlob(b, id, &error), blob);

        // A DM file is never named by a channel message.
        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("leak")}, {"channelId", channelId_},
                                  {"attachments", QJsonArray{ id }} });
        Frame refused;
        QVERIFY(a.await(MAGIC_ERROR, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("ATTACHMENT_INVALID"));

        b.send(MAGIC_ATTACH_RELEASE, { {"attachmentId", id} });
        b.collect(200);
        QVERIFY(fetchBlob(b, id, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("NOT_FOUND"));
    }

    // -----------------------------------------------------------------------
    // GIF search: MAGIC_GIF_SEARCH / MAGIC_GIF_MEDIA, against FakeKlipy
    // -----------------------------------------------------------------------

    void gifSearchGoesThroughTheServer() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        a.collect(400); a.forget();

        a.send(MAGIC_GIF_SEARCH, { {"ref", "s1"}, {"q", "cat"}, {"page", 1} });
        Frame f;
        QVERIFY(a.await(MAGIC_GIF_SEARCH_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("ref").toString(), QStringLiteral("s1"));
        QVERIFY(f.payload.value("hasNext").toBool());

        // The sponsored item and the one hosted elsewhere are gone.
        const QJsonArray results = f.payload.value("results").toArray();
        QCOMPARE(results.size(), 2);
        QCOMPARE(results[0].toObject().value("id").toString(), QStringLiteral("cat-one"));
        QCOMPARE(results[0].toObject().value("width").toInt(), 320);
        QCOMPARE(results[0].toObject().value("previewWidth").toInt(), 160);

        const QStringList asked = klipy_.requests();
        QVERIFY(std::any_of(asked.begin(), asked.end(), [](const QString& r) {
            return r.contains("/gifs/search") && r.contains("q=cat") && r.contains("content_filter=medium")
                && !r.contains("customer_id");
        }));

        // A second time is served from the server's cache.
        a.send(MAGIC_GIF_SEARCH, { {"ref", "s2"}, {"q", "cat"}, {"page", 1} });
        QVERIFY(a.await(MAGIC_GIF_SEARCH_RESPONSE, &f));
        QCOMPARE(f.payload.value("results").toArray().size(), 2);
        QCOMPARE(klipy_.requests().size(), asked.size());

        a.send(MAGIC_GIF_SEARCH, { {"ref", "t"}, {"q", ""}, {"page", 1} });
        QVERIFY(a.await(MAGIC_GIF_SEARCH_RESPONSE, &f));
        QCOMPARE(f.payload.value("results").toArray()[0].toObject().value("id").toString(), QStringLiteral("trending-one"));
    }

    void gifFilesComeOnlyFromWhatTheProviderListed() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        a.collect(400); a.forget();
        a.send(MAGIC_GIF_SEARCH, { {"ref", "s"}, {"q", "dog"}, {"page", 1} });
        QVERIFY(a.await(MAGIC_GIF_SEARCH_RESPONSE, &ignored));

        a.send(MAGIC_GIF_MEDIA, { {"ids", QJsonArray{ "dog-one", "dog-two", "elsewhere", "https://example.com/x.gif" }}, {"full", false} });
        QHash<QString, Frame> byId;
        for (int i = 0; i < 4; ++i) {
            Frame f;
            QVERIFY(a.await(MAGIC_GIF_MEDIA_RESPONSE, &f));
            byId.insert(f.payload.value("id").toString(), f);
        }

        QCOMPARE(QByteArray::fromBase64(byId["dog-one"].payload.value("data").toString().toLatin1()), FakeKlipy::gif("dog-one-sm.gif"));
        QCOMPARE(QByteArray::fromBase64(byId["dog-two"].payload.value("data").toString().toLatin1()), FakeKlipy::gif("dog-two-sm.gif"));
        QCOMPARE(byId["elsewhere"].payload.value("error").toString(), QStringLiteral("NOT_FOUND"));
        QCOMPARE(byId["https://example.com/x.gif"].payload.value("error").toString(), QStringLiteral("NOT_FOUND"));

        a.send(MAGIC_GIF_MEDIA, { {"ids", QJsonArray{ "dog-one" }}, {"full", true} });
        Frame full;
        QVERIFY(a.await(MAGIC_GIF_MEDIA_RESPONSE, &full));
        QCOMPARE(full.status, quint8(0));
        QCOMPARE(QByteArray::fromBase64(full.payload.value("data").toString().toLatin1()), FakeKlipy::gif("dog-one-md.gif"));

        for (const QString& r : klipy_.requests()) QVERIFY2(!r.contains("elsewhere"), qPrintable(r));
    }

    void aReplayedFrameEndsTheConnection() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userB_, passB_, &ignored));
        client.collect(400); client.forget();

        client.send(MAGIC_TYPING_START, { {"channelId", channelId_.isEmpty() ? QStringLiteral("1") : channelId_} });
        client.collect(200); client.forget();

        // Byte for byte the frame the server just accepted. Its sequence
        // number has been used, so the server must refuse it and hang up.
        client.sendRaw(client.lastSent());
        QVERIFY2(client.awaitDisconnect(), "a replayed frame was tolerated");
    }

    void aTamperedHeaderEndsTheConnection() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userB_, passB_, &ignored));
        client.collect(400); client.forget();

        // A frame the server has not seen yet, with one header byte changed.
        // The sealed body is intact; the header is what the tag has to cover.
        QByteArray frame = client.layerSealForTest(MAGIC_TYPING_STOP,
            QJsonDocument(QJsonObject{ {"channelId", QStringLiteral("1")} }).toJson(QJsonDocument::Compact));
        frame[0] = static_cast<char>(frame[0] ^ 0x10);   // MAGIC_TYPING_STOP -> a different magic
        client.sendRaw(frame);
        QVERIFY2(client.awaitDisconnect(), "a frame with a relabelled header was tolerated");
    }

    void anUnsealedFrameEndsTheConnection() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userB_, passB_, &ignored));
        client.collect(400); client.forget();

        synapsys::network::SecureRequest plain;
        plain.header.magic  = MAGIC_TYPING_START;
        plain.header.status = 0;
        plain.header.flags  = LAYER_NONE;
        plain.body = QByteArrayLiteral("{\"channelId\":\"1\"}");
        client.sendRaw(plain.serialize());
        QVERIFY2(client.awaitDisconnect(), "a frame that was never sealed was tolerated");
    }

    void anImpossibleBodySizeEndsTheConnection() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userB_, passB_, &ignored));
        client.collect(400); client.forget();

        // 0x80000000 is INT_MIN once cast to int, which used to walk the parser
        // backwards off the front of its buffer.
        QByteArray header(synapsys::network::SecureRequest::kHeaderSize, '\0');
        qToBigEndian<quint32>(0x80000000u, reinterpret_cast<uchar*>(header.data()));
        header.append(QByteArray(AEAD_NONCE_SIZE, 0));
        client.sendRaw(header);
        QVERIFY2(client.awaitDisconnect(), "a frame declaring a 2 GiB body was tolerated");
    }

    void junkBeforeTheHandshakeEndsTheConnection() {
        REQUIRE_SERVER();

        // Eight kilobytes of not-a-handshake. The pre-handshake buffer is a few
        // kilobytes, not the ten megabytes the frame buffer allows after login.
        QTcpSocket raw;
        raw.connectToHost(QHostAddress::LocalHost, server_.port());
        QVERIFY(raw.waitForConnected(5000));
        raw.write(QByteArray(8 * 1024, 'x'));
        raw.flush();

        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 5000 && raw.state() == QAbstractSocket::ConnectedState)
            raw.waitForReadyRead(100);
        QVERIFY2(raw.state() != QAbstractSocket::ConnectedState, "junk before the handshake was buffered rather than refused");
    }

    void theOwnerProvisionsRecoveryAfterThePasswordChange() {
        REQUIRE_SERVER();

        // The server made the account without a seed phrase or backup codes;
        // the client supplies both once it holds a password of its own.
        ProtocolClient owner;
        Frame login;
        QVERIFY(loginOwner(owner, &login));
        QCOMPARE(login.status, quint8(0));
        const QString accountId = login.payload.value("user").toObject().value("accountId").toString();
        QVERIFY2(!accountId.isEmpty(), "no account id in the owner's login response");
        owner.collect(300); owner.forget();

        QByteArray pub(crypto_sign_PUBLICKEYBYTES, '\0'), priv(crypto_sign_SECRETKEYBYTES, '\0');
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(priv.data()));
        QByteArray salt(crypto_pwhash_SALTBYTES, '\0');
        randombytes_buf(salt.data(), static_cast<size_t>(salt.size()));
        const QString keyHex  = QString::fromLatin1(pub.toHex());
        const QString saltHex = QString::fromLatin1(salt.toHex());

        // A session alone is not enough: the password has to come with it.
        owner.send(MAGIC_RECOVERY_PROVISION, { {"current", sha256Hex("not it")}, {"recoveryKey", keyHex}, {"recoverySalt", saltHex},
                                               {"verifiers", verifierSet()} });
        Frame refused;
        QVERIFY(owner.await(MAGIC_RECOVERY_PROVISION_RESPONSE, &refused));
        QVERIFY(refused.status != 0);
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("WRONG_PASSWORD"));

        // The phrase and the codes are one set: without the codes' verifiers, neither.
        owner.send(MAGIC_RECOVERY_PROVISION, { {"current", ownerPass_}, {"recoveryKey", keyHex}, {"recoverySalt", saltHex} });
        QVERIFY(owner.await(MAGIC_RECOVERY_PROVISION_RESPONSE, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        owner.send(MAGIC_RECOVERY_PROVISION, { {"current", ownerPass_}, {"recoveryKey", keyHex}, {"recoverySalt", saltHex},
                                               {"verifiers", verifierSet()} });
        Frame issued;
        QVERIFY(owner.await(MAGIC_RECOVERY_PROVISION_RESPONSE, &issued));
        QCOMPARE(issued.status, quint8(0));
        QVERIFY2(!issued.payload.contains("backupCodes"), "the server answered with backup codes it should never have had");

        // The key answers a recovery challenge, and the password it sets logs in.
        ProtocolClient recover;
        QString error;
        QVERIFY2(recover.open(server_.port(), &error), qPrintable(error));

        recover.send(MAGIC_RECOVERY_REQUEST, { {"accountId", accountId} });
        Frame challenge;
        QVERIFY(recover.await(MAGIC_RECOVERY_CHALLENGE, &challenge));
        QCOMPARE(challenge.payload.value("salt").toString(), saltHex);

        auto sign = [&priv](const QByteArray& message) {
            QByteArray signature(crypto_sign_BYTES, '\0');
            crypto_sign_detached(reinterpret_cast<unsigned char*>(signature.data()), nullptr,
                                 reinterpret_cast<const unsigned char*>(message.constData()),
                                 static_cast<unsigned long long>(message.size()),
                                 reinterpret_cast<const unsigned char*>(priv.constData()));
            return QString::fromLatin1(signature.toHex());
        };

        auto freshChallenge = [&recover, &accountId]() {
            recover.send(MAGIC_RECOVERY_REQUEST, { {"accountId", accountId} });
            Frame f;
            if (!recover.await(MAGIC_RECOVERY_CHALLENGE, &f)) return QByteArray();
            return QByteArray::fromHex(f.payload.value("challenge").toString().toLatin1());
        };

        const QString newSalt = synapsys::auth::newLoginSalt();
        const QString newCredential = sha256Hex("owner-recovered");
        Frame recovered;

        // The bare challenge, as it was signed before, is refused: what the
        // key signs names this server, the account and what is being set,
        // so a signature over anything else is good for nothing here.
        const QByteArray bare = QByteArray::fromHex(challenge.payload.value("challenge").toString().toLatin1());
        recover.send(MAGIC_RECOVERY_VERIFY, { {"accountId", accountId}, {"signature", sign(bare)},
                                              {"newPassword", newCredential}, {"newSalt", newSalt} });
        QVERIFY(recover.await(MAGIC_RECOVERY_RESPONSE, &recovered));
        QCOMPARE(recovered.payload.value("error").toString(), QStringLiteral("INVALID_SIGNATURE"));

        // Signed for one credential, sent with another.
        QByteArray c = freshChallenge();
        QCOMPARE(c.size(), 32);

        recover.send(MAGIC_RECOVERY_VERIFY, {
            {"accountId", accountId},
            {"signature", sign(synapsys::auth::recoveryMessage(recover.serverIdentityKey(), accountId, c, newSalt, newCredential))},
            {"newPassword", sha256Hex("somebody else's")}, {"newSalt", newSalt} });
        QVERIFY(recover.await(MAGIC_RECOVERY_RESPONSE, &recovered));
        QCOMPARE(recovered.payload.value("error").toString(), QStringLiteral("INVALID_SIGNATURE"));

        c = freshChallenge();
        recover.send(MAGIC_RECOVERY_VERIFY, {
            {"accountId", accountId},
            {"signature", sign(synapsys::auth::recoveryMessage(recover.serverIdentityKey(), accountId, c, newSalt, newCredential))},
            {"newPassword", newCredential}, {"newSalt", newSalt} });
        QVERIFY(recover.await(MAGIC_RECOVERY_RESPONSE, &recovered));
        QCOMPARE(recovered.status, quint8(0));

        // The salt the client chose is the account's now.
        ProtocolClient again;
        QString err;
        QVERIFY2(again.open(server_.port(), &err), qPrintable(err));
        QCOMPARE(loginSaltOf(again, QStringLiteral("admin")), newSalt);

        ProtocolClient relog;
        Frame relogin;
        QVERIFY(this->login(relog, QStringLiteral("admin"), newCredential, &relogin));
        QCOMPARE(relogin.status, quint8(0));

        ownerPass_ = newCredential;
    }

    void dmMessageWithoutAnAcceptedSessionIsRefused() {
        REQUIRE_SERVER();
        if (idA_.isEmpty()) QSKIP("registration case did not run");

        ProtocolClient b;
        Frame ignored;
        QVERIFY(login(b, userB_, passB_, &ignored));
        b.collect(400); b.forget();

        // Earlier cases left an accepted session behind; end it first.
        b.send(MAGIC_DM_SESSION_END, { {"toUserId", idA_} });
        b.collect(400); b.forget();

        // Nobody asked, nobody accepted: the server must not carry this.
        b.send(MAGIC_DM_MESSAGE_SEND, {
            {"toUserId", idA_}, {"ciphertext", QStringLiteral("AAAA")}, {"nonce", QStringLiteral("AAAA")},
            {"timestamp", QStringLiteral("1")}, {"ratchetKey", QStringLiteral("AAAA")},
            {"prevChain", QStringLiteral("0")}, {"msgNum", QStringLiteral("0")}
        });

        Frame f;
        QVERIFY2(b.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &f), "no answer to a DM outside any session");
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NO_DM_SESSION"));
    }

    void recoveryChallengeCarriesASalt() {
        REQUIRE_SERVER();
        if (accountA_.isEmpty()) QSKIP("registration case did not run");

        static const QRegularExpression hex32(QStringLiteral("\\A[0-9a-f]{32}\\z"));

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(MAGIC_RECOVERY_REQUEST, { {"accountId", accountA_} });
        Frame real;
        QVERIFY(client.await(MAGIC_RECOVERY_CHALLENGE, &real));
        QVERIFY2(hex32.match(real.payload.value("salt").toString()).hasMatch(), "no salt with the challenge");

        // An account that does not exist gets a challenge and a salt too, and
        // the same salt each time, so the endpoint does not say which ids are real.
        const QString nobody = QStringLiteral("00000000000000000000000000000BAD");
        client.send(MAGIC_RECOVERY_REQUEST, { {"accountId", nobody} });
        Frame fake1;
        QVERIFY(client.await(MAGIC_RECOVERY_CHALLENGE, &fake1));

        client.send(MAGIC_RECOVERY_REQUEST, { {"accountId", nobody} });
        Frame fake2;
        QVERIFY(client.await(MAGIC_RECOVERY_CHALLENGE, &fake2));

        QVERIFY(hex32.match(fake1.payload.value("salt").toString()).hasMatch());
        QCOMPARE(fake1.payload.value("salt").toString(), fake2.payload.value("salt").toString());
        QVERIFY(fake1.payload.value("salt").toString() != real.payload.value("salt").toString());
    }

    // --- Input policy ---

    void aMessageTheClientsCannotDecodeIsRefused() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        a.collect(400); a.forget();

        // One code point cannot be a channel ciphertext, and every client that
        // received it used to terminate on it.
        a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("a")}, {"channelId", channelId_} });

        Frame f;
        QVERIFY2(a.await(MAGIC_ERROR, &f), "a one-character message was accepted");
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CONTENT_INVALID"));
    }

    void registrationRefusesUsernamesOutsideThePolicy() {
        REQUIRE_SERVER();

        const QStringList bad = {
            QStringLiteral("ab"),                                   // too short
            QStringLiteral("has space"),
            QStringLiteral("trailing."),
            QStringLiteral("0123456789ABCDEF0123456789ABCDEF"),     // the shape of an account id
            QString(33, QLatin1Char('x')),                          // too long
        };

        for (const QString& name : bad) {
            ProtocolClient client;
            QString error;
            QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

            client.send(MAGIC_REGISTER, registration(name, sha256Hex("pw"), server_.inviteCode(20)));
            Frame f;
            QVERIFY(client.await(MAGIC_REGISTER_RESPONSE, &f));
            QVERIFY2(f.status != 0, qPrintable(QStringLiteral("accepted '%1'").arg(name)));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_USERNAME"));
        }
    }

    // --- MAGIC_BACKUP_REGENERATE / _RESPONSE ---

    void backupCodesCanBeRegenerated() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(500); client.forget();

        // The codes are made by the client; what it sends is their
        // verifiers, a full set of distinct ones, or nothing changes.
        client.send(MAGIC_BACKUP_REGENERATE, {});
        Frame refused;
        QVERIFY(client.await(MAGIC_BACKUP_REGENERATE_RESPONSE, &refused));
        QVERIFY(refused.status != 0);
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        QJsonArray seven = verifierSet();
        seven.removeLast();
        client.send(MAGIC_BACKUP_REGENERATE, { {"current", passA_}, {"verifiers", seven} });
        QVERIFY(client.await(MAGIC_BACKUP_REGENERATE_RESPONSE, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        QJsonArray oneEightTimes;
        const QString one = randomHex64();
        for (int i = 0; i < synapsys::auth::kBackupCodeCount; ++i) oneEightTimes.append(one);
        client.send(MAGIC_BACKUP_REGENERATE, { {"current", passA_}, {"verifiers", oneEightTimes} });
        QVERIFY(client.await(MAGIC_BACKUP_REGENERATE_RESPONSE, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        // A backup code is a password, so a session alone does not get new
        // ones: the current password has to come with the request.
        client.send(MAGIC_BACKUP_REGENERATE, { {"current", sha256Hex("not it either")}, {"verifiers", verifierSet()} });
        QVERIFY(client.await(MAGIC_BACKUP_REGENERATE_RESPONSE, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("WRONG_PASSWORD"));

        QStringList fresh;
        client.send(MAGIC_BACKUP_REGENERATE, { {"current", passA_}, {"verifiers", verifierSet(&fresh)} });

        Frame f;
        QVERIFY(client.await(MAGIC_BACKUP_REGENERATE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY2(!f.payload.contains("backupCodes"), "the server answered with backup codes it should never have had");
        verifiersA_ = fresh;
    }

    void regeneratingBackupCodesRequiresALogin() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(MAGIC_BACKUP_REGENERATE, {});

        // Not one of the requests a connection may make before logging in,
        // so the connection ends rather than being answered.
        QVERIFY2(client.awaitDisconnect(3000), "an unauthenticated request kept the connection");
        QVERIFY2(!client.sawAny(MAGIC_BACKUP_REGENERATE_RESPONSE), "an unauthenticated request was answered");
    }

    // --- MAGIC_BACKUP_RECOVERY / MAGIC_RECOVERY_REQUEST / _VERIFY ---

    void backupRecoveryRefusesAWrongCode() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        // A verifier of a code it does not have.
        client.send(MAGIC_BACKUP_RECOVERY, {
            {"accountId", accountA_},
            {"verifier", randomHex64()},
            {"newPassword", sha256Hex("something new")},
            {"newSalt", synapsys::auth::newLoginSalt()}
        });

        Frame f;
        QVERIFY(client.await(MAGIC_BACKUP_RECOVERY_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_CODE"));
    }

    void aBackupCodeIsSpentOnceByItsVerifierAndSetsTheSaltSent() {
        REQUIRE_SERVER();

        QString name, pass, id, accountId;
        QStringList verifiers;
        QVERIFY(registerThrowaway(QStringLiteral("coded"), &name, &pass, &id, &verifiers, nullptr, &accountId));
        QCOMPARE(verifiers.size(), synapsys::auth::kBackupCodeCount);

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));
        const QString newSalt = synapsys::auth::newLoginSalt();
        const QString newCredential = sha256Hex(name + QStringLiteral(" recovered"));
        Frame f;

        // The salt the new credential was derived with comes with it, or nothing changes.
        client.send(MAGIC_BACKUP_RECOVERY, { {"accountId", accountId}, {"verifier", verifiers.at(3)},
                                             {"newPassword", newCredential} });
        QVERIFY(client.await(MAGIC_BACKUP_RECOVERY_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        client.send(MAGIC_BACKUP_RECOVERY, { {"accountId", accountId}, {"verifier", verifiers.at(3)},
                                             {"newPassword", newCredential}, {"newSalt", newSalt} });
        QVERIFY(client.await(MAGIC_BACKUP_RECOVERY_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        // Spent.
        client.send(MAGIC_BACKUP_RECOVERY, { {"accountId", accountId}, {"verifier", verifiers.at(3)},
                                             {"newPassword", sha256Hex("again")}, {"newSalt", newSalt} });
        QVERIFY(client.await(MAGIC_BACKUP_RECOVERY_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_CODE"));

        // What is stored is a hash of each verifier, not the verifier.
        QString why;
        const auto rows = server_.query(QStringLiteral("SELECT backup_codes, login_salt FROM users WHERE user_id = %1").arg(id.toULongLong()), &why);
        QVERIFY2(rows.size() == 1, qPrintable(why));
        const QString stored = rows.first().at(0).toString();
        for (const QString& v : verifiers) QVERIFY2(!stored.contains(v), "a verifier is stored as it was sent");
        // And a recovery voids every other way back in: whoever forced it may have set them up.
        QCOMPARE(QJsonDocument::fromJson(stored.toUtf8()).array().size(), 0);
        QCOMPARE(rows.first().at(1).toString(), newSalt);
        const auto key = server_.query(QStringLiteral("SELECT recovery_public_key IS NULL FROM users WHERE user_id = %1").arg(id.toULongLong()), &why);
        QVERIFY2(key.size() == 1 && key.first().at(0).toInt() == 1, qPrintable(why));

        // The account logs in with what it was given, under the salt it was given.
        ProtocolClient again;
        QVERIFY2(again.open(server_.port(), &error), qPrintable(error));
        QCOMPARE(loginSaltOf(again, name), newSalt);
        ProtocolClient relog;
        QVERIFY(login(relog, name, newCredential, &f));
        QCOMPARE(f.status, quint8(0));

        // Told it has none, so the app makes new ones.
        QVERIFY(f.payload.value("recoveryUnset").toBool());
    }

    void theLoginSaltSaysNothingOfWhetherAnAccountExists() {
        REQUIRE_SERVER();
        QVERIFY2(!saltA_.isEmpty(), "registration case must run first");

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        // An account's own salt, the one it registered with, however the name is spelt.
        QCOMPARE(loginSaltOf(client, userA_), saltA_);
        QCOMPARE(loginSaltOf(client, userA_.toUpper()), saltA_);

        // A name nobody has gets one too, the same each time, and unlike another's.
        const QString nobody = QStringLiteral("nobody%1").arg(QDateTime::currentMSecsSinceEpoch());
        const QString decoy = loginSaltOf(client, nobody);
        QVERIFY(synapsys::auth::isLoginSalt(decoy));
        QCOMPARE(loginSaltOf(client, nobody), decoy);
        QVERIFY(loginSaltOf(client, nobody + QStringLiteral("x")) != decoy);
        QVERIFY(decoy != saltA_);

        // The same shape either way.
        client.send(MAGIC_LOGIN_SALT, { {"username", userA_} });
        Frame real, fake;
        QVERIFY(client.await(MAGIC_LOGIN_SALT_RESPONSE, &real));

        client.send(MAGIC_LOGIN_SALT, { {"username", nobody} });
        QVERIFY(client.await(MAGIC_LOGIN_SALT_RESPONSE, &fake));
        QCOMPARE(real.payload.keys(), fake.payload.keys());
        QCOMPARE(real.status, fake.status);
    }

    // --- MAGIC_PRESENCE_SET / MAGIC_PRESENCE_CHOICE ---

    void aChosenPresenceIsShownToEveryoneAndKept() {
        REQUIRE_SERVER();

        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("present"), &name, &pass, &id));
        ProtocolClient watcher, c;
        Frame f;
        QVERIFY(login(watcher, userB_, passB_, &f));
        QVERIFY(login(c, name, pass, &f));
        QCOMPARE(f.payload.value("presence").toString(), QStringLiteral("online"));
        QVERIFY2(awaitRosterShowing(watcher, name, QStringLiteral("online")), "a login without a choice is not shown online");

        // Chosen, and every session of the account is told.
        c.send(MAGIC_PRESENCE_SET, { {"choice", "dnd"} });
        QVERIFY(c.await(MAGIC_PRESENCE_CHOICE, &f));
        QCOMPARE(f.payload.value("choice").toString(), QStringLiteral("dnd"));
        QVERIFY2(awaitRosterShowing(watcher, name, QStringLiteral("dnd")), "Do Not Disturb was not shown");

        // Online, while the only session is away, is shown as idle; back, as online.
        c.send(MAGIC_PRESENCE_SET, { {"choice", "online"}, {"away", true} });
        QVERIFY2(awaitRosterShowing(watcher, name, QStringLiteral("idle")), "an away session was not shown as idle");

        c.send(MAGIC_PRESENCE_SET, { {"away", false} });
        QVERIFY2(awaitRosterShowing(watcher, name, QStringLiteral("online")), "coming back did not show as online");

        // One away session of two is not idle; both are.
        ProtocolClient c2;
        Frame second;
        QVERIFY(login(c2, name, pass, &second));

        c.send(MAGIC_PRESENCE_SET, { {"away", true} });
        watcher.collect(1500);
        c2.send(MAGIC_PRESENCE_SET, { {"away", true} });
        QVERIFY2(awaitRosterShowing(watcher, name, QStringLiteral("idle")), "every session away was not shown as idle");

        Frame roster;
        int entries = 0;
        c2.send(MAGIC_PRESENCE_SET, { {"away", false} });
        QVERIFY(awaitRosterShowing(watcher, name, QStringLiteral("online"), &roster));

        for (const QJsonValue& v : roster.payload.value("activeUsers").toArray())
            if (v.toObject().value("username").toString() == name) ++entries;
        QCOMPARE(entries, 1);

        // A choice made in one session reaches the other.
        c.send(MAGIC_PRESENCE_SET, { {"choice", "idle"} });
        QVERIFY2(c2.await(MAGIC_PRESENCE_CHOICE, &f), "the other session was not told the choice");
        QCOMPARE(f.payload.value("choice").toString(), QStringLiteral("idle"));
        QVERIFY(awaitRosterShowing(watcher, name, QStringLiteral("idle")));

        // Anything that is not a presence changes nothing.
        watcher.collect(1200); c.forget();
        c.send(MAGIC_PRESENCE_SET, { {"choice", "busy"} });
        c.send(MAGIC_PRESENCE_SET, { {"away", "yes"} });
        c.send(MAGIC_PRESENCE_SET, { {"choice", "online"}, {"away", 1} });
        c.send(MAGIC_PRESENCE_SET, {});
        const auto after = watcher.collect(1500);
        for (const Frame& fr : after)
            QVERIFY2(fr.magic != MAGIC_USER_LIST_UPDATE && fr.magic != MAGIC_USER_LIST_DELTA, "a malformed presence sent a roster");
        QVERIFY(!c.sawAny(MAGIC_PRESENCE_CHOICE));

        // Kept for the next login.
        ProtocolClient again;
        QVERIFY(login(again, name, pass, &f));
        QCOMPARE(f.payload.value("presence").toString(), QStringLiteral("idle"));

        // The choice is the account's own: no roster entry carries one.
        QVERIFY(again.await(MAGIC_USER_LIST_UPDATE, &roster));
        for (const QJsonValue& v : roster.payload.value("inactiveUsers").toArray())
            QVERIFY2(!v.toObject().contains("presence"), "an offline entry said something of a presence");
    }

    void invisibleLooksExactlyLikeOffline() {
        REQUIRE_SERVER();

        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("unseen"), &name, &pass, &id));
        ProtocolClient watcher;
        Frame f;
        QVERIFY(login(watcher, userB_, passB_, &f));

        {
            ProtocolClient c;
            QVERIFY(login(c, name, pass, &f));
            QVERIFY(awaitRosterShowing(watcher, name, QStringLiteral("online")));

            c.send(MAGIC_PRESENCE_SET, { {"choice", "invisible"} });
            Frame roster;
            QVERIFY2(awaitRosterShowing(watcher, name, QStringLiteral("offline"), &roster), "an invisible account was listed online");

            // Listed the way an account that is not connected is: the same fields, nothing more.
            QJsonObject unseen, offline;
            for (const QJsonValue& v : roster.payload.value("inactiveUsers").toArray()) {
                const QJsonObject u = v.toObject();
                if (u.value("username").toString() == name) unseen = u;
                else if (offline.isEmpty() && u.value("isActive").toBool()) offline = u;
            }
            QVERIFY(!unseen.isEmpty());
            if (!offline.isEmpty()) QCOMPARE(unseen.keys(), offline.keys());
            watcher.collect(1500);
        }

        // Gone without a word, and back without one: nothing said of it at all.
        auto quiet = watcher.collect(2000);
        QVERIFY2(!changeNames(quiet, name), "an invisible account's logout was announced");

        ProtocolClient back;
        QVERIFY(login(back, name, pass, &f));
        QCOMPARE(f.payload.value("presence").toString(), QStringLiteral("invisible"));

        Frame own;
        QVERIFY2(back.await(MAGIC_USER_LIST_UPDATE, &own), "an invisible login got no roster of its own");

        quiet = watcher.collect(2000);
        QVERIFY2(!changeNames(quiet, name), "an invisible account's login was announced");
        for (const Frame& fr : quiet) QVERIFY2(fr.magic != MAGIC_USER_LIST_UPDATE, "an invisible login sent everyone a roster");

        // Shown again the moment it chooses to be.
        back.send(MAGIC_PRESENCE_SET, { {"choice", "online"} });
        QVERIFY(awaitRosterShowing(watcher, name, QStringLiteral("online")));
    }

    void seedPhraseRecoveryIssuesAChallenge() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(MAGIC_RECOVERY_REQUEST, { {"accountId", accountA_} });

        Frame f;
        QVERIFY(client.await(MAGIC_RECOVERY_CHALLENGE, &f));

        // Hex, not base64: 32 random bytes written as 64 characters.
        const QString challenge = f.payload.value("challenge").toString();
        QCOMPARE(challenge.size(), 64);
        QCOMPARE(QByteArray::fromHex(challenge.toLatin1()).size(), 32);
    }

    void seedPhraseRecoveryRefusesAWrongSignature() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(MAGIC_RECOVERY_REQUEST, { {"accountId", accountA_} });
        Frame challenge;
        QVERIFY(client.await(MAGIC_RECOVERY_CHALLENGE, &challenge));

        client.send(MAGIC_RECOVERY_VERIFY, {
            {"accountId", accountA_},
            {"signature", QString::fromLatin1(QByteArray(crypto_sign_BYTES, '\x00').toHex())},
            {"newPassword", sha256Hex("nope")},
            {"newSalt", synapsys::auth::newLoginSalt()}
        });

        Frame f;
        QVERIFY(client.await(MAGIC_RECOVERY_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_SIGNATURE"));
    }

    // --- MAGIC_USER_MGMT_ACTION / _RESPONSE, and MAGIC_ERROR as a forced disconnect ---

    // -----------------------------------------------------------------------
    // What is stored about an account, and deleting one: MAGIC_ACCOUNT_DELETE
    // -----------------------------------------------------------------------

private:
    /**
     * @brief Registers an account nobody else uses, on an invite from the owner.
     * @return false if any step failed.
     */
    bool registerThrowaway(const QString& prefix, QString* name, QString* pass, QString* id,
                           QStringList* verifiers = nullptr, QString* salt = nullptr, QString* accountId = nullptr) {
        ProtocolClient owner;
        Frame f;
        if (!loginOwner(owner, &f) || f.status != 0) return false;

        owner.collect(300); owner.forget();
        owner.send(MAGIC_INVITE_CREATE, { {"hours", 1} });
        if (!owner.await(MAGIC_INVITE_CREATE_RESPONSE, &f) || f.status != 0) return false;
        const QString invite = f.payload.value("code").toString();

        *name = QStringLiteral("%1%2").arg(prefix).arg(QDateTime::currentMSecsSinceEpoch());
        *pass = sha256Hex(*name + QStringLiteral(" password"));

        ProtocolClient c;
        QString error;
        if (!c.open(server_.port(), &error)) return false;
        c.send(MAGIC_REGISTER, registration(*name, *pass, invite, verifiers, salt));
        if (!c.await(MAGIC_REGISTER_RESPONSE, &f) || f.status != 0) return false;

        *id = f.payload.value("user").toObject().value("userId").toString();
        if (accountId) *accountId = f.payload.value("accountId").toString();
        return !id->isEmpty();
    }

    /** @brief The channel's newest messages, as the server hands them out. */
    QJsonArray historyOf(ProtocolClient& c, const QString& channelId) {
        c.forget();
        c.send(MAGIC_CHANNEL_HISTORY, { {"channelId", channelId}, {"limit", 100} });
        Frame f;
        return c.await(MAGIC_CHANNEL_HISTORY, &f) ? f.payload.value("messages").toArray() : QJsonArray();
    }

    static QJsonObject messageById(const QJsonArray& messages, const QString& id) {
        for (const QJsonValue& v : messages)
            if (v.toObject().value("id").toString() == id) return v.toObject();
        return {};
    }

    /** @brief Sends one channel message and returns its id, as the other client heard it. */
    QString sendAndHear(ProtocolClient& from, ProtocolClient& to, const QString& text) {
        to.forget();
        from.send(MAGIC_CHAT_SEND, { {"content", text}, {"channelId", channelId_} });
        Frame relayed;
        if (!to.await(MAGIC_CHAT_MESSAGE, &relayed)) return {};
        return relayed.payload.value("message").toObject().value("id").toString();
    }

private slots:
    // --- MAGIC_REACTION_SET and the server's emoji and stickers ---

    void rolePermissionsCombineAsRolesDoElsewhere() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        const QString vice = makeRole(owner, QStringLiteral("Vice Commander"), 0);
        const QString guard = makeRole(owner, QStringLiteral("Neo-Roman Guard"), 0);
        const QString member = makeRole(owner, QStringLiteral("Member"), ViewChannel | SendMessages);
        QVERIFY(!vice.isEmpty() && !guard.isEmpty() && !member.isEmpty());

        QVERIFY(channelBatch(owner, {
            QJsonObject{ {"type", "create_category"}, {"name", "Combine"}, {"client_id", "temp-cc"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "both-roles"}, {"client_id", "temp-c1"}, {"category_id", "temp-cc"} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-c1"}, {"kind", "channel"},
                         {"roleId", guard}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-c1"}, {"kind", "channel"},
                         {"roleId", vice}, {"allow", QString::number(ViewChannel)}, {"deny", "0"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "members-only"}, {"client_id", "temp-c2"}, {"category_id", "temp-cc"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString both = f.payload.value("mappings").toObject().value("temp-c1").toString();
        const QString membersOnly = f.payload.value("mappings").toObject().value("temp-c2").toString();
        owner.collect(400); owner.forget();

        QString mName, mPass, mId, why;
        QVERIFY(registerThrowaway(QStringLiteral("combine"), &mName, &mPass, &mId));

        auto sees = [&](const QString& channel) {
            ProtocolClient c;
            Frame answer;
            if (!this->login(c, mName, mPass, &answer)) return false;
            for (const QJsonValue& cat : answer.payload.value("channels").toArray())
                for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                    if (ch.toObject().value("id").toString() == channel) return true;
            return false;
        };

        // A role that denies and a role that allows, both held: the allow wins, whichever is higher.
        QVERIFY2(changeRole(mId, QStringLiteral("Neo-Roman Guard"), true, &why), qPrintable(why));
        QVERIFY2(!sees(both), "the denying role alone did not keep the member out");

        // And a member logged in all along is sent the tree that now holds it.
        ProtocolClient live;
        Frame first;
        QVERIFY(this->login(live, mName, mPass, &first));
        live.collect(300); live.forget();
        QVERIFY2(changeRole(mId, QStringLiteral("Vice Commander"), true, &why), qPrintable(why));
        bool told = false;
        for (const Frame& fr : live.collect(3000)) {
            if (fr.magic != MAGIC_CHANNEL_STRUCTURE) continue;
            for (const QJsonValue& cat : fr.payload.value("channels").toArray())
                for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                    told = told || ch.toObject().value("id").toString() == both;
        }
        QVERIFY2(told, "a member given a role was not sent the channel it lets them see");
        QVERIFY2(sees(both), "an allow on a held role did not win over a deny on another held role");

        // @everyone without View Channel, a role with it: the role's grant counts.
        EveryoneBack back{ *this, owner };
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("update")}, {"roleId", QString::number(kEveryoneRoleId)},
                                        {"permissions", QString::number(kEveryoneDefault & ~quint64(ViewChannel))} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        owner.collect(300); owner.forget();
        QVERIFY2(!sees(membersOnly), "a member saw a channel with View Channel off for everyone and no role granting it");
        QVERIFY2(changeRole(mId, QStringLiteral("Member"), true, &why), qPrintable(why));
        QVERIFY2(sees(membersOnly), "a role's View Channel did not count with @everyone lacking it");

        // The category lets one held role in, the channel keeps another held role out.
        QVERIFY(channelBatch(owner, {
            QJsonObject{ {"type", "create_category"}, {"name", "Layers"}, {"client_id", "temp-lc"} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-lc"}, {"kind", "category"},
                         {"roleId", vice}, {"allow", QString::number(ViewChannel)}, {"deny", "0"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "layered"}, {"client_id", "temp-l1"}, {"category_id", "temp-lc"} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-l1"}, {"kind", "channel"},
                         {"roleId", guard}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString layered = f.payload.value("mappings").toObject().value("temp-l1").toString();
        owner.collect(400); owner.forget();
        // One set applies: the channel's copy of the category's with its own deny, and Vice's allow still beats it.
        QVERIFY2(sees(layered), "a category's allow on one held role was undone by a channel's deny on another");

        dropRoles(owner, { vice, guard, member });
    }

    /** @brief A channel of a tree by id, or an empty object. */
    static QJsonObject channelIn(const Frame& tree, const QString& id) {
        for (const QJsonValue& cat : tree.payload.value("channels").toArray())
            for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                if (ch.toObject().value("id").toString() == id) return ch.toObject();
        return {};
    }

    /** @brief Whether an account, logged in afresh, is sent a channel in its tree. */
    bool seesInTree(const QString& name, const QString& pass, const QString& channel) {
        ProtocolClient c;
        Frame answer;
        if (!this->login(c, name, pass, &answer)) return false;
        return !channelIn(answer, channel).isEmpty();
    }

    void channelsFollowTheirCategoryUntilTheyHoldTheirOwn() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        const QString crew = makeRole(owner, QStringLiteral("Sync Crew"), 0);
        const QString guest = makeRole(owner, QStringLiteral("Sync Guest"), 0);
        QVERIFY(!crew.isEmpty() && !guest.isEmpty());

        // A category only the crew sees, and two channels made in it.
        QVERIFY(channelBatch(owner, {
            QJsonObject{ {"type", "create_category"}, {"name", "Synced"}, {"client_id", "temp-sk"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "follows"}, {"client_id", "temp-s1"}, {"category_id", "temp-sk"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "copies"}, {"client_id", "temp-s2"}, {"category_id", "temp-sk"} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-sk"}, {"kind", "category"},
                         {"roleId", crew}, {"allow", QString::number(ViewChannel)}, {"deny", "0"} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-sk"}, {"kind", "category"},
                         {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject made = f.payload.value("mappings").toObject();
        const QString category = made.value("temp-sk").toString();
        const QString follows = made.value("temp-s1").toString(), copies = made.value("temp-s2").toString();
        owner.collect(400); owner.forget();

        // Made synced, with no set of their own.
        Frame tree;
        {
            ProtocolClient look;
            QVERIFY(loginOwner(look, &tree));
        }
        QVERIFY(channelIn(tree, follows).value("synced").toBool());
        QVERIFY(channelIn(tree, follows).value("overwrites").toArray().isEmpty());

        QString mName, mPass, mId, why;
        QVERIFY(registerThrowaway(QStringLiteral("synced"), &mName, &mPass, &mId));
        QVERIFY2(changeRole(mId, QStringLiteral("Sync Guest"), true, &why), qPrintable(why));
        QVERIFY(!seesInTree(mName, mPass, follows));
        QVERIFY(!seesInTree(mName, mPass, copies));

        // Changed, a channel takes the category's set with the change on top, and holds it as its own.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "set_permissions"}, {"id", copies}, {"kind", "channel"},
                                                   {"roleId", guest}, {"allow", QString::number(ViewChannel)}, {"deny", "0"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        owner.collect(400); owner.forget();
        {
            ProtocolClient look;
            QVERIFY(loginOwner(look, &tree));
        }
        QVERIFY(!channelIn(tree, copies).value("synced").toBool(true));
        QCOMPARE(channelIn(tree, copies).value("overwrites").toArray().size(), 3);
        QVERIFY(seesInTree(mName, mPass, copies));
        QVERIFY(!seesInTree(mName, mPass, follows));

        // The category opening up reaches the synced channel, and not the one holding its own.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "clear_permissions"}, {"id", category}, {"kind", "category"},
                                                   {"roleId", QString::number(kEveryoneRoleId)} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        owner.collect(400); owner.forget();
        QVERIFY2(changeRole(mId, QStringLiteral("Sync Guest"), false, &why), qPrintable(why));
        QVERIFY(seesInTree(mName, mPass, follows));
        QVERIFY2(!seesInTree(mName, mPass, copies), "a category's change reached a channel holding a set of its own");

        // Synced again, it follows the category: open.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "sync_permissions"}, {"id", copies}} }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        owner.collect(400); owner.forget();
        QVERIFY(seesInTree(mName, mPass, copies));

        // A clear about a role the category says nothing of leaves it synced.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "clear_permissions"}, {"id", copies}, {"kind", "channel"},
                                                   {"roleId", guest} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        // Detached, it holds a copy: the same entries, its own.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "detach_permissions"}, {"id", follows}} }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        owner.collect(400); owner.forget();
        {
            ProtocolClient look;
            QVERIFY(loginOwner(look, &tree));
        }
        QVERIFY(channelIn(tree, copies).value("synced").toBool());
        QVERIFY(!channelIn(tree, follows).value("synced").toBool(true));
        QCOMPARE(channelIn(tree, follows).value("overwrites").toArray(), categoryIn(tree.payload.value("channels").toArray(), category).value("overwrites").toArray());

        // Each step is in the log: the change that copied, the sync, the copy.
        QVERIFY(auditPage(owner, { {"action", "overwrite.set"} }, &f));
        bool detachedSet = false;
        for (const QJsonObject& e : aboutTarget(f, copies)) detachedSet = detachedSet || e.value("details").toObject().value("detached").toBool();
        QVERIFY2(detachedSet, "the change that gave a channel its own copy does not say so");
        QVERIFY(auditPage(owner, { {"action", "overwrite.sync"} }, &f));
        QVERIFY(!aboutTarget(f, copies).isEmpty());
        QVERIFY(auditPage(owner, { {"action", "overwrite.detach"} }, &f));
        QVERIFY(!aboutTarget(f, follows).isEmpty());

        // Only channels follow; and nothing about a category is synced.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "sync_permissions"}, {"id", category}} }, &f));
        QVERIFY(!f.payload.value("success").toBool());

        owner.collect(300); owner.forget();
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }, &f));
        dropRoles(owner, { crew, guest });
    }

    void aMemberIsLetInOrKeptOutByName() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        // Made first, so it sits above the crew.
        const QString mod = makeRole(owner, QStringLiteral("Named Mod"), ManagePermissions);
        const QString crew = makeRole(owner, QStringLiteral("Named Crew"), 0);
        QVERIFY(!mod.isEmpty() && !crew.isEmpty());

        QString aName, aPass, aId, bName, bPass, bId, why;
        QVERIFY(registerThrowaway(QStringLiteral("nameda"), &aName, &aPass, &aId));
        QVERIFY(registerThrowaway(QStringLiteral("namedb"), &bName, &bPass, &bId));

        QVERIFY(channelBatch(owner, {
            QJsonObject{ {"type", "create_category"}, {"name", "Named"}, {"client_id", "temp-nk"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "backstage"}, {"client_id", "temp-n1"}, {"category_id", "temp-nk"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString category = f.payload.value("mappings").toObject().value("temp-nk").toString();
        const QString backstage = f.payload.value("mappings").toObject().value("temp-n1").toString();
        owner.collect(400); owner.forget();

        // Both members logged in, with the same roles: none.
        ProtocolClient a, b;
        QVERIFY(loginAs(a, aName, aPass));
        QVERIFY(loginAs(b, bName, bPass));

        // Closed to everyone but A, by name: the allow first, so the order is the one a client sends.
        QVERIFY(channelBatch(owner, {
            QJsonObject{ {"type", "set_permissions"}, {"id", backstage}, {"kind", "channel"},
                         {"userId", aId}, {"allow", QString::number(ViewChannel)}, {"deny", "0"} },
            QJsonObject{ {"type", "set_permissions"}, {"id", backstage}, {"kind", "channel"},
                         {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        // Each is sent their own tree, though they hold the same roles.
        auto lastTree = [&](ProtocolClient& c, Frame* out) {
            bool any = false;
            for (const Frame& fr : c.collect(2000))
                if (fr.magic == MAGIC_CHANNEL_STRUCTURE) { *out = fr; any = true; }
            return any;
        };
        Frame treeA, treeB;
        QVERIFY(lastTree(a, &treeA));
        QVERIFY(lastTree(b, &treeB));
        QVERIFY2(!channelIn(treeA, backstage).isEmpty(), "a member let in by name was not sent the channel");
        QVERIFY2(channelIn(treeB, backstage).isEmpty(), "a member with the same roles was sent the tree of one let in by name");
        a.forget(); b.forget();

        // And only A hears what is said there.
        owner.collect(200); owner.forget();
        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("named only")}, {"channelId", backstage} });
        Frame heard;
        QVERIFY(a.await(MAGIC_CHAT_MESSAGE, &heard));
        bool bHeard = false;
        for (const Frame& fr : b.collect(800)) bHeard = bHeard || fr.magic == MAGIC_CHAT_MESSAGE;
        QVERIFY(!bHeard);

        // The tree names the member for those who manage it.
        Frame tree;
        {
            ProtocolClient look;
            QVERIFY(loginOwner(look, &tree));
        }
        bool named = false;
        for (const QJsonValue& w : channelIn(tree, backstage).value("overwrites").toArray())
            named = named || w.toObject().value("userId").toString() == aId;
        QVERIFY(named);

        // A member's own deny beats a role's allow.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "set_permissions"}, {"id", backstage}, {"kind", "channel"},
                                                   {"roleId", crew}, {"allow", QString::number(ViewChannel)}, {"deny", "0"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QVERIFY2(changeRole(bId, QStringLiteral("Named Crew"), true, &why), qPrintable(why));
        QVERIFY(seesInTree(bName, bPass, backstage));
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "set_permissions"}, {"id", backstage}, {"kind", "channel"},
                                                   {"userId", bId}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QVERIFY2(!seesInTree(bName, bPass, backstage), "a role's allow beat the member's own deny");

        // A role and a member at once is no operation.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "set_permissions"}, {"id", backstage}, {"kind", "channel"},
                                                   {"roleId", crew}, {"userId", bId}, {"allow", "0"}, {"deny", "0"} } }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "set_permissions"}, {"id", backstage}, {"kind", "channel"},
                                                   {"userId", "987654321987"}, {"allow", QString::number(ViewChannel)}, {"deny", "0"} } }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("USER_NOT_FOUND"));

        // A moderator names only members below them, never themselves or the owner, and gives only what they hold.
        QVERIFY2(changeRole(aId, QStringLiteral("Named Mod"), true, &why), qPrintable(why));
        a.collect(300); a.forget();
        auto byMod = [&](const QString& userId, quint64 allow) {
            return channelBatch(a, { QJsonObject{ {"type", "set_permissions"}, {"id", backstage}, {"kind", "channel"},
                                                  {"userId", userId}, {"allow", QString::number(allow)}, {"deny", "0"} } }, &f);
        };
        QVERIFY(byMod(bId, ViewChannel));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QVERIFY(byMod(aId, ViewChannel | SendMessages));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        QVERIFY(byMod(ownerId_, ViewChannel));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        QVERIFY(byMod(bId, ViewChannel | ManageMessages));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CANNOT_GRANT"));

        // In the log by name, for those who manage permissions.
        owner.collect(300); owner.forget();
        QVERIFY(auditPage(owner, { {"action", "overwrite.set"} }, &f));
        bool byName = false;
        for (const QJsonObject& e : aboutTarget(f, backstage)) {
            const QJsonObject member = e.value("details").toObject().value("member").toObject();
            byName = byName || (member.value("id").toString() == aId && member.value("name").toString() == aName);
        }
        QVERIFY2(byName, "an overwrite about a member is not in the log by their name");

        // An account that goes takes what was said about it along.
        owner.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("delete")}, {"userId", bId} });
        QVERIFY(owner.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        {
            ProtocolClient look;
            QVERIFY(loginOwner(look, &tree));
        }
        for (const QJsonValue& w : channelIn(tree, backstage).value("overwrites").toArray())
            QVERIFY2(w.toObject().value("userId").toString() != bId, "a deleted account is still named in a channel's set");

        owner.collect(300); owner.forget();
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }, &f));
        dropRoles(owner, { mod, crew });
    }

    void channelViewersNameWhoSeesAChannelToThoseWhoSeeIt() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        QVERIFY(channelBatch(owner, {
            QJsonObject{ {"type", "create_category"}, {"name", "Viewers"}, {"client_id", "temp-vc"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "lobby"}, {"client_id", "temp-vo"}, {"category_id", "temp-vc"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "backroom"}, {"client_id", "temp-vh"}, {"category_id", "temp-vc"} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-vh"}, {"kind", "channel"},
                         {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString open = f.payload.value("mappings").toObject().value("temp-vo").toString();
        const QString hidden = f.payload.value("mappings").toObject().value("temp-vh").toString();
        owner.collect(400); owner.forget();

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("viewer"), &mName, &mPass, &mId));
        ProtocolClient member;
        QVERIFY(loginAs(member, mName, mPass));
        member.collect(300); member.forget();

        auto ask = [&](ProtocolClient& who, const QString& channel, Frame* out) {
            who.send(MAGIC_CHANNEL_VIEWERS, { {"channelId", channel} });
            return who.await(MAGIC_CHANNEL_VIEWERS_RESPONSE, out);
        };
        auto lists = [](const Frame& fr, const QString& key) {
            QStringList out;
            for (const QJsonValue& v : fr.payload.value(key).toArray()) out << v.toString();
            return out;
        };

        // A channel everyone sees: everyone, in a few bytes.
        QVERIFY(ask(member, open, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(f.payload.value("all").toBool());

        // One the member does not see answers as one that is not there.
        QVERIFY(ask(member, hidden, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        // The owner sees it, and is told the member does not.
        QVERIFY(ask(owner, hidden, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(!f.payload.value("all").toBool());
        if (f.payload.contains("viewers")) {
            QVERIFY(lists(f, "viewers").contains(ownerId_));
            QVERIFY(!lists(f, "viewers").contains(mId));
        } else {
            QVERIFY(lists(f, "hidden").contains(mId));
            QVERIFY(!lists(f, "hidden").contains(ownerId_));
        }
    }

    void reactionsAndTheServersEmojiAndStickers() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        namespace ex = synapsys::model::expressions;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame tree, f;
        QVERIFY(loginOwner(owner, &tree));
        QVERIFY2(tree.payload.value("expressions").isArray(), "the login did not say what the server's emoji are");
        owner.collect(300); owner.forget();

        QVERIFY(channelBatch(owner, {
            QJsonObject{ {"type", "create_category"}, {"name", "Reactions"}, {"client_id", "temp-rc"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "reacts"}, {"client_id", "temp-ro"}, {"category_id", "temp-rc"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "staff"}, {"client_id", "temp-rh"}, {"category_id", "temp-rc"} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-rh"}, {"kind", "channel"},
                         {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QString open = f.payload.value("mappings").toObject().value("temp-ro").toString();
        const QString hidden = f.payload.value("mappings").toObject().value("temp-rh").toString();

        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t openKey = keyIn(tree, open), hiddenKey = keyIn(tree, hidden);
        owner.collect(300); owner.forget();

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("reactor"), &mName, &mPass, &mId));
        ProtocolClient member;
        QVERIFY(loginAs(member, mName, mPass));
        member.collect(300); member.forget();

        auto say = [&](ProtocolClient& who, const QString& channel, uint32_t key, const QString& text) {
            const QString sealed = QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString()));
            who.send(MAGIC_CHAT_SEND, { {"content", sealed}, {"channelId", channel} });
            for (const Frame& fr : who.collect(1500)) {
                const QJsonObject m = fr.payload.value("message").toObject();
                if (fr.magic == MAGIC_CHAT_MESSAGE && m.value("content").toString() == sealed) return m.value("id").toString();
            }
            return QString();
        };

        auto react = [&](ProtocolClient& who, const QString& messageId, const QString& key, bool on, Frame* out) {
            who.send(MAGIC_REACTION_SET, { {"messageId", messageId}, {"key", key}, {"on", on} });
            return who.await(MAGIC_REACTION_SET_RESPONSE, out);
        };

        auto reactionsOf = [&](ProtocolClient& who, const QString& channel, const QString& messageId) {
            who.send(MAGIC_CHANNEL_HISTORY, { {"channelId", channel}, {"limit", 50} });
            Frame h;
            if (!who.await(MAGIC_CHANNEL_HISTORY, &h)) return QJsonArray();
            for (const QJsonValue& v : h.payload.value("messages").toArray())
                if (v.toObject().value("id").toString() == messageId) return v.toObject().value("reactions").toArray();
            return QJsonArray();
        };

        const QString msg = say(owner, open, openKey, QStringLiteral("react to me"));
        const QString secret = say(owner, hidden, hiddenKey, QStringLiteral("staff only"));
        QVERIFY(!msg.isEmpty() && !secret.isEmpty());
        member.collect(500); member.forget();

        // A reaction is told to everyone who sees the channel, the one who made it too.
        QVERIFY(react(member, msg, QStringLiteral("👍"), true, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        QVERIFY2(owner.await(MAGIC_REACTION_BROADCAST, &f), "the reaction was not told");
        QCOMPARE(f.payload.value("messageId").toString(), msg);
        QCOMPARE(f.payload.value("key").toString(), QStringLiteral("👍"));
        QCOMPARE(f.payload.value("userId").toString(), mId);
        QVERIFY(f.payload.value("on").toBool());

        QVERIFY(react(owner, msg, QStringLiteral("👍"), true, &f));
        QVERIFY(react(owner, msg, QStringLiteral("1️⃣"), true, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        member.collect(500); member.forget(); owner.collect(300); owner.forget();
        QJsonArray reactions = reactionsOf(member, open, msg);
        QCOMPARE(reactions.size(), 2);
        QCOMPARE(reactions.at(0).toObject().value("key").toString(), QStringLiteral("👍"));
        QCOMPARE(reactions.at(0).toObject().value("users").toArray().size(), 2);

        // Again is nothing, and tells nobody.
        QVERIFY(react(member, msg, QStringLiteral("👍"), true, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        for (const Frame& fr : owner.collect(600)) QVERIFY2(fr.magic != MAGIC_REACTION_BROADCAST, "an unchanged reaction was told");

        // Only emoji, and only messages one can see.
        for (const QString& bad : { QStringLiteral("lol"), QStringLiteral("á"), QStringLiteral("<b>"), QStringLiteral("1"),
                                    QStringLiteral("c:"), QStringLiteral("c:abc"), QStringLiteral("👍 x"), QString() }) {
            QVERIFY(react(member, msg, bad, true, &f));
            QVERIFY2(f.payload.contains("error"), qPrintable(QStringLiteral("took %1").arg(bad)));
        }

        QVERIFY(react(member, secret, QStringLiteral("👍"), true, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MESSAGE_NOT_FOUND"));

        QVERIFY(react(member, msg, QStringLiteral("c:999999999"), true, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BAD_KEY"));

        // Ten of one member's own at most, leaving room for everyone else's.
        const QStringList mine = { "😀","😃","😄","😁","😆","😅","🤣","😂","🙂" };
        for (const QString& k : mine) {
            QVERIFY(react(member, msg, k, true, &f));
            QVERIFY2(!f.payload.contains("error"), qPrintable(f.payload.value("error").toString()));
        }
        QVERIFY(react(member, msg, QStringLiteral("🎈"), true, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TOO_MANY_OWN_REACTIONS"));
        QCOMPARE(f.payload.value("max").toInt(), ex::kMaxOwnReactionsPerMessage);

        // Invisible tag characters ride along with nothing; a flag of a region takes them.
        QVERIFY(react(member, msg, QString::fromUcs4(U"\U0001F44D\U000E0041\U000E007F"), true, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BAD_KEY"));

        // Twenty kinds at most, among everyone's: a second member fills the rest.
        QString sName, sPass, sId;
        QVERIFY(registerThrowaway(QStringLiteral("reactor"), &sName, &sPass, &sId));
        ProtocolClient second;
        QVERIFY(loginAs(second, sName, sPass));
        second.collect(300); second.forget();

        const QStringList theirs = { "🙃","😉","😊","😇","🥰","😍","🤩","😘","😗" };
        for (const QString& k : theirs) {
            QVERIFY(react(second, msg, k, true, &f));
            QVERIFY2(!f.payload.contains("error"), qPrintable(f.payload.value("error").toString()));
        }
        QVERIFY(react(second, msg, QStringLiteral("🎉"), true, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("REACTION_LIMIT"));
        QCOMPARE(f.payload.value("max").toInt(), ex::kMaxReactionsPerMessage);

        // Taking one back makes room; the last one out takes its kind with it.
        QVERIFY(react(second, msg, QStringLiteral("😗"), false, &f));
        QVERIFY(react(second, msg, QStringLiteral("🎉"), true, &f));
        QVERIFY(!f.payload.contains("error"));

        member.collect(500); member.forget(); owner.collect(500); owner.forget(); second.collect(300); second.forget();
        reactions = reactionsOf(member, open, msg);
        QCOMPARE(reactions.size(), 20);

        bool sawKissing = false;
        for (const QJsonValue& v : reactions) sawKissing |= v.toObject().value("key").toString() == QLatin1String("😗");
        QVERIFY(!sawKissing);

        // Taking one off for everyone is a moderator's, and told to all.
        member.send(MAGIC_REACTION_SET, { {"messageId", msg}, {"key", QStringLiteral("🎉")}, {"on", false}, {"all", true} });
        QVERIFY(member.await(MAGIC_REACTION_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(MAGIC_REACTION_SET, { {"messageId", msg}, {"key", QStringLiteral("🎉")}, {"on", false}, {"all", true} });
        QVERIFY(owner.await(MAGIC_REACTION_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY2(member.await(MAGIC_REACTION_BROADCAST, &f), "the cleared reaction was not told");
        QVERIFY(f.payload.value("cleared").toBool());
        QVERIFY(!f.payload.contains("userId"));
        member.collect(300); member.forget(); owner.collect(300); owner.forget();
        QCOMPARE(reactionsOf(member, open, msg).size(), 19);

        // The server's emoji: only for those who may manage them, and only pictures.
        const QString png = QStringLiteral("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg==");
        const QString gif = QStringLiteral("R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7");
        const QString redPng = QStringLiteral("iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAYAAABytg0kAAAAEUlEQVR4nGP4z8DwH4QZYAwAR8oH+WdZbrcAAAAASUVORK5CYII=");

        member.send(MAGIC_EXPRESSION_ADD, { {"kind", "emoji"}, {"name", "nope"}, {"image", png} });
        QVERIFY(member.await(MAGIC_EXPRESSION_ADD_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        auto add = [&](const QString& kind, const QString& name, const QString& image, Frame* out) {
            owner.send(MAGIC_EXPRESSION_ADD, { {"kind", kind}, {"name", name}, {"image", image} });
            return owner.await(MAGIC_EXPRESSION_ADD_RESPONSE, out);
        };

        QVERIFY(add(QStringLiteral("emoji"), QStringLiteral("bad name!"), png, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_NAME"));
        QVERIFY(add(QStringLiteral("emoji"), QStringLiteral("garbage"), QStringLiteral("bm90IGFuIGltYWdl"), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("IMAGE_INVALID"));
        QVERIFY(add(QStringLiteral("emoji"), QStringLiteral("huge"), QString(400 * 1024, QLatin1Char('A')), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("IMAGE_TOO_LARGE"));

        const QString name = QStringLiteral("party%1").arg(QDateTime::currentMSecsSinceEpoch() % 100000);
        QVERIFY(add(QStringLiteral("emoji"), name, png, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        const auto added = ex::Expression::fromJson(f.payload.value("expression").toObject());
        QVERIFY(added.has_value());
        QVERIFY(!added->animated);

        QVERIFY2(member.await(MAGIC_EXPRESSIONS_CHANGED, &f), "the new emoji was not told");
        bool listed = false;
        for (const QJsonValue& v : f.payload.value("expressions").toArray()) listed |= v.toObject().value("id").toString() == QString::number(added->id);
        QVERIFY(listed);

        QVERIFY(add(QStringLiteral("emoji"), name.toUpper(), png, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NAME_TAKEN"));

        // Its picture is fetched like an avatar, and is the one its hash names.
        member.send(MAGIC_AVATAR_REQUEST, { {"hashes", QJsonArray{ added->hash }} });
        QVERIFY(member.await(MAGIC_AVATAR_RESPONSE, &f));
        const QString picture = f.payload.value("avatars").toObject().value(added->hash).toString();
        QVERIFY(!picture.isEmpty());
        QCOMPARE(sha256Hex(picture), added->hash);

        // Animated: a GIF, put back together by the server; a sticker, with its own slots.
        QVERIFY(add(QStringLiteral("emoji"), name + QStringLiteral("_a"), gif, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(f.payload.value("expression").toObject().value("animated").toBool());

        owner.send(MAGIC_SETTINGS_UPDATE, { {"name", ex::kMaxStickersSetting}, {"value", 1} });
        QVERIFY(owner.await(MAGIC_SETTINGS_UPDATE_RESPONSE, &f));
        owner.collect(300); owner.forget();
        QVERIFY(add(QStringLiteral("sticker"), name + QStringLiteral("_s"), redPng, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        const quint64 stickerId = f.payload.value("expression").toObject().value("id").toString().toULongLong();
        QVERIFY(add(QStringLiteral("sticker"), name + QStringLiteral("_t"), png, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("SLOTS_FULL"));
        QCOMPARE(f.payload.value("max").toInt(), 1);

        owner.send(MAGIC_SETTINGS_UPDATE, { {"name", ex::kMaxStickersSetting}, {"value", 30} });
        QVERIFY(owner.await(MAGIC_SETTINGS_UPDATE_RESPONSE, &f));
        owner.collect(300); owner.forget();

        // A sticker is no reaction.
        QVERIFY(react(member, msg, ex::customReactionKey(stickerId), true, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BAD_KEY"));

        // Reacted with, renamed, and gone with its reactions. One of the
        // member's own taken back first, to be within their ten.
        QVERIFY(react(member, msg, QStringLiteral("🙂"), false, &f));
        QVERIFY(react(member, msg, ex::customReactionKey(added->id), true, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        owner.send(MAGIC_EXPRESSION_RENAME, { {"id", QString::number(added->id)}, {"name", name + QStringLiteral("_new")} });
        QVERIFY(owner.await(MAGIC_EXPRESSION_RENAME_RESPONSE, &f));
        QCOMPARE(f.payload.value("expression").toObject().value("name").toString(), name + QStringLiteral("_new"));

        owner.send(MAGIC_EXPRESSION_DELETE, { {"id", QString::number(added->id)} });
        QVERIFY(owner.await(MAGIC_EXPRESSION_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        member.collect(500); member.forget(); owner.collect(300); owner.forget();
        for (const QJsonValue& v : reactionsOf(member, open, msg))
            QVERIFY2(v.toObject().value("key").toString() != ex::customReactionKey(added->id), "a removed emoji's reaction stayed");
        member.send(MAGIC_AVATAR_REQUEST, { {"hashes", QJsonArray{ added->hash }} });
        QVERIFY(member.await(MAGIC_AVATAR_RESPONSE, &f));
        QVERIFY2(!f.payload.value("avatars").toObject().contains(added->hash), "a removed emoji's picture is still served");

        // A deleted message takes its reactions with it.
        owner.send(MAGIC_MSG_DELETE, { {"messageId", msg}, {"channelId", open} });
        owner.collect(800); owner.forget();
        QVERIFY(react(member, msg, QStringLiteral("👍"), false, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MESSAGE_NOT_FOUND"));

        // In the audit log, by name, never by picture.
        Frame page;
        QVERIFY(auditPage(owner, { {"group", "expressions"} }, &page));

        QStringList actions;
        for (const QJsonValue& v : page.payload.value("entries").toArray()) {
            actions << v.toObject().value("action").toString();
            QVERIFY(!QJsonDocument(v.toObject()).toJson().contains(png.left(20).toLatin1()));
        }
        QVERIFY2(actions.contains("expression.add") && actions.contains("expression.rename") && actions.contains("expression.delete"),
                 qPrintable(actions.join(',')));
    }

    // --- MAGIC_SEARCH, and history around a message ---

    void searchFindsWordsOnlyWhereTheAskerMayRead() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame tree, f;
        QVERIFY(loginOwner(owner, &tree));
        owner.collect(300); owner.forget();

        QVERIFY(channelBatch(owner, {
            QJsonObject{ {"type", "create_category"}, {"name", "Search"}, {"client_id", "temp-sc"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "found"}, {"client_id", "temp-so"}, {"category_id", "temp-sc"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "hidden"}, {"client_id", "temp-sh"}, {"category_id", "temp-sc"} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-sh"}, {"kind", "channel"},
                         {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QString open = f.payload.value("mappings").toObject().value("temp-so").toString();
        const QString hidden = f.payload.value("mappings").toObject().value("temp-sh").toString();

        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t openKey = keyIn(tree, open), hiddenKey = keyIn(tree, hidden);
        QVERIFY(openKey != 0 && hiddenKey != 0);
        owner.collect(300); owner.forget();

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("seeker"), &mName, &mPass, &mId));
        ProtocolClient member;
        QVERIFY(loginAs(member, mName, mPass));
        member.collect(300); member.forget();

        // Said as the client says it: obfuscated under the channel's key.
        // Known by its own ciphertext: others' messages may still be on their way to this connection.
        auto say = [&](ProtocolClient& who, const QString& channel, uint32_t key, const QString& text) {
            const QString sealed = QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString()));
            who.send(MAGIC_CHAT_SEND, { {"content", sealed}, {"channelId", channel} });
            for (const Frame& fr : who.collect(1500)) {
                const QJsonObject m = fr.payload.value("message").toObject();
                if (fr.magic == MAGIC_CHAT_MESSAGE && m.value("content").toString() == sealed) return m.value("id").toString();
            }
            return QString();
        };

        const QString fine     = say(owner, open, openKey, QStringLiteral("The deployment went fine"));
        const QString staging  = say(owner, open, openKey, QStringLiteral("deploy to staging tonight"));
        const QString lunch    = say(owner, open, openKey, QStringLiteral("lunch plans, anyone?"));
        const QString secret   = say(owner, hidden, hiddenKey, QStringLiteral("deploy the secret thing"));
        const QString mine     = say(member, open, openKey, QStringLiteral("Deployed staging myself"));
        const QString withFile = say(member, open, openKey,
            QStringLiteral("<file:%1:%2:2048:quarterly-report.pdf>see the figures").arg(QString(32, QLatin1Char('c')), QString(43, QLatin1Char('k'))));
        QVERIFY(!fine.isEmpty() && !staging.isEmpty() && !lunch.isEmpty() && !secret.isEmpty() && !mine.isEmpty() && !withFile.isEmpty());

        int requestId = 0;
        auto ask = [&](ProtocolClient& who, QJsonObject query, Frame* out) {
            query["requestId"] = ++requestId;

            // Ready within moments of starting; until then it says how far along it is.
            QElapsedTimer clock;
            clock.start();
            for (;;) {
                who.send(MAGIC_SEARCH, query);
                if (!who.await(MAGIC_SEARCH_RESPONSE, out)) return false;
                if (out->payload.value("error").toString() != QLatin1String("INDEXING")) break;
                if (clock.elapsed() > 15000) return false;
                QTest::qWait(200);
            }
            return out->payload.value("requestId").toInt() == requestId;
        };

        auto idsOf = [](const Frame& fr) {
            QStringList ids;
            for (const QJsonValue& v : fr.payload.value("messages").toArray()) ids << v.toObject().value("id").toString();
            return ids;
        };

        const QJsonArray onlyHere{ open, hidden };

        // Word starts, newest first, in every channel the member reads and none other.
        QVERIFY(ask(member, { {"text", "deploy"}, {"channelIds", onlyHere} }, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QCOMPARE(idsOf(f), (QStringList{ mine, staging, fine }));
        QCOMPARE(f.payload.value("total").toInt(), 3);
        QVERIFY(!f.payload.value("more").toBool());

        const QJsonObject first = f.payload.value("messages").toArray().first().toObject();
        QCOMPARE(QString::fromStdString(NCCrypt(openKey).msgDecrypt(first.value("content").toString().toStdString())),
                 QStringLiteral("Deployed staging myself"));
        QCOMPARE(first.value("username").toString(), mName);

        // The owner reads both.
        QVERIFY(ask(owner, { {"text", "deploy"}, {"channelIds", onlyHere} }, &f));
        QCOMPARE(idsOf(f), (QStringList{ mine, secret, staging, fine }));

        // Asking for the hidden channel by name finds nothing, as if it were empty.
        QVERIFY(ask(member, { {"text", "deploy"}, {"channelIds", QJsonArray{ hidden }} }, &f));
        QCOMPARE(f.payload.value("total").toInt(), 0);
        QVERIFY(ask(member, { {"text", "secret"} }, &f));
        QCOMPARE(f.payload.value("total").toInt(), 0);

        // Every word, quoted ones whole.
        QVERIFY(ask(member, { {"text", "STAGING deploy"}, {"channelIds", onlyHere} }, &f));
        QCOMPARE(idsOf(f), (QStringList{ mine, staging }));
        QVERIFY(ask(member, { {"text", "\"deploy\""}, {"channelIds", onlyHere} }, &f));
        QCOMPARE(idsOf(f), QStringList{ staging });

        // Filters, alone or with words.
        QVERIFY(ask(member, { {"authorIds", QJsonArray{ mId }}, {"channelIds", onlyHere} }, &f));
        QCOMPARE(idsOf(f), (QStringList{ withFile, mine }));
        QVERIFY(ask(member, { {"has", search::HasFile}, {"channelIds", onlyHere} }, &f));
        QCOMPARE(idsOf(f), QStringList{ withFile });
        QVERIFY(ask(member, { {"text", "quarterly"}, {"channelIds", onlyHere} }, &f));
        QCOMPARE(idsOf(f), QStringList{ withFile });
        QVERIFY(ask(member, { {"text", "k"}, {"channelIds", onlyHere} }, &f));
        QVERIFY2(!idsOf(f).contains(withFile), "the key a file is sealed with was searchable");

        // The next page, after the last one shown.
        QVERIFY(ask(member, { {"text", "deploy"}, {"channelIds", onlyHere}, {"olderThan", mine} }, &f));
        QCOMPARE(idsOf(f), (QStringList{ staging, fine }));
        QCOMPARE(f.payload.value("total").toInt(), 3);

        // An edit is found by its new words, not its old; a deletion not at all.
        member.send(MAGIC_MSG_EDIT, { {"messageId", mine}, {"channelId", open},
                                      {"content", QString::fromStdString(NCCrypt(openKey).msgEncrypt("all about cats now"))} });
        member.collect(800); member.forget();
        QVERIFY(ask(member, { {"text", "staging"}, {"channelIds", onlyHere} }, &f));
        QCOMPARE(idsOf(f), QStringList{ staging });
        QVERIFY(ask(member, { {"text", "cats"}, {"channelIds", onlyHere} }, &f));
        QCOMPARE(idsOf(f), QStringList{ mine });

        owner.send(MAGIC_MSG_DELETE, { {"messageId", lunch}, {"channelId", open} });
        owner.collect(800); owner.forget();
        QVERIFY(ask(owner, { {"text", "lunch"}, {"channelIds", onlyHere} }, &f));
        QCOMPARE(f.payload.value("total").toInt(), 0);

        // A query of nothing, or of nonsense, is refused.
        QVERIFY(ask(member, { {"text", "  !? "} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("EMPTY_QUERY"));
        QVERIFY(ask(member, { {"text", "x"}, {"authorIds", QJsonArray{ QStringLiteral("not-an-id") }} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BAD_QUERY"));

        // History around a message, and after it: a stretch of the past to page from either way.
        member.send(MAGIC_CHANNEL_HISTORY, { {"channelId", open}, {"around", staging}, {"limit", 2} });
        QVERIFY(member.await(MAGIC_CHANNEL_HISTORY, &f));
        QCOMPARE(f.payload.value("around").toString(), staging);
        QStringList around;
        for (const QJsonValue& v : f.payload.value("messages").toArray()) around << v.toObject().value("id").toString();
        QVERIFY2(around.contains(staging) && around.contains(fine), qPrintable(around.join(',')));
        QCOMPARE(around.indexOf(fine) + 1, around.indexOf(staging));
        QVERIFY(f.payload.value("hasNewer").toBool());

        member.send(MAGIC_CHANNEL_HISTORY, { {"channelId", open}, {"after", staging}, {"limit", 50} });
        QVERIFY(member.await(MAGIC_CHANNEL_HISTORY, &f));
        QStringList after;
        for (const QJsonValue& v : f.payload.value("messages").toArray()) after << v.toObject().value("id").toString();
        QCOMPARE(after, (QStringList{ mine, withFile }));
        QVERIFY(!f.payload.value("hasNewer").toBool());

        member.send(MAGIC_CHANNEL_HISTORY, { {"channelId", hidden}, {"around", secret} });
        QVERIFY(member.await(MAGIC_CHANNEL_HISTORY, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
    }

    void inboxListsWhatPingsTheAsker() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame tree, f;
        QVERIFY(loginOwner(owner, &tree));
        owner.collect(300); owner.forget();

        QVERIFY(channelBatch(owner, {
            QJsonObject{ {"type", "create_category"}, {"name", "Inbox"}, {"client_id", "temp-ic"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "pings"}, {"client_id", "temp-ip"}, {"category_id", "temp-ic"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "unseen"}, {"client_id", "temp-iu"}, {"category_id", "temp-ic"} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-iu"}, {"kind", "channel"},
                         {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString pings = f.payload.value("mappings").toObject().value("temp-ip").toString();
        const QString unseen = f.payload.value("mappings").toObject().value("temp-iu").toString();
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t pingsKey = keyIn(tree, pings), unseenKey = keyIn(tree, unseen);
        QVERIFY(pingsKey != 0 && unseenKey != 0);
        owner.collect(300); owner.forget();

        QString mName, mPass, mId, pName, pPass, pId;
        QVERIFY(registerThrowaway(QStringLiteral("pinged"), &mName, &mPass, &mId));
        QVERIFY(registerThrowaway(QStringLiteral("pinger"), &pName, &pPass, &pId));
        ProtocolClient member, pinger;
        QVERIFY(loginAs(member, mName, mPass));
        QVERIFY(loginAs(pinger, pName, pPass));
        member.collect(300); member.forget();
        pinger.collect(300); pinger.forget();

        auto say = [&](ProtocolClient& who, const QString& channel, uint32_t key, const QString& text) {
            const QString sealed = QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString()));
            who.send(MAGIC_CHAT_SEND, { {"content", sealed}, {"channelId", channel} });
            for (const Frame& fr : who.collect(1500)) {
                const QJsonObject m = fr.payload.value("message").toObject();
                if (fr.magic == MAGIC_CHAT_MESSAGE && m.value("content").toString() == sealed) return m.value("id").toString();
            }
            return QString();
        };

        const QString me = QStringLiteral("<@%1>").arg(mId);
        const QString hello   = say(owner, pings, pingsKey, me + QStringLiteral(" hello"));
        const QString lunch   = say(owner, pings, pingsKey, QStringLiteral("<@everyone> lunch"));
        const QString secret  = say(owner, unseen, unseenKey, me + QStringLiteral(" not for you to see"));
        const QString spam    = say(pinger, pings, pingsKey, QStringLiteral("<@everyone> just words from someone who may not"));
        const QString reply   = say(pinger, pings, pingsKey, QStringLiteral("<reply:%1@%2>thanks").arg(hello, mId));
        const QString nudge   = say(pinger, pings, pingsKey, me + QStringLiteral(" from the pinger"));
        const QString own     = say(member, pings, pingsKey, me + QStringLiteral(" talking to myself"));
        QVERIFY(!hello.isEmpty() && !lunch.isEmpty() && !secret.isEmpty() && !spam.isEmpty() && !reply.isEmpty()
                && !nudge.isEmpty() && !own.isEmpty());

        int requestId = 0;
        auto ask = [&](QJsonObject query, Frame* out) {
            query["requestId"] = ++requestId;
            QElapsedTimer clock;
            clock.start();
            for (;;) {
                member.send(MAGIC_INBOX, query);
                if (!member.await(MAGIC_INBOX_RESPONSE, out)) return false;
                if (out->payload.value("error").toString() != QLatin1String("INDEXING")) break;
                if (clock.elapsed() > 15000) return false;
                QTest::qWait(200);
            }
            return out->payload.value("requestId").toInt() == requestId;
        };
        // Only this case's channel: earlier cases may have pinged nobody, but say so all the same.
        auto here = [&](const Frame& fr) {
            QStringList ids;
            for (const QJsonValue& v : fr.payload.value("messages").toArray())
                if (v.toObject().value("channelId").toString() == pings || v.toObject().value("channelId").toString() == unseen)
                    ids << v.toObject().value("id").toString();
            return ids;
        };

        // Mentions and pinging replies, newest first; never their own, never where they cannot read.
        QVERIFY(ask({ {"pings", search::PingYou} }, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QCOMPARE(here(f), (QStringList{ nudge, reply, hello }));

        // @everyone only from someone allowed to ping everyone.
        QVERIFY(ask({ {"pings", search::PingEveryone} }, &f));
        QCOMPARE(here(f), QStringList{ lunch });
        QVERIFY(ask({ {"pings", search::PingAll} }, &f));
        QCOMPARE(here(f), (QStringList{ nudge, reply, lunch, hello }));

        // A muted channel is left out when the device says so; only newer ones when asked for a count.
        QVERIFY(ask({ {"pings", search::PingAll}, {"skipChannelIds", QJsonArray{ pings }} }, &f));
        QVERIFY(here(f).isEmpty());
        QVERIFY(ask({ {"pings", search::PingYou}, {"olderThan", reply} }, &f));
        QCOMPARE(here(f), QStringList{ hello });
        QVERIFY(ask({ {"pings", search::PingAll}, {"after", static_cast<double>(QDateTime::currentMSecsSinceEpoch() + 3600000)} }, &f));
        QCOMPARE(f.payload.value("total").toInt(), 0);

        // Someone blocked is left out.
        member.send(MAGIC_BLOCK_SET, { {"userId", pId}, {"blocked", true} });
        QVERIFY(member.await(MAGIC_BLOCK_SET_RESPONSE, &f));
        member.collect(300); member.forget();
        QVERIFY(ask({ {"pings", search::PingAll} }, &f));
        QCOMPARE(here(f), (QStringList{ lunch, hello }));

        // What it refuses.
        QVERIFY(ask({ {"pings", 0} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("EMPTY_QUERY"));
        QVERIFY(ask({ {"pings", search::PingAll}, {"skipChannelIds", QJsonArray{ QStringLiteral("abc") }} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BAD_QUERY"));
        QJsonArray tooMany;
        for (int i = 1; i <= search::kInboxMaxSkipped + 1; ++i) tooMany.append(QString::number(i));
        QVERIFY(ask({ {"pings", search::PingAll}, {"skipChannelIds", tooMany} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BAD_QUERY"));
        QVERIFY(ask({ {"pings", search::PingAll}, {"after", -5} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BAD_QUERY"));
        Q_UNUSED(spam); Q_UNUSED(secret); Q_UNUSED(own);

        member.send(MAGIC_BLOCK_SET, { {"userId", pId}, {"blocked", false} });
        QVERIFY(member.await(MAGIC_BLOCK_SET_RESPONSE, &f));
    }

    void forwardKeepsOnlyTrueCopies() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        namespace fwd = synapsys::model::forward;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame tree, f;
        QVERIFY(loginOwner(owner, &tree));
        owner.collect(300); owner.forget();

        QVERIFY(channelBatch(owner, {
            QJsonObject{ {"type", "create_category"}, {"name", "Forwards"}, {"client_id", "temp-fc"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "source"}, {"client_id", "temp-fs"}, {"category_id", "temp-fc"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "target"}, {"client_id", "temp-ft"}, {"category_id", "temp-fc"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "hidden"}, {"client_id", "temp-fh"}, {"category_id", "temp-fc"} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-fh"}, {"kind", "channel"},
                         {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject mapped = f.payload.value("mappings").toObject();
        const QString source = mapped.value("temp-fs").toString(), target = mapped.value("temp-ft").toString();
        const QString hidden = mapped.value("temp-fh").toString();
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t sourceKey = keyIn(tree, source), targetKey = keyIn(tree, target), hiddenKey = keyIn(tree, hidden);
        QVERIFY(sourceKey != 0 && targetKey != 0 && hiddenKey != 0);
        owner.collect(300); owner.forget();

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("forwarder"), &mName, &mPass, &mId));
        ProtocolClient member;
        QVERIFY(loginAs(member, mName, mPass));
        member.collect(300); member.forget();

        // Sends, and says what came back: the message, or the error.
        auto send = [](ProtocolClient& who, QJsonObject request, uint32_t key, const QString& text, QJsonObject* message) {
            const QString sealed = QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString()));
            request["content"] = sealed;
            who.send(MAGIC_CHAT_SEND, request);
            for (const Frame& fr : who.collect(1500)) {
                if (fr.magic == MAGIC_ERROR) return fr.payload.value("error").toString();
                const QJsonObject m = fr.payload.value("message").toObject();
                if (fr.magic == MAGIC_CHAT_MESSAGE && m.value("content").toString() == sealed) {
                    if (message) *message = m;
                    return QStringLiteral("ok");
                }
            }
            return QStringLiteral("nothing");
        };
        auto sentMs = [](const QJsonObject& m) { return QDateTime::fromString(m.value("timestamp").toString(), Qt::ISODate).toMSecsSinceEpoch(); };

        // The source: a reply header, a picture, a mention and words.
        QString error;
        const QString picture = uploadBlob(owner, QByteArray(300, 'p'), QString(), &error);
        QVERIFY2(!picture.isEmpty(), qPrintable(error));
        const QString keyA(43, QLatin1Char('a')), keyB(43, QLatin1Char('b'));
        const QString words = QStringLiteral("<@%1> the plan is **here**").arg(mId);
        const QString original = QStringLiteral("<reply:5><img:%1:%2:png:10x10:300:plan.png>").arg(picture, keyA) + words;
        QJsonObject sourceMsg;
        QCOMPARE(send(owner, { {"channelId", source}, {"attachments", QJsonArray{ picture }} }, sourceKey, original, &sourceMsg),
                 QStringLiteral("ok"));
        const QString ownerId = sourceMsg.value("userId").toString();
        owner.collect(300); owner.forget();

        // A true copy: its header, the picture uploaded again under a new key, the same words.
        const QString again = uploadBlob(member, QByteArray(300, 'q'), QString(), &error);
        QVERIFY2(!again.isEmpty(), qPrintable(error));
        fwd::Header from;
        from.channelId = source.toULongLong();
        from.messageId = sourceMsg.value("id").toString().toULongLong();
        from.authorId = ownerId.toULongLong();
        from.sentMs = sentMs(sourceMsg);
        from.name = QStringLiteral("owner");
        const QString copy = fwd::copyOf(original, from, { { picture, { again, keyB } } });
        QVERIFY(!copy.isEmpty());
        const QJsonObject asked{ {"messageId", sourceMsg.value("id").toString()} };

        // What is refused: other words, another author, files not named, no header, a bad source, a kind.
        const auto refused = [&](const QString& text, QJsonObject request) {
            if (!request.contains("channelId")) request["channelId"] = target;
            return send(member, request, targetKey, text, nullptr);
        };
        const QString invalid = QStringLiteral("FORWARD_INVALID");
        QCOMPARE(refused(QString(copy).replace(QStringLiteral("**here**"), QStringLiteral("there")),
                         { {"forward", asked}, {"attachments", QJsonArray{ again }} }), invalid);
        fwd::Header someoneElse = from;
        someoneElse.authorId = mId.toULongLong();
        QCOMPARE(refused(fwd::copyOf(original, someoneElse, { { picture, { again, keyB } } }),
                         { {"forward", asked}, {"attachments", QJsonArray{ again }} }), invalid);
        QCOMPARE(refused(copy, { {"forward", asked} }), invalid);
        QCOMPARE(refused(copy.mid(fwd::token(from).size()), { {"forward", asked}, {"attachments", QJsonArray{ again }} }), invalid);
        QCOMPARE(refused(copy, { {"forward", QJsonObject{ {"messageId", "abc"} }}, {"attachments", QJsonArray{ again }} }), invalid);
        QCOMPARE(refused(copy, { {"forward", asked}, {"attachments", QJsonArray{ again }}, {"kind", "post"} }), QStringLiteral("FORBIDDEN"));
        member.collect(300); member.forget();

        // Kept: stamped with where it came from, pinging nobody.
        QJsonObject forwarded;
        QCOMPARE(send(member, { {"channelId", target}, {"forward", asked}, {"attachments", QJsonArray{ again }} }, targetKey, copy, &forwarded),
                 QStringLiteral("ok"));
        const auto stamp = fwd::fromStamp(forwarded.value("forward"));
        QVERIFY(stamp.has_value());
        QVERIFY(fwd::agree(*stamp, from));
        QVERIFY(!forwarded.value("mentionEveryone").toBool());
        member.collect(300); member.forget();

        // It stays the copy it is: not edited, not even by its author.
        member.send(MAGIC_MSG_EDIT, { {"messageId", forwarded.value("id").toString()}, {"channelId", target},
                                      {"content", QString::fromStdString(NCCrypt(targetKey).msgEncrypt("changed"))} });
        bool editRefused = false;
        for (const Frame& fr : member.collect(1500))
            if (fr.magic == MAGIC_MSG_EDIT && fr.payload.value("error").toString() == QLatin1String("EDIT_FAILED")) editRefused = true;
        QVERIFY(editRefused);
        member.forget();

        // A forward of the forward keeps the first header, and the first stamp.
        const QString third = uploadBlob(member, QByteArray(300, 's'), QString(), &error);
        QVERIFY2(!third.isEmpty(), qPrintable(error));
        fwd::Header ignored = from;
        ignored.messageId = forwarded.value("id").toString().toULongLong();
        const QString copyOfCopy = fwd::copyOf(copy, ignored, { { again, { third, keyA } } });
        QCOMPARE(copyOfCopy.left(fwd::token(from).size()), fwd::token(from));
        QJsonObject twice;
        QCOMPARE(send(member, { {"channelId", source}, {"forward", QJsonObject{ {"messageId", forwarded.value("id").toString()} }},
                                {"attachments", QJsonArray{ third }} }, sourceKey, copyOfCopy, &twice), QStringLiteral("ok"));
        QVERIFY(fwd::agree(*fwd::fromStamp(twice.value("forward")), from));
        member.collect(300); member.forget();

        // Nothing it cannot see: a message in a channel hidden from it.
        QJsonObject secret;
        QCOMPARE(send(owner, { {"channelId", hidden} }, hiddenKey, QStringLiteral("not for members"), &secret), QStringLiteral("ok"));
        fwd::Header fromHidden;
        fromHidden.channelId = hidden.toULongLong();
        fromHidden.messageId = secret.value("id").toString().toULongLong();
        fromHidden.authorId = ownerId.toULongLong();
        fromHidden.sentMs = sentMs(secret);
        QCOMPARE(refused(fwd::copyOf(QStringLiteral("not for members"), fromHidden, {}),
                         { {"forward", QJsonObject{ {"messageId", secret.value("id").toString()} }} }), invalid);

        // From a direct message: only that it came from one.
        fwd::Header fromDm;
        fromDm.dm = true;
        fromDm.sentMs = 1700000000000;
        fromDm.name = QStringLiteral("robin");
        QJsonObject dmForward;
        QCOMPARE(send(member, { {"channelId", target}, {"forward", QJsonObject{ {"dm", true} }} }, targetKey,
                      fwd::token(fromDm) + QStringLiteral("happy to review"), &dmForward), QStringLiteral("ok"));
        QVERIFY(fwd::fromStamp(dmForward.value("forward"))->dm);
        QCOMPARE(refused(fwd::token(from) + QStringLiteral("happy to review"), { {"forward", QJsonObject{ {"dm", true} }} }), invalid);
        QCOMPARE(refused(fwd::token(fromDm) + QStringLiteral("x"), { {"forward", QJsonObject{ {"dm", true}, {"messageId", "1"} }} }),
                 invalid);
    }

    void usernamesAndBiosAreSealedAtRest() {
        REQUIRE_SERVER();

        ProtocolClient b;
        Frame f;
        QVERIFY(login(b, userB_, passB_, &f));
        b.collect(300); b.forget();

        const QString bio = QStringLiteral("a bio nobody should find in a dump");
        const QString status = QStringLiteral("a status nobody should find in a dump");
        b.send(MAGIC_UPDATE, { {"bio", bio}, {"customStatus", status} });
        QVERIFY(b.await(MAGIC_UPDATE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("user").toObject().value("bio").toString(), bio);
        QCOMPARE(f.payload.value("user").toObject().value("customStatus").toString(), status);

        QString why;
        const auto rows = server_.query(
            QStringLiteral("SELECT username, username_index, COALESCE(bio, ''), COALESCE(custom_status, '') FROM users"), &why);
        QVERIFY2(!rows.isEmpty(), qPrintable(why));

        static const QRegularExpression hex64(QStringLiteral("\\A[0-9a-f]{64}\\z"));
        for (const QVariantList& row : rows) {
            const QString stored = row.at(0).toString();
            QVERIFY2(stored != userA_ && stored != userB_ && stored != QLatin1String("admin"),
                     qPrintable(QStringLiteral("a username is stored as plain text: ") + stored));
            QVERIFY(hex64.match(row.at(1).toString()).hasMatch());
            QVERIFY2(!row.at(2).toString().contains(QStringLiteral("dump")), "a bio is stored as plain text");
            QVERIFY2(!row.at(3).toString().contains(QStringLiteral("dump")), "a status is stored as plain text");
        }

        // Found by the index, so a name still logs in whatever its case.
        ProtocolClient upper;
        QVERIFY(login(upper, userB_.toUpper(), passB_, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("user").toObject().value("username").toString(), userB_);
    }

    void aSoftDeletedMessageIsLeftOutOfHistory() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); b.collect(400);

        const QString id = sendAndHear(a, b, QStringLiteral("soon gone"));
        QVERIFY(!id.isEmpty());
        QVERIFY(!messageById(historyOf(b, channelId_), id).isEmpty());

        a.send(MAGIC_MSG_DELETE, { {"messageId", id}, {"channelId", channelId_} });
        Frame f;
        QVERIFY(b.await(MAGIC_MSG_DELETE_BROADCAST, &f));
        QVERIFY2(messageById(historyOf(b, channelId_), id).isEmpty(), "a deleted message still comes back with the history");
    }

    void deletingYourAccountTakesYourPassword() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("keeper"), &name, &pass, &id));
        ProtocolClient c;
        Frame f;
        QVERIFY(login(c, name, pass, &f));
        c.collect(300); c.forget();

        c.send(MAGIC_ACCOUNT_DELETE, { {"current", sha256Hex("not it")} });
        QVERIFY(c.await(MAGIC_ACCOUNT_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("WRONG_PASSWORD"));

        ProtocolClient again;
        QVERIFY(login(again, name, pass, &f));
        QCOMPARE(f.status, quint8(0));
    }

    void theOwnerCannotDeleteTheirAccount() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        owner.send(MAGIC_ACCOUNT_DELETE, { {"current", ownerPass_} });
        QVERIFY(owner.await(MAGIC_ACCOUNT_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("OWNER_CANNOT_DELETE"));
    }

    void aDeletedAccountLeavesItsMessagesUnderItsIdByDefault() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty() || ownerPass_.isEmpty()) QSKIP("channel or owner case did not run");

        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("leaver"), &name, &pass, &id));
        ProtocolClient c, other, b;
        Frame f;
        QVERIFY(login(c, name, pass, &f));
        QVERIFY(login(other, name, pass, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        c.collect(400); other.collect(400); b.collect(400);

        const QString msg = sendAndHear(c, b, QStringLiteral("written, then left"));
        QVERIFY(!msg.isEmpty());

        other.forget();
        c.send(MAGIC_ACCOUNT_DELETE, { {"current", pass} });
        QVERIFY(c.await(MAGIC_ACCOUNT_DELETE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        // Every other session of it ends, and says why.
        QVERIFY(other.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ACCOUNT_DELETED"));

        // Its message stays, under its id, with no name the server could give it.
        const QJsonObject kept = messageById(historyOf(b, channelId_), msg);
        QVERIFY2(!kept.isEmpty(), "the message went although it was to be kept");
        QCOMPARE(kept.value("userId").toString(), id);
        QCOMPARE(kept.value("username").toString(), QString());

        // Nothing is left to log into, and the name is free again.
        ProtocolClient gone;
        QVERIFY(login(gone, name, pass, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
        QString why;
        QVERIFY(server_.query(QStringLiteral("SELECT 1 FROM users WHERE user_id = %1").arg(id), &why).isEmpty());
        QVERIFY(server_.query(QStringLiteral("SELECT 1 FROM user_roles WHERE user_id = %1").arg(id), &why).isEmpty());
    }

    void deletingWithTheMessagesTakesThemOffTheChannel() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty() || ownerPass_.isEmpty()) QSKIP("channel or owner case did not run");

        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("eraser"), &name, &pass, &id));
        ProtocolClient c, b;
        Frame f;
        QVERIFY(login(c, name, pass, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        c.collect(400); b.collect(400);

        const QString msg = sendAndHear(c, b, QStringLiteral("take this with me"));
        QVERIFY(!msg.isEmpty());

        b.forget();
        c.send(MAGIC_ACCOUNT_DELETE, { {"current", pass}, {"removeMessages", true} });
        QVERIFY(c.await(MAGIC_ACCOUNT_DELETE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        // Whoever is reading the channel is told to reload it.
        QVERIFY(b.await(MAGIC_MSG_BULK_DELETE_BROADCAST, &f));
        QCOMPARE(f.payload.value("channelId").toString(), channelId_);
        QVERIFY(messageById(historyOf(b, channelId_), msg).isEmpty());
    }

    void deletingWithoutTheMetadataLeavesMessagesWithNoAuthor() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty() || ownerPass_.isEmpty()) QSKIP("channel or owner case did not run");

        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("ghost"), &name, &pass, &id));
        ProtocolClient c, b;
        Frame f;
        QVERIFY(login(c, name, pass, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        c.collect(400); b.collect(400);

        const QString msg = sendAndHear(c, b, QStringLiteral("nobody wrote this"));
        QVERIFY(!msg.isEmpty());

        c.send(MAGIC_ACCOUNT_DELETE, { {"current", pass}, {"removeMetadata", true} });
        QVERIFY(c.await(MAGIC_ACCOUNT_DELETE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        const QJsonObject kept = messageById(historyOf(b, channelId_), msg);
        QVERIFY2(!kept.isEmpty(), "the message went although only the metadata was to go");
        QCOMPARE(kept.value("userId").toString(), QString::number(synapsys::model::User::kDeletedUserId));
        QCOMPARE(kept.value("username").toString(), QString());

        // Nor does the audit log name it: that it joined and left stays, by nobody.
        ProtocolClient owner;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        QVERIFY(auditPage(owner, { {"group", "members"}, {"limit", 100} }, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY2(!QJsonDocument(f.payload).toJson().contains(id.toUtf8()), "the audit log still names an account deleted without its metadata");
        QCOMPARE(f.payload.value("entries").toArray().first().toObject().value("action").toString(),
                 QStringLiteral("member.self_delete"));
        QVERIFY(f.payload.value("entries").toArray().first().toObject().value("actor").toObject().value("forgotten").toBool());
    }

    void moderationIsRefusedToAPlainMember() {
        REQUIRE_SERVER();

        ProtocolClient b;
        Frame ignored;
        QVERIFY(login(b, userB_, passB_, &ignored));
        b.collect(500); b.forget();

        b.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("ban")}, {"userId", idA_} });

        Frame f;
        QVERIFY(b.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
        QVERIFY2(f.status != 0 || !f.payload.value("success").toBool(),
                 "a plain member was allowed to ban somebody");
    }

    void moderationOnAnUnknownUserFails() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        a.collect(500); a.forget();

        a.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("kick")},
                                          {"userId", QStringLiteral("999999999999")} });

        Frame f;
        QVERIFY(a.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
        QVERIFY2(f.status != 0 || !f.payload.value("success").toBool(),
                 "moderating a user who does not exist reported success");
    }

    // --- MAGIC_LOGOUT, and what an unknown magic does ---

    void logoutEndsTheSessionAndItsResumeTokens() {
        REQUIRE_SERVER();

        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("logout"), &name, &pass, &id));

        // Logged in on a token, as a remembered device is.
        ProtocolClient client;
        const QString token = loginForToken(client, name, pass);
        QVERIFY2(synapsys::auth::isResumeToken(token), qPrintable(token));
        client.collect(400); client.forget();

        // Logging out ends the connection...
        client.send(MAGIC_LOGOUT, {});
        QVERIFY2(client.awaitDisconnect(), "the server kept the session after a logout");

        // ...and the chain: a copy of the token taken before is worth nothing.
        ProtocolClient copy;
        Frame f;
        QVERIFY(resume(copy, token, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RESUME_REFUSED"));
        QCOMPARE(server_.query(QStringLiteral("SELECT chain_id FROM resume_chains WHERE user_id = %1").arg(id)).size(), 0);
    }

    void anUnknownMagicIsIgnoredWithoutDroppingTheConnection() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(400); client.forget();

        client.send(0x0BADF00D, { {"nonsense", true} });
        client.collect(500);

        // Still usable afterwards: an unknown request must not be fatal, or a
        // newer client talking to an older server would lose its session.
        QVERIFY2(client.connected(), "an unknown magic dropped the connection");

        client.send(MAGIC_AVATAR_REQUEST, { {"hashes", QJsonArray{}} });
        Frame f;
        QVERIFY2(client.await(MAGIC_AVATAR_RESPONSE, &f), "the connection stopped answering");
    }

    void aStreamOfUnknownMagicsEndsTheConnection() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(400); client.forget();

        // One is a newer client; a stream of them is something else, and
        // each one used to be a line in the log.
        for (int i = 0; i < 20; ++i) client.send(0x0BADF00D + quint32(i), { {"nonsense", i} });
        QVERIFY2(client.awaitDisconnect(5000), "twenty unknown magics kept the connection");
    }

    void aFrameLargerThanItsKindNeedsEndsTheConnection() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(400); client.forget();

        // A typing notice is a channel id. One that is 64 KiB is not one.
        client.send(MAGIC_TYPING_START, { {"channelId", channelId_}, {"pad", QString(64 * 1024, QLatin1Char('p'))} });
        QVERIFY2(client.awaitDisconnect(3000), "an oversized typing notice kept the connection");
    }

    void anOversizedHeaderIsRefusedBeforeItsBodyArrives() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(400); client.forget();

        // Only the header, declaring a body larger than any request needs. What
        // kind of request it is, is sealed inside, so the bound before the body
        // is the largest there is. The body is never sent: the server must not
        // wait for it, holding the buffer open, before deciding.
        QByteArray header(synapsys::network::SecureRequest::kHeaderSize, '\0');
        qToBigEndian<quint32>(6u * 1024u * 1024u, reinterpret_cast<uchar*>(header.data()));
        header.append(QByteArray(AEAD_NONCE_SIZE, '\0'));
        client.sendRaw(header);
        QVERIFY2(client.awaitDisconnect(3000), "the server waited for a body its header should have been refused for");

        // Before login, nothing allowed needs even 64 KiB.
        ProtocolClient fresh;
        QString error;
        QVERIFY2(fresh.open(server_.port(), &error), qPrintable(error));

        QByteArray small(synapsys::network::SecureRequest::kHeaderSize, '\0');
        qToBigEndian<quint32>(64u * 1024u, reinterpret_cast<uchar*>(small.data()));
        small.append(QByteArray(AEAD_NONCE_SIZE, '\0'));
        fresh.sendRaw(small);
        QVERIFY2(fresh.awaitDisconnect(3000), "a connection not logged in was let declare a frame no login needs");
    }

    void requestsBeforeLoginEndTheConnection() {
        REQUIRE_SERVER();

        // Before login only login, registration and recovery are accepted.
        // Anything else used to be refused with an answer, and every answer
        // is a frame the server has to write to a peer that may never read
        // it; now the connection simply ends, with nothing written. A sample
        // of clusters is enough to show the gate is on the shared path.
        const QVector<quint32> magics = {
            MAGIC_CHAT_SEND, MAGIC_CHANNEL_HISTORY, MAGIC_USER_MGMT_ACTION, MAGIC_AVATAR_REQUEST,
            MAGIC_DM_MESSAGE_SEND, MAGIC_CHANNEL_UNREAD_QUERY, MAGIC_MSG_LOOKUP, 0x0BADF00D,
        };

        for (const quint32 magic : magics) {
            ProtocolClient client;
            QString error;
            QVERIFY2(client.open(server_.port(), &error), qPrintable(error));
            client.forget();
            client.send(magic, { {"channelId", QStringLiteral("1")}, {"toUserId", idB_} });

            QVERIFY2(client.awaitDisconnect(3000),
                     qPrintable(QStringLiteral("magic 0x%1 before login kept the connection")
                                    .arg(magic, 8, 16, QLatin1Char('0'))));

            const auto frames = client.collect(0);
            if (!frames.isEmpty())
                QFAIL(qPrintable(QStringLiteral("magic 0x%1 before login was answered with 0x%2")
                                     .arg(magic, 8, 16, QLatin1Char('0'))
                                     .arg(frames.first().magic, 8, 16, QLatin1Char('0'))));
        }
    }

    void aLoginCanStillBeRetriedOnTheSameConnection() {
        REQUIRE_SERVER();

        // The gate counts frames, and a person who mistypes a password tries
        // again without reconnecting.
        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(MAGIC_LOGIN, { {"username", userA_}, {"password", sha256Hex(QStringLiteral("not it"))} });
        Frame f;
        QVERIFY(client.await(MAGIC_LOGIN_RESPONSE, &f));
        QVERIFY(f.status != 0);

        client.send(MAGIC_LOGIN, { {"username", userA_}, {"password", passA_} });
        QVERIFY(client.await(MAGIC_LOGIN_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
    }

    void tooManyFramesBeforeLoginEndTheConnection() {
        REQUIRE_SERVER();

        // Requests that are allowed before login, but more of them than any
        // login or recovery needs. Empty ones, which are refused before any
        // limiter or database is involved, so this costs the rest of the
        // suite nothing.
        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        QByteArray burst;
        for (int i = 0; i < 40; ++i) burst += client.layerSealForTest(MAGIC_LOGIN, QByteArrayLiteral("{}"));
        client.sendRaw(burst);

        QVERIFY2(client.awaitDisconnect(5000), "forty frames before login kept the connection");
        int answered = 0;
        for (const Frame& f : client.collect(0))
            if (f.magic == MAGIC_LOGIN_RESPONSE) ++answered;
        QVERIFY2(answered <= 16, qPrintable(QStringLiteral("%1 frames before login were answered").arg(answered)));
    }

    // --- Budgets: what one account or one address may do to the rest ---

    void aHistoryRequestCannotAskForEverything() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        a.collect(400); a.forget();

        // Zero used to mean "no limit" to the database.
        for (const int limit : { 0, -5, 100000 }) {
            a.send(MAGIC_CHANNEL_HISTORY, { {"channelId", channelId_}, {"limit", limit} });
            Frame f;
            QVERIFY2(a.await(MAGIC_CHANNEL_HISTORY, &f), "no history answer");
            QCOMPARE(f.status, quint8(0));
            const int got = f.payload.value("messages").toArray().size();
            QVERIFY2(got >= 1 && got <= 100, qPrintable(QStringLiteral("limit %1 returned %2 messages").arg(limit).arg(got)));
        }
    }

    void loginLockoutCountsEverySpellingOfAName() {
        REQUIRE_SERVER();

        // A third account, because the lockout this earns lasts a minute and
        // the two shared ones are needed afterwards.
        const QString name = QStringLiteral("carol%1").arg(QDateTime::currentMSecsSinceEpoch());
        const QString pass = sha256Hex("carol's real password");

        {
            ProtocolClient reg;
            QString error;
            QVERIFY2(reg.open(server_.port(), &error), qPrintable(error));

            reg.send(MAGIC_REGISTER, registration(name, pass, server_.inviteCode(21)));
            Frame f;
            QVERIFY(reg.await(MAGIC_REGISTER_RESPONSE, &f));
            QCOMPARE(f.status, quint8(0));
        }

        // The database compares names without case, so these are one account.
        // Five wrong guesses, each spelt differently, have to add up.
        const QStringList spellings = { name.toUpper(), name.toLower(), name.left(1).toUpper() + name.mid(1),
                                        name.left(2).toUpper() + name.mid(2), name.left(3).toUpper() + name.mid(3) };
        for (const QString& spelt : spellings) {
            ProtocolClient c;
            QString error;
            QVERIFY2(c.open(server_.port(), &error), qPrintable(error));

            c.send(MAGIC_LOGIN, { {"username", spelt}, {"password", sha256Hex("wrong")} });
            Frame f;
            QVERIFY(c.await(MAGIC_LOGIN_RESPONSE, &f));
            QVERIFY(f.status != 0);
        }

        ProtocolClient c;
        QString error;
        QVERIFY2(c.open(server_.port(), &error), qPrintable(error));

        c.send(MAGIC_LOGIN, { {"username", name}, {"password", pass} });
        Frame f;
        QVERIFY(c.await(MAGIC_LOGIN_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TOO_MANY_ATTEMPTS"));
    }

    // --- MAGIC_LOGIN_RESUME: back in without the password, once per token ---

    /** @brief A loopback address of its own, so refusals spend a budget nothing else uses. */
    static QHostAddress resumeAddress() { return QHostAddress(QStringLiteral("127.0.0.77")); }

    /** @brief Opens a connection and resumes with @p token; the answer goes to @p out. */
    bool resume(ProtocolClient& client, const QJsonValue& token, Frame* out) {
        client.setSourceAddress(resumeAddress());
        QString error;
        if (!client.open(server_.port(), &error)) return false;
        client.send(MAGIC_LOGIN_RESUME, { {"token", token} });
        return client.await(MAGIC_LOGIN_RESPONSE, out);
    }

    /** @return The resume token a login that asks for one is handed, or an empty string. */
    QString loginForToken(ProtocolClient& client, const QString& name, const QString& pass) {
        client.setSourceAddress(resumeAddress());
        QString error;
        if (!client.open(server_.port(), &error)) return {};
        client.send(MAGIC_LOGIN, { {"username", name}, {"password", pass}, {"resume", true} });
        Frame f;
        if (!client.await(MAGIC_LOGIN_RESPONSE, &f) || f.status != 0) return {};
        return f.payload.value("resumeToken").toString();
    }

    void aResumeTokenLogsBackInOnceAndHandsOutTheNext() {
        REQUIRE_SERVER();

        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("resume"), &name, &pass, &id));

        // Only to a login that asks.
        ProtocolClient plain;
        Frame f;
        QVERIFY(login(plain, name, pass, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(!f.payload.contains("resumeToken"));
        plain.close();

        ProtocolClient first;
        const QString t0 = loginForToken(first, name, pass);
        QVERIFY2(synapsys::auth::isResumeToken(t0), qPrintable(t0));
        first.close();

        // The server keeps the chain and a digest of the secret, never the secret.
        auto rows = server_.query(QStringLiteral("SELECT chain_id, current_hash FROM resume_chains WHERE user_id = %1").arg(id));
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().at(0).toString(), t0.left(32));
        QVERIFY(rows.first().at(1).toString() != t0.mid(32));

        // Back in as the account, without the password, and handed the next one.
        ProtocolClient second;
        QVERIFY(resume(second, t0, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("user").toObject().value("userId").toString(), id);
        QVERIFY(f.payload.value("channels").isArray());
        const QString t1 = f.payload.value("resumeToken").toString();
        QVERIFY(synapsys::auth::isResumeToken(t1));
        QVERIFY(t1 != t0);
        QCOMPARE(t1.left(32), t0.left(32));
        second.close();

        // An answer lost on the way costs nothing: the token before it still works.
        ProtocolClient third;
        QVERIFY(resume(third, t0, &f));
        QCOMPARE(f.status, quint8(0));
        const QString t2 = f.payload.value("resumeToken").toString();
        QVERIFY(synapsys::auth::isResumeToken(t2) && t2 != t1);
        third.close();

        // Once the newest is used, every one before it is used up. A session
        // it opened stays, until one of those is used again.
        ProtocolClient fourth;
        QVERIFY(resume(fourth, t2, &f));
        QCOMPARE(f.status, quint8(0));
        const QString t3 = f.payload.value("resumeToken").toString();
        QVERIFY(synapsys::auth::isResumeToken(t3));
        fourth.collect(300); fourth.forget();

        ProtocolClient copy;
        QVERIFY(resume(copy, t0, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RESUME_REFUSED"));

        // Used again, a token ends its chain and what the chain opened.
        Frame told;
        QVERIFY2(fourth.await(MAGIC_ERROR, &told), "a session of the ended chain was not told");
        QCOMPARE(told.payload.value("error").toString(), QStringLiteral("SESSION_REVOKED"));
        QVERIFY(fourth.awaitDisconnect());

        ProtocolClient late;
        QVERIFY(resume(late, t3, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RESUME_REFUSED"));
        QCOMPARE(server_.query(QStringLiteral("SELECT chain_id FROM resume_chains WHERE user_id = %1").arg(id)).size(), 0);

        // The password still works, and starts a chain of its own.
        ProtocolClient again;
        QVERIFY(synapsys::auth::isResumeToken(loginForToken(again, name, pass)));
    }

    void aResumeTokenIsTakenOnlyAsOne() {
        REQUIRE_SERVER();

        Frame f;
        QByteArray random(48, Qt::Uninitialized);
        randombytes_buf(random.data(), static_cast<size_t>(random.size()));

        // Not shaped like one, or shaped like one the server never handed out.
        for (const QJsonValue& token : { QJsonValue(QStringLiteral("abc")), QJsonValue(12),
                                         QJsonValue(QString::fromLatin1(random.toHex()).toUpper()),
                                         QJsonValue(QString::fromLatin1(random.toHex())) }) {
            ProtocolClient c;
            QVERIFY(resume(c, token, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RESUME_REFUSED"));
            QVERIFY(!f.payload.contains("user"));
        }

        // One identity per connection.
        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("resonce"), &name, &pass, &id));
        ProtocolClient c;
        const QString token = loginForToken(c, name, pass);
        QVERIFY(synapsys::auth::isResumeToken(token));
        c.send(MAGIC_LOGIN_RESUME, { {"token", token} });
        QVERIFY(c.await(MAGIC_LOGIN_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ALREADY_LOGGED_IN"));
    }

    void aNewPasswordEndsEveryOtherDevicesTokens() {
        REQUIRE_SERVER();

        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("resgone"), &name, &pass, &id));

        ProtocolClient here, there;
        const QString mine = loginForToken(here, name, pass);
        const QString theirs = loginForToken(there, name, pass);
        QVERIFY(synapsys::auth::isResumeToken(mine) && synapsys::auth::isResumeToken(theirs));
        there.close();
        here.collect(300); here.forget();

        here.send(MAGIC_UPDATE, { {"current", pass}, {"new", sha256Hex(name + QStringLiteral(" new password"))} });
        Frame f;
        QVERIFY(here.await(MAGIC_UPDATE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));

        // The device that changed it goes on; every other one is asked for the new password.
        ProtocolClient elsewhere;
        QVERIFY(resume(elsewhere, theirs, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RESUME_REFUSED"));

        here.close();
        ProtocolClient back;
        QVERIFY(resume(back, mine, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("user").toObject().value("userId").toString(), id);
    }

    void dmKeyMaterialOfTheWrongShapeIsNotKept() {
        REQUIRE_SERVER();

        ProtocolClient b, a;
        Frame ignored;
        QVERIFY(login(b, userB_, passB_, &ignored));
        QVERIFY(login(a, userA_, passA_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        // A key that is not 32 bytes is not a key. Every client hands what
        // the server relays straight to libsodium, which reads 32 bytes from
        // wherever it is pointed, so the server does not pass these on.
        b.send(MAGIC_DM_KEY_UPLOAD, { {"publicKey", QStringLiteral("abcd")}, {"signPublicKey", randomB64Key(crypto_sign_PUBLICKEYBYTES)} });
        b.send(MAGIC_DM_KEY_UPLOAD, { {"publicKey", randomHexKey()}, {"signPublicKey", randomB64Key(5)} });
        b.send(MAGIC_PREKEY_UPLOAD, {
            {"spk", QJsonObject{ {"keyId", "77"}, {"publicKey", randomB64Key(3)}, {"signature", randomB64Key(crypto_sign_BYTES)}, {"createdAtMs", "1"} }},
            {"opks", QJsonArray{ QJsonObject{ {"keyId", "78"}, {"publicKey", randomB64Key(2)} } }}
        });
        b.collect(500);

        a.send(MAGIC_DM_IDENTITY_REQUEST, { {"userId", idB_} });
        Frame identity;
        QVERIFY(a.await(MAGIC_DM_IDENTITY_RESPONSE, &identity));
        if (identity.status == 0) {
            QCOMPARE(identity.payload.value("dhPublicKey").toString().size(), 2 * crypto_scalarmult_BYTES);
            QCOMPARE(QByteArray::fromBase64(identity.payload.value("signPublicKey").toString().toLatin1()).size(),
                     int(crypto_sign_PUBLICKEYBYTES));
        }

        a.send(MAGIC_PREKEY_BUNDLE_REQUEST, { {"userId", idB_} });
        Frame bundle;
        QVERIFY(a.await(MAGIC_PREKEY_BUNDLE_RESPONSE, &bundle));

        if (bundle.status == 0) {
            const QJsonObject spk = bundle.payload.value("spk").toObject();
            QCOMPARE(QByteArray::fromBase64(spk.value("publicKey").toString().toLatin1()).size(), int(crypto_scalarmult_BYTES));
            QVERIFY(spk.value("keyId").toString() != QLatin1String("77"));
            if (bundle.payload.contains("opk"))
                QVERIFY(bundle.payload.value("opk").toObject().value("keyId").toString() != QLatin1String("78"));
        }
    }

    /**
     * @brief Sends a burst of large messages and then one more, and times the last one's arrival.
     * @return Milliseconds from sending the last message to @p listener having it, or -1.
     */
    qint64 timeAMessageBehindFiller(ProtocolClient& talker, ProtocolClient& listener, int fillers) {
        const QString filler(8000, QLatin1Char('y'));
        for (int i = 0; i < fillers; ++i)
            talker.send(MAGIC_CHAT_SEND, { {"content", filler}, {"channelId", channelId_} });

        const QString marker = QStringLiteral("after the filler %1").arg(QDateTime::currentMSecsSinceEpoch());
        QElapsedTimer clock;
        clock.start();
        talker.send(MAGIC_CHAT_SEND, { {"content", marker}, {"channelId", channelId_} });

        QElapsedTimer sinceTalkerRead;
        sinceTalkerRead.start();
        while (clock.elapsed() < 15000) {
            // The talker reads too, now and then, as a real client does: its
            // own messages come back to it, and it must not become a silent
            // peer itself.
            if (sinceTalkerRead.elapsed() > 500) {
                talker.collect(1);
                sinceTalkerRead.restart();
            }

            Frame f;
            if (!listener.await(MAGIC_CHAT_MESSAGE, &f, 100)) continue;
            if (f.payload.value("message").toObject().value("content").toString() == marker) return clock.elapsed();
        }
        return -1;
    }

    void aMemberWhoStopsReadingDoesNotHoldUpTheOthers() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        // Three members of one channel. One logs in and then takes nothing
        // more off the wire; the other two go on talking. The server used to
        // write every broadcast to every member in turn, waiting on each, so
        // once the silent one's buffers were full each message between the
        // other two waited out the silent one's stall budget first.
        ProtocolClient listener, talker;
        Frame ignored;
        QVERIFY(login(listener, userA_, passA_, &ignored));
        QVERIFY(login(talker, userB_, passB_, &ignored));
        listener.collect(300); listener.forget();
        talker.collect(300); talker.forget();

        // First with nobody silent, for how long the same burst takes anyway.
        constexpr int kFillers = 40;
        const qint64 alone = timeAMessageBehindFiller(talker, listener, kFillers);
        QVERIFY2(alone >= 0, "the message after the filler never arrived, with nobody silent");
        talker.collect(300); listener.collect(300);

        ProtocolClient silent;
        QString error;
        QVERIFY2(silent.open(server_.port(), &error), qPrintable(error));
        silent.pinReceiveBuffer(64 * 1024);
        silent.send(MAGIC_LOGIN, { {"username", userA_}, {"password", passA_} });
        QVERIFY(silent.await(MAGIC_LOGIN_RESPONSE, &ignored));
        silent.collect(300); silent.forget();
        listener.collect(300); talker.collect(300);

        // Several times what the silent member's pinned receive buffer and
        // the server's send buffer for it can hold between them.
        const qint64 beside = timeAMessageBehindFiller(talker, listener, kFillers);
        qInfo().noquote() << QStringLiteral("a message behind %1 large ones took %2 ms, and %3 ms beside a member not reading")
                                 .arg(kFillers).arg(alone).arg(beside);

        QVERIFY2(beside >= 0, "the message after the filler never reached the member who was reading");
        QVERIFY2(beside < alone + 1500,
                 qPrintable(QStringLiteral("a message took %1 ms beside a member not reading, %2 ms without")
                                .arg(beside).arg(alone)));
        QVERIFY2(server_.serverStillRunning(), "the server died");
    }

    void aPeerThatStopsReadingIsDroppedAndTheRestGoOn() {
        REQUIRE_SERVER();

        // One that logs in and then takes nothing more off the wire. Every
        // broadcast reaches it in turn, and the thread sending each one used
        // to wait two minutes on it, so the whole server went quiet.
        ProtocolClient reader;
        QString error;
        QVERIFY2(reader.open(server_.port(), &error), qPrintable(error));
        reader.pinReceiveBuffer(64 * 1024);
        reader.send(MAGIC_LOGIN, { {"username", userA_}, {"password", passA_} });
        Frame ignored;
        QVERIFY(reader.await(MAGIC_LOGIN_RESPONSE, &ignored));
        reader.collect(300); reader.forget();

        ProtocolClient talker;
        QVERIFY(login(talker, userB_, passB_, &ignored));
        talker.collect(300); talker.forget();

        // Enough to fill the reader's pinned receive buffer and the server's
        // send buffer for it several times over; past that, every send to it
        // blocks until the stall budget runs out.
        const QString filler(8000, QLatin1Char('x'));
        for (int i = 0; i < 150; ++i)
            talker.send(MAGIC_CHAT_SEND, { {"content", filler}, {"channelId", channelId_} });

        // The reader stays silent, not read at all, for long enough for its
        // buffers to fill and the stall budget to run out; the talker keeps
        // reading meanwhile, as a real client would. Only then is the reader
        // read, to find the hangup queued behind what it never took.
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 8000) talker.collect(250);

        QVERIFY2(reader.awaitDisconnect(15000),
                 qPrintable(QStringLiteral("the peer that stopped reading kept its connection: %1").arg(reader.describe())));
        qInfo().noquote() << QStringLiteral("a silent peer was gone after %1 ms").arg(clock.elapsed());

        // Everyone else carries on, and the server is still there.
        talker.forget();
        talker.send(MAGIC_AVATAR_REQUEST, { {"hashes", QJsonArray{}} });
        Frame f;
        QVERIFY2(talker.await(MAGIC_AVATAR_RESPONSE, &f, 20000), "the rest of the server stayed stuck behind a silent peer");
        QVERIFY2(server_.serverStillRunning(), "the server died");
    }

    void aFloodOfMessagesIsRefused() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        a.collect(400); a.forget();

        // Well past the suite's limit of 200 in ten seconds.
        for (int i = 0; i < 230; ++i)
            a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("flood %1").arg(i)}, {"channelId", channelId_} });

        bool refused = false;
        QElapsedTimer clock;
        clock.start();
        while (!refused && clock.elapsed() < 20000) {
            for (const Frame& f : a.collect(500))
                if (f.magic == MAGIC_ERROR && f.payload.value("error").toString() == QLatin1String("RATE_LIMITED")) refused = true;
        }
        QVERIFY2(refused, "230 messages in a burst were all accepted");
        QVERIFY2(a.connected(), "a flood should be refused, not disconnected");
    }

    void aConnectionThatNeverLogsInIsDropped() {
        REQUIRE_SERVER();

        // Silent from the start, and silent after the handshake: both are
        // slots held for nothing, and both go once the budget is spent.
        QTcpSocket silent;
        silent.connectToHost(QHostAddress::LocalHost, server_.port());
        QVERIFY(silent.waitForConnected(3000));

        ProtocolClient shaken;
        QString error;
        QVERIFY2(shaken.open(server_.port(), &error), qPrintable(error));

        QElapsedTimer clock;
        clock.start();
        QVERIFY2(shaken.awaitDisconnect(12000), "a handshaken connection that never logged in was kept");

        while (silent.state() == QAbstractSocket::ConnectedState && clock.elapsed() < 12000) {
            silent.waitForReadyRead(200);
            silent.readAll();
        }
        QVERIFY2(silent.state() != QAbstractSocket::ConnectedState, "a connection that never spoke was kept");
        qInfo().noquote() << QStringLiteral("idle connections were dropped after %1 ms").arg(clock.elapsed());
    }

    void aSocketThatNeverHandshakesGoesBeforeTheLoginDeadline() {
        REQUIRE_SERVER();

        // Two budgets: the suite gives a handshake two seconds and a login
        // four. A real client handshakes in a round trip, so a socket that
        // has not is gone well before one that has and is still deciding.
        QTcpSocket silent;
        silent.connectToHost(QHostAddress::LocalHost, server_.port());
        QVERIFY(silent.waitForConnected(3000));

        ProtocolClient shaken;
        QString error;
        QVERIFY2(shaken.open(server_.port(), &error), qPrintable(error));

        QElapsedTimer clock;
        clock.start();
        while (silent.state() == QAbstractSocket::ConnectedState && clock.elapsed() < 3500) {
            silent.waitForReadyRead(100);
            silent.readAll();
        }
        QVERIFY2(silent.state() != QAbstractSocket::ConnectedState,
                 "a socket that never handshook outlived the handshake deadline");
        qInfo().noquote() << QStringLiteral("a socket without a handshake was dropped after %1 ms").arg(clock.elapsed());

        shaken.collect(50);   // reads, so a hangup would be noticed
        QVERIFY2(shaken.connected(), "a handshaken connection was dropped before its login deadline");
    }

    void connectionsWaitingToLogInMakeWayForNewOnes() {
        REQUIRE_SERVER();

        // The suite allows thirty connections per address that have not
        // logged in. Past that, a new one is not refused: the oldest is
        // dropped instead, so a host sitting on idle sockets pushes out its
        // own and never keeps a real client from getting in.
        constexpr int kOpened = 36;
        std::vector<std::unique_ptr<QTcpSocket>> held;
        for (int i = 0; i < kOpened; ++i) {
            auto s = std::make_unique<QTcpSocket>();
            s->connectToHost(QHostAddress::LocalHost, server_.port());
            QVERIFY(s->waitForConnected(3000));
            held.push_back(std::move(s));
        }

        QTest::qWait(300);

        // Under the handshake deadline still, so whatever is gone was evicted.
        QVector<bool> alive;
        for (auto& s : held) {
            s->waitForReadyRead(20);
            s->readAll();
            alive << (s->state() == QAbstractSocket::ConnectedState);
        }

        const int kept = int(alive.count(true));
        qInfo().noquote() << QStringLiteral("%1 of %2 connections waiting to log in were kept").arg(kept).arg(kOpened);

        QVERIFY2(kept <= 30, qPrintable(QStringLiteral("%1 connections from one address were left waiting").arg(kept)));
        for (int i = kOpened - 5; i < kOpened; ++i)
            QVERIFY2(alive[i], qPrintable(QStringLiteral("connection %1, one of the newest, was dropped").arg(i + 1)));

        // Oldest first: once one is kept, every later one is too.
        const int firstKept = int(alive.indexOf(true));
        for (int i = firstKept; i < kOpened; ++i)
            QVERIFY2(alive[i], qPrintable(QStringLiteral("connection %1 was dropped while older ones were kept").arg(i + 1)));

        // And a client gets in regardless.
        ProtocolClient client;
        Frame f;
        QVERIFY2(login(client, userA_, passA_, &f), "a client could not log in past the idle sockets");
        QCOMPARE(f.status, quint8(0));

        for (auto& s : held) s->abort();
    }

    void aPeerPipeliningBeforeLoginDoesNotDelayAnotherLogin() {
        REQUIRE_SERVER();

        // Peers that handshake, then pipeline thousands of requests and read
        // none of the answers. Every answer used to be written by the worker
        // handling the request, blocking on a peer that would never take it,
        // so a score of these held the whole pool and nobody could log in.
        // Half send requests that are not allowed before login, half send
        // empty logins, which are, but far more than any login needs.
        constexpr int kPeers = 28;
        constexpr int kFrames = 15000;

        // How long a login takes here anyway, for comparison: it is an Argon2
        // and several database round trips, and on a busy machine that alone
        // can be a second or more.
        qint64 unhindered = 0;

        {
            ProtocolClient control;
            QElapsedTimer clock;
            clock.start();
            Frame f;
            QVERIFY2(login(control, userB_, passB_, &f), "no login with nobody pipelining");
            unhindered = clock.elapsed();
        }

        std::vector<std::unique_ptr<ProtocolClient>> peers;
        std::vector<QByteArray> bursts;
        for (int i = 0; i < kPeers; ++i) {
            auto c = std::make_unique<ProtocolClient>();
            QString error;
            QVERIFY2(c->open(server_.port(), &error), qPrintable(error));
            c->pinReceiveBuffer(64 * 1024);
            const quint32 magic = (i % 2) ? MAGIC_LOGIN : MAGIC_AVATAR_REQUEST;
            const QByteArray body = (i % 2) ? QByteArrayLiteral("{}") : QByteArrayLiteral("{\"hashes\":[]}");
            QByteArray burst;
            for (int f = 0; f < kFrames; ++f) burst += c->layerSealForTest(magic, body);
            bursts.push_back(burst);
            peers.push_back(std::move(c));
        }

        // All at once, so they are all at it together, the way a pool is
        // exhausted; sealed beforehand, because sealing this much takes a
        // while and the first would otherwise be over before the last began.
        for (int i = 0; i < kPeers; ++i) peers[i]->sendRaw(bursts[i]);
        QElapsedTimer sinceBurst;
        sinceBurst.start();

        // Long enough for the event loop to write what Qt still holds of
        // each burst, as far as the server takes it.
        QTest::qWait(500);

        ProtocolClient client;
        QElapsedTimer clock;
        clock.start();
        Frame f;
        QVERIFY2(login(client, userB_, passB_, &f), "no login while peers pipelined requests");
        const qint64 took = clock.elapsed();
        qInfo().noquote() << QStringLiteral("a login took %1 ms beside %2 peers pipelining before login, %3 ms without")
                                 .arg(took).arg(kPeers).arg(unhindered);

        QCOMPARE(f.status, quint8(0));
        QVERIFY2(took < unhindered + 1500,
                 qPrintable(QStringLiteral("a login took %1 ms beside them, %2 ms without").arg(took).arg(unhindered)));

        // Cut off at the first request it may not make, or the first past
        // the cap, not after a stall budget spent waiting on it.
        for (auto& c : peers)
            QVERIFY2(c->awaitDisconnect(int(std::max<qint64>(1, 2500 - sinceBurst.elapsed()))),
                     qPrintable(QStringLiteral("a peer pipelining before login still had its connection %1 ms on")
                                    .arg(sinceBurst.elapsed())));
        QVERIFY2(server_.serverStillRunning(), "the server died");
    }

    void oneAddressCannotHoldEveryConnection() {
        REQUIRE_SERVER();

        // The suite's cap is forty per address. Connections past it are
        // refused the way a full server refuses, so a client shows it.
        // Logged in one at a time: connections that have not logged in are
        // capped well below forty on their own, and make way for each other
        // rather than being refused, which has its own case above.
        //
        // Each reads what it is sent, as a real client would. One that stops
        // is dropped once its peer has taken nothing for the stall budget,
        // and a login is followed by history, DM state and a roster each
        // time anyone else arrives.
        std::vector<std::unique_ptr<ProtocolClient>> held;
        for (int i = 0; i < 40; ++i) {
            auto c = std::make_unique<ProtocolClient>();
            Frame f;
            if (!login(*c, userB_, passB_, &f)) break;
            c->collect(200);
            held.push_back(std::move(c));
            if (i % 4 == 3)
                for (auto& h : held) h->collect(1);
        }

        qInfo().noquote() << QStringLiteral("%1 connections from one address logged in").arg(held.size());

        QTcpSocket extra;
        extra.connectToHost(QHostAddress::LocalHost, server_.port());
        QVERIFY(extra.waitForConnected(3000));

        // The refusal arrives and the server hangs up in one go, and Qt may
        // report the hangup rather than the data: read either way.
        QByteArray reply;
        QElapsedTimer clock;
        clock.start();
        while (extra.state() == QAbstractSocket::ConnectedState && clock.elapsed() < 2000) {
            extra.waitForReadyRead(100);
            reply += extra.readAll();
        }
        QVERIFY2(held.size() >= 39, qPrintable(QStringLiteral("refused after only %1 connections").arg(held.size())));
        QVERIFY2(reply.contains("SERVER_FULL") || extra.state() != QAbstractSocket::ConnectedState,
                 "a connection past the per-address cap was admitted");

        held.clear();
        QTest::qWait(500);

        // With them gone the address gets in again.
        ProtocolClient again;
        QString error;
        QVERIFY2(again.open(server_.port(), &error), qPrintable(error));
    }

    // --- The reactor itself ---

    void aClientThatVanishesMidFrameDoesNotDisturbTheRest() {
        REQUIRE_SERVER();

        // The survivor connects first, deliberately. Connecting after a burst
        // of disconnects is a different thing entirely, and it has its own
        // case below because the server currently fails it.
        ProtocolClient survivor;
        Frame ignored;
        QVERIFY(login(survivor, userA_, passA_, &ignored));
        survivor.collect(400); survivor.forget();

        // Half a frame, then gone. The reactor has to tear this down without
        // touching the connection next to it.
        {
            QTcpSocket rude;
            rude.connectToHost(QHostAddress::LocalHost, server_.port());
            QVERIFY(rude.waitForConnected(3000));
            rude.write(QByteArray(7, '\x01'));   // shorter than a frame header
            rude.flush();
            rude.abort();
        }

        QTest::qWait(500);

        survivor.send(MAGIC_AVATAR_REQUEST, { {"hashes", QJsonArray{}} });
        Frame f;
        QVERIFY2(survivor.await(MAGIC_AVATAR_RESPONSE, &f), "a neighbouring client stopped being answered");
        QVERIFY2(server_.serverStillRunning(), "the server died");
    }

    void aBurstOfLoginsSendsFewerRosters() {
        REQUIRE_SERVER();

        ProtocolClient observer;
        Frame ignored;
        QVERIFY(login(observer, userA_, passA_, &ignored));

        // Past any interval a previous case left running.
        observer.collect(1500); observer.forget();

        // Handshaken first and then logged in together, so the logins land
        // close together however busy the machine is: one a second apart
        // would rightly be a roster each.
        constexpr int kLogins = 6;
        std::vector<std::unique_ptr<ProtocolClient>> crowd;
        for (int i = 0; i < kLogins; ++i) {
            auto c = std::make_unique<ProtocolClient>();
            QString error;
            QVERIFY2(c->open(server_.port(), &error), qPrintable(error));
            crowd.push_back(std::move(c));
        }

        for (auto& c : crowd) c->send(MAGIC_LOGIN, { {"username", userB_}, {"password", passB_} });

        // Read in turns, as clients each reading their own socket would: one
        // left unread while the others are waited on in sequence is dropped
        // once it has taken nothing for the stall budget.
        std::vector<bool> answered(kLogins, false);
        int done = 0;
        QElapsedTimer clock;
        clock.start();
        while (done < kLogins && clock.elapsed() < 15000) {
            for (int i = 0; i < kLogins; ++i) {
                if (answered[i]) { crowd[i]->collect(1); continue; }
                if (crowd[i]->await(MAGIC_LOGIN_RESPONSE, &ignored, 1)) { answered[i] = true; ++done; }
            }
        }
        QCOMPARE(done, kLogins);
        for (auto& c : crowd) c->collect(100);

        // A change goes to every connection, and each of these logins used to
        // send one of its own; now the changes of a burst fold into a few.
        int rosters = 0;
        QStringList sizes;
        for (const Frame& f : observer.collect(2500)) {
            QVERIFY2(f.magic != MAGIC_USER_LIST_UPDATE, "a connection with a roster was sent all of it again");
            if (f.magic != MAGIC_USER_LIST_DELTA) continue;
            ++rosters;
            sizes << QString::number(f.payload.value("changed").toArray().size());
        }
        const QJsonObject last = observer.roster();

        qInfo().noquote() << QStringLiteral("%1 logins in a row sent %2 change(s), carrying %3 entries")
                                 .arg(kLogins).arg(rosters).arg(sizes.join(QStringLiteral(", ")));
        QVERIFY2(rosters >= 1, "nobody was told about a burst of logins");
        QVERIFY2(rosters < kLogins, qPrintable(QStringLiteral("%1 logins sent %2 rosters").arg(kLogins).arg(rosters)));

        // Folded, not dropped: the roster as the observer holds it has the
        // account that logged in, once, however many sessions it has.
        int listed = 0;
        for (const QJsonValue& v : last.value("activeUsers").toArray())
            if (v.toObject().value("username").toString() == userB_) ++listed;
        QVERIFY2(listed == 1, qPrintable(QStringLiteral("the roster after the burst listed the account %1 times").arg(listed)));
    }

    /**
     * @brief Runs last, with the crowd case, because it leaves a mess.
     *
     * Two dozen clients disconnecting at once stalls the server's accept path
     * for seconds - see aNewClientGetsInWhileACrowdIsLeaving. Until that is
     * fixed, anything scheduled after this fails for a reason that has nothing
     * to do with what it was testing.
     */
    void manyClientsAtOnce() {
        REQUIRE_SERVER();

        // One thread reads all of these now. If the reactor loses a wakeup or
        // fails to re-arm a socket, a client stops being answered and this is
        // where that shows up.
        constexpr int kClients = 24;

        std::vector<std::unique_ptr<ProtocolClient>> clients;
        for (int i = 0; i < kClients; ++i) {
            auto c = std::make_unique<ProtocolClient>();
            QString error;
            QVERIFY2(c->open(server_.port(), &error), qPrintable(error));
            clients.push_back(std::move(c));
        }

        for (auto& c : clients)
            c->send(MAGIC_LOGIN, { {"username", userB_}, {"password", passB_} });

        int answered = 0;
        for (auto& c : clients) {
            Frame f;
            if (c->await(MAGIC_LOGIN_RESPONSE, &f, 15000)) ++answered;
        }
        QCOMPARE(answered, kClients);
    }

    /**
     * @brief A new client still gets in while a crowd is leaving, eventually.
     *
     * Two dozen clients disconnecting at once produce, per departure, a
     * teardown, a status broadcast and a rebuilt roster, all of which take
     * ServerState::mutex. std::mutex is unfair, so the accept thread can be
     * starved of it: the connection is accepted by the kernel and then not
     * picked up for seconds, with no capacity refusal and nothing in the log.
     *
     * Asserted as a generous deadline rather than a single attempt, because
     * the stall is real and intermittent - about half of runs - and a test
     * that failed on the first try would be flaky rather than informative.
     *
     * The measured figure is the point of this case, not the pass: it has been
     * seen at 31 seconds. The qInfo line is what to watch. Tighten the deadline
     * once the stall is fixed, and this becomes its regression test.
     */
    void aNewClientGetsInWhileACrowdIsLeaving() {
        REQUIRE_SERVER();

        constexpr int kCrowd = 24;
        constexpr int kDeadlineMs = 60000;

        std::vector<std::unique_ptr<ProtocolClient>> crowd;
        for (int i = 0; i < kCrowd; ++i) {
            auto c = std::make_unique<ProtocolClient>();
            QString error;
            if (!c->open(server_.port(), &error)) QSKIP(qPrintable(error));
            c->send(MAGIC_LOGIN, { {"username", userB_}, {"password", passB_} });
            Frame f;
            QVERIFY(c->await(MAGIC_LOGIN_RESPONSE, &f, 15000));
            crowd.push_back(std::move(c));
        }

        crowd.clear();   // everybody leaves at once

        QElapsedTimer clock;
        clock.start();

        bool in = false;
        QString error;
        while (!in && clock.elapsed() < kDeadlineMs) {
            ProtocolClient latecomer;
            in = latecomer.open(server_.port(), &error);
            if (!in) QTest::qWait(250);
        }

        qInfo().noquote() << QStringLiteral("a new connection took %1 ms to be accepted")
                                 .arg(clock.elapsed());

        if (!in) {
            // Printed because this case is a known intermittent failure and
            // the counters are where the next investigation should start.
            const QString log = server_.serverOutput();
            qWarning() << "accept-loop errors:" << log.count(QStringLiteral("Problem with client connecting"));
            qWarning() << "capacity refusals:" << log.count(QStringLiteral("At capacity"));
            qWarning() << "pool exhausted:"    << log.count(QStringLiteral("pooled connections are busy"));
            qWarning().noquote() << "tail of the server log:" << log.right(600);
        }
        QVERIFY2(in, qPrintable(QStringLiteral("no new connection within %1 ms: %2")
                                    .arg(kDeadlineMs).arg(error)));
    }

    // Last: it restarts the server.
    void aChannelFromBeforeSyncingGetsItsCategoryFoldedInOnce() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        const QString crew = makeRole(owner, QStringLiteral("Fold Crew"), 0);
        const QString quiet = makeRole(owner, QStringLiteral("Fold Quiet"), 0);
        QVERIFY(!crew.isEmpty() && !quiet.isEmpty());

        // A private category, the crew let in, and a channel in it.
        QVERIFY(channelBatch(owner, {
            QJsonObject{ {"type", "create_category"}, {"name", "Folded"}, {"client_id", "temp-fk"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "older"}, {"client_id", "temp-f1"}, {"category_id", "temp-fk"} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-fk"}, {"kind", "category"},
                         {"roleId", crew}, {"allow", QString::number(ViewChannel)}, {"deny", "0"} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-fk"}, {"kind", "category"},
                         {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString category = f.payload.value("mappings").toObject().value("temp-fk").toString();
        const QString older = f.payload.value("mappings").toObject().value("temp-f1").toString();
        owner.collect(400); owner.forget();

        // As a server before syncing left it: the channel's own entries, meant to lie on top of the
        // category's, and marked to have the category folded in at the next start.
        QString why;
        for (const QString& sql : {
                 QStringLiteral("DELETE FROM permission_overwrites WHERE target_id = %1 AND target_kind = 0").arg(older),
                 QStringLiteral("INSERT INTO permission_overwrites (target_id, target_kind, role_id, allow_bits, deny_bits) "
                                "VALUES (%1, 0, %2, 0, %3)").arg(older, quiet).arg(SendMessages),
                 QStringLiteral("INSERT INTO channel_own_permissions (channel_id, pending_fold) VALUES (%1, 1)").arg(older) }) {
            server_.query(sql, &why);
            QVERIFY2(why.isEmpty(), qPrintable(why));
        }

        QVERIFY2(server_.restart(&why), qPrintable(why));

        // The category's set with the channel's laid over it: still closed to everyone but the crew,
        // the quiet role still unable to write, and nothing left to fold.
        Frame tree;
        ProtocolClient again;
        QVERIFY(loginOwner(again, &tree));
        again.collect(300); again.forget();
        const QJsonObject channel = channelIn(tree, older);
        QVERIFY(!channel.value("synced").toBool(true));
        QCOMPARE(channel.value("overwrites").toArray().size(), 3);

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("folded"), &mName, &mPass, &mId));
        QVERIFY2(!seesInTree(mName, mPass, older), "folding opened a private category's channel");
        QVERIFY2(changeRole(mId, QStringLiteral("Fold Crew"), true, &why), qPrintable(why));
        QVERIFY(seesInTree(mName, mPass, older));
        QVERIFY2(changeRole(mId, QStringLiteral("Fold Quiet"), true, &why), qPrintable(why));
        {
            ProtocolClient m;
            Frame theirs;
            QVERIFY(this->login(m, mName, mPass, &theirs));
            QVERIFY(!(permsIn(theirs, older) & SendMessages));
        }
        QCOMPARE(server_.query(QStringLiteral("SELECT pending_fold FROM channel_own_permissions WHERE channel_id = %1").arg(older), &why)
                     .value(0).value(0).toInt(), 0);

        again.collect(300); again.forget();
        QVERIFY(channelBatch(again, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }, &f));
        dropRoles(again, { crew, quiet });
    }

    // --- Phase 11a: time-outs, slow mode, channel locks, the invite pause ---

    /** @brief Makes a category with one text channel as the owner. @return The channel's id; @p category its category's. */
    QString makeRoom(ProtocolClient& owner, const QString& name, QString* category) {
        Frame f;
        if (!channelBatch(owner, {
                QJsonObject{ {"type", "create_category"}, {"name", name + QStringLiteral(" cat")}, {"client_id", "temp-rc"} },
                QJsonObject{ {"type", "create_channel"}, {"name", name}, {"client_id", "temp-r1"}, {"category_id", "temp-rc"} } }, &f)
            || !f.payload.value("success").toBool())
            return {};
        owner.collect(400); owner.forget();
        *category = f.payload.value("mappings").toObject().value("temp-rc").toString();
        return f.payload.value("mappings").toObject().value("temp-r1").toString();
    }

    /**
     * @brief Sends a message and says what became of it.
     * @return "OK" when the sender heard it back, the error code when refused, empty when nothing came.
     */
    static QString trySend(ProtocolClient& c, const QString& channel, const QString& text, int* retryAfter = nullptr) {
        c.forget();
        c.send(MAGIC_CHAT_SEND, { {"content", text}, {"channelId", channel} });
        for (const Frame& fr : c.collect(1500)) {
            if (fr.magic == MAGIC_ERROR) {
                if (retryAfter) *retryAfter = fr.payload.value("retryAfterSeconds").toInt();
                return fr.payload.value("error").toString();
            }
            if (fr.magic == MAGIC_CHAT_MESSAGE && fr.payload.value("message").toObject().value("channelId").toString() == channel)
                return QStringLiteral("OK");
        }
        return {};
    }

    /** @brief One user management action as @p c; @return the error code, empty on success. */
    static QString userAction(ProtocolClient& c, const QJsonObject& body) {
        c.forget();
        c.send(MAGIC_USER_MGMT_ACTION, body);
        Frame f;
        if (!c.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f)) return QStringLiteral("NO_ANSWER");
        return f.status == 0 ? QString() : f.payload.value("error").toString();
    }

    /** @brief A channel batch's error code, empty on success. */
    static QString batchError(ProtocolClient& c, const QJsonArray& ops) {
        Frame f;
        if (!channelBatch(c, ops, &f)) return QStringLiteral("NO_ANSWER");
        return f.payload.value("success").toBool() ? QString() : f.payload.value("error").toString();
    }

    /** @brief A roster entry by id, as the client holds the roster. */
    static QJsonObject rosterEntryOf(const ProtocolClient& c, const QString& id) {
        for (const char* list : { "activeUsers", "inactiveUsers" })
            for (const QJsonValue& v : c.roster().value(list).toArray())
                if (v.toObject().value("userId").toVariant().toString() == id) return v.toObject();
        return {};
    }

    /** @brief Waits until the roster @p c holds says what @p holds wants. */
    static bool rosterUntil(ProtocolClient& c, const std::function<bool()>& holds, int timeoutMs = 5000) {
        QElapsedTimer clock;
        clock.start();
        while (!holds()) {
            if (clock.elapsed() > timeoutMs) return false;
            c.awaitRosterChange(500);
        }
        return true;
    }

    /** @brief The newest tree in what @p c was sent within @p ms, or an empty frame. */
    static Frame newestTree(ProtocolClient& c, int ms) {
        Frame tree;
        for (const Frame& fr : c.collect(ms))
            if (fr.magic == MAGIC_CHANNEL_STRUCTURE) tree = fr;
        return tree;
    }

    void timeOutStopsWritingUntilItIsLifted() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        const QString ownerId = f.payload.value("user").toObject().value("userId").toVariant().toString();

        QString category;
        const QString room = makeRoom(owner, QStringLiteral("timeout-room"), &category);
        QVERIFY(!room.isEmpty());
        const QString timer = makeRole(owner, QStringLiteral("Timer"), TimeoutMembers);
        const QString admin = makeRole(owner, QStringLiteral("Timeout Admin"), Administrator);
        QVERIFY(!timer.isEmpty() && !admin.isEmpty());

        QString mName, mPass, mId, nName, nPass, nId, aName, aPass, aId, why;
        QVERIFY(registerThrowaway(QStringLiteral("muted"), &mName, &mPass, &mId));
        QVERIFY(registerThrowaway(QStringLiteral("timer"), &nName, &nPass, &nId));
        QVERIFY(registerThrowaway(QStringLiteral("tadmin"), &aName, &aPass, &aId));
        QVERIFY2(changeRole(nId, QStringLiteral("Timer"), true, &why), qPrintable(why));
        QVERIFY2(changeRole(aId, QStringLiteral("Timeout Admin"), true, &why), qPrintable(why));

        ProtocolClient m, n;
        QVERIFY(loginAs(m, mName, mPass));
        QVERIFY(loginAs(n, nName, nPass));
        QCOMPARE(trySend(m, room, QStringLiteral("before")), QStringLiteral("OK"));

        // Who may, and how long: the permission, a rank above, a whole number of seconds in range.
        const auto timeout = [&](const QString& who, QJsonValue seconds, const QString& reason = QString()) {
            QJsonObject body{ {"action", "timeout"}, {"userId", who}, {"seconds", seconds} };
            if (!reason.isNull()) body["reason"] = reason;
            return body;
        };
        QCOMPARE(userAction(m, timeout(nId, 600)), QStringLiteral("FORBIDDEN"));
        QCOMPARE(userAction(n, timeout(ownerId, 600)), QStringLiteral("INSUFFICIENT_RANK"));
        QCOMPARE(userAction(owner, timeout(ownerId, 600)), QStringLiteral("CANNOT_TARGET_SELF"));
        QCOMPARE(userAction(owner, timeout(aId, 600)), QStringLiteral("CANNOT_TIME_OUT_ADMIN"));
        QCOMPARE(userAction(owner, timeout(mId, 59)), QStringLiteral("INVALID_DURATION"));
        QCOMPARE(userAction(owner, timeout(mId, 28 * 24 * 3600 + 1)), QStringLiteral("INVALID_DURATION"));
        QCOMPARE(userAction(owner, timeout(mId, QStringLiteral("600"))), QStringLiteral("INVALID_DURATION"));
        QCOMPARE(userAction(owner, timeout(mId, 600.5)), QStringLiteral("INVALID_DURATION"));
        QCOMPARE(userAction(owner, timeout(mId, 600, QString(201, QLatin1Char('x')))), QStringLiteral("INVALID_REASON"));
        QCOMPARE(userAction(owner, { {"action", "end_timeout"}, {"userId", mId} }), QStringLiteral("NOT_TIMED_OUT"));

        // A moderator below the owner times out a plain member.
        m.forget();
        QCOMPARE(userAction(n, timeout(mId, 600, QStringLiteral("spam\nin #general"))), QString());

        // Their tree: reading kept, writing gone; the roster shows until when.
        const Frame mutedTree = newestTree(m, 2500);
        QVERIFY2(!mutedTree.payload.isEmpty(), "the timed-out member was not sent their tree");
        QVERIFY(permsIn(mutedTree, room) & ViewChannel);
        QVERIFY(!(permsIn(mutedTree, room) & SendMessages));
        QVERIFY(rosterUntil(owner, [&] { return !rosterEntryOf(owner, mId).value("timedOutUntil").toString().isEmpty(); }));
        const qint64 until = rosterEntryOf(owner, mId).value("timedOutUntil").toString().toLongLong();
        QVERIFY(until > QDateTime::currentMSecsSinceEpoch() + 590 * 1000);

        // Nothing that reaches others: messages, reactions, threads, a public profile, a new conversation.
        QCOMPARE(trySend(m, room, QStringLiteral("muted")), QStringLiteral("TIMED_OUT"));

        owner.forget();
        const QString ownerMessage = [&] {
            owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("react to me")}, {"channelId", room} });
            Frame heard;
            return owner.await(MAGIC_CHAT_MESSAGE, &heard) ? heard.payload.value("message").toObject().value("id").toString() : QString();
        }();
        QVERIFY(!ownerMessage.isEmpty());
        m.forget();
        m.send(MAGIC_REACTION_SET, { {"messageId", ownerMessage}, {"key", QStringLiteral("\U0001F44D")}, {"on", true} });
        QVERIFY(m.await(MAGIC_REACTION_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TIMED_OUT"));

        m.send(MAGIC_THREAD_CREATE, { {"channelId", room}, {"name", QStringLiteral("muted thread")} });
        QVERIFY(m.await(MAGIC_THREAD_CREATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TIMED_OUT"));

        m.send(MAGIC_UPDATE, { {"username", mName}, {"bio", QStringLiteral("buy my stuff")} });
        QVERIFY(m.await(MAGIC_UPDATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TIMED_OUT"));

        m.forget();
        m.send(MAGIC_DM_REQUEST, { {"toUserId", ownerId}, {"ephemeralPublicKey", randomB64Key(crypto_scalarmult_BYTES)},
                                   {"spkKeyId", QStringLiteral("42")}, {"ephemeral", false} });
        QVERIFY(m.await(MAGIC_ERROR, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TIMED_OUT"));

        // A timed-out moderator moderates nobody: their own powers are cut down too.
        QCOMPARE(userAction(owner, timeout(nId, 600)), QString());
        QCOMPARE(userAction(n, { {"action", "end_timeout"}, {"userId", mId} }), QStringLiteral("FORBIDDEN"));
        QCOMPARE(userAction(owner, { {"action", "end_timeout"}, {"userId", nId} }), QString());

        // On the record, the reason one line.
        QVERIFY(auditPage(owner, { {"action", "member.timeout"} }, &f));
        const QList<QJsonObject> entries = aboutTarget(f, mId);
        QVERIFY(!entries.isEmpty());
        QCOMPARE(entries.first().value("details").toObject().value("reason").toString(), QStringLiteral("spam in #general"));

        // Lifted early: writing again, the badge gone.
        m.forget();
        QCOMPARE(userAction(owner, { {"action", "end_timeout"}, {"userId", mId} }), QString());
        const Frame freedTree = newestTree(m, 2500);
        QVERIFY(permsIn(freedTree, room) & SendMessages);
        QCOMPARE(trySend(m, room, QStringLiteral("free")), QStringLiteral("OK"));
        QVERIFY(rosterUntil(owner, [&] { return rosterEntryOf(owner, mId).value("timedOutUntil").toString().isEmpty(); }));
        QVERIFY(auditPage(owner, { {"action", "member.timeout_end"} }, &f));
        QVERIFY(!aboutTarget(f, mId).isEmpty());

        QCOMPARE(batchError(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }), QString());
        dropRoles(owner, { timer, admin });
    }

    void slowModeSpacesOutWrites() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        QString category;
        const QString room = makeRoom(owner, QStringLiteral("slow-room"), &category);
        QVERIFY(!room.isEmpty());

        const auto slow = [&](QJsonValue seconds) {
            return QJsonArray{ QJsonObject{ {"type", "set_slowmode"}, {"id", room}, {"seconds", seconds} } };
        };
        QCOMPARE(batchError(owner, slow(7)), QStringLiteral("INVALID_SLOW_MODE"));
        QCOMPARE(batchError(owner, slow(QStringLiteral("5"))), QStringLiteral("INVALID_SLOW_MODE"));
        QCOMPARE(batchError(owner, { QJsonObject{ {"type", "set_slowmode"}, {"id", room}, {"seconds", 5} },
                                     QJsonObject{ {"type", "update_channel"}, {"id", room}, {"name", "renamed"} } }),
                 QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(batchError(owner, { QJsonObject{ {"type", "set_slowmode"}, {"id", "999999999"}, {"seconds", 5} } }),
                 QStringLiteral("FORBIDDEN"));
        QCOMPARE(batchError(owner, slow(5)), QString());

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("slow"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(login(m, mName, mPass, &f));
        QCOMPARE(channelIn(f, room).value("slowSeconds").toInt(), 5);
        m.collect(300); m.forget();

        // Not a manager: no slow mode of their own to set.
        QCOMPARE(batchError(m, slow(0)), QStringLiteral("FORBIDDEN"));

        int wait = 0;
        QCOMPARE(trySend(m, room, QStringLiteral("one")), QStringLiteral("OK"));
        QCOMPARE(trySend(m, room, QStringLiteral("two"), &wait), QStringLiteral("SLOW_MODE"));
        QVERIFY2(wait >= 1 && wait <= 5, qPrintable(QString::number(wait)));

        // Whoever manages the channel is not slowed.
        QCOMPARE(trySend(owner, room, QStringLiteral("owner one")), QStringLiteral("OK"));
        QCOMPARE(trySend(owner, room, QStringLiteral("owner two")), QStringLiteral("OK"));

        QTest::qWait(5200);
        QCOMPARE(trySend(m, room, QStringLiteral("three")), QStringLiteral("OK"));

        QVERIFY(auditPage(owner, { {"action", "channel.slowmode"} }, &f));
        QVERIFY(!aboutTarget(f, room).isEmpty());

        QCOMPARE(batchError(owner, slow(0)), QString());
        ProtocolClient again;
        QVERIFY(login(again, mName, mPass, &f));
        QVERIFY(!channelIn(f, room).contains("slowSeconds"));
        QCOMPARE(batchError(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }), QString());
    }

    void lockKeepsAChannelReadOnly() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        QString category, why;
        const QString room = makeRoom(owner, QStringLiteral("lock-room"), &category);
        QVERIFY(!room.isEmpty());
        const QString staff = makeRole(owner, QStringLiteral("Lock Staff"), 0);
        QVERIFY(!staff.isEmpty());

        QString mName, mPass, mId, sName, sPass, sId;
        QVERIFY(registerThrowaway(QStringLiteral("locked"), &mName, &mPass, &mId));
        QVERIFY(registerThrowaway(QStringLiteral("lstaff"), &sName, &sPass, &sId));
        QVERIFY2(changeRole(sId, QStringLiteral("Lock Staff"), true, &why), qPrintable(why));

        const auto lock = [&](QJsonValue locked, QJsonValue minutes, QJsonArray exempt) {
            QJsonObject op{ {"type", "set_lock"}, {"id", room}, {"exempt", exempt} };
            if (!locked.isUndefined()) op["locked"] = locked;
            if (!minutes.isUndefined()) op["minutes"] = minutes;
            return QJsonArray{ op };
        };
        QCOMPARE(batchError(owner, lock(QJsonValue(), 0, {})), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(batchError(owner, lock(true, 24 * 60 + 1, {})), QStringLiteral("INVALID_DURATION"));
        QCOMPARE(batchError(owner, lock(true, 0, { QString::number(kEveryoneRoleId) })), QStringLiteral("ROLE_NOT_FOUND"));
        QJsonArray many;
        for (int i = 0; i < 26; ++i) many.append(staff);
        QCOMPARE(batchError(owner, lock(true, 0, many)), QStringLiteral("TOO_MANY_ROLES"));

        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        QCOMPARE(batchError(m, lock(true, 0, {})), QStringLiteral("FORBIDDEN"));
        QCOMPARE(trySend(owner, room, QStringLiteral("before the lock")), QStringLiteral("OK"));

        m.forget();
        QCOMPARE(batchError(owner, lock(true, 0, { staff })), QString());

        // Everyone sees the lock; the member keeps reading but not writing, the staff role writes on.
        const Frame lockedTree = newestTree(m, 2500);
        const QJsonObject shown = channelIn(lockedTree, room).value("lock").toObject();
        QCOMPARE(shown.value("until").toString(), QStringLiteral("0"));
        QVERIFY(shown.value("exempt").toArray().contains(staff));
        QVERIFY(permsIn(lockedTree, room) & ViewChannel);
        QVERIFY(!(permsIn(lockedTree, room) & SendMessages));
        QCOMPARE(trySend(m, room, QStringLiteral("locked out")), QStringLiteral("CHANNEL_LOCKED"));

        owner.forget();
        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("react to me")}, {"channelId", room} });
        QVERIFY(owner.await(MAGIC_CHAT_MESSAGE, &f));
        const QString ownerMessage = f.payload.value("message").toObject().value("id").toString();
        m.forget();
        m.send(MAGIC_REACTION_SET, { {"messageId", ownerMessage}, {"key", QStringLiteral("\U0001F44D")}, {"on", true} });
        QVERIFY(m.await(MAGIC_REACTION_SET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_LOCKED"));

        ProtocolClient s;
        QVERIFY(login(s, sName, sPass, &f));
        QVERIFY(permsIn(f, room) & SendMessages);
        s.collect(300); s.forget();
        QCOMPARE(trySend(s, room, QStringLiteral("staff writes")), QStringLiteral("OK"));

        QVERIFY(auditPage(owner, { {"action", "channel.lock"} }, &f));
        QVERIFY(!aboutTarget(f, room).isEmpty());

        // Unlocked: everyone writes again.
        QCOMPARE(batchError(owner, lock(false, QJsonValue(), {})), QString());
        QTest::qWait(400);
        QCOMPARE(trySend(m, room, QStringLiteral("unlocked")), QStringLiteral("OK"));
        QVERIFY(auditPage(owner, { {"action", "channel.unlock"} }, &f));
        QVERIFY(!aboutTarget(f, room).isEmpty());

        QCOMPARE(batchError(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }), QString());
        QCOMPARE(server_.query(QStringLiteral("SELECT COUNT(*) FROM channel_moderation WHERE channel_id = %1").arg(room), &why)
                     .value(0).value(0).toInt(), 0);
        dropRoles(owner, { staff });
    }

    void timeOutsAndLocksEndOnTheirOwn() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        QString category, why;
        const QString room = makeRoom(owner, QStringLiteral("ending-room"), &category);
        QVERIFY(!room.isEmpty());

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("ending"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));

        QCOMPARE(userAction(owner, { {"action", "timeout"}, {"userId", mId}, {"seconds", 60} }), QString());
        QCOMPARE(batchError(owner, { QJsonObject{ {"type", "set_lock"}, {"id", room}, {"locked", true}, {"minutes", 1} } }), QString());
        QCOMPARE(trySend(m, room, QStringLiteral("too soon")), QStringLiteral("TIMED_OUT"));

        // Both end at their time with nobody touching them, and the member is told.
        bool freed = false;
        QElapsedTimer clock;
        clock.start();
        while (!freed && clock.elapsed() < 80'000) {
            for (const Frame& fr : m.collect(1000))
                if (fr.magic == MAGIC_CHANNEL_STRUCTURE && (permsIn(fr, room) & SendMessages) && !channelIn(fr, room).contains("lock"))
                    freed = true;
        }
        QVERIFY2(freed, "the member was not sent a tree with the time-out and the lock over");
        QCOMPARE(trySend(m, room, QStringLiteral("after")), QStringLiteral("OK"));
        QVERIFY(rosterUntil(owner, [&] { return rosterEntryOf(owner, mId).value("timedOutUntil").toString().isEmpty(); }));
        QCOMPARE(server_.query(QStringLiteral("SELECT COUNT(*) FROM member_timeouts WHERE user_id = %1").arg(mId), &why)
                     .value(0).value(0).toInt(), 0);

        QCOMPARE(batchError(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }), QString());
    }

    void invitePauseStopsRegistrationOnly() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        const auto pause = [&](ProtocolClient& c, const QJsonObject& body, Frame* answer) {
            c.forget();
            c.send(MAGIC_INVITE_PAUSE, body);
            return c.await(MAGIC_INVITE_PAUSE_RESPONSE, answer);
        };

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("nopause"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        QVERIFY(pause(m, { {"action", "pause"}, {"minutes", 15} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        m.send(MAGIC_INVITE_PAUSE_GET, QJsonObject{});
        QVERIFY(m.await(MAGIC_INVITE_PAUSE_GET_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        QVERIFY(pause(owner, { {"action", "pause"}, {"minutes", 24 * 60 + 1} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_DURATION"));
        QVERIFY(pause(owner, { {"action", "pause"}, {"minutes", QStringLiteral("5")} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_DURATION"));
        QVERIFY(pause(owner, { {"action", "stop"} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QVERIFY(pause(owner, { {"action", "resume"} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_PAUSED"));

        owner.send(MAGIC_INVITE_CREATE, { {"hours", 1} });
        QVERIFY(owner.await(MAGIC_INVITE_CREATE_RESPONSE, &f));
        const QString invite = f.payload.value("code").toString();
        QVERIFY(!invite.isEmpty());

        QVERIFY(pause(owner, { {"action", "pause"}, {"minutes", 0} }, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(f.payload.value("paused").toBool());
        QVERIFY(f.payload.value("indefinite").toBool());
        Frame changed;
        QVERIFY2(owner.await(MAGIC_INVITE_PAUSE_CHANGED, &changed), "the pause was not sent to whoever sees the Invites page");
        QVERIFY(changed.payload.value("paused").toBool());

        // Refused before the invite is looked at: it is not spent.
        const QString name = QStringLiteral("paused%1").arg(QDateTime::currentMSecsSinceEpoch());
        const QString pass = sha256Hex(name + QStringLiteral(" password"));
        {
            ProtocolClient c;
            QString error;
            QVERIFY(c.open(server_.port(), &error));
            c.send(MAGIC_REGISTER, registration(name, pass, invite));
            QVERIFY(c.await(MAGIC_REGISTER_RESPONSE, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVITES_PAUSED"));
        }

        owner.send(MAGIC_INVITE_PAUSE_GET, QJsonObject{});
        QVERIFY(owner.await(MAGIC_INVITE_PAUSE_GET_RESPONSE, &f));
        QVERIFY(f.payload.value("paused").toBool());

        QVERIFY(pause(owner, { {"action", "resume"} }, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(!f.payload.value("paused").toBool());
        {
            ProtocolClient c;
            QString error;
            QVERIFY(c.open(server_.port(), &error));
            c.send(MAGIC_REGISTER, registration(name, pass, invite));
            QVERIFY(c.await(MAGIC_REGISTER_RESPONSE, &f));
            QVERIFY2(f.status == 0, qPrintable(f.payload.value("error").toString()));
        }

        // One with an end says when.
        QVERIFY(pause(owner, { {"action", "pause"}, {"minutes", 15} }, &f));
        QVERIFY(f.payload.value("until").toString().toLongLong() > QDateTime::currentMSecsSinceEpoch() + 14 * 60 * 1000);
        QVERIFY(pause(owner, { {"action", "resume"} }, &f));
        QCOMPARE(f.status, quint8(0));

        QVERIFY(auditPage(owner, { {"action", "invite.pause"} }, &f));
        QVERIFY(!f.payload.value("entries").toArray().isEmpty());
        QVERIFY(auditPage(owner, { {"action", "invite.resume"} }, &f));
        QVERIFY(!f.payload.value("entries").toArray().isEmpty());
    }

    // --- Phase 11b: reflexes ---

private:

    /** @brief A 1x1 PNG, as base64: the smallest picture a reflex may have. */
    static QString tinyPng() {
        return QStringLiteral("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==");
    }

    /** @brief One reflex request and its answer's payload; @p status set to the answer's status. */
    static QJsonObject reflexAsk(ProtocolClient& c, quint32 magic, quint32 answer, const QJsonObject& body, quint8* status = nullptr) {
        c.forget();
        c.send(magic, body);
        Frame f;
        if (!c.await(answer, &f)) return QJsonObject{ {"error", "NO_ANSWER"} };
        if (status) *status = f.status;
        return f.payload;
    }

    /** @brief Saves a reflex; @return the answer: {status, id} or {error, where, ...}. */
    static QJsonObject saveReflex(ProtocolClient& c, const QJsonObject& definition, bool enabled = true,
                                  const QString& id = QString(), const QJsonValue& picture = QJsonValue::Undefined) {
        QJsonObject body{ {"definition", definition}, {"enabled", enabled} };
        if (!id.isEmpty()) body["id"] = id;
        if (!picture.isUndefined()) body["picture"] = picture;
        return reflexAsk(c, MAGIC_REFLEX_SAVE, MAGIC_REFLEX_SAVE_RESPONSE, body);
    }

    /** @brief A reflex that posts in @p channel when a member joins, and gives @p role when one is named. */
    static QJsonObject greeting(const QString& persona, const QString& channel, const QString& text, const QString& role = QString()) {
        QJsonArray steps{ QJsonObject{ {"kind", "post"}, {"channel", channel}, {"text", text}, {"pings", "member"} } };
        if (!role.isEmpty()) steps.append(QJsonObject{ {"kind", "give_role"}, {"role", role}, {"seconds", 0} });
        return QJsonObject{ {"name", persona + QStringLiteral(" message")}, {"persona", persona},
                            {"trigger", QJsonObject{ {"kind", "member_join"} }}, {"steps", steps} };
    }

    /** @brief One summary from a list, by id. */
    static QJsonObject reflexIn(const QJsonArray& summaries, const QString& id) {
        for (const QJsonValue& v : summaries)
            if (v.toObject().value("id").toString() == id) return v.toObject();
        return {};
    }

    /** @brief The first post a reflex makes in @p channel within @p ms, or an empty object. */
    static QJsonObject reflexPostIn(ProtocolClient& c, const QString& channel, int ms) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < ms) {
            for (const Frame& fr : c.collect(200)) {
                if (fr.magic != MAGIC_CHAT_MESSAGE) continue;
                const QJsonObject msg = fr.payload.value("message").toObject();
                if (msg.value("channelId").toString() == channel && msg.contains("reflex")) return msg;
            }
        }
        return {};
    }

    /** @brief Deletes every reflex there is, as the owner: later cases register members and must set nothing off. */
    void dropReflexes(ProtocolClient& owner) {
        const QJsonObject list = reflexAsk(owner, MAGIC_REFLEX_LIST, MAGIC_REFLEX_LIST_RESPONSE, {});
        for (const QJsonValue& v : list.value("reflexes").toArray())
            reflexAsk(owner, MAGIC_REFLEX_DELETE, MAGIC_REFLEX_DELETE_RESPONSE, { {"id", v.toObject().value("id").toString()} });
        reflexAsk(owner, MAGIC_REFLEX_PAUSE_ALL, MAGIC_REFLEX_PAUSE_ALL_RESPONSE, { {"paused", false} });
        owner.collect(300); owner.forget();
    }

    struct ReflexesGone {
        TestProtocol& test;
        ProtocolClient& owner;
        ~ReflexesGone() { test.dropReflexes(owner); }
    };

    /** @brief Makes a category with one text channel and waits for its key. @return The channel's id. */
    QString makeKeyedRoom(ProtocolClient& owner, const QString& name, QString* category, uint32_t* key) {
        Frame f;
        if (!channelBatch(owner, {
                QJsonObject{ {"type", "create_category"}, {"name", name + QStringLiteral(" cat")}, {"client_id", "temp-kc"} },
                QJsonObject{ {"type", "create_channel"}, {"name", name}, {"client_id", "temp-k1"}, {"category_id", "temp-kc"} } }, &f)
            || !f.payload.value("success").toBool())
            return {};
        *category = f.payload.value("mappings").toObject().value("temp-kc").toString();
        const QString room = f.payload.value("mappings").toObject().value("temp-k1").toString();
        Frame tree;
        if (!owner.await(MAGIC_CHANNEL_STRUCTURE, &tree)) return {};
        *key = keyIn(tree, room);
        owner.collect(300); owner.forget();
        return room;
    }

private slots:
    void reflexesAreForManagersAndCheckedWhole() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        const QString room = makeRoom(owner, QStringLiteral("checked-room"), &category);
        QVERIFY(!room.isEmpty());

        // Without Manage Reflexes nothing is seen, let alone changed.
        QString mName, mPass, mId, why;
        QVERIFY(registerThrowaway(QStringLiteral("noreflex"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        quint8 status = 0;
        QCOMPARE(reflexAsk(m, MAGIC_REFLEX_LIST, MAGIC_REFLEX_LIST_RESPONSE, {}, &status).value("error").toString(), QStringLiteral("FORBIDDEN"));
        QCOMPARE(saveReflex(m, greeting(QStringLiteral("Sneaky"), room, QStringLiteral("hi"))).value("error").toString(),
                 QStringLiteral("FORBIDDEN"));

        const QJsonObject list = reflexAsk(owner, MAGIC_REFLEX_LIST, MAGIC_REFLEX_LIST_RESPONSE, {}, &status);
        QCOMPARE(status, quint8(0));
        QCOMPARE(list.value("limit").toInt(), 50);

        // The shape: nothing unknown, no markup but mentions and links, channels that are there.
        QJsonObject odd = greeting(QStringLiteral("Checker"), room, QStringLiteral("Hi {member.mention}"));
        odd["script"] = QStringLiteral("rm -rf");
        QCOMPARE(saveReflex(owner, odd).value("error").toString(), QStringLiteral("UNKNOWN_FIELD"));

        QJsonObject answer = saveReflex(owner, greeting(QStringLiteral("Checker"), room, QStringLiteral("<img:abc:def> look")));
        QCOMPARE(answer.value("error").toString(), QStringLiteral("TEMPLATE_MARKUP"));
        QCOMPARE(answer.value("where").toString(), QStringLiteral("steps.0.text"));

        answer = saveReflex(owner, greeting(QStringLiteral("Checker"), QStringLiteral("999999999"), QStringLiteral("Hi there")));
        QCOMPARE(answer.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
        QCOMPARE(answer.value("where").toString(), QStringLiteral("steps.0.channel"));

        answer = saveReflex(owner, greeting(QStringLiteral("Checker"), room, QStringLiteral("Read {channel:999999999}")));
        QCOMPARE(answer.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
        QCOMPARE(answer.value("where").toString(), QStringLiteral("steps.0.text"));

        // Its name never passes for a member's, nor for everyone.
        QCOMPARE(saveReflex(owner, greeting(mName, room, QStringLiteral("Hi there"))).value("error").toString(), QStringLiteral("PERSONA_TAKEN"));
        QCOMPARE(saveReflex(owner, greeting(QStringLiteral("everyone"), room, QStringLiteral("Hi there"))).value("error").toString(),
                 QStringLiteral("PERSONA_INVALID"));
        QCOMPARE(saveReflex(owner, greeting(QStringLiteral("Checker"), room, QStringLiteral("Hi there")), true, QString(),
                            QStringLiteral("not a picture")).value("error").toString(),
                 QStringLiteral("PICTURE_INVALID"));

        // A manager saves only what they could do by hand: no handing on Administrator.
        const QString reflexer = makeRole(owner, QStringLiteral("Reflexer"), ManageReflexes | ManageRoles);
        const QString lofty = makeRole(owner, QStringLiteral("Lofty"), Administrator);
        QVERIFY(!reflexer.isEmpty() && !lofty.isEmpty());
        QString rName, rPass, rId;
        QVERIFY(registerThrowaway(QStringLiteral("reflexer"), &rName, &rPass, &rId));
        QVERIFY2(changeRole(rId, QStringLiteral("Reflexer"), true, &why), qPrintable(why));
        ProtocolClient r;
        QVERIFY(loginAs(r, rName, rPass));

        answer = saveReflex(r, greeting(QStringLiteral("Lifter"), room, QStringLiteral("Hi {member.name}"), lofty));
        QCOMPARE(answer.value("error").toString(), QStringLiteral("CANNOT_GRANT"));
        QCOMPARE(answer.value("role").toString(), lofty);

        answer = saveReflex(r, greeting(QStringLiteral("Greeter"), room, QStringLiteral("Hi {member.name}")), false);
        QVERIFY2(!answer.value("id").toString().isEmpty(), qPrintable(answer.value("error").toString()));

        // Ids that are not there.
        QCOMPARE(reflexAsk(owner, MAGIC_REFLEX_GET, MAGIC_REFLEX_GET_RESPONSE, { {"id", "123"} }).value("error").toString(),
                 QStringLiteral("NOT_FOUND"));
        QCOMPARE(reflexAsk(owner, MAGIC_REFLEX_ENABLE, MAGIC_REFLEX_ENABLE_RESPONSE, { {"id", "123"}, {"enabled", true} })
                     .value("error").toString(), QStringLiteral("NOT_FOUND"));
        QCOMPARE(saveReflex(owner, greeting(QStringLiteral("Checker"), room, QStringLiteral("Hi there")), true, QStringLiteral("123"))
                     .value("error").toString(), QStringLiteral("NOT_FOUND"));

        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }, &f));
        dropRoles(owner, { reflexer, lofty });
    }

    void welcomeReflexGreetsAndGivesARole() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("welcome-room"), &category, &key);
        QVERIFY(!room.isEmpty() && key != 0);
        const QString newcomer = makeRole(owner, QStringLiteral("Newcomer"), 0);
        QVERIFY(!newcomer.isEmpty());

        const QString text = QStringLiteral("Welcome {member.mention}! Read {channel:%1} first, {member.name}.").arg(room);
        QJsonObject answer = saveReflex(owner, greeting(QStringLiteral("Welcome"), room, text, newcomer), true, QString(), tinyPng());
        const QString id = answer.value("id").toString();
        QVERIFY2(!id.isEmpty(), qPrintable(answer.value("error").toString() + " " + answer.value("where").toString()));

        // Every manager online hears of it, without its words.
        Frame changed;
        QVERIFY(owner.await(MAGIC_REFLEX_CHANGED, &changed));
        const QJsonObject summary = reflexIn(changed.payload.value("reflexes").toArray(), id);
        QCOMPARE(summary.value("persona").toString(), QStringLiteral("Welcome"));
        QVERIFY(summary.value("enabled").toBool());
        QCOMPARE(summary.value("steps").toArray().at(0).toObject().value("channel").toString(), room);
        QVERIFY(!summary.value("steps").toArray().at(0).toObject().contains("text"));
        const QString picture = summary.value("picture").toString();
        QCOMPARE(picture.size(), 64);

        const QJsonObject got = reflexAsk(owner, MAGIC_REFLEX_GET, MAGIC_REFLEX_GET_RESPONSE, { {"id", id} });
        QCOMPARE(got.value("definition").toObject().value("steps").toArray().at(0).toObject().value("text").toString(), text);

        // A member joins: the reflex greets them under its own name, and gives them the role.
        owner.forget();
        QString gName, gPass, gId;
        QVERIFY(registerThrowaway(QStringLiteral("greeted"), &gName, &gPass, &gId));
        const QJsonObject post = reflexPostIn(owner, room, 5000);
        QVERIFY2(!post.isEmpty(), "the welcome was never posted");
        QCOMPARE(post.value("userId").toString(), QStringLiteral("3"));
        QCOMPARE(post.value("reflex").toObject().value("id").toString(), id);
        QCOMPARE(post.value("reflex").toObject().value("name").toString(), QStringLiteral("Welcome"));
        QCOMPARE(post.value("reflex").toObject().value("picture").toString(), picture);
        QVERIFY(!post.value("mentionEveryone").toBool());
        const QString shown = QString::fromStdString(NCCrypt(key).msgDecrypt(post.value("content").toString().toStdString()));
        QCOMPARE(shown, QStringLiteral("Welcome <@%1>! Read <#%2> first, %3.").arg(gId, room, gName));

        QVERIFY2(rosterUntil(owner, [&] { return rosterEntryOf(owner, gId).value("roles").toArray().contains(QJsonValue(newcomer)); }),
                 "the role was never given");

        // History names it too, and its picture is there for the asking.
        const QJsonObject kept = messageById(historyOf(owner, room), post.value("id").toString());
        QCOMPARE(kept.value("reflex").toObject().value("name").toString(), QStringLiteral("Welcome"));
        owner.send(MAGIC_AVATAR_REQUEST, { {"hashes", QJsonArray{ picture }} });
        QVERIFY(owner.await(MAGIC_AVATAR_RESPONSE, &f));
        QVERIFY(f.payload.value("avatars").toObject().contains(picture));

        // In the audit log, under the reflexes.
        owner.forget();
        QVERIFY(auditPage(owner, { {"group", "reflexes"} }, &f));
        QStringList actions;
        for (const QJsonValue& v : f.payload.value("entries").toArray()) actions << v.toObject().value("action").toString();
        QVERIFY2(actions.contains(QStringLiteral("reflex.create")) && actions.contains(QStringLiteral("reflex.post")),
                 qPrintable(actions.join(", ")));

        // Switched off, or everything paused: nothing.
        quint8 status = 0;
        reflexAsk(owner, MAGIC_REFLEX_ENABLE, MAGIC_REFLEX_ENABLE_RESPONSE, { {"id", id}, {"enabled", false} }, &status);
        QCOMPARE(status, quint8(0));
        QString xName, xPass, xId;
        owner.forget();
        QVERIFY(registerThrowaway(QStringLiteral("unseen"), &xName, &xPass, &xId));
        QVERIFY2(reflexPostIn(owner, room, 1500).isEmpty(), "a reflex switched off still ran");

        reflexAsk(owner, MAGIC_REFLEX_ENABLE, MAGIC_REFLEX_ENABLE_RESPONSE, { {"id", id}, {"enabled", true} });
        reflexAsk(owner, MAGIC_REFLEX_PAUSE_ALL, MAGIC_REFLEX_PAUSE_ALL_RESPONSE, { {"paused", true} }, &status);
        QCOMPARE(status, quint8(0));
        QVERIFY(reflexAsk(owner, MAGIC_REFLEX_LIST, MAGIC_REFLEX_LIST_RESPONSE, {}).value("pausedAll").toBool());
        owner.forget();
        QVERIFY(registerThrowaway(QStringLiteral("unseen"), &xName, &xPass, &xId));
        QVERIFY2(reflexPostIn(owner, room, 1500).isEmpty(), "a reflex ran with every reflex paused");
        reflexAsk(owner, MAGIC_REFLEX_PAUSE_ALL, MAGIC_REFLEX_PAUSE_ALL_RESPONSE, { {"paused", false} });

        // Deleted, it is gone, and its posts keep its name.
        reflexAsk(owner, MAGIC_REFLEX_DELETE, MAGIC_REFLEX_DELETE_RESPONSE, { {"id", id} }, &status);
        QCOMPARE(status, quint8(0));
        QCOMPARE(reflexAsk(owner, MAGIC_REFLEX_GET, MAGIC_REFLEX_GET_RESPONSE, { {"id", id} }).value("error").toString(),
                 QStringLiteral("NOT_FOUND"));
        QCOMPARE(messageById(historyOf(owner, room), post.value("id").toString()).value("reflex").toObject().value("name").toString(),
                 QStringLiteral("Welcome"));

        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }, &f));
        dropRoles(owner, { newcomer });
    }

    void reflexPicturesAreTheReflexsAndGoWhereItsPostsGo() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("gallery-room"), &category, &key);
        QVERIFY(!room.isEmpty() && key != 0);

        // A member who sees the room and manages nothing, with an upload of their own.
        QString mName, mPass, mId, error;
        QVERIFY(registerThrowaway(QStringLiteral("viewer"), &mName, &mPass, &mId));
        ProtocolClient member;
        QVERIFY(loginAs(member, mName, mPass));
        const QString theirs = uploadBlob(member, randomBlob(3000), QString(), &error);
        QVERIFY2(!theirs.isEmpty(), qPrintable(error));

        // The owner's picture: uploaded, sent nowhere.
        const QByteArray blob = randomBlob(5000);
        const QString picture = uploadBlob(owner, blob, QString(), &error);
        QVERIFY2(!picture.isEmpty(), qPrintable(error));
        const QString sealKey(43, QLatin1Char('k'));
        const auto showing = [&](const QString& id) {
            QJsonObject d = greeting(QStringLiteral("Gallery"), room, QString());
            QJsonArray steps = d["steps"].toArray();
            QJsonObject post = steps[0].toObject();
            post["media"] = QJsonArray{ QJsonObject{ {"kind", "image"}, {"id", id}, {"key", sealKey}, {"type", "png"},
                                                     {"w", 64}, {"h", 48}, {"bytes", 4000}, {"name", "wave.png"} } };
            steps[0] = post;
            d["steps"] = steps;
            return d;
        };

        // Somebody else's upload is not the saver's to show.
        QJsonObject answer = saveReflex(owner, showing(theirs));
        QCOMPARE(answer.value("error").toString(), QStringLiteral("MEDIA_INVALID"));

        // Its own: taken by the reflex, still nobody else's to fetch until a post shows it.
        answer = saveReflex(owner, showing(picture));
        const QString id = answer.value("id").toString();
        QVERIFY2(!id.isEmpty(), qPrintable(answer.value("error").toString() + " " + answer.value("where").toString()));
        QVERIFY(fetchBlob(member, picture, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("NOT_FOUND"));

        // Let go of by its uploader, as a closed editor does, it stays: it is the reflex's now. No message can take it.
        owner.send(MAGIC_ATTACH_RELEASE, { {"attachmentId", picture} });
        QCOMPARE(fetchBlob(owner, picture, &error), blob);
        QCOMPARE(saveReflex(owner, showing(picture), false).value("error").toString(), QStringLiteral("MEDIA_INVALID"));

        // A member joins: the post names the picture as a message does, and whoever sees the room may fetch it.
        owner.forget();
        QString gName, gPass, gId;
        QVERIFY(registerThrowaway(QStringLiteral("pictured"), &gName, &gPass, &gId));
        const QJsonObject post = reflexPostIn(owner, room, 5000);
        QVERIFY2(!post.isEmpty(), "the welcome was never posted");
        const QString shown = QString::fromStdString(NCCrypt(key).msgDecrypt(post.value("content").toString().toStdString()));
        QCOMPARE(shown, QStringLiteral("<img:%1:%2:png:64x48:4000:wave.png>").arg(picture, sealKey));
        QCOMPARE(fetchBlob(member, picture, &error), blob);

        // Saved without it, then deleted: its post still shows it.
        answer = saveReflex(owner, greeting(QStringLiteral("Gallery"), room, QStringLiteral("Hello")), true, id);
        QVERIFY2(answer.value("error").toString().isEmpty(), qPrintable(answer.value("error").toString()));
        quint8 status = 0;
        reflexAsk(owner, MAGIC_REFLEX_DELETE, MAGIC_REFLEX_DELETE_RESPONSE, { {"id", id} }, &status);
        QCOMPARE(status, quint8(0));
        QCOMPARE(fetchBlob(member, picture, &error), blob);

        // The post deleted, nothing keeps it: gone, for its uploader too.
        owner.send(MAGIC_MSG_DELETE, { {"messageId", post.value("id").toString()}, {"channelId", room} });
        QVERIFY2(QTest::qWaitFor([&] {
            QString why;
            return fetchBlob(owner, picture, &why).isEmpty() && why == QLatin1String("NOT_FOUND");
        }, 5000), "the picture outlived everything that showed it");

        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }, &f));
    }

    void reflexesPauseForTheirSaverAndIgnoreEachOther() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        const QString ownerId = f.payload.value("user").toObject().value("userId").toVariant().toString();
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        const QString room = makeRoom(owner, QStringLiteral("loop-room"), &category);
        QVERIFY(!room.isEmpty());
        // Made last, so it sits lowest: below the role that may hand it on.
        const QString reflexer = makeRole(owner, QStringLiteral("Reflexer"), ManageReflexes | ManageRoles);
        const QString marked = makeRole(owner, QStringLiteral("Marked"), 0);
        QVERIFY(!marked.isEmpty() && !reflexer.isEmpty());

        QString rName, rPass, rId, why;
        QVERIFY(registerThrowaway(QStringLiteral("saver"), &rName, &rPass, &rId));
        QVERIFY2(changeRole(rId, QStringLiteral("Reflexer"), true, &why), qPrintable(why));
        ProtocolClient r;
        QVERIFY(loginAs(r, rName, rPass));

        // A: marks whoever joins. B: says so when someone is marked.
        const QJsonObject marker{ {"name", "Marker"}, {"persona", "Marker"}, {"trigger", QJsonObject{ {"kind", "member_join"} }},
                                  {"steps", QJsonArray{ QJsonObject{ {"kind", "give_role"}, {"role", marked}, {"seconds", 0} } }} };
        const QString a = saveReflex(r, marker).value("id").toString();
        QVERIFY(!a.isEmpty());
        const QJsonObject teller{ {"name", "Teller"}, {"persona", "Teller"},
                                  {"trigger", QJsonObject{ {"kind", "role_given"}, {"role", marked} }},
                                  {"steps", QJsonArray{ QJsonObject{ {"kind", "post"}, {"channel", room}, {"text", "{member.name} was marked"} } }} };
        const QString b = saveReflex(owner, teller).value("id").toString();
        QVERIFY(!b.isEmpty());

        // What A does sets nothing off: B stays quiet.
        owner.forget();
        QString xName, xPass, xId;
        QVERIFY(registerThrowaway(QStringLiteral("marked"), &xName, &xPass, &xId));
        QVERIFY2(rosterUntil(owner, [&] { return rosterEntryOf(owner, xId).value("roles").toArray().contains(QJsonValue(marked)); }),
                 "the reflex never gave the role");
        QVERIFY2(reflexPostIn(owner, room, 1500).isEmpty(), "a reflex set another off");

        // A person giving the role does.
        QVERIFY2(changeRole(xId, QStringLiteral("Marked"), false, &why), qPrintable(why));
        owner.forget();
        QVERIFY2(changeRole(xId, QStringLiteral("Marked"), true, &why), qPrintable(why));
        QVERIFY2(!reflexPostIn(owner, room, 5000).isEmpty(), "a role given by hand set nothing off");

        // A's saver can no longer manage reflexes: A pauses at its next run, and the managers hear why.
        QVERIFY2(changeRole(rId, QStringLiteral("Reflexer"), false, &why), qPrintable(why));
        owner.collect(500); owner.forget();
        QString yName, yPass, yId;
        QVERIFY(registerThrowaway(QStringLiteral("unmarked"), &yName, &yPass, &yId));
        Frame notice;
        QVERIFY2(owner.await(MAGIC_REFLEX_NOTICE, &notice), "nobody was told the reflex paused");
        QCOMPARE(notice.payload.value("id").toString(), a);
        QCOMPARE(notice.payload.value("reason").toString(), QStringLiteral("SAVER_LOST"));
        QCOMPARE(notice.payload.value("args").toObject().value("permission").toString(), QStringLiteral("manage_reflexes"));
        QJsonObject listed = reflexIn(reflexAsk(owner, MAGIC_REFLEX_LIST, MAGIC_REFLEX_LIST_RESPONSE, {}).value("reflexes").toArray(), a);
        QCOMPARE(listed.value("pause").toObject().value("reason").toString(), QStringLiteral("SAVER_LOST"));
        QVERIFY(!rosterEntryOf(owner, yId).value("roles").toArray().contains(QJsonValue(marked)));

        // Saved again, by someone who may: it acts as them, and runs.
        const QJsonObject definition = reflexAsk(owner, MAGIC_REFLEX_GET, MAGIC_REFLEX_GET_RESPONSE, { {"id", a} }).value("definition").toObject();
        QCOMPARE(saveReflex(owner, definition, true, a).value("id").toString(), a);
        listed = reflexIn(reflexAsk(owner, MAGIC_REFLEX_LIST, MAGIC_REFLEX_LIST_RESPONSE, {}).value("reflexes").toArray(), a);
        QVERIFY(!listed.contains("pause"));
        QCOMPARE(listed.value("saver").toString(), ownerId);

        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }, &f));
        dropRoles(owner, { marked, reflexer });
    }

    void aGoodbyeIsPostedWhenAMemberLeaves() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        const QString room = makeRoom(owner, QStringLiteral("goodbye-room"), &category);
        QVERIFY(!room.isEmpty());
        const QJsonObject goodbye{ {"name", "Goodbye"}, {"persona", "Farewell"}, {"trigger", QJsonObject{ {"kind", "member_leave"} }},
                                   {"steps", QJsonArray{ QJsonObject{ {"kind", "post"}, {"channel", room}, {"text", "{member.name} has left."},
                                                                      {"pings", "none"} } }} };
        const QJsonObject saved = saveReflex(owner, goodbye);
        QVERIFY2(!saved.value("id").toString().isEmpty(), qPrintable(saved.value("error").toString()));

        // Leaving by their own hand, traces kept.
        QString xName, xPass, xId;
        QVERIFY(registerThrowaway(QStringLiteral("leaver"), &xName, &xPass, &xId));
        {
            ProtocolClient x;
            QVERIFY(loginAs(x, xName, xPass));
            x.send(MAGIC_ACCOUNT_DELETE, { {"current", xPass}, {"removeMessages", false}, {"removeMetadata", false} });
            QVERIFY(x.await(MAGIC_ACCOUNT_DELETE_RESPONSE, &f));
            QCOMPARE(f.status, quint8(0));
        }
        QVERIFY2(!reflexPostIn(owner, room, 5000).isEmpty(), "nothing was said when a member deleted their account");

        // Deleted by someone who may.
        QString yName, yPass, yId;
        QVERIFY(registerThrowaway(QStringLiteral("removed"), &yName, &yPass, &yId));
        owner.forget();
        QCOMPARE(userAction(owner, { {"action", "delete"}, {"userId", yId} }), QString());
        QVERIFY2(!reflexPostIn(owner, room, 5000).isEmpty(), "nothing was said when a member's account was deleted");

        // Asked to leave no trace: nothing names them.
        QString zName, zPass, zId;
        QVERIFY(registerThrowaway(QStringLiteral("traceless"), &zName, &zPass, &zId));
        {
            ProtocolClient z;
            QVERIFY(loginAs(z, zName, zPass));
            z.send(MAGIC_ACCOUNT_DELETE, { {"current", zPass}, {"removeMessages", false}, {"removeMetadata", true} });
            QVERIFY(z.await(MAGIC_ACCOUNT_DELETE_RESPONSE, &f));
        }
        owner.forget();
        QVERIFY2(reflexPostIn(owner, room, 2000).isEmpty(), "a member who asked to leave no trace was named");

        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }, &f));
    }

    void aRoleGivenForAWhileIsTakenBack() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        const QString trial = makeRole(owner, QStringLiteral("Trial"), 0);
        QVERIFY(!trial.isEmpty());
        const QJsonObject trialist{ {"name", "Trial period"}, {"persona", "Trialist"}, {"trigger", QJsonObject{ {"kind", "member_join"} }},
                                    {"steps", QJsonArray{ QJsonObject{ {"kind", "give_role"}, {"role", trial}, {"seconds", 60} } }} };
        QVERIFY(!saveReflex(owner, trialist).value("id").toString().isEmpty());

        QString xName, xPass, xId;
        QVERIFY(registerThrowaway(QStringLiteral("trial"), &xName, &xPass, &xId));
        QVERIFY2(rosterUntil(owner, [&] { return rosterEntryOf(owner, xId).value("roles").toArray().contains(QJsonValue(trial)); }),
                 "the role was never given");

        // A minute later it is gone again, with nobody asking.
        QVERIFY2(rosterUntil(owner, [&] { return !rosterEntryOf(owner, xId).value("roles").toArray().contains(QJsonValue(trial)); }, 75000),
                 "the role was never taken back");

        dropRoles(owner, { trial });
    }

    // --- Phase 11c: commands and actions ---

private:

    /** @brief Uses a command; @return the answer, {status, name} or {error, option, retryAfter}. */
    static QJsonObject useCommand(ProtocolClient& c, const QString& channel, const QString& name, const QJsonObject& options,
                                  quint8* status = nullptr) {
        return reflexAsk(c, MAGIC_REFLEX_COMMAND, MAGIC_REFLEX_COMMAND_RESPONSE,
                         { {"channelId", channel}, {"name", name}, {"options", options} }, status);
    }

    /** @brief The commands @p c may use in a channel. */
    static QJsonArray commandsIn(ProtocolClient& c, const QString& channel) {
        return reflexAsk(c, MAGIC_REFLEX_COMMANDS, MAGIC_REFLEX_COMMANDS_RESPONSE, { {"channelId", channel} }).value("commands").toArray();
    }

    /** @brief Gives or takes a role by id, as the owner. */
    static bool setRole(ProtocolClient& owner, const QString& userId, const QString& roleId, bool add) {
        owner.forget();
        owner.send(MAGIC_USER_MGMT_ACTION, { {"action", add ? QStringLiteral("add_role") : QStringLiteral("remove_role")},
                                              {"userId", userId}, {"roleId", roleId} });
        Frame f;
        const bool ok = owner.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f) && f.status == 0;
        owner.collect(300); owner.forget();
        return ok;
    }

private slots:
    void commandsAreListedAndCheckedOnEveryUse() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category, otherCategory;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("hug-room"), &category, &key);
        QVERIFY(!room.isEmpty() && key != 0);
        const QString elsewhere = makeRoom(owner, QStringLiteral("no-hugs"), &otherCategory);
        QVERIFY(!elsewhere.isEmpty());
        const QString huggers = makeRole(owner, QStringLiteral("Huggers"), 0);
        QVERIFY(!huggers.isEmpty());

        const QJsonObject hug{
            {"name", "Hug"}, {"persona", "Hugger"},
            {"trigger", QJsonObject{
                {"kind", "command"}, {"name", "hug"}, {"description", "Hug someone"},
                {"roles", QJsonArray{ huggers }}, {"channels", QJsonArray{ room }},
                {"cooldown", QJsonObject{ {"per", "member"}, {"seconds", 30} }},
                {"options", QJsonArray{
                    QJsonObject{ {"name", "who"}, {"type", "member"}, {"required", true}, {"notSelf", true} },
                    QJsonObject{ {"name", "times"}, {"type", "number"}, {"min", 1}, {"max", 10} },
                    QJsonObject{ {"name", "how"}, {"type", "choice"}, {"choices", QJsonArray{ "gently", "tightly" }} } }} }},
            {"steps", QJsonArray{
                QJsonObject{ {"kind", "reply"}, {"to", "channel"},
                             {"text", "{user.mention} hugs {option.who} {option.times|plural:time:times}, {option.how}."} },
                QJsonObject{ {"kind", "reply"}, {"text", "Hugged {option.who.name}."} } }} };
        const QJsonObject saved = saveReflex(owner, hug);
        QVERIFY2(!saved.value("id").toString().isEmpty(), qPrintable(saved.value("error").toString() + " " + saved.value("where").toString()));

        // A command's name is the server's only one of that name.
        QJsonObject twin = hug;
        twin["name"] = QStringLiteral("Hug again");
        QCOMPARE(saveReflex(owner, twin).value("error").toString(), QStringLiteral("COMMAND_TAKEN"));

        // Without the role it is neither listed nor used.
        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("hugger"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        QVERIFY(commandsIn(m, room).isEmpty());
        QCOMPARE(useCommand(m, room, QStringLiteral("hug"), { {"who", ownerId_} }).value("error").toString(), QStringLiteral("NOT_FOUND"));

        // With it, only where it is allowed, with its options and nothing else.
        QVERIFY(setRole(owner, mId, huggers, true));
        m.collect(500); m.forget();
        const QJsonArray listed = commandsIn(m, room);
        QCOMPARE(listed.size(), 1);
        QCOMPARE(listed.at(0).toObject().value("name").toString(), QStringLiteral("hug"));
        QCOMPARE(listed.at(0).toObject().value("description").toString(), QStringLiteral("Hug someone"));
        QCOMPARE(listed.at(0).toObject().value("options").toArray().size(), 3);
        QVERIFY(!listed.at(0).toObject().contains("steps"));
        QVERIFY(commandsIn(m, elsewhere).isEmpty());
        QCOMPARE(useCommand(m, elsewhere, QStringLiteral("hug"), { {"who", ownerId_} }).value("error").toString(), QStringLiteral("NOT_FOUND"));

        // Every option by its rules.
        const auto refusal = [&](const QJsonObject& options) {
            const QJsonObject a = useCommand(m, room, QStringLiteral("hug"), options);
            return a.value("error").toString() + QLatin1Char(':') + a.value("option").toString();
        };
        QCOMPARE(refusal({}), QStringLiteral("OPTION_REQUIRED:who"));
        QCOMPARE(refusal({ {"who", mId} }), QStringLiteral("INVALID_OPTION:who"));
        QCOMPARE(refusal({ {"who", "123456"} }), QStringLiteral("INVALID_OPTION:who"));
        QCOMPARE(refusal({ {"who", ownerId_}, {"times", 11} }), QStringLiteral("INVALID_OPTION:times"));
        QCOMPARE(refusal({ {"who", ownerId_}, {"times", 1.5} }), QStringLiteral("INVALID_OPTION:times"));
        QCOMPARE(refusal({ {"who", ownerId_}, {"times", "3"} }), QStringLiteral("INVALID_OPTION:times"));
        QCOMPARE(refusal({ {"who", ownerId_}, {"how", "wildly"} }), QStringLiteral("INVALID_OPTION:how"));
        QCOMPARE(refusal({ {"who", ownerId_}, {"mood", "happy"} }), QStringLiteral("INVALID_OPTION:mood"));
        QCOMPARE(useCommand(m, room, QStringLiteral("Hug!"), { {"who", ownerId_} }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // Used: an answer in the channel naming who used it and how, and one only they see.
        owner.forget();
        m.forget();
        quint8 status = 1;
        const QJsonObject used = useCommand(m, room, QStringLiteral("hug"), { {"who", ownerId_}, {"times", 3}, {"how", "gently"} }, &status);
        QVERIFY2(status == 0, qPrintable(used.value("error").toString()));

        const QJsonObject post = reflexPostIn(owner, room, 5000);
        QVERIFY2(!post.isEmpty(), "the answer was never posted");
        QCOMPARE(post.value("userId").toString(), QStringLiteral("3"));
        const QString shown = QString::fromStdString(NCCrypt(key).msgDecrypt(post.value("content").toString().toStdString()));
        QCOMPARE(shown, QStringLiteral("<@%1> hugs <@%2> 3 times, gently.").arg(mId, ownerId_));
        const QJsonObject invocation = post.value("invocation").toObject();
        QCOMPARE(invocation.value("userId").toString(), mId);
        QCOMPARE(invocation.value("kind").toString(), QStringLiteral("command"));
        QCOMPARE(invocation.value("name").toString(), QStringLiteral("/hug"));
        const QString args = QString::fromStdString(NCCrypt(key).msgDecrypt(invocation.value("args").toString().toStdString()));
        QVERIFY2(args.startsWith(QStringLiteral("who: @")) && args.contains(QStringLiteral("times: 3")), qPrintable(args));

        // Kept with the message too.
        const QJsonObject kept = messageById(historyOf(owner, room), post.value("id").toString());
        QCOMPARE(kept.value("invocation").toObject().value("name").toString(), QStringLiteral("/hug"));

        Frame ephemeral;
        QVERIFY2(m.await(MAGIC_REFLEX_EPHEMERAL, &ephemeral), "the private answer never came");
        QCOMPARE(ephemeral.payload.value("channelId").toString(), room);
        QVERIFY(ephemeral.payload.value("text").toString().startsWith(QStringLiteral("Hugged ")));
        QCOMPARE(ephemeral.payload.value("reflex").toObject().value("name").toString(), QStringLiteral("Hugger"));
        QCOMPARE(ephemeral.payload.value("invocation").toObject().value("name").toString(), QStringLiteral("/hug"));
        bool ownerSawIt = false;
        for (const Frame& fr : owner.collect(500)) ownerSawIt |= fr.magic == MAGIC_REFLEX_EPHEMERAL;
        QVERIFY2(!ownerSawIt, "someone else saw a private answer");

        // Once in thirty seconds for each member.
        const QJsonObject again = useCommand(m, room, QStringLiteral("hug"), { {"who", ownerId_} });
        QCOMPARE(again.value("error").toString(), QStringLiteral("COOLDOWN"));
        QVERIFY(again.value("retryAfter").toInt() > 0 && again.value("retryAfter").toInt() <= 30);

        // Timed out: no commands either.
        m.forget();
        QCOMPARE(userAction(owner, { {"action", "timeout"}, {"userId", mId}, {"seconds", 60} }), QString());
        m.collect(300); m.forget();
        QVERIFY(commandsIn(m, room).isEmpty());
        QCOMPARE(useCommand(m, room, QStringLiteral("hug"), { {"who", ownerId_} }).value("error").toString(), QStringLiteral("TIMED_OUT"));

        dropRoles(owner, { huggers });
    }

    void handingOutRolesToEveryoneIsConfirmedFirst() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        const QString room = makeRoom(owner, QStringLiteral("join-room"), &category);
        QVERIFY(!room.isEmpty());
        const QString gamers = makeRole(owner, QStringLiteral("Gamers"), 0);
        QVERIFY(!gamers.isEmpty());

        const QJsonObject join{
            {"name", "Join gamers"}, {"persona", "Doorman"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "gamer"}, {"description", "Join the gamers"},
                                     {"roles", QJsonArray{ QString::number(kEveryoneRoleId) }} }},
            {"conditions", QJsonArray{ QJsonObject{ {"kind", "lacks_role"}, {"subject", "user"}, {"role", gamers} } }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "give_role"}, {"role", gamers}, {"target", "user"} },
                                  QJsonObject{ {"kind", "reply"}, {"text", "Welcome to the gamers."} } }} };
        QCOMPARE(saveReflex(owner, join).value("error").toString(), QStringLiteral("NEEDS_CONFIRM"));

        QJsonObject body{ {"definition", join}, {"enabled", true}, {"confirmEveryone", true} };
        const QJsonObject saved = reflexAsk(owner, MAGIC_REFLEX_SAVE, MAGIC_REFLEX_SAVE_RESPONSE, body);
        QVERIFY2(!saved.value("id").toString().isEmpty(), qPrintable(saved.value("error").toString() + " " + saved.value("where").toString()));

        // Anyone may use it, and gets the role with the saver's permissions.
        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("gamer"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        QCOMPARE(commandsIn(m, room).size(), 1);
        quint8 status = 1;
        useCommand(m, room, QStringLiteral("gamer"), {}, &status);
        QCOMPARE(status, quint8(0));
        QVERIFY2(rosterUntil(owner, [&] { return rosterEntryOf(owner, mId).value("roles").toArray().contains(QJsonValue(gamers)); }),
                 "the role was never given");
        Frame ephemeral;
        QVERIFY(m.await(MAGIC_REFLEX_EPHEMERAL, &ephemeral));

        dropRoles(owner, { gamers });
    }

    void anActionIsUsedOnAMessageOrAMember() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category, modCategory;
        uint32_t key = 0, modKey = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("report-room"), &category, &key);
        const QString mods = makeKeyedRoom(owner, QStringLiteral("report-mods"), &modCategory, &modKey);
        QVERIFY(!room.isEmpty() && !mods.isEmpty());

        const QJsonObject report{
            {"name", "Report a message"}, {"persona", "Reporter"},
            {"trigger", QJsonObject{ {"kind", "message_action"}, {"label", "Report"},
                                     {"roles", QJsonArray{ QString::number(kEveryoneRoleId) }} }},
            {"steps", QJsonArray{
                QJsonObject{ {"kind", "post"}, {"channel", mods}, {"pings", "none"},
                             {"text", "{user.name} reported {message.author} in {message.channel}: {message.text}"} },
                QJsonObject{ {"kind", "reply"}, {"text", "Thanks, the moderators were told."} } }} };
        const QString reportId = saveReflex(owner, report).value("id").toString();
        QVERIFY(!reportId.isEmpty());

        // A member action has no channel to answer in.
        QJsonObject greet{
            {"name", "Greet"}, {"persona", "Greeter"},
            {"trigger", QJsonObject{ {"kind", "member_action"}, {"label", "Greet"},
                                     {"roles", QJsonArray{ QString::number(kEveryoneRoleId) }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"text", "Hi {member.mention}"} } }} };
        const QJsonObject refused = saveReflex(owner, greet);
        QCOMPARE(refused.value("error").toString(), QStringLiteral("INVALID_STEP"));
        QCOMPARE(refused.value("where").toString(), QStringLiteral("steps.0.to"));
        greet["steps"] = QJsonArray{ QJsonObject{ {"kind", "post"}, {"channel", room}, {"text", "{user.name} waves at {member.mention}"} } };
        const QString greetId = saveReflex(owner, greet).value("id").toString();
        QVERIFY(!greetId.isEmpty());

        // Listed for anyone, as the menus show them.
        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("reporter"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        const QJsonObject actions = reflexAsk(m, MAGIC_REFLEX_ACTIONS, MAGIC_REFLEX_ACTIONS_RESPONSE, {});
        QCOMPARE(actions.value("messages").toArray().size(), 1);
        QCOMPARE(actions.value("messages").toArray().at(0).toObject().value("label").toString(), QStringLiteral("Report"));
        QCOMPARE(actions.value("members").toArray().size(), 1);

        // The owner says something; the member reports it.
        owner.forget();
        const std::string said = NCCrypt(key).msgEncrypt("Read **this** <@everyone>");
        owner.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(said)}, {"channelId", room} });
        QVERIFY(owner.await(MAGIC_CHAT_MESSAGE, &f));
        const QString messageId = f.payload.value("message").toObject().value("id").toString();
        QVERIFY(!messageId.isEmpty());
        owner.collect(300); owner.forget();
        m.collect(300); m.forget();

        const auto act = [&](const QJsonObject& body) {
            quint8 st = 1;
            const QJsonObject a = reflexAsk(m, MAGIC_REFLEX_ACTION, MAGIC_REFLEX_ACTION_RESPONSE, body, &st);
            return st == 0 ? QStringLiteral("ok") : a.value("error").toString();
        };
        QCOMPARE(act({ {"id", reportId}, {"messageId", messageId}, {"userId", ownerId_} }), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(act({ {"id", reportId}, {"messageId", "123456"} }), QStringLiteral("MESSAGE_NOT_FOUND"));
        QCOMPARE(act({ {"id", "123456"}, {"messageId", messageId} }), QStringLiteral("NOT_FOUND"));
        QCOMPARE(act({ {"id", greetId}, {"userId", "123456"} }), QStringLiteral("USER_NOT_FOUND"));

        owner.forget();
        QCOMPARE(act({ {"id", reportId}, {"messageId", messageId} }), QStringLiteral("ok"));
        const QJsonObject told = reflexPostIn(owner, mods, 5000);
        QVERIFY2(!told.isEmpty(), "the moderators were never told");
        const QString text = QString::fromStdString(NCCrypt(modKey).msgDecrypt(told.value("content").toString().toStdString()));

        // The quote is words only: no formatting, and no mention that pings.
        QVERIFY2(text.startsWith(mName + QStringLiteral(" reported \\@")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("<#%1>").arg(room)), qPrintable(text));
        QVERIFY2(!text.contains(QStringLiteral("<@everyone>")) && !text.contains(QStringLiteral("**")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("Read this")), qPrintable(text));
        Frame ephemeral;
        QVERIFY(m.await(MAGIC_REFLEX_EPHEMERAL, &ephemeral));
        QCOMPARE(ephemeral.payload.value("channelId").toString(), room);

        // On a member.
        owner.forget();
        QCOMPARE(act({ {"id", greetId}, {"userId", ownerId_} }), QStringLiteral("ok"));
        const QJsonObject waved = reflexPostIn(owner, room, 5000);
        QVERIFY(!waved.isEmpty());
        QCOMPARE(QString::fromStdString(NCCrypt(key).msgDecrypt(waved.value("content").toString().toStdString())),
                 QStringLiteral("%1 waves at <@%2>").arg(mName, ownerId_));
    }

    // --- Phase 11d: saved values, waits, messages and reactions, schedules, tests, versions ---

private:

    /** @brief Makes a saved value as the owner; @return its id, or empty. */
    static QString makeValue(ProtocolClient& owner, const QJsonObject& value, QJsonObject* refused = nullptr) {
        const QJsonObject a = reflexAsk(owner, MAGIC_REFLEX_VALUE_SAVE, MAGIC_REFLEX_VALUE_SAVE_RESPONSE, value);
        if (refused) *refused = a;
        return a.value("id").toString();
    }

    /** @brief Deletes every saved value, when a case is over, however it ends. */
    struct ValuesGone {
        ProtocolClient& owner;
        ~ValuesGone() {
            const QJsonObject list = reflexAsk(owner, MAGIC_REFLEX_VALUES, MAGIC_REFLEX_VALUES_RESPONSE, {});
            for (const QJsonValue& v : list.value("values").toArray())
                reflexAsk(owner, MAGIC_REFLEX_VALUE_DELETE, MAGIC_REFLEX_VALUE_DELETE_RESPONSE, { {"id", v.toObject().value("id").toString()} });
        }
    };

    /** @brief The words of the first post a reflex makes in a channel within @p ms, opened; empty for none. */
    static QString reflexWordsIn(ProtocolClient& c, const QString& channel, uint32_t key, int ms) {
        const QJsonObject post = reflexPostIn(c, channel, ms);
        if (post.isEmpty()) return {};
        return QString::fromStdString(NCCrypt(key).msgDecrypt(post.value("content").toString().toStdString()));
    }

private slots:
    void savedValuesAreCountedRankedAndKeptInUse() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };
        ValuesGone valuesGone{ owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("points-room"), &category, &key);
        QVERIFY(!room.isEmpty());

        // A number for each member, and a list for the server; a name twice, or a range upside down, refused.
        QJsonObject refused;
        const QString points = makeValue(owner, { {"key", "points"}, {"kind", "number"}, {"scope", "member"}, {"min", 0}, {"max", 100} });
        QVERIFY(!points.isEmpty());
        QVERIFY(makeValue(owner, { {"key", "points"}, {"kind", "list"}, {"scope", "server"} }, &refused).isEmpty());
        QCOMPARE(refused.value("error").toString(), QStringLiteral("VALUE_TAKEN"));
        QVERIFY(makeValue(owner, { {"key", "odd"}, {"min", 10}, {"max", 1} }, &refused).isEmpty());
        QCOMPARE(refused.value("error").toString(), QStringLiteral("INVALID_RANGE"));
        const QString quotes = makeValue(owner, { {"key", "quotes"}, {"kind", "list"}, {"scope", "server"} });
        QVERIFY(!quotes.isEmpty());

        // /give adds points to someone, keeps a line, and says where they stand.
        const QJsonObject give{
            {"name", "Give points"}, {"persona", "Scorer"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "give"}, {"description", "Give points"},
                                     {"roles", QJsonArray{ QString::number(kEveryoneRoleId) }},
                                     {"options", QJsonArray{ QJsonObject{ {"name", "who"}, {"type", "member"}, {"required", true} },
                                                             QJsonObject{ {"name", "much"}, {"type", "number"}, {"required", true} } }} }},
            {"steps", QJsonArray{
                QJsonObject{ {"kind", "change_value"}, {"value", "points"}, {"target", "option.who"}, {"op", "add"}, {"amount", 30} },
                QJsonObject{ {"kind", "add_line"}, {"value", "quotes"}, {"text", "{user.name} gave {option.who.name} points"} },
                QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"pings", "none"},
                             {"text", "{option.who.name}: {option.who.value.points}, {option.who.rank.points|ordinal} of {count.points}. {server.value.quotes}"} } }} };
        const QJsonObject saved = saveReflex(owner, give);
        QVERIFY2(!saved.value("id").toString().isEmpty(), qPrintable(saved.value("error").toString() + " " + saved.value("where").toString()));

        QString aName, aPass, aId, bName, bPass, bId;
        QVERIFY(registerThrowaway(QStringLiteral("scorer"), &aName, &aPass, &aId));
        QVERIFY(registerThrowaway(QStringLiteral("scored"), &bName, &bPass, &bId));
        ProtocolClient a;
        QVERIFY(loginAs(a, aName, aPass));

        // Twice to one, once to the other: added up, ranked, and the line kept.
        owner.forget();
        useCommand(a, room, QStringLiteral("give"), { {"who", bId}, {"much", 1} });
        QCOMPARE(reflexWordsIn(owner, room, key, 5000), QStringLiteral("%1: 30, 1st of 1. %2 gave %1 points").arg(bName, aName));
        owner.forget();
        useCommand(a, room, QStringLiteral("give"), { {"who", bId}, {"much", 1} });
        QVERIFY(reflexWordsIn(owner, room, key, 5000).startsWith(QStringLiteral("%1: 60, 1st of 1.").arg(bName)));
        owner.forget();
        useCommand(a, room, QStringLiteral("give"), { {"who", ownerId_}, {"much", 1} });
        QVERIFY(reflexWordsIn(owner, room, key, 5000).contains(QStringLiteral(": 30, 2nd of 2.")));

        const QJsonObject values = reflexAsk(owner, MAGIC_REFLEX_VALUES, MAGIC_REFLEX_VALUES_RESPONSE, {});
        QJsonObject pointsRow;
        for (const QJsonValue& v : values.value("values").toArray())
            if (v.toObject().value("id").toString() == points) pointsRow = v.toObject();
        QCOMPARE(pointsRow.value("count").toInt(), 2);
        QCOMPARE(pointsRow.value("usedBy").toArray().first().toString(), QStringLiteral("Give points"));

        // In use: not deleted, and the refusal names who uses it.
        const QJsonObject inUse = reflexAsk(owner, MAGIC_REFLEX_VALUE_DELETE, MAGIC_REFLEX_VALUE_DELETE_RESPONSE, { {"id", points} });
        QCOMPARE(inUse.value("error").toString(), QStringLiteral("VALUE_IN_USE"));
        QCOMPARE(inUse.value("usedBy").toArray().size(), 1);

        // By hand: set, and a line taken out; both in the audit log. A list's lines are sealed at rest.
        quint8 status = 1;
        reflexAsk(owner, MAGIC_REFLEX_VALUE_SET, MAGIC_REFLEX_VALUE_SET_RESPONSE, { {"id", points}, {"user", bId}, {"number", 500} }, &status);
        QCOMPARE(status, quint8(0));
        const QJsonObject entries = reflexAsk(owner, MAGIC_REFLEX_VALUE_ENTRIES, MAGIC_REFLEX_VALUE_ENTRIES_RESPONSE, { {"id", points} });
        bool capped = false;
        for (const QJsonValue& e : entries.value("entries").toArray())
            capped |= e.toObject().value("user").toString() == bId && e.toObject().value("number").toInt() == 100;
        QVERIFY2(capped, "a number set by hand was not kept within its range");
        reflexAsk(owner, MAGIC_REFLEX_VALUE_SET, MAGIC_REFLEX_VALUE_SET_RESPONSE, { {"id", quotes}, {"user", "0"}, {"removeLine", 0} }, &status);
        QCOMPARE(status, quint8(0));
        QCOMPARE(server_.mongoCount(QStringLiteral("reflex_value_entries"), QStringLiteral("{data: /gave/}")), 0);
        QVERIFY(auditPage(owner, { {"group", "reflexes"} }, &f));
        QStringList actions;
        for (const QJsonValue& v : f.payload.value("entries").toArray()) actions << v.toObject().value("action").toString();
        QVERIFY2(actions.contains(QStringLiteral("reflex.value_set")) && actions.contains(QStringLiteral("reflex.value_create")),
                 qPrintable(actions.join(", ")));
    }

    void messagesAndReactionsSetReflexesOff() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("faq-room"), &category, &key);
        QVERIFY(!room.isEmpty());

        // Whole words only, any case or accent: "hello" in "Héllo there", not in "othello".
        const QJsonObject faq{
            {"name", "FAQ"}, {"persona", "Helper"},
            {"trigger", QJsonObject{ {"kind", "message"}, {"channels", QJsonArray{ room }}, {"words", QJsonArray{ "hello", "good morning" }},
                                     {"match", "word"} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"pings", "none"},
                                               {"text", "Hi {user.name}, you said: {message.text}"} } }} };
        QVERIFY(!saveReflex(owner, faq).value("id").toString().isEmpty());
        const QJsonObject liked{
            {"name", "Liked"}, {"persona", "Likes"},
            {"trigger", QJsonObject{ {"kind", "reaction"}, {"channels", QJsonArray{ room }}, {"emoji", QJsonArray{ "👍" }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "post"}, {"channel", room}, {"pings", "none"}, {"text", "{user.name} liked: {message.text}"} } }} };
        QVERIFY(!saveReflex(owner, liked).value("id").toString().isEmpty());

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("greeter"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));

        const auto say = [&](const QString& words) {
            m.forget();
            m.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(words.toStdString()))}, {"channelId", room} });
            Frame sent;
            return m.await(MAGIC_CHAT_MESSAGE, &sent) ? sent.payload.value("message").toObject().value("id").toString() : QString();
        };

        owner.forget();
        QVERIFY(!say(QStringLiteral("I saw othello yesterday")).isEmpty());
        QVERIFY2(reflexWordsIn(owner, room, key, 1500).isEmpty(), "a word inside another set it off");
        owner.forget();
        const QString said = say(QStringLiteral("Héllo there"));
        QCOMPARE(reflexWordsIn(owner, room, key, 5000), QStringLiteral("Hi %1, you said: Héllo there").arg(mName));

        // A reaction from the list, on the message; another reaction, nothing.
        owner.forget();
        m.send(MAGIC_REACTION_SET, { {"messageId", said}, {"key", "😀"}, {"on", true} });
        QVERIFY(m.await(MAGIC_REACTION_SET_RESPONSE, &f));
        QVERIFY(reflexWordsIn(owner, room, key, 1500).isEmpty());
        m.send(MAGIC_REACTION_SET, { {"messageId", said}, {"key", "👍"}, {"on", true} });
        QVERIFY(m.await(MAGIC_REACTION_SET_RESPONSE, &f));
        QCOMPARE(reflexWordsIn(owner, room, key, 5000), QStringLiteral("%1 liked: Héllo there").arg(mName));
    }

    void schedulesTestsAndVersions() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("weekly-room"), &category, &key);
        QVERIFY(!room.isEmpty());

        // A time zone there isn't, and a single run already past, refused.
        QJsonObject weekly{
            {"name", "Weekly"}, {"persona", "Reminder"}, {"notes", "For the stand-up."},
            {"trigger", QJsonObject{ {"kind", "schedule"}, {"every", "weekdays"}, {"days", QJsonArray{ 1, 3, 5 }}, {"time", "09:30"},
                                     {"zone", "Nowhere/Atlantis"} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "post"}, {"channel", room}, {"text", "Stand-up in {here}? No: in {channel:%1}."} } }} };
        QJsonObject steps = weekly["steps"].toArray().first().toObject();
        steps["text"] = QStringLiteral("Stand-up time, {server.name}!");
        weekly["steps"] = QJsonArray{ steps };
        QCOMPARE(saveReflex(owner, weekly).value("error").toString(), QStringLiteral("INVALID_SCHEDULE"));
        QJsonObject trigger = weekly["trigger"].toObject();
        trigger["zone"] = QStringLiteral("Europe/Berlin");
        weekly["trigger"] = trigger;
        const QString id = saveReflex(owner, weekly).value("id").toString();
        QVERIFY(!id.isEmpty());

        const QJsonObject summary = reflexIn(reflexAsk(owner, MAGIC_REFLEX_LIST, MAGIC_REFLEX_LIST_RESPONSE, {}).value("reflexes").toArray(), id);
        QVERIFY(summary.value("nextRun").toDouble() > QDateTime::currentMSecsSinceEpoch());
        QCOMPARE(summary.value("notes").toString(), QStringLiteral("For the stand-up."));

        // A dry test: what it would do, and nothing done.
        owner.forget();
        const QJsonObject tested = reflexAsk(owner, MAGIC_REFLEX_TEST, MAGIC_REFLEX_TEST_RESPONSE, { {"id", id}, {"definition", weekly} });
        const QJsonArray results = tested.value("results").toArray();
        QVERIFY2(results.size() == 2, qPrintable(QJsonDocument(tested).toJson()));
        QCOMPARE(results.at(1).toObject().value("what").toString(), QStringLiteral("post"));
        QVERIFY(results.at(1).toObject().value("text").toString().startsWith(QStringLiteral("Stand-up time")));
        QVERIFY2(reflexPostIn(owner, room, 1500).isEmpty(), "a test posted");

        // Run now posts, and the history keeps it.
        quint8 status = 1;
        reflexAsk(owner, MAGIC_REFLEX_RUN_NOW, MAGIC_REFLEX_RUN_NOW_RESPONSE, { {"id", id} }, &status);
        QCOMPARE(status, quint8(0));
        QVERIFY(reflexWordsIn(owner, room, key, 5000).startsWith(QStringLiteral("Stand-up time")));
        QTest::qWait(300);
        const QJsonArray runs = reflexAsk(owner, MAGIC_REFLEX_HISTORY, MAGIC_REFLEX_HISTORY_RESPONSE, { {"id", id} }).value("runs").toArray();
        QVERIFY(!runs.isEmpty());
        QCOMPARE(runs.first().toObject().value("state").toString(), QStringLiteral("done"));
        QVERIFY(!runs.first().toObject().contains("event"));

        // With no id, every reflex's runs, each saying whose it is.
        const QJsonObject all = reflexAsk(owner, MAGIC_REFLEX_HISTORY, MAGIC_REFLEX_HISTORY_RESPONSE, {});
        QVERIFY2(all.value("id").toString() == QLatin1String("0"), QJsonDocument(all).toJson(QJsonDocument::Compact).constData());
        QVERIFY(!all.value("runs").toArray().isEmpty());
        QCOMPARE(all.value("runs").toArray().first().toObject().value("reflex").toString(), id);

        // A version per save and per switch; an old one restored as a new one.
        steps["text"] = QStringLiteral("Stand-up, everyone.");
        weekly["steps"] = QJsonArray{ steps };
        QCOMPARE(saveReflex(owner, weekly, true, id).value("id").toString(), id);
        reflexAsk(owner, MAGIC_REFLEX_ENABLE, MAGIC_REFLEX_ENABLE_RESPONSE, { {"id", id}, {"enabled", false} });
        QJsonArray versions = reflexAsk(owner, MAGIC_REFLEX_VERSIONS, MAGIC_REFLEX_VERSIONS_RESPONSE, { {"id", id} }).value("versions").toArray();
        QCOMPARE(versions.size(), 3);
        QCOMPARE(versions.at(0).toObject().value("changes").toArray().first().toString(), QStringLiteral("disabled"));
        QCOMPARE(versions.at(1).toObject().value("changes").toArray().first().toString(), QStringLiteral("step:1"));
        QVERIFY(!versions.at(0).toObject().contains("definition"));

        reflexAsk(owner, MAGIC_REFLEX_RESTORE, MAGIC_REFLEX_RESTORE_RESPONSE, { {"id", id}, {"n", 1} }, &status);
        QCOMPARE(status, quint8(0));
        const QJsonObject now = reflexAsk(owner, MAGIC_REFLEX_GET, MAGIC_REFLEX_GET_RESPONSE, { {"id", id} });
        QVERIFY(now.value("definition").toObject().value("steps").toArray().first().toObject().value("text").toString().startsWith("Stand-up time"));
        versions = reflexAsk(owner, MAGIC_REFLEX_VERSIONS, MAGIC_REFLEX_VERSIONS_RESPONSE, { {"id", id} }).value("versions").toArray();
        QCOMPARE(versions.at(0).toObject().value("changes").toArray().first().toString(), QStringLiteral("restored:1"));
        QCOMPARE(versions.at(0).toObject().value("n").toInt(), 4);
    }

    void aTimeOutStepAndAWaitThatCarriesOn() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("later-room"), &category, &key);
        const QString mods = makeRole(owner, QStringLiteral("Mods"), 0);
        QVERIFY(!room.isEmpty() && !mods.isEmpty());

        // /mute times someone out with the owner's permission; only Mods may use it.
        const QJsonObject mute{
            {"name", "Mute"}, {"persona", "Muter"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "mute"}, {"description", "Mute someone"}, {"roles", QJsonArray{ mods }},
                                     {"options", QJsonArray{ QJsonObject{ {"name", "who"}, {"type", "member"}, {"required", true}, {"notSelf", true} } }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "timeout"}, {"target", "option.who"}, {"seconds", 600} } }} };
        QVERIFY(!saveReflex(owner, mute).value("id").toString().isEmpty());

        // /later waits a minute, then answers in the channel: it waits on the server, and carries on.
        const QJsonObject later{
            {"name", "Later"}, {"persona", "Clock"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "later"}, {"description", "Later"}, {"roles", QJsonArray{ mods }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "wait"}, {"seconds", 60} },
                                  QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"pings", "none"}, {"text", "A minute later, {user.name}."} } }} };
        const QString laterId = saveReflex(owner, later).value("id").toString();
        QVERIFY(!laterId.isEmpty());

        QString aName, aPass, aId, bName, bPass, bId;
        QVERIFY(registerThrowaway(QStringLiteral("mod"), &aName, &aPass, &aId));
        QVERIFY(registerThrowaway(QStringLiteral("loud"), &bName, &bPass, &bId));
        QVERIFY(setRole(owner, aId, mods, true));
        ProtocolClient a;
        QVERIFY(loginAs(a, aName, aPass));

        quint8 status = 1;
        useCommand(a, room, QStringLiteral("mute"), { {"who", bId} }, &status);
        QCOMPARE(status, quint8(0));
        QVERIFY2(rosterUntil(owner, [&] { return !rosterEntryOf(owner, bId).value("timedOutUntil").toString().isEmpty(); }),
                 "the time-out was never given");

        // Two runs wait; the newer one is stopped by hand.
        useCommand(a, room, QStringLiteral("later"), {}, &status);
        QCOMPARE(status, quint8(0));
        QTest::qWait(300);
        useCommand(a, room, QStringLiteral("later"), {}, &status);
        QCOMPARE(status, quint8(0));
        QTest::qWait(500);
        QJsonArray runs = reflexAsk(owner, MAGIC_REFLEX_HISTORY, MAGIC_REFLEX_HISTORY_RESPONSE, { {"id", laterId} }).value("runs").toArray();
        QCOMPARE(runs.size(), 2);
        QCOMPARE(runs.first().toObject().value("state").toString(), QStringLiteral("waiting"));
        QCOMPARE(server_.mongoCount(QStringLiteral("reflex_runs_waiting"), QStringLiteral("{}")), 2);
        reflexAsk(owner, MAGIC_REFLEX_STOP_RUN, MAGIC_REFLEX_STOP_RUN_RESPONSE,
                  { {"id", laterId}, {"runId", runs.first().toObject().value("id").toString()} }, &status);
        QCOMPARE(status, quint8(0));
        QCOMPARE(server_.mongoCount(QStringLiteral("reflex_runs_waiting"), QStringLiteral("{}")), 1);

        // The other carries on after its minute, once.
        owner.forget();
        QVERIFY2(reflexWordsIn(owner, room, key, 75000) == QStringLiteral("A minute later, %1.").arg(aName), "the wait never carried on");
        QVERIFY2(reflexPostIn(owner, room, 2500).isEmpty(), "a stopped run carried on");
        runs = reflexAsk(owner, MAGIC_REFLEX_HISTORY, MAGIC_REFLEX_HISTORY_RESPONSE, { {"id", laterId} }).value("runs").toArray();
        QStringList states;
        for (const QJsonValue& r : runs) states << r.toObject().value("state").toString();
        QVERIFY2(states.contains(QStringLiteral("done")) && states.contains(QStringLiteral("stopped")), qPrintable(states.join(", ")));
        QCOMPARE(server_.mongoCount(QStringLiteral("reflex_runs_waiting"), QStringLiteral("{}")), 0);

        dropRoles(owner, { mods });
    }

    // --- Phase 11e: buttons, forms, protection, moderation, the other kinds of channel ---

    void switchingOnAsksAndDeletedPostsKeepNothing() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("switch-room"), &category, &key);
        const QString helpers = makeRole(owner, QStringLiteral("Helpers"), 0);
        QVERIFY(!room.isEmpty() && !helpers.isEmpty());

        // A command anyone may use that hands out a role: saved switched off, nothing is asked yet; the save names itself.
        const QJsonObject claim{
            {"name", "Claim"}, {"persona", "Claims"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "claim"}, {"description", "Claim"}, {"roles", QJsonArray{ "1" }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "give_role"}, {"role", helpers}, {"target", "user"} } }} };
        QJsonObject answer = reflexAsk(owner, MAGIC_REFLEX_SAVE, MAGIC_REFLEX_SAVE_RESPONSE,
                                       { {"definition", claim}, {"enabled", false}, {"ref", "editor-7"} });
        QVERIFY2(!answer.contains("error"), qPrintable(answer.value("error").toString()));
        QCOMPARE(answer.value("ref").toString(), QStringLiteral("editor-7"));
        const QString id = answer.value("id").toString();

        // Switched on, it asks what a save would have; confirmed, it goes on.
        QCOMPARE(reflexAsk(owner, MAGIC_REFLEX_ENABLE, MAGIC_REFLEX_ENABLE_RESPONSE, { {"id", id}, {"enabled", true} }).value("error").toString(),
                 QStringLiteral("NEEDS_CONFIRM"));
        QVERIFY(!reflexAsk(owner, MAGIC_REFLEX_ENABLE, MAGIC_REFLEX_ENABLE_RESPONSE,
                           { {"id", id}, {"enabled", true}, {"confirmEveryone", true} }).contains("error"));
        QCOMPARE(reflexIn(reflexAsk(owner, MAGIC_REFLEX_LIST, MAGIC_REFLEX_LIST_RESPONSE, {}).value("reflexes").toArray(), id)
                     .value("enabled").toBool(), true);

        // Left to a role: the owner and Administrators may use it all the same, a member without the role may not, nor sees it.
        QJsonObject staff = claim;
        staff["name"] = "Staff only";
        staff["persona"] = "Staffers";
        staff["trigger"] = QJsonObject{ {"kind", "command"}, {"name", "staffonly"}, {"description", "Staff"}, {"roles", QJsonArray{ helpers }} };
        staff["steps"] = QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"text", "Hello staff"} } };
        QVERIFY(!saveReflex(owner, staff).value("id").toString().isEmpty());
        quint8 used = 1;
        useCommand(owner, room, QStringLiteral("staffonly"), {}, &used);
        QCOMPARE(used, quint8(0));
        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("nostaff"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        m.collect(300); m.forget();
        QCOMPARE(useCommand(m, room, QStringLiteral("staffonly"), {}).value("error").toString(), QStringLiteral("NOT_FOUND"));
        for (const QJsonValue& c : commandsIn(m, room)) QVERIFY(c.toObject().value("name").toString() != QLatin1String("staffonly"));
        QString why;
        QVERIFY2(changeRole(mId, QStringLiteral("Administrator"), true, &why), qPrintable(why));
        used = 1;
        useCommand(m, room, QStringLiteral("staffonly"), {}, &used);
        QCOMPARE(used, quint8(0));   // Administrators go past its roles, as the owner does
        QVERIFY2(changeRole(mId, QStringLiteral("Administrator"), false, &why), qPrintable(why));

        // Each part within its limit, the whole past it.
        QJsonArray many;
        for (int i = 0; i < 40; ++i)
            many.append(QJsonObject{ {"kind", "post"}, {"channel", room}, {"text", QString(2000, QLatin1Char('x'))} });
        QJsonObject big = claim;
        big["name"] = "Big";
        big["persona"] = "Bigger";
        big["steps"] = many;
        QCOMPARE(saveReflex(owner, big, false).value("error").toString(), QStringLiteral("TOO_LARGE"));

        // A post with a button anyone may press again; deleted, its button is gone with it.
        const QJsonObject card{
            {"name", "Card"}, {"persona", "Cards"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "card"}, {"description", "Card"}, {"roles", QJsonArray{ "1" }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "post"}, {"channel", room}, {"text", "Press it"}, {"pings", "none"},
                {"buttons", QJsonArray{ QJsonObject{ {"label", "Wave"}, {"again", true},
                    {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"text", "Hi {user.name}"} } }} } }} } }} };
        QVERIFY(!saveReflex(owner, card).value("id").toString().isEmpty());
        owner.forget();
        quint8 status = 1;
        useCommand(owner, room, QStringLiteral("card"), {}, &status);
        QCOMPARE(status, quint8(0));
        const QJsonObject post = reflexPostIn(owner, room, 5000);
        const QString postId = post.value("id").toString();
        QVERIFY(!postId.isEmpty());
        QVERIFY(!reflexAsk(owner, MAGIC_REFLEX_BUTTON, MAGIC_REFLEX_BUTTON_RESPONSE, { {"messageId", postId}, {"button", 0} }).contains("error"));

        owner.forget();
        owner.send(MAGIC_MSG_DELETE, { {"messageId", postId}, {"channelId", room} });
        QVERIFY(owner.await(MAGIC_MSG_DELETE_BROADCAST, &f));
        QTest::qWait(3200);   // past the presser's own pause between presses
        QCOMPARE(reflexAsk(owner, MAGIC_REFLEX_BUTTON, MAGIC_REFLEX_BUTTON_RESPONSE, { {"messageId", postId}, {"button", 0} }).value("error").toString(),
                 QStringLiteral("NOT_FOUND"));

        // A number no whole number holds is refused, not converted.
        QCOMPARE(reflexAsk(owner, MAGIC_REFLEX_BUTTON, MAGIC_REFLEX_BUTTON_RESPONSE, { {"messageId", postId}, {"button", 1e300} }).value("error").toString(),
                 QStringLiteral("INVALID_FORMAT"));
    }

    void aDropdownSwapsOneRoleOrSetsSeveral() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("menu-room"), &category, &key);
        const QString eu = makeRole(owner, QStringLiteral("Europe"), 0);
        const QString as = makeRole(owner, QStringLiteral("Asia"), 0);
        const QString anime = makeRole(owner, QStringLiteral("Anime"), 0);
        const QString sci = makeRole(owner, QStringLiteral("Science"), 0);
        QVERIFY(!room.isEmpty() && !eu.isEmpty() && !as.isEmpty() && !anime.isEmpty() && !sci.isEmpty());

        // Two posts, one dropdown each: one region at a time, any interests at once.
        const auto menuReflex = [&](const QString& name, bool multiple, const QJsonArray& roles) {
            return QJsonObject{ {"name", name}, {"persona", name + QStringLiteral(" menu")},
                {"trigger", QJsonObject{ {"kind", "command"}, {"name", name.toLower()}, {"description", name}, {"roles", QJsonArray{ "1" }} }},
                {"steps", QJsonArray{ QJsonObject{ {"kind", "post"}, {"channel", room}, {"text", "Pick"}, {"pings", "none"},
                    {"menu", QJsonObject{ {"multiple", multiple}, {"roles", roles} }} } }} };
        };
        for (const QJsonObject& def : { menuReflex(QStringLiteral("Regions"), false, QJsonArray{ eu, as }),
                                        menuReflex(QStringLiteral("Interests"), true, QJsonArray{ anime, sci }) }) {
            // Anyone may pick, and it hands out roles: confirmed.
            QCOMPARE(saveReflex(owner, def).value("error").toString(), QStringLiteral("NEEDS_CONFIRM"));
            QVERIFY(!reflexAsk(owner, MAGIC_REFLEX_SAVE, MAGIC_REFLEX_SAVE_RESPONSE,
                               { {"definition", def}, {"enabled", true}, {"confirmEveryone", true} }).value("id").toString().isEmpty());
        }
        const auto posted = [&](const QString& command) {
            owner.forget();
            quint8 status = 1;
            useCommand(owner, room, command, {}, &status);
            return status == 0 ? reflexPostIn(owner, room, 5000).value("id").toString() : QString();
        };
        const QString regions = posted(QStringLiteral("regions"));
        const QString interests = posted(QStringLiteral("interests"));
        QVERIFY(!regions.isEmpty() && !interests.isEmpty());

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("picker"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        m.collect(300); m.forget();
        const auto pick = [&](const QString& post, const QJsonArray& roles) {
            return reflexAsk(m, MAGIC_REFLEX_PICK, MAGIC_REFLEX_PICK_RESPONSE, { {"messageId", post}, {"roles", roles} });
        };
        const auto holds = [&](const QString& role) { return rosterEntryOf(owner, mId).value("roles").toArray().contains(QJsonValue(role)); };

        // One at a time: Europe, then Asia in its place.
        QVERIFY(!pick(regions, QJsonArray{ eu }).contains("error"));
        QVERIFY2(rosterUntil(owner, [&] { return holds(eu); }), "Europe was never given");
        QTest::qWait(3200);
        QVERIFY(!pick(regions, QJsonArray{ as }).contains("error"));
        QVERIFY2(rosterUntil(owner, [&] { return holds(as) && !holds(eu); }), "Asia did not take Europe's place");
        QTest::qWait(3200);
        QCOMPARE(pick(regions, QJsonArray{ eu, as }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(pick(regions, QJsonArray{ anime }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // Several: both, then only Science.
        QVERIFY(!pick(interests, QJsonArray{ anime, sci }).contains("error"));
        QVERIFY2(rosterUntil(owner, [&] { return holds(anime) && holds(sci); }), "the interests were never given");
        QTest::qWait(3200);
        QVERIFY(!pick(interests, QJsonArray{ sci }).contains("error"));
        QVERIFY2(rosterUntil(owner, [&] { return holds(sci) && !holds(anime); }), "Anime was not taken back");
        QVERIFY(holds(as));
    }

    void buttonsAndFormsAnswerAsTheyWerePosted() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("apply-room"), &category, &key);
        const QString deciders = makeRole(owner, QStringLiteral("Deciders"), 0);
        QVERIFY(!room.isEmpty() && !deciders.isEmpty());

        // /apply asks with a form, then posts a card only Deciders may decide; anyone may wave at it, again and again.
        const QJsonObject apply{
            {"name", "Applications"}, {"persona", "Applications"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "apply"}, {"description", "Apply"}, {"roles", QJsonArray{ "1" }} }},
            {"steps", QJsonArray{
                QJsonObject{ {"kind", "ask_form"}, {"title", "Staff application"},
                             {"questions", QJsonArray{ QJsonObject{ {"label", "Why?"}, {"type", "paragraph"}, {"required", true} } }} },
                QJsonObject{ {"kind", "post"}, {"channel", room}, {"style", "card"}, {"title", "{user.name} applied"}, {"text", ""},
                             {"pings", "none"}, {"fields", QJsonArray{ QJsonObject{ {"name", "Why"}, {"value", "{form.1}"} } }},
                             {"buttons", QJsonArray{
                                 QJsonObject{ {"label", "Accept"}, {"style", "primary"}, {"roles", QJsonArray{ deciders }},
                                              {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"text", "Thanks, {user.name}"} },
                                                                    QJsonObject{ {"kind", "mark"}, {"text", "Accepted by {user.name}"} } }} },
                                 QJsonObject{ {"label", "Wave"}, {"again", true},
                                              {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"text", "{user.name} waved"} } }} } }} } }} };
        QVERIFY(!saveReflex(owner, apply).value("id").toString().isEmpty());

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("applicant"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        m.collect(300); m.forget();

        // The form comes to whoever used it; only they may answer, once.
        quint8 status = 1;
        useCommand(m, room, QStringLiteral("apply"), {}, &status);
        QCOMPARE(status, quint8(0));
        Frame asked;
        QVERIFY2(m.await(MAGIC_REFLEX_FORM, &asked), "the form never came");
        const QString runId = asked.payload.value("runId").toString();
        QCOMPARE(asked.payload.value("form").toObject().value("title").toString(), QStringLiteral("Staff application"));
        QCOMPARE(reflexAsk(owner, MAGIC_REFLEX_FORM_ANSWER, MAGIC_REFLEX_FORM_ANSWER_RESPONSE,
                           { {"runId", runId}, {"answers", QJsonArray{ QJsonObject{ {"q", 0}, {"text", "Mine now"} } }} }).value("error").toString(),
                 QStringLiteral("NOT_FOUND"));
        QCOMPARE(reflexAsk(m, MAGIC_REFLEX_FORM_ANSWER, MAGIC_REFLEX_FORM_ANSWER_RESPONSE, { {"runId", runId}, {"answers", QJsonArray()} })
                     .value("error").toString(), QStringLiteral("ANSWER_REQUIRED"));
        owner.forget();
        reflexAsk(m, MAGIC_REFLEX_FORM_ANSWER, MAGIC_REFLEX_FORM_ANSWER_RESPONSE,
                  { {"runId", runId}, {"answers", QJsonArray{ QJsonObject{ {"q", 0}, {"text", "I like helping"} } }} }, &status);
        QCOMPARE(status, quint8(0));

        // The card: sealed words with its buttons, kind rcard.
        const QJsonObject post = reflexPostIn(owner, room, 5000);
        QCOMPARE(post.value("kind").toString(), QStringLiteral("rcard"));
        const QJsonObject words = QJsonDocument::fromJson(QByteArray::fromStdString(
            NCCrypt(key).msgDecrypt(post.value("content").toString().toStdString()))).object();
        QCOMPARE(words.value("title").toString(), QStringLiteral("%1 applied").arg(mName));
        QCOMPARE(words.value("fields").toArray().first().toObject().value("value").toString(), QStringLiteral("I like helping"));
        QCOMPARE(words.value("buttons").toArray().size(), 2);
        const QString postId = post.value("id").toString();

        // Accept is for Deciders only; Wave for anyone, though not twice in a breath.
        const auto pressed = [&](ProtocolClient& c, int button) {
            return reflexAsk(c, MAGIC_REFLEX_BUTTON, MAGIC_REFLEX_BUTTON_RESPONSE, { {"messageId", postId}, {"button", button} });
        };
        QCOMPARE(pressed(m, 0).value("error").toString(), QStringLiteral("FORBIDDEN"));
        QVERIFY(!pressed(m, 1).contains("error"));
        Frame waved;
        QVERIFY(m.await(MAGIC_REFLEX_EPHEMERAL, &waved));
        QCOMPARE(waved.payload.value("text").toString(), QStringLiteral("%1 waved").arg(mName));
        QCOMPARE(pressed(m, 1).value("error").toString(), QStringLiteral("COOLDOWN"));

        // The owner decides: everyone sees it decided, then the note it was marked with.
        m.forget();
        QVERIFY(!pressed(owner, 0).contains("error"));
        Frame decided;
        QVERIFY(m.await(MAGIC_REFLEX_POST_UPDATE, &decided));
        QCOMPARE(decided.payload.value("card").toObject().value("decided").toObject().value("button").toInt(), 0);
        QVERIFY(m.await(MAGIC_REFLEX_POST_UPDATE, &decided));
        const QString note = decided.payload.value("card").toObject().value("decided").toObject().value("note").toString();
        QVERIFY(QString::fromStdString(NCCrypt(key).msgDecrypt(note.toStdString())).startsWith(QStringLiteral("Accepted by ")));
        QTest::qWait(3100);
        QCOMPARE(pressed(m, 1).value("error").toString(), QStringLiteral("DECIDED"));

        // Administrators go past its roles, as the owner does: they reach what a Decider would, decided by now.
        QCOMPARE(pressed(m, 0).value("error").toString(), QStringLiteral("FORBIDDEN"));
        QString why;
        QVERIFY2(changeRole(mId, QStringLiteral("Administrator"), true, &why), qPrintable(why));
        QTest::qWait(3100);
        QCOMPARE(pressed(m, 0).value("error").toString(), QStringLiteral("DECIDED"));
        QVERIFY2(changeRole(mId, QStringLiteral("Administrator"), false, &why), qPrintable(why));

        // History says so too, to anyone reading it later.
        m.forget();
        m.send(MAGIC_CHANNEL_HISTORY, { {"channelId", room} });
        QVERIFY(m.await(MAGIC_CHANNEL_HISTORY, &f));
        QJsonObject kept;
        for (const QJsonValue& v : f.payload.value("messages").toArray())
            if (v.toObject().value("id").toString() == postId) kept = v.toObject();
        QCOMPARE(kept.value("card").toObject().value("decided").toObject().value("by").toString(), ownerId_);

        // And after the server starts again, to someone logging in afresh.
        QVERIFY2(server_.restart(&why), qPrintable(why));
        QTest::qWait(2000);   // past the sweep of posts whose message is gone, which starts with the server
        ProtocolClient again;
        QVERIFY(loginOwner(again, &f));
        again.collect(300); again.forget();
        again.send(MAGIC_CHANNEL_HISTORY, { {"channelId", room} });
        QVERIFY(again.await(MAGIC_CHANNEL_HISTORY, &f));
        kept = QJsonObject();
        for (const QJsonValue& v : f.payload.value("messages").toArray())
            if (v.toObject().value("id").toString() == postId) kept = v.toObject();
        QCOMPARE(kept.value("card").toObject().value("decided").toObject().value("by").toString(), ownerId_);
    }

    void channelViewersFollowOneMembersRoleAtOnce() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        // A channel only a role sees, beside one everyone sees.
        const QString roleId = makeRole(owner, QStringLiteral("Lookers"), 0);
        QVERIFY(!roleId.isEmpty());
        QVERIFY(channelBatch(owner, {
            QJsonObject{ {"type", "create_category"}, {"name", "Looking"}, {"client_id", "temp-lk"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "plaza"}, {"client_id", "temp-lko"}, {"category_id", "temp-lk"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "peek"}, {"client_id", "temp-lkh"}, {"category_id", "temp-lk"} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-lkh"}, {"kind", "channel"},
                         {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} },
            QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-lkh"}, {"kind", "channel"},
                         {"roleId", roleId}, {"allow", QString::number(ViewChannel)}, {"deny", "0"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString category = f.payload.value("mappings").toObject().value("temp-lk").toString();
        const QString plaza = f.payload.value("mappings").toObject().value("temp-lko").toString();
        const QString peek = f.payload.value("mappings").toObject().value("temp-lkh").toString();
        owner.collect(400); owner.forget();

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("looker"), &mName, &mPass, &mId));

        auto ask = [&](const QString& channel, Frame* out) {
            owner.send(MAGIC_CHANNEL_VIEWERS, { {"channelId", channel} });
            return owner.await(MAGIC_CHANNEL_VIEWERS_RESPONSE, out) && out->status == 0;
        };
        auto sees = [](const Frame& fr, const QString& id) {
            if (fr.payload.value("all").toBool()) return true;
            QStringList listed;
            const bool viewers = fr.payload.contains("viewers");
            for (const QJsonValue& v : fr.payload.value(viewers ? "viewers" : "hidden").toArray()) listed << v.toString();
            return viewers == listed.contains(id);
        };

        // Asked once, so the answers are kept.
        QVERIFY(ask(peek, &f));
        QVERIFY2(!sees(f, mId), "a member without the role is said to see the channel");
        QVERIFY(sees(f, ownerId_));
        QVERIFY(ask(plaza, &f));
        QVERIFY(f.payload.value("all").toBool());

        // One member given the role: the kept answer is brought up to date for them at once.
        QString why;
        QVERIFY2(changeRole(mId, QStringLiteral("Lookers"), true, &why), qPrintable(why));
        QVERIFY(ask(peek, &f));
        QVERIFY2(sees(f, mId), "a member given the role is still said not to see the channel");
        QVERIFY(sees(f, ownerId_));
        QVERIFY(ask(plaza, &f));
        QVERIFY2(f.payload.value("all").toBool(), "a channel everyone sees stopped saying so after a role change");

        // And taken away again.
        QVERIFY2(changeRole(mId, QStringLiteral("Lookers"), false, &why), qPrintable(why));
        QVERIFY(ask(peek, &f));
        QVERIFY2(!sees(f, mId), "a member whose role was taken away is still said to see the channel");
        QVERIFY(sees(f, ownerId_));

        owner.collect(300); owner.forget();
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }, &f));
        dropRoles(owner, { roleId });
    }

    void listItemReflexesMoveWhatMembersMoveAndMessagesBecomeItems() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        for (ProtocolClient* c : { &owner, &a }) { c->collect(400); c->forget(); }
        QVERIFY(everyoneAlso(owner, CreateListItems));
        EveryoneBack everyoneBack{ *this, owner };

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Flow"}, {"client_id", "temp-fc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "flow"}, {"client_id", "temp-fl"}, {"category_id", "temp-fc"},
                                {"channel_type", "list"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-fc").toString(), list = ids.value("temp-fl").toString();

        struct Cleanup {
            TestProtocol& test; ProtocolClient& owner; QString category;
            ~Cleanup() {
                test.dropReflexes(owner);
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ *this, owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, list);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        // Moved into In progress by hand, it goes on to Done: a column of its one list, as a manager of its items would.
        auto mover = [&](const QJsonObject& trigger, const QString& column) {
            return QJsonObject{ {"name", "Mover"}, {"persona", "Mover"}, {"trigger", trigger},
                                {"steps", QJsonArray{ QJsonObject{ {"kind", "move_list_item"}, {"column", column} } }} };
        };
        const QJsonObject into{ {"kind", "list_item_moved"}, {"channels", QJsonArray{ list }}, {"column", "progress"} };
        QCOMPARE(saveReflex(owner, mover(into, "nope")).value("error").toString(), QStringLiteral("COLUMN_NOT_FOUND"));
        QCOMPARE(saveReflex(owner, mover(QJsonObject{ {"kind", "list_item_moved"} }, "done")).value("error").toString(), QStringLiteral("INVALID_STEP"));
        QCOMPARE(saveReflex(owner, mover(QJsonObject{ {"kind", "list_item_moved"}, {"column", "done"} }, "done")).value("error").toString(),
                 QStringLiteral("INVALID_COLUMN"));
        QCOMPARE(saveReflex(owner, mover(QJsonObject{ {"kind", "list_item_added"}, {"channels", QJsonArray{ list }}, {"column", "done"} }, "done"))
                     .value("error").toString(), QStringLiteral("UNKNOWN_FIELD"));
        const QJsonObject saved = saveReflex(owner, mover(into, "done"));
        QVERIFY2(saved.value("error").toString().isEmpty(), qPrintable(saved.value("error").toString()));

        // A message's words as a new item, with no column named: the list's first.
        a.send(MAGIC_LIST_CREATE, { {"channelId", list}, {"column", ""}, {"title", seal("From chat")},
                                    {"content", seal("{\"body\":\"From chat\",\"checklist\":[],\"source\":{\"channel\":\"1\",\"message\":\"2\"}}")},
                                    {"checks", QJsonArray()} });
        QVERIFY(a.await(MAGIC_LIST_CREATE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        const QString item = f.payload.value("itemId").toString();
        auto columnOf = [&] {
            a.send(MAGIC_LIST_GET, { {"channelId", list} });
            Frame r;
            if (a.await(MAGIC_LIST_GET_RESPONSE, &r))
                for (const QJsonValue& v : r.payload.value("items").toArray())
                    if (v.toObject().value("id").toString() == item) return v.toObject().value("column").toString();
            return QString();
        };
        QCOMPARE(columnOf(), QStringLiteral("ideas"));

        // Into another column: nothing. Into In progress: on to Done, once, and nothing after its own move.
        a.send(MAGIC_LIST_MOVE, { {"itemId", item}, {"column", "planned"}, {"index", 0} });
        QVERIFY(a.await(MAGIC_LIST_MOVE_RESPONSE, &f));
        a.collect(800);
        QCOMPARE(columnOf(), QStringLiteral("planned"));
        a.send(MAGIC_LIST_MOVE, { {"itemId", item}, {"column", "progress"}, {"index", 0} });
        QVERIFY(a.await(MAGIC_LIST_MOVE_RESPONSE, &f));
        QString now;
        for (int i = 0; i < 20 && now != QLatin1String("done"); ++i) {
            a.collect(250);
            now = columnOf();
        }
        QCOMPARE(now, QStringLiteral("done"));
    }

    void aPickOfAGoneRoleNeverPausesTheReflex() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("gone-menu-room"), &category, &key);
        const QString kept = makeRole(owner, QStringLiteral("Kept"), 0);
        const QString goes = makeRole(owner, QStringLiteral("Goes"), 0);
        QVERIFY(!room.isEmpty() && !kept.isEmpty() && !goes.isEmpty());

        const QJsonObject def{ {"name", "Gone menu"}, {"persona", "Gone menu"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "gonemenu"}, {"description", "Menu"}, {"roles", QJsonArray{ "1" }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "post"}, {"channel", room}, {"text", "Pick"}, {"pings", "none"},
                {"menu", QJsonObject{ {"multiple", true}, {"roles", QJsonArray{ kept, goes }} }} } }} };
        const QString id = reflexAsk(owner, MAGIC_REFLEX_SAVE, MAGIC_REFLEX_SAVE_RESPONSE,
                                     { {"definition", def}, {"enabled", true}, {"confirmEveryone", true} }).value("id").toString();
        QVERIFY(!id.isEmpty());
        owner.forget();
        quint8 status = 1;
        useCommand(owner, room, QStringLiteral("gonemenu"), {}, &status);
        QCOMPARE(status, quint8(0));
        const QString post = reflexPostIn(owner, room, 5000).value("id").toString();
        QVERIFY(!post.isEmpty());

        // The role goes after the post was made: picking it is refused, and nothing is paused.
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("delete")}, {"roleId", goes} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f) && f.status == 0);
        owner.collect(300); owner.forget();

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("gonepicker"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        m.collect(300); m.forget();
        QCOMPARE(reflexAsk(m, MAGIC_REFLEX_PICK, MAGIC_REFLEX_PICK_RESPONSE, { {"messageId", post}, {"roles", QJsonArray{ goes }} })
                     .value("error").toString(), QStringLiteral("NOT_FOUND"));

        // The role still there is given as before, and the reflex runs on.
        QVERIFY(!reflexAsk(m, MAGIC_REFLEX_PICK, MAGIC_REFLEX_PICK_RESPONSE, { {"messageId", post}, {"roles", QJsonArray{ kept }} })
                     .contains("error"));
        QVERIFY2(rosterUntil(owner, [&] { return rosterEntryOf(owner, mId).value("roles").toArray().contains(QJsonValue(kept)); }),
                 "the role still there was never given");
        const QJsonObject listed = reflexIn(reflexAsk(owner, MAGIC_REFLEX_LIST, MAGIC_REFLEX_LIST_RESPONSE, {}).value("reflexes").toArray(), id);
        QVERIFY2(!listed.contains("pause") && listed.value("enabled").toBool(), "a member's pick paused the reflex");
    }

    void idsAreTakenOnlyAsTheServerWritesThem() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        const QString id = sendAndHear(a, b, QStringLiteral("spelled once"));
        QVERIFY(!id.isEmpty());

        // Another spelling of a channel is no channel: nothing is answered,
        // or kept, for "0<id>" or " <id>".
        b.forget();
        b.send(MAGIC_CHANNEL_UNREAD_QUERY, { {"channels", QJsonArray{
            QJsonObject{ {"channelId", QStringLiteral("0") + channelId_}, {"after", QString()} },
            QJsonObject{ {"channelId", QStringLiteral("00") + channelId_}, {"after", QString()} },
            QJsonObject{ {"channelId", QStringLiteral(" ") + channelId_}, {"after", QString()} },
            QJsonObject{ {"channelId", channelId_}, {"after", QString()} },
        }} });
        QVERIFY(b.await(MAGIC_CHANNEL_UNREAD_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        const QJsonArray answered = f.payload.value("channels").toArray();
        QCOMPARE(answered.size(), 1);
        QCOMPARE(answered.at(0).toObject().value("channelId").toString(), channelId_);

        // Nor is a message edited, or deleted, by another spelling of its id.
        a.forget();
        a.send(MAGIC_MSG_EDIT, { {"messageId", QStringLiteral("0") + id}, {"channelId", channelId_}, {"content", QStringLiteral("respelled")} });
        QVERIFY(a.await(MAGIC_MSG_EDIT, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        a.send(MAGIC_MSG_DELETE, { {"messageId", QStringLiteral("0") + id}, {"channelId", channelId_} });
        QVERIFY(a.await(MAGIC_MSG_DELETE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        a.send(MAGIC_MSG_DELETE, { {"messageId", id}, {"channelId", channelId_} });
        bool gone = false;
        for (int i = 0; i < 4 && !gone && b.await(MAGIC_MSG_DELETE_BROADCAST, &f); ++i)
            gone = f.payload.value("messageId").toString() == id;
        QVERIFY2(gone, "the message as written could not be deleted");
    }

    void anOwnPostTakesOthersRepliesOnlyWithTheRightToManagePosts() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }
        QVERIFY(everyoneAlso(owner, CreateForumPosts));
        EveryoneBack everyoneBack{ *this, owner };

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Replies kept"}, {"client_id", "temp-rk"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "asks"}, {"client_id", "temp-ra"}, {"category_id", "temp-rk"},
                                {"channel_type", "forum"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-rk").toString(), asks = ids.value("temp-ra").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, asks);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        // A post, and its thread, with someone else's reply in it.
        auto post = [&](ProtocolClient& c, const QString& title, QString* thread) {
            c.send(MAGIC_CHAT_SEND, { {"content", seal(QStringLiteral("{\"title\":\"%1\",\"body\":\"why\"}").arg(title))},
                                      {"channelId", asks}, {"kind", "forum"}, {"tags", QJsonArray{}}, {"threadName", title} });
            Frame heard;
            if (!b.await(MAGIC_CHAT_MESSAGE, &heard)) return QString();
            const QJsonObject message = heard.payload.value("message").toObject();
            *thread = message.value("card").toObject().value("threadId").toString();
            return message.value("id").toString();
        };

        QString aThread;
        const QString aPost = post(a, QStringLiteral("Mine"), &aThread);
        QVERIFY(!aPost.isEmpty() && !aThread.isEmpty());
        b.collect(300); b.forget();
        b.send(MAGIC_CHAT_SEND, { {"content", seal("an answer of mine")}, {"channelId", aThread} });
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &f));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // Its author alone may not take the answer with it.
        a.send(MAGIC_MSG_DELETE, { {"messageId", aPost}, {"channelId", asks} });
        QVERIFY(a.await(MAGIC_MSG_DELETE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        QCOMPARE(server_.mongoCount(server_.messageCollection(), QStringLiteral("{channelId: '%1'}").arg(aThread)), 1);

        // Whoever manages the forum's posts may, deleting their own: and it is on the record.
        QString ownerThread;
        const QString ownerPost = post(owner, QStringLiteral("Theirs"), &ownerThread);
        QVERIFY(!ownerPost.isEmpty() && !ownerThread.isEmpty());
        b.collect(300); b.forget();
        b.send(MAGIC_CHAT_SEND, { {"content", seal("another answer")}, {"channelId", ownerThread} });
        QVERIFY(b.await(MAGIC_CHAT_MESSAGE, &f));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        owner.send(MAGIC_MSG_DELETE, { {"messageId", ownerPost}, {"channelId", asks} });
        bool threadGone = false;
        for (int i = 0; i < 6 && !threadGone && b.await(MAGIC_THREAD_UPDATE, &f); ++i)
            threadGone = f.payload.value("op").toString() == QLatin1String("deleted") && f.payload.value("threadId").toString() == ownerThread;
        QVERIFY2(threadGone, "a moderator's own post kept its thread");

        owner.collect(300); owner.forget();
        QVERIFY(auditPage(owner, { {"action", "thread.delete"} }, &f));
        QVERIFY2(!aboutTarget(f, asks).isEmpty(), "others' replies went with no record of it");
    }

    void movingMessagesNeedsSightOfBothChannels() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(400); owner.forget();

        // A private channel, the usual way: @everyone may not view it. Beside it, a public one.
        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Moves"}, {"client_id", "temp-mv"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "hidden"}, {"client_id", "temp-mh"}, {"category_id", "temp-mv"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "open"}, {"client_id", "temp-mo"}, {"category_id", "temp-mv"} });
        ops.append(QJsonObject{ {"type", "set_permissions"}, {"client_id", "temp-mh"}, {"kind", "channel"},
                                {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-mv").toString(), hidden = ids.value("temp-mh").toString(),
                      open = ids.value("temp-mo").toString();

        // Manage Messages server-wide, which the private channel's overwrite leaves alone.
        const QString movers = makeRole(owner, QStringLiteral("Movers"), ManageMessages);
        QVERIFY(!movers.isEmpty());
        QString why;
        QVERIFY2(changeRole(idB_, QStringLiteral("Movers"), true, &why), qPrintable(why));

        struct Cleanup {
            TestProtocol& test; ProtocolClient& owner; QString category, role;
            ~Cleanup() {
                test.changeRole(test.idB_, QStringLiteral("Movers"), false);
                test.dropRoles(owner, { role });
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ *this, owner, category, movers };

        owner.collect(400); owner.forget();
        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("for the few")}, {"channelId", hidden} });
        QVERIFY(owner.await(MAGIC_CHAT_MESSAGE, &f));
        const QString secret = f.payload.value("message").toObject().value("id").toString();
        QVERIFY(!secret.isEmpty());
        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("for everyone")}, {"channelId", open} });
        QVERIFY(owner.await(MAGIC_CHAT_MESSAGE, &f));
        const QString known = f.payload.value("message").toObject().value("id").toString();
        QVERIFY(!known.isEmpty());

        QVERIFY(login(b, userB_, passB_, &f));
        b.collect(400); b.forget();

        // Out of the channel they cannot see, into one they read: as if it were not there.
        b.send(MAGIC_MSG_BULK_MOVE, { {"targetChannelId", open}, {"items", QJsonArray{
            QJsonObject{ {"messageId", secret}, {"content", QStringLiteral("x")} } }} });
        QVERIFY(b.await(MAGIC_MSG_BULK_MOVE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
        QCOMPARE(server_.mongoCount(server_.messageCollection(), QStringLiteral("{channelId: '%1'}").arg(hidden)), 1);

        // Nor the other way.
        b.send(MAGIC_MSG_BULK_MOVE, { {"targetChannelId", hidden}, {"items", QJsonArray{
            QJsonObject{ {"messageId", known}, {"content", QStringLiteral("x")} } }} });
        QVERIFY(b.await(MAGIC_MSG_BULK_MOVE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
        QCOMPARE(server_.mongoCount(server_.messageCollection(), QStringLiteral("{channelId: '%1'}").arg(open)), 1);
    }

    void aGivenUpUsernameIsHeldForItsHolderAlone() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        QString name, pass, id, otherName, otherPass, otherId;
        QVERIFY(registerThrowaway(QStringLiteral("held"), &name, &pass, &id));
        QVERIFY(registerThrowaway(QStringLiteral("taker"), &otherName, &otherPass, &otherId));

        ProtocolClient x, y;
        QVERIFY(loginAs(x, name, pass));
        QVERIFY(loginAs(y, otherName, otherPass));

        auto rename = [](ProtocolClient& c, const QString& to) {
            c.forget();
            c.send(MAGIC_UPDATE, { {"username", to} });
            Frame answer;
            if (!c.await(MAGIC_UPDATE_RESPONSE, &answer)) return QStringLiteral("no answer");
            return answer.status == 0 ? QString() : answer.payload.value("error").toString();
        };

        // Given up by a rename: nobody else takes it, nor anything that passes for it.
        QCOMPARE(rename(x, name + QStringLiteral("_new")), QString());
        QCOMPARE(rename(y, name), QStringLiteral("USER_EXISTS"));
        QString lookAlike = name;
        lookAlike.replace(QLatin1Char('l'), QLatin1Char('1'));
        QVERIFY(lookAlike != name);
        QCOMPARE(rename(y, lookAlike), QStringLiteral("USER_EXISTS"));

        // Its holder takes it back.
        QCOMPARE(rename(x, name), QString());

        // Given up with the account: held still, for everyone.
        x.send(MAGIC_ACCOUNT_DELETE, { {"current", pass} });
        Frame f;
        QVERIFY(x.await(MAGIC_ACCOUNT_DELETE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(rename(y, name), QStringLiteral("USER_EXISTS"));

        y.send(MAGIC_ACCOUNT_DELETE, { {"current", otherPass} });
        QVERIFY(y.await(MAGIC_ACCOUNT_DELETE_RESPONSE, &f));
    }

    void bulkDeleteOfAnOwnForumPostWithOthersRepliesIsRefused() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        for (ProtocolClient* c : { &owner, &a }) { c->collect(400); c->forget(); }
        QVERIFY(everyoneAlso(owner, CreateForumPosts));
        EveryoneBack everyoneBack{ *this, owner };

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Bulk Forum"}, {"client_id", "temp-bfc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "bulkhelp"}, {"client_id", "temp-bfh"}, {"category_id", "temp-bfc"},
                                {"channel_type", "forum"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString category = f.payload.value("mappings").toObject().value("temp-bfc").toString(),
                      help = f.payload.value("mappings").toObject().value("temp-bfh").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, help);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        auto post = [&](const QString& title) {
            a.send(MAGIC_CHAT_SEND, { {"content", seal(QStringLiteral("{\"title\":\"%1\",\"body\":\"text\"}").arg(title))},
                                      {"channelId", help}, {"kind", "forum"}, {"tags", QJsonArray{}}, {"threadName", title} });
            Frame made;
            if (!owner.await(MAGIC_CHAT_MESSAGE, &made)) return QPair<QString, QString>();
            const QJsonObject message = made.payload.value("message").toObject();
            return qMakePair(message.value("id").toString(), message.value("card").toObject().value("threadId").toString());
        };

        // A post with a reply by someone else, and one that stayed unanswered.
        const auto answered = post(QStringLiteral("Answered"));
        const auto alone = post(QStringLiteral("Alone"));
        QVERIFY(!answered.first.isEmpty() && !answered.second.isEmpty() && !alone.first.isEmpty());
        for (ProtocolClient* c : { &owner, &a }) { c->collect(300); c->forget(); }

        owner.send(MAGIC_CHAT_SEND, { {"content", seal("An answer from someone else")}, {"channelId", answered.second} });
        QVERIFY(a.await(MAGIC_FORUM_UPDATE, &f));
        for (ProtocolClient* c : { &owner, &a }) { c->collect(300); c->forget(); }

        // Taking both back in one go: the unanswered one goes, the other stays with its reply.
        a.send(MAGIC_MSG_BULK_DELETE, { {"messageIds", QJsonArray{ answered.first, alone.first }} });
        QVERIFY2(owner.await(MAGIC_MSG_BULK_DELETE_BROADCAST, &f), "nothing of the bulk delete was applied");
        a.collect(400);

        a.send(MAGIC_FORUM_POST, { {"postId", alone.first} });
        QVERIFY(a.await(MAGIC_FORUM_POST_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("POST_NOT_FOUND"));

        a.send(MAGIC_FORUM_POST, { {"postId", answered.first} });
        QVERIFY(a.await(MAGIC_FORUM_POST_RESPONSE, &f));
        QVERIFY2(!f.payload.contains("error"), "a bulk delete took a post with someone else's reply in it");

        a.send(MAGIC_CHANNEL_HISTORY, { {"channelId", answered.second} });
        QVERIFY(a.await(MAGIC_CHANNEL_HISTORY, &f));
        QCOMPARE(f.payload.value("messages").toArray().size(), 1);
    }

    void aMovedChannelSurvivesItsOldCategoryBeingDeletedInTheSameBatch() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(400); owner.forget();

        QJsonArray make;
        make.append(QJsonObject{ {"type", "create_category"}, {"name", "Move From"}, {"client_id", "temp-mfa"} });
        make.append(QJsonObject{ {"type", "create_category"}, {"name", "Move To"}, {"client_id", "temp-mfb"} });
        make.append(QJsonObject{ {"type", "create_channel"}, {"name", "traveller"}, {"client_id", "temp-mfx"}, {"category_id", "temp-mfa"} });
        QVERIFY(channelBatch(owner, make, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString from = ids.value("temp-mfa").toString(), to = ids.value("temp-mfb").toString(),
                      traveller = ids.value("temp-mfx").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, to };
        owner.collect(400); owner.forget();

        owner.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("must survive the move")}, {"channelId", traveller} });
        owner.collect(600); owner.forget();

        // The order an old client sent: the old category's delete first, the layout that moves the channel out after it.
        // The batch is safe whatever the order: deletes wait for the layout.
        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "delete_category"}, {"id", from} });
        ops.append(QJsonObject{ {"type", "set_layout"},
                                {"layout", QJsonArray{ QJsonObject{ {"category", to}, {"channels", QJsonArray{ traveller }} } }} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        owner.collect(400); owner.forget();
        owner.send(MAGIC_CHANNEL_HISTORY, { {"channelId", traveller} });
        QVERIFY(owner.await(MAGIC_CHANNEL_HISTORY, &f));
        QVERIFY2(!f.payload.contains("error"), "the moved channel went with its old category");
        QCOMPARE(f.payload.value("messages").toArray().size(), 1);

        // And it is where it was moved to; the old category is gone.
        QJsonArray more;
        more.append(QJsonObject{ {"type", "update_channel"}, {"id", traveller}, {"name", "traveller-again"} });
        QVERIFY(channelBatch(owner, more, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const QStringList layout = treeLayout(tree);
        QVERIFY2(layout.contains(QStringLiteral("Move To:traveller-again")), qPrintable(layout.join(" | ")));
        QVERIFY(std::none_of(layout.cbegin(), layout.cend(), [](const QString& l) { return l.startsWith(QStringLiteral("Move From")); }));
    }

    void aGifMediaRequestWithThousandsOfIdsIsAnsweredQuicklyAndBounded() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        a.collect(400); a.forget();

        // One frame can hold far more ids than a page: they are cut before anything compares them.
        QJsonArray ids;
        for (int i = 0; i < 20000; ++i) ids.append(QStringLiteral("a%1").arg(i));

        QElapsedTimer clock;
        clock.start();
        a.send(MAGIC_GIF_MEDIA, { {"ids", ids}, {"full", false} });
        QVERIFY(a.await(MAGIC_GIF_MEDIA_RESPONSE, &f));
        QVERIFY2(clock.elapsed() < 3000, qPrintable(QStringLiteral("answered after %1 ms").arg(clock.elapsed())));

        int answers = 1;
        for (const Frame& fr : a.collect(500))
            if (fr.magic == MAGIC_GIF_MEDIA_RESPONSE) ++answers;
        QVERIFY2(answers <= 24, qPrintable(QStringLiteral("%1 answers to one request").arg(answers)));

        // One file at a time for the full size, however many were named.
        a.send(MAGIC_GIF_MEDIA, { {"ids", ids}, {"full", true} });
        QVERIFY(a.await(MAGIC_GIF_MEDIA_RESPONSE, &f));
        int fullAnswers = 1;
        for (const Frame& fr : a.collect(300))
            if (fr.magic == MAGIC_GIF_MEDIA_RESPONSE) ++fullAnswers;
        QCOMPARE(fullAnswers, 1);
    }

    void aLowerRankedPageManagerCannotDeleteAHigherRankedMembersPage() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Page Rank"}, {"client_id", "temp-prc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "rankwiki"}, {"client_id", "temp-prw"}, {"category_id", "temp-prc"},
                                {"channel_type", "docs"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString category = f.payload.value("mappings").toObject().value("temp-prc").toString(),
                      wiki = f.payload.value("mappings").toObject().value("temp-prw").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t key = keyIn(tree, wiki);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        auto words = [&seal](const QString& body) { return seal(QStringLiteral("{\"body\":\"%1\",\"media\":[]}").arg(body)); };

        // Members may write pages here; b also manages them, with a role below the administrators'.
        QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "set_permissions"}, {"kind", "channel"}, {"id", wiki},
                                  {"roleId", QString::number(kEveryoneRoleId)}, {"allow", QString::number(CreatePages)}, {"deny", "0"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QString pageManagers = makeRole(owner, QStringLiteral("Page Managers"), ManagePages);
        QVERIFY(!pageManagers.isEmpty());
        struct Roles {
            TestProtocol& test; QString idA, idB, role;
            ProtocolClient& owner;
            ~Roles() {
                test.changeRole(idA, QStringLiteral("Administrator"), false);
                test.changeRole(idB, QStringLiteral("Page Managers"), false);
                test.dropRoles(owner, { role });
            }
        } roles{ *this, idA_, idB_, pageManagers, owner };

        QString why;
        QVERIFY2(changeRole(idB_, QStringLiteral("Page Managers"), true, &why), qPrintable(why));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        auto page = [&](ProtocolClient& c, const QString& title) {
            c.send(MAGIC_DOCS_CREATE, { {"channelId", wiki}, {"parentId", "0"}, {"title", seal(title)}, {"content", words(title)} });
            Frame made;
            return c.await(MAGIC_DOCS_CREATE_RESPONSE, &made) ? made.payload.value("pageId").toString() : QString();
        };

        // A member's page a manager outranks goes.
        const QString low = page(a, QStringLiteral("By a member"));
        QVERIFY(!low.isEmpty());
        b.send(MAGIC_DOCS_DELETE, { {"pageId", low} });
        QVERIFY(b.await(MAGIC_DOCS_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("removed").toInt(), 1);

        // The same member made an administrator: a manager below them cannot take their page, nor one inside it.
        QVERIFY2(changeRole(idA_, QStringLiteral("Administrator"), true, &why), qPrintable(why));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        const QString high = page(a, QStringLiteral("By an administrator"));
        QVERIFY(!high.isEmpty());
        b.send(MAGIC_DOCS_DELETE, { {"pageId", high} });
        QVERIFY(b.await(MAGIC_DOCS_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        const QString mine = page(b, QStringLiteral("By the manager"));
        QVERIFY(!mine.isEmpty());
        a.send(MAGIC_DOCS_MOVE, { {"pageId", high}, {"parentId", mine}, {"index", 0} });
        QVERIFY(a.await(MAGIC_DOCS_MOVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        b.send(MAGIC_DOCS_DELETE, { {"pageId", mine} });
        QVERIFY(b.await(MAGIC_DOCS_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        b.send(MAGIC_DOCS_HISTORY, { {"pageId", high} });
        QVERIFY(b.await(MAGIC_DOCS_HISTORY_RESPONSE, &f));
        QVERIFY2(!f.payload.contains("error"), "a lower-ranked manager deleted an administrator's page");

        // The owner outranks everyone.
        owner.send(MAGIC_DOCS_DELETE, { {"pageId", mine} });
        QVERIFY(owner.await(MAGIC_DOCS_DELETE_RESPONSE, &f));
        QCOMPARE(f.payload.value("removed").toInt(), 2);
    }

    // --- DM mailbox acknowledgements (protocol 24) ---

    /**
     * @brief Signs @p user in and acknowledges what the mailbox delivers, until it delivers nothing more.
     * @return false if the sign-in failed.
     */
    bool emptyMailboxOf(const QString& user, const QString& pass) {
        ProtocolClient c;
        c.setMailboxAcks(false);
        Frame f;
        if (!login(c, user, pass, &f)) return false;

        for (int step = 0; step < 60; ++step) {
            quint64 messages = 0, controls = 0;
            for (const Frame& fr : c.collect(500)) {
                const quint64 id = fr.payload.value("mailboxId").toString().toULongLong();
                if (id == 0) continue;
                quint64& highest = fr.payload.value("mailbox").toString() == QLatin1String("controls") ? controls : messages;
                highest = qMax(highest, id);
            }
            if (messages == 0 && controls == 0) return true;

            QJsonObject ack;
            if (messages) ack["messages"] = QString::number(messages);
            if (controls) ack["controls"] = QString::number(controls);
            c.send(MAGIC_DM_MAILBOX_ACK, ack);
        }
        return false;
    }

    /** @brief A message to @p toUserId in the shape the server relays; @p ciphertext tells it apart. */
    QJsonObject mailboxedDm(const QString& toUserId, const QString& ciphertext) {
        return { {"toUserId", toUserId}, {"ciphertext", ciphertext}, {"nonce", randomB64Key(24)},
                 {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())},
                 {"ratchetKey", randomB64Key(crypto_scalarmult_BYTES)},
                 {"prevChain", QStringLiteral("0")}, {"msgNum", QStringLiteral("0")} };
    }

    void aMailboxRowOutlivesALoginThatDoesNotAcknowledgeIt() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        a.collect(500); a.forget();
        b.collect(500); b.forget();
        QVERIFY(establishDmSession(a, b, idA_, idB_));

        b.send(MAGIC_DM_MAILBOX_PREF_UPDATE, { {"enabled", true} });
        b.collect(300);
        b.close();
        QVERIFY(emptyMailboxOf(userB_, passB_));

        const QString ciphertext = QString::fromLatin1(randomBlob(24).toBase64());
        a.send(MAGIC_DM_MESSAGE_SEND, mailboxedDm(idB_, ciphertext));
        a.collect(400);

        // Somebody else's acknowledgement, of any id at all, deletes nothing of B's.
        a.send(MAGIC_DM_MAILBOX_ACK, { {"messages", QStringLiteral("999999999999")}, {"controls", QStringLiteral("999999999999")} });
        a.collect(300);

        const auto mine = [&](const QVector<Frame>& frames) {
            for (const Frame& fr : frames)
                if (fr.magic == MAGIC_DM_MESSAGE_RECEIVE && fr.payload.value("ciphertext").toString() == ciphertext) return fr;
            return Frame();
        };

        // A login that does not acknowledge: the message is delivered, and stays.
        ProtocolClient first;
        first.setMailboxAcks(false);
        QVERIFY(login(first, userB_, passB_, &f));
        const Frame one = mine(first.collect(700));
        QVERIFY2(one.magic == MAGIC_DM_MESSAGE_RECEIVE, "the mailboxed message was not delivered");
        QCOMPARE(one.payload.value("mailbox").toString(), QStringLiteral("messages"));
        const QString rowId = one.payload.value("mailboxId").toString();
        QVERIFY(rowId.toULongLong() > 0);
        first.close();

        // The next login gets it again, the same row.
        ProtocolClient second;
        second.setMailboxAcks(false);
        QVERIFY(login(second, userB_, passB_, &f));
        const Frame two = mine(second.collect(700));
        QVERIFY2(two.magic == MAGIC_DM_MESSAGE_RECEIVE, "an unacknowledged message was not delivered again");
        QCOMPARE(two.payload.value("mailboxId").toString(), rowId);

        // Acknowledgements that are not ids are dropped, and delete nothing.
        for (const QJsonValue& bad : { QJsonValue(5), QJsonValue(QStringLiteral("0")), QJsonValue(QStringLiteral("-1")),
                                       QJsonValue(QStringLiteral("12abc")), QJsonValue(QStringLiteral("")),
                                       QJsonValue(QStringLiteral("99999999999999999999999")), QJsonValue(true) })
            second.send(MAGIC_DM_MAILBOX_ACK, { {"messages", bad} });
        second.send(MAGIC_DM_MAILBOX_ACK, {});
        second.collect(400);
        second.close();

        ProtocolClient third;
        third.setMailboxAcks(false);
        QVERIFY(login(third, userB_, passB_, &f));
        QVERIFY2(mine(third.collect(700)).magic == MAGIC_DM_MESSAGE_RECEIVE, "a malformed acknowledgement deleted a row");

        // Acknowledged, it is gone for good.
        third.send(MAGIC_DM_MAILBOX_ACK, { {"messages", rowId} });
        third.collect(400);
        third.close();

        ProtocolClient fourth;
        QVERIFY(login(fourth, userB_, passB_, &f));
        for (const Frame& fr : fourth.collect(700))
            QVERIFY2(fr.magic != MAGIC_DM_MESSAGE_RECEIVE, "an acknowledged message was delivered again");
    }

    void theWholeMailboxIsDeliveredAndOnlyWhatIsAcknowledgedGoes() {
        REQUIRE_SERVER();

        ProtocolClient a, b;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        a.collect(500); a.forget();
        b.collect(500); b.forget();
        QVERIFY(establishDmSession(a, b, idA_, idB_));

        b.send(MAGIC_DM_MAILBOX_PREF_UPDATE, { {"enabled", true} });
        b.collect(300);
        b.close();
        QVERIFY(emptyMailboxOf(userB_, passB_));

        // More than a page, and a control frame nobody will acknowledge: an end
        // of the session, sent last but delivered first, as controls always are.
        constexpr int kHeld = 70;
        for (int i = 0; i < kHeld; ++i) {
            a.send(MAGIC_DM_MESSAGE_SEND, mailboxedDm(idB_, QString::fromLatin1(randomBlob(24).toBase64())));
            if (i % 10 == 9) a.collect(100);
        }
        a.send(MAGIC_DM_SESSION_END, { {"toUserId", idB_} });
        a.collect(500);

        const auto messageIds = [](const QVector<Frame>& frames) {
            QVector<quint64> ids;
            for (const Frame& fr : frames)
                if (fr.magic == MAGIC_DM_MESSAGE_RECEIVE) ids << fr.payload.value("mailboxId").toString().toULongLong();
            return ids;
        };

        // Not acknowledged: all of it, every page, and all of it again next time.
        ProtocolClient never;
        never.setMailboxAcks(false);
        QVERIFY(login(never, userB_, passB_, &f));
        const QVector<quint64> all = messageIds(never.collect(2000));
        QCOMPARE(all.size(), kHeld);
        never.close();

        ProtocolClient again;
        again.setMailboxAcks(false);
        QVERIFY(login(again, userB_, passB_, &f));
        QCOMPARE(messageIds(again.collect(2000)), all);

        // Part acknowledged: only the rest comes back.
        again.send(MAGIC_DM_MAILBOX_ACK, { {"messages", QString::number(all.at(63))} });
        again.collect(300);
        again.close();

        ProtocolClient part;
        part.setMailboxAcks(false);
        QVERIFY(login(part, userB_, passB_, &f));
        QCOMPARE(messageIds(part.collect(1500)), all.mid(64));
        part.send(MAGIC_DM_MAILBOX_ACK, { {"messages", QString::number(all.constLast())} });
        part.collect(300);
        part.close();

        ProtocolClient last;
        last.setMailboxAcks(false);
        QVERIFY(login(last, userB_, passB_, &f));
        QVERIFY(messageIds(last.collect(700)).isEmpty());
    }

    void anInvisibleRecipientWithoutAMailboxLooksOfflineToADmUpload() {
        REQUIRE_SERVER();

        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("hidden"), &name, &pass, &id));

        ProtocolClient a, c;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(c, name, pass, &f));
        a.collect(500); a.forget();
        c.collect(500); c.forget();
        QVERIFY(establishDmSession(a, c, idA_, id));

        c.send(MAGIC_DM_MAILBOX_PREF_UPDATE, { {"enabled", false} });
        c.send(MAGIC_PRESENCE_SET, { {"choice", "invisible"} });
        QVERIFY(c.await(MAGIC_PRESENCE_CHOICE, &f));

        const auto beginUpload = [&] {
            a.send(MAGIC_ATTACH_BEGIN, { {"ref", "dm"}, {"size", 10}, {"scope", "dm"}, {"toUserId", id} });
            Frame answer;
            return a.await(MAGIC_ATTACH_BEGIN_RESPONSE, &answer) ? answer : Frame();
        };

        // Invisible, it is answered as for somebody who is not there.
        const Frame hidden = beginUpload();
        QVERIFY(hidden.magic == MAGIC_ATTACH_BEGIN_RESPONSE);
        QCOMPARE(hidden.payload.value("error").toString(), QStringLiteral("RECIPIENT_OFFLINE_NO_MAILBOX"));

        // Shown again, the same upload is taken.
        c.send(MAGIC_PRESENCE_SET, { {"choice", "online"} });
        QVERIFY(c.await(MAGIC_PRESENCE_CHOICE, &f));
        const Frame shown = beginUpload();
        QVERIFY(shown.magic == MAGIC_ATTACH_BEGIN_RESPONSE);
        QCOMPARE(shown.status, quint8(0));
        QVERIFY(!shown.payload.value("attachmentId").toString().isEmpty());
    }

    void oneMemberFloodingAWordDoesNotPauseTheReflexForOthers() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("pong-room"), &category, &key);
        QVERIFY(!room.isEmpty() && key != 0);

        const QJsonObject pong{
            {"name", "Pong"}, {"persona", "Pong"},
            {"trigger", QJsonObject{ {"kind", "message"}, {"channels", QJsonArray{ room }}, {"words", QJsonArray{ "pingpong" }}, {"match", "word"} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"pings", "none"}, {"text", "pong {user.name}"} } }} };
        const QString id = saveReflex(owner, pong).value("id").toString();
        QVERIFY(!id.isEmpty());

        QString aName, aPass, aId, bName, bPass, bId;
        QVERIFY(registerThrowaway(QStringLiteral("flooder"), &aName, &aPass, &aId));
        QVERIFY(registerThrowaway(QStringLiteral("bystander"), &bName, &bPass, &bId));
        ProtocolClient a, b;
        QVERIFY(loginAs(a, aName, aPass));
        QVERIFY(loginAs(b, bName, bPass));
        const auto say = [&](ProtocolClient& c, const QString& words) {
            c.forget();
            c.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(words.toStdString()))}, {"channelId", room} });
            Frame sent;
            return c.await(MAGIC_CHAT_MESSAGE, &sent);
        };

        // Forty in a row, well past the thirty a minute that pause a reflex: one member's own excess is dropped,
        // a few answered, and nothing is paused.
        for (int i = 0; i < 40; ++i) QVERIFY(say(a, QStringLiteral("pingpong %1").arg(i)));

        int answered = 0;
        for (const Frame& fr : owner.collect(4000)) {
            if (fr.magic != MAGIC_CHAT_MESSAGE) continue;
            const QJsonObject msg = fr.payload.value("message").toObject();
            if (msg.value("channelId").toString() == room && msg.contains("reflex")) ++answered;
        }
        QVERIFY2(answered > 0, "the reflex never answered the flooder");
        QVERIFY2(answered < 30, qPrintable(QStringLiteral("a member got %1 answers in a minute").arg(answered)));
        owner.forget();

        const QJsonObject listed = reflexIn(reflexAsk(owner, MAGIC_REFLEX_LIST, MAGIC_REFLEX_LIST_RESPONSE, {}).value("reflexes").toArray(), id);
        QVERIFY2(!listed.contains("pause"), "one member's flood paused the reflex for everyone");

        // Someone else saying it is still answered.
        owner.forget();
        QVERIFY(say(b, QStringLiteral("pingpong")));
        QCOMPARE(reflexWordsIn(owner, room, key, 5000), QStringLiteral("pong %1").arg(bName));

        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }, &f));
    }

    void aTimedRoleGivenTwiceLastsFromTheSecondGrant() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        const QString room = makeRoom(owner, QStringLiteral("pass-room"), &category);
        const QString pass = makeRole(owner, QStringLiteral("DayPass"), 0);
        QVERIFY(!room.isEmpty() && !pass.isEmpty());

        // A command anyone may use: the role for a minute, as often as they ask.
        const QJsonObject give{
            {"name", "Day pass"}, {"persona", "Door"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "daypass"}, {"description", "A pass for a minute"},
                                     {"roles", QJsonArray{ QString::number(kEveryoneRoleId) }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "give_role"}, {"role", pass}, {"target", "user"}, {"seconds", 60} } }} };
        const QJsonObject saved = reflexAsk(owner, MAGIC_REFLEX_SAVE, MAGIC_REFLEX_SAVE_RESPONSE,
                                            { {"definition", give}, {"enabled", true}, {"confirmEveryone", true} });
        QVERIFY2(!saved.value("id").toString().isEmpty(), qPrintable(saved.value("error").toString() + " " + saved.value("where").toString()));

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("passholder"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        const auto holds = [&] { return rosterEntryOf(owner, mId).value("roles").toArray().contains(QJsonValue(pass)); };

        quint8 status = 1;
        useCommand(m, room, QStringLiteral("daypass"), {}, &status);
        QCOMPARE(status, quint8(0));
        QVERIFY2(rosterUntil(owner, holds), "the role was never given");

        // Asked again forty seconds in: the minute starts over, so at a minute and a bit it is still held, which
        // the first grant's own timer would not allow.
        QTest::qWait(40000);
        m.forget();
        useCommand(m, room, QStringLiteral("daypass"), {}, &status);
        QCOMPARE(status, quint8(0));
        QVERIFY2(!rosterUntil(owner, [&] { return !holds(); }, 35000), "the first grant took the renewed role back early");

        // And at the end of the second minute it goes.
        QVERIFY2(rosterUntil(owner, [&] { return !holds(); }, 40000), "the role was never taken back");

        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "delete_category"}, {"id", category} } }, &f));
        dropRoles(owner, { pass });
    }

    void aReflexChangedInTheDatabaseIsRefusedAndARealSwitchSurvivesARestart() {
        if (!usable_) QSKIP(qPrintable(skipReason_));
        using namespace synapsys::model;

        // A server of its own, so its database can be written to and the server started again on it.
        ServerFixture fx;
        QString why;
        if (!fx.start(&why)) QSKIP(qPrintable(why));
        if (fx.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");
        struct Stop { ServerFixture& server; ~Stop() { server.stop(); } } stop{ fx };

        static const QRegularExpression pattern(QStringLiteral("one-time password: ([A-Z2-7-]+)"));
        QTRY_VERIFY_WITH_TIMEOUT(pattern.match(fx.operatorSecrets()).hasMatch(), 10000);
        const QRegularExpressionMatch m = pattern.match(fx.operatorSecrets());

        ProtocolClient owner;
        QVERIFY2(owner.open(fx.port(), &why), qPrintable(why));
        const QString salt = loginSaltOf(owner, QStringLiteral("admin"));
        const QString credential = synapsys::auth::loginCredential(m.captured(1), salt, owner.serverIdentityKey());
        owner.send(MAGIC_LOGIN, { {"username", QStringLiteral("admin")}, {"password", credential} });
        Frame login;
        QVERIFY(owner.await(MAGIC_LOGIN_RESPONSE, &login));
        QCOMPARE(login.status, quint8(0));
        const QString ownerId = login.payload.value("user").toObject().value("userId").toVariant().toString();
        const QString chosen = sha256Hex("reflex-owner");
        owner.send(MAGIC_UPDATE, { {"current", credential}, {"new", chosen} });
        Frame f;
        QVERIFY(owner.await(MAGIC_UPDATE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        // The first channel of the first category: the tree's top level holds categories.
        const QString room = login.payload.value("channels").toArray().first().toObject()
                                 .value("channels").toArray().first().toObject().value("id").toString();
        QVERIFY(!room.isEmpty());
        owner.collect(400); owner.forget();

        // Four reflexes: one saved off, one on, one switched on afterwards, one that stays as it is.
        const QString off = saveReflex(owner, greeting(QStringLiteral("Off"), room, QStringLiteral("off")), false).value("id").toString();
        const QString on = saveReflex(owner, greeting(QStringLiteral("On"), room, QStringLiteral("on")), true).value("id").toString();
        const QString later = saveReflex(owner, greeting(QStringLiteral("Later"), room, QStringLiteral("later")), false).value("id").toString();
        const QString steady = saveReflex(owner, greeting(QStringLiteral("Steady"), room, QStringLiteral("steady")), true).value("id").toString();
        QVERIFY(!off.isEmpty() && !on.isEmpty() && !later.isEmpty() && !steady.isEmpty());
        QVERIFY(!reflexAsk(owner, MAGIC_REFLEX_ENABLE, MAGIC_REFLEX_ENABLE_RESPONSE, { {"id", later}, {"enabled", true} }).contains("error"));

        // Someone with the database and no key: the switched-off one switched on, the other one handed to
        // another account.
        QCOMPARE(fx.mongoEval(QStringLiteral(
            "d.reflexes.updateOne({_id: NumberLong('%1')}, {$set: {enabled: true}});"
            "d.reflexes.updateOne({_id: NumberLong('%2')}, {$set: {saver: NumberLong('1')}}); print('ok')").arg(off, on)),
            QStringLiteral("ok"));

        QVERIFY2(fx.restart(&why), qPrintable(why));
        ProtocolClient again;
        QVERIFY2(again.open(fx.port(), &why), qPrintable(why));
        again.send(MAGIC_LOGIN, { {"username", QStringLiteral("admin")}, {"password", chosen} });
        QVERIFY(again.await(MAGIC_LOGIN_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        again.collect(400); again.forget();

        const QJsonArray listed = reflexAsk(again, MAGIC_REFLEX_LIST, MAGIC_REFLEX_LIST_RESPONSE, {}).value("reflexes").toArray();
        QVERIFY2(!reflexIn(listed, off).value("enabled").toBool(), "a reflex switched on from outside runs");
        QVERIFY2(!reflexIn(listed, on).value("enabled").toBool(), "a reflex handed to another saver from outside runs");
        QCOMPARE(reflexIn(listed, on).value("saver").toString(), QStringLiteral("0"));

        // What the server itself changed is kept: a switch, and a reflex nobody touched.
        QVERIFY2(reflexIn(listed, later).value("enabled").toBool(), "a reflex switched on by a manager was refused after a restart");
        QCOMPARE(reflexIn(listed, later).value("saver").toString(), ownerId);
        QVERIFY(reflexIn(listed, steady).value("enabled").toBool());
        QCOMPARE(reflexIn(listed, steady).value("saver").toString(), ownerId);
    }

    void aRestoreWithoutTheNoteKeepsATrueMarkerAndWritesTheNoteAgain() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        if (fx.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(fx.workingDirectory() + "/sealed-text-v2"), 20000);

        // A restore without the note beside the key, the database's own marker still there and nothing sealed
        // the first way under it: the marker is believed, nothing is sealed again, and the note is written once
        // more. (A marker over values sealed the first way is not believed; that needs such values, which only
        // the key can make, so tst_contentcipher and the migration's own cases cover the values.)
        QVERIFY(QFile::remove(fx.workingDirectory() + "/sealed-text-v2"));
        QVERIFY2(fx.restart(&why), qPrintable(why));
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(fx.workingDirectory() + "/sealed-text-v2"), 20000);
        QVERIFY(!fx.serverOutput().contains("written from outside the server"));
        QVERIFY(!fx.serverOutput().contains("Stored text sealed to its documents"));
        QCOMPARE(fx.mongoCount("meta", "{_id: 'sealed-text-v2'}"), qint64(1));
    }

    void aGuardScopedToAChannelAlsoHoldsItsThreads() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("thread-guard-room"), &category, &key);
        QVERIFY(!room.isEmpty());

        const QJsonObject mentions{
            {"name", "Thread mentions"}, {"persona", "Guard"},
            {"trigger", QJsonObject{ {"kind", "mentions"}, {"count", 3}, {"channels", QJsonArray{ room }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "delete"}, {"what", "message"} } }} };
        QVERIFY(!saveReflex(owner, mentions).value("id").toString().isEmpty());

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("threader"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        m.collect(300); m.forget();

        // A thread of the room: what is said there is the room's, for the guard too.
        m.send(MAGIC_THREAD_CREATE, { {"channelId", room}, {"name", "side talk"} });
        Frame made;
        QVERIFY(m.await(MAGIC_THREAD_CREATE_RESPONSE, &made));
        const QString thread = made.payload.value("thread").toObject().value("id").toString();
        QVERIFY2(!thread.isEmpty(), qPrintable(made.payload.value("error").toString()));
        m.collect(300); m.forget();

        m.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(
                                       QStringLiteral("<@1> <@2> <@3> <@%1> look").arg(mId).toStdString()))},
                                  {"channelId", thread} });
        Frame sent;
        QVERIFY(m.await(MAGIC_CHAT_MESSAGE, &sent));
        const QString pinged = sent.payload.value("message").toObject().value("id").toString();
        QVERIFY(!pinged.isEmpty());
        Frame gone1;
        QVERIFY2(m.await(MAGIC_MSG_DELETE_BROADCAST, &gone1), "four mentions in a thread stayed");
        QCOMPARE(gone1.payload.value("messageId").toString(), pinged);
    }

    void theIdentitySeedMovesIntoItsSealedFile() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        // The fixture's .env carries the seed in the clear, as an older server's did.
        ServerFixture fx;
        fx.setExtraEnv({ {"SERVER_IDENTITY_SEED_B64", QString::fromLatin1(QByteArray(32, '\x2a').toBase64())} });
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        QVERIFY2(fx.serverOutput().contains("moved from the .env into"), qPrintable(fx.serverOutput()));

        // Sealed beside the key file, and out of the .env once the server was up.
        const QFileInfo sealed(fx.workingDirectory() + "/server.identity");
        QVERIFY(sealed.exists());
        QCOMPARE(sealed.size(), qint64(80));
        QVERIFY(!(sealed.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther)));
        QFile env(fx.workingDirectory() + "/.env");
        QVERIFY(env.open(QIODevice::ReadOnly));
        QVERIFY(!env.readAll().contains("SERVER_IDENTITY_SEED_B64"));
        env.close();

        // The same identity from the sealed file on the next start.
        static const QRegularExpression fingerprint(QStringLiteral("identity fingerprint: (\\S+)"));
        QVERIFY2(fx.restart(&why), qPrintable(why));
        QVERIFY(!fx.serverOutput().contains("made and sealed in"));
        QStringList seen;
        for (auto it = fingerprint.globalMatch(fx.serverOutput()); it.hasNext();) seen << it.next().captured(1);
        QVERIFY(!seen.isEmpty());
        seen.removeDuplicates();
        QCOMPARE(seen.size(), 1);
    }

    void protectionCountsAndModerationEnds() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("guard-room"), &category, &key);
        QVERIFY(!room.isEmpty());

        // Three messages in ten seconds: they go, slow mode comes, and the channel is told why.
        const QJsonObject flood{
            {"name", "Flood"}, {"persona", "Guard"},
            {"trigger", QJsonObject{ {"kind", "flood"}, {"count", 3}, {"seconds", 10}, {"scope", "channel"}, {"channels", QJsonArray{ room }} }},
            {"steps", QJsonArray{
                QJsonObject{ {"kind", "delete"}, {"what", "recent"}, {"target", "member"}, {"count", 10} },
                QJsonObject{ {"kind", "slow_mode"}, {"seconds", 5}, {"channels", QJsonArray{ room }}, {"minutes", 1} },
                QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"pings", "none"}, {"text", "{user.name}, slow down: {trigger.count}"} } }} };
        QVERIFY(!saveReflex(owner, flood).value("id").toString().isEmpty());

        // More than three mentions in one message: it goes.
        const QJsonObject mentions{
            {"name", "Mentions"}, {"persona", "Guard"},
            {"trigger", QJsonObject{ {"kind", "mentions"}, {"count", 3}, {"channels", QJsonArray{ room }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "delete"}, {"what", "message"} } }} };
        QVERIFY(!saveReflex(owner, mentions).value("id").toString().isEmpty());

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("flooder"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        m.collect(300); m.forget();
        const auto say = [&](const QString& words) {
            m.forget();
            m.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(words.toStdString()))}, {"channelId", room} });
            Frame sent;
            return m.await(MAGIC_CHAT_MESSAGE, &sent) ? sent.payload.value("message").toObject().value("id").toString() : QString();
        };

        const QString pinged = say(QStringLiteral("<@1> <@2> <@3> <@%1> look").arg(mId));
        QVERIFY(!pinged.isEmpty());
        Frame gone1;
        QVERIFY2(m.await(MAGIC_MSG_DELETE_BROADCAST, &gone1), "four mentions stayed");
        QCOMPARE(gone1.payload.value("messageId").toString(), pinged);

        owner.forget();
        QVERIFY(!say(QStringLiteral("one")).isEmpty());
        QVERIFY(!say(QStringLiteral("two")).isEmpty());
        m.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt("three"))}, {"channelId", room} });
        int deleted = 0;
        bool slowed = false;
        QString told;
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 6000 && (told.isEmpty() || !slowed || deleted < 3)) {
            for (const Frame& fr : owner.collect(200)) {
                deleted += fr.magic == MAGIC_MSG_DELETE_BROADCAST ? 1 : 0;
                if (fr.magic == MAGIC_CHANNEL_STRUCTURE) slowed |= channelIn(fr, room).value("slowSeconds").toInt() == 5;
                const QJsonObject msg = fr.payload.value("message").toObject();
                if (fr.magic == MAGIC_CHAT_MESSAGE && msg.contains("reflex"))
                    told = QString::fromStdString(NCCrypt(key).msgDecrypt(msg.value("content").toString().toStdString()));
            }
        }
        QCOMPARE(told, QStringLiteral("%1, slow down: 3").arg(mName));
        QVERIFY2(deleted >= 3, qPrintable(QStringLiteral("%1 deleted").arg(deleted)));
        QVERIFY(slowed);

        // The owner, a moderator, is never counted.
        dropReflexes(owner);
        QVERIFY(saveReflex(owner, flood).value("id").toString().size() > 0);
        owner.forget();
        for (const char* words : { "a", "b", "c" })
            owner.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(words))}, {"channelId", room} });
        QVERIFY2(reflexWordsIn(owner, room, key, 2000).isEmpty(), "a moderator set the flood guard off");

        // Slow mode back off by hand, for whoever comes next.
        channelBatch(owner, { QJsonObject{ {"type", "set_slowmode"}, {"id", room}, {"seconds", 0} } }, &f);
    }

    void aJoinWaveLocksAndAButtonUnlocks() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("raid-room"), &category, &key);
        QVERIFY(!room.isEmpty());

        // Three joins within a minute: the room is locked, and a post asks whether to end it.
        const QJsonObject raid{
            {"name", "Raid"}, {"persona", "Alarm"},
            {"trigger", QJsonObject{ {"kind", "join_wave"}, {"count", 3}, {"seconds", 60}, {"cooldown", QJsonObject{ {"per", "all"}, {"seconds", 600} }} }},
            {"steps", QJsonArray{
                QJsonObject{ {"kind", "lock"}, {"locked", true}, {"channels", QJsonArray{ room }}, {"minutes", 5} },
                QJsonObject{ {"kind", "post"}, {"channel", room}, {"pings", "none"}, {"text", "{trigger.count} joined: {trigger.joined}"},
                             {"buttons", QJsonArray{ QJsonObject{ {"label", "End it"}, {"roles", QJsonArray{ makeRole(owner, QStringLiteral("Wardens"), 0) }},
                                 {"steps", QJsonArray{ QJsonObject{ {"kind", "lock"}, {"locked", false}, {"channels", QJsonArray{ room }} } }} } }} } }} };
        QVERIFY(!saveReflex(owner, raid).value("id").toString().isEmpty());

        // Links from accounts under a day old are answered privately.
        const QJsonObject links{
            {"name", "Links"}, {"persona", "Guard"},
            {"trigger", QJsonObject{ {"kind", "new_links"}, {"seconds", 86400}, {"channels", QJsonArray{ room }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"text", "Not yet, {user.name}."} } }} };
        QVERIFY(!saveReflex(owner, links).value("id").toString().isEmpty());

        owner.forget();
        QStringList names;
        for (int i = 0; i < 3; ++i) {
            QString n, p, id;
            QVERIFY(registerThrowaway(QStringLiteral("wave%1").arg(i), &n, &p, &id));
            names << n;
        }
        bool locked = false;
        QString said, postId;
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 6000 && (!locked || said.isEmpty())) {
            for (const Frame& fr : owner.collect(200)) {
                if (fr.magic == MAGIC_CHANNEL_STRUCTURE) locked |= channelIn(fr, room).contains("lock");
                const QJsonObject msg = fr.payload.value("message").toObject();
                if (fr.magic == MAGIC_CHAT_MESSAGE && msg.contains("reflex") && msg.value("channelId").toString() == room) {
                    postId = msg.value("id").toString();
                    said = QJsonDocument::fromJson(QByteArray::fromStdString(
                        NCCrypt(key).msgDecrypt(msg.value("content").toString().toStdString()))).object().value("text").toString();
                }
            }
        }
        QVERIFY(locked);
        QVERIFY2(said.startsWith(QStringLiteral("3 joined: ")) && said.contains(names.last()), qPrintable(said));

        // The owner ends it: unlocked for everyone.
        owner.forget();
        quint8 status = 1;
        reflexAsk(owner, MAGIC_REFLEX_BUTTON, MAGIC_REFLEX_BUTTON_RESPONSE, { {"messageId", postId}, {"button", 0} }, &status);
        QCOMPARE(status, quint8(0));
        bool unlocked = false;
        clock.restart();
        while (clock.elapsed() < 5000 && !unlocked)
            for (const Frame& fr : owner.collect(200))
                if (fr.magic == MAGIC_CHANNEL_STRUCTURE && !channelIn(fr, room).isEmpty()) unlocked = !channelIn(fr, room).contains("lock");
        QVERIFY(unlocked);

        // A new account's link.
        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("linker"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        m.collect(300); m.forget();
        m.send(MAGIC_CHAT_SEND, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt("see https://example.org/free"))}, {"channelId", room} });
        Frame answer;
        QVERIFY2(m.await(MAGIC_REFLEX_EPHEMERAL, &answer), "a new account's link went unanswered");
        QCOMPARE(answer.payload.value("text").toString(), QStringLiteral("Not yet, %1.").arg(mName));
    }

    void channelKindsAndTheCalendar() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("plan-room"), &category, &key);
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "create_channel"}, {"name", "plans"}, {"client_id", "temp-cal"},
                                                   {"category_id", category}, {"channel_type", "calendar"} } }, &f));
        const QString calendar = f.payload.value("mappings").toObject().value("temp-cal").toString();
        QVERIFY(!room.isEmpty() && !calendar.isEmpty());
        owner.collect(500); owner.forget();

        // Before an event starts, an hour ahead: it is posted with its title.
        const QJsonObject soon{
            {"name", "Countdown"}, {"persona", "Calendar"},
            {"trigger", QJsonObject{ {"kind", "event_soon"}, {"channels", QJsonArray{ calendar }}, {"minutes", 60} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "post"}, {"channel", room}, {"pings", "none"}, {"text", "Soon: {event.title}"} } }} };
        QVERIFY(!saveReflex(owner, soon).value("id").toString().isEmpty());

        // /plan makes a poll, a thread and an event: the event, starting within the hour, sets the countdown off.
        const QJsonObject plan{
            {"name", "Plan"}, {"persona", "Planner"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "plan"}, {"description", "Plan"}, {"roles", QJsonArray{ "1" }},
                                     {"options", QJsonArray{ QJsonObject{ {"name", "what"}, {"type", "text"}, {"required", true} } }} }},
            {"steps", QJsonArray{
                QJsonObject{ {"kind", "create_poll"}, {"channel", room}, {"title", "Coming to {option.what}?"},
                             {"choices", QJsonArray{ "Yes", "No" }}, {"multiple", false}, {"closesIn", 3600} },
                QJsonObject{ {"kind", "create_thread"}, {"channel", room}, {"title", "{option.what}"}, {"text", "Talk about it here."} },
                QJsonObject{ {"kind", "create_event"}, {"channel", calendar}, {"title", "{option.what}"}, {"minutes", 0}, {"duration", 60} } }} };
        QVERIFY(!saveReflex(owner, plan).value("id").toString().isEmpty());

        quint8 status = 1;
        useCommand(owner, room, QStringLiteral("plan"), QJsonObject{ {"what", "Movie night"} }, &status);
        QCOMPARE(status, quint8(0));
        bool poll = false, thread = false, event = false;
        QString countdown;
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 8000 && (!poll || !thread || !event || countdown.isEmpty())) {
            for (const Frame& fr : owner.collect(200)) {
                const QJsonObject msg = fr.payload.value("message").toObject();
                if (fr.magic == MAGIC_CHAT_MESSAGE && msg.value("kind").toString() == QLatin1String("poll")) {
                    const QJsonObject words = QJsonDocument::fromJson(QByteArray::fromStdString(
                        NCCrypt(key).msgDecrypt(msg.value("content").toString().toStdString()))).object();
                    poll = words.value("question").toString() == QLatin1String("Coming to Movie night?") && msg.contains("reflex");
                }
                if (fr.magic == MAGIC_CHAT_MESSAGE && msg.value("channelId").toString() == room && msg.contains("reflex")
                    && msg.value("kind").toString().isEmpty())
                    countdown = QString::fromStdString(NCCrypt(key).msgDecrypt(msg.value("content").toString().toStdString()));
                if (fr.magic == MAGIC_THREAD_UPDATE && fr.payload.value("op").toString() == QLatin1String("created")) thread = true;
                if (fr.magic == MAGIC_EVENT_UPDATE && fr.payload.value("change").toString() == QLatin1String("event")) event = true;
            }
        }
        QVERIFY(poll);
        QVERIFY(thread);
        QVERIFY(event);
        QCOMPARE(countdown, QStringLiteral("Soon: Movie night"));
    }


    void reflexEventPicker() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("pick-room"), &category, &key);
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "create_channel"}, {"name", "picks"}, {"client_id", "temp-cal"},
                                                   {"category_id", category}, {"channel_type", "calendar"} } }, &f));
        const QString calendar = f.payload.value("mappings").toObject().value("temp-cal").toString();
        QVERIFY(!room.isEmpty() && !calendar.isEmpty());
        owner.collect(500); owner.forget();

        // Two events, one repeating, both a day or more away so that no reminder is due.
        const qint64 day = 24ll * 3600 * 1000;
        const qint64 start = QDateTime::currentMSecsSinceEpoch() + 3 * day;
        QStringList eventIds;
        for (const char* repeat : { "weekly", "none" }) {
            owner.send(MAGIC_EVENT_CREATE, QJsonObject{ {"channelId", calendar}, {"title", "sealed-title"}, {"content", "sealed-words"},
                                                        {"start", start}, {"end", start + 3600 * 1000}, {"allDay", false},
                                                        {"repeat", repeat}, {"zone", "Europe/Berlin"}, {"colour", 1} });
            QVERIFY(owner.await(MAGIC_EVENT_CREATE_RESPONSE, &f));
            QCOMPARE(f.status, quint8(0));
            eventIds << f.payload.value("eventId").toString();
        }
        owner.collect(300); owner.forget();

        // Listed: both, nothing else, no more to come.
        quint8 status = 1;
        QJsonObject answer = reflexAsk(owner, MAGIC_REFLEX_EVENTS, MAGIC_REFLEX_EVENTS_RESPONSE, { {"channelId", calendar} }, &status);
        QCOMPARE(status, quint8(0));
        QCOMPARE(answer.value("events").toArray().size(), 2);
        QVERIFY(!answer.value("more").toBool());
        QVERIFY(!answer.value("events").toArray().at(0).toObject().contains("spec"));

        // By id: the one asked after, and the ones that are not here as missing.
        answer = reflexAsk(owner, MAGIC_REFLEX_EVENTS, MAGIC_REFLEX_EVENTS_RESPONSE,
                           { {"channelId", calendar}, {"ids", QJsonArray{ eventIds.at(1), "4242424242" }} }, &status);
        QCOMPARE(status, quint8(0));
        QCOMPARE(answer.value("events").toArray().size(), 1);
        QCOMPARE(answer.value("events").toArray().at(0).toObject().value("id").toString(), eventIds.at(1));
        QCOMPARE(answer.value("missing").toArray().size(), 1);

        // Refused: a channel that is no calendar, ids that are not ids, too many of them.
        answer = reflexAsk(owner, MAGIC_REFLEX_EVENTS, MAGIC_REFLEX_EVENTS_RESPONSE, { {"channelId", room} }, &status);
        QCOMPARE(status, quint8(1));
        QCOMPARE(answer.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
        answer = reflexAsk(owner, MAGIC_REFLEX_EVENTS, MAGIC_REFLEX_EVENTS_RESPONSE,
                           { {"channelId", calendar}, {"ids", QJsonArray{ "abc" }} }, &status);
        QCOMPARE(answer.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QJsonArray many;
        for (int i = 1; i <= 26; ++i) many.append(QString::number(i));
        answer = reflexAsk(owner, MAGIC_REFLEX_EVENTS, MAGIC_REFLEX_EVENTS_RESPONSE, { {"channelId", calendar}, {"ids", many} }, &status);
        QCOMPARE(answer.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        answer = reflexAsk(owner, MAGIC_REFLEX_EVENTS, MAGIC_REFLEX_EVENTS_RESPONSE, { {"channelId", calendar}, {"ids", "7"} }, &status);
        QCOMPARE(answer.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // A reflex may name events; it keeps them, and is refused on bad ones.
        auto countdown = [&](const QJsonValue& events) {
            QJsonObject trigger{ {"kind", "event_soon"}, {"channels", QJsonArray{ calendar }}, {"minutes", 60} };
            if (!events.isUndefined()) trigger["events"] = events;
            return QJsonObject{ {"name", "Picked countdown"}, {"persona", "Calendar"}, {"trigger", trigger},
                                {"steps", QJsonArray{ QJsonObject{ {"kind", "post"}, {"channel", room}, {"pings", "none"},
                                                                    {"text", "Soon: {event.title}"} } }} };
        };
        const QJsonObject saved = saveReflex(owner, countdown(QJsonArray{ eventIds.at(0) }));
        QVERIFY2(!saved.value("id").toString().isEmpty(), qPrintable(QString::fromUtf8(QJsonDocument(saved).toJson())));
        answer = reflexAsk(owner, MAGIC_REFLEX_GET, MAGIC_REFLEX_GET_RESPONSE, { {"id", saved.value("id").toString()} });
        QCOMPARE(answer.value("definition").toObject().value("trigger").toObject().value("events").toArray(), QJsonArray{ eventIds.at(0) });

        for (const QJsonValue& bad : { QJsonValue(QJsonArray{ "abc" }), QJsonValue(QJsonArray{ "0" }), QJsonValue(many), QJsonValue("5") }) {
            answer = saveReflex(owner, countdown(bad), true, saved.value("id").toString());
            QCOMPARE(answer.value("error").toString(), QStringLiteral("INVALID_EVENT"));
        }

        // A member who may not manage reflexes is told no.
        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("picker"), &name, &pass, &id));
        ProtocolClient plain;
        QVERIFY(loginAs(plain, name, pass));
        plain.collect(300); plain.forget();
        answer = reflexAsk(plain, MAGIC_REFLEX_EVENTS, MAGIC_REFLEX_EVENTS_RESPONSE, { {"channelId", calendar} }, &status);
        QCOMPARE(status, quint8(1));
        QCOMPARE(answer.value("error").toString(), QStringLiteral("FORBIDDEN"));
    }


    // --- Phase 15a: channels reflexes make ---

    // --- Stage rooms: speakers are heard, the audience only listens ---

    void watchTogetherKeepsToTheCallTheHostAndWhatEachMaySee() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        const auto place = makeCallPlace(owner, "watch");
        QVERIFY(place);

        // Two media channels: one everyone sees, one kept from everyone but a role the host holds.
        QVERIFY(channelBatch(owner, {
            QJsonObject{ {"type", "create_channel"}, {"name", "clips"}, {"client_id", "temp-wm"}, {"category_id", place->category}, {"channel_type", "media"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "vault"}, {"client_id", "temp-wv"}, {"category_id", place->category}, {"channel_type", "media"} } }, &f));
        const QString clips = f.payload.value("mappings").toObject().value("temp-wm").toString();
        const QString vault = f.payload.value("mappings").toObject().value("temp-wv").toString();
        QVERIFY(!clips.isEmpty() && !vault.isEmpty());
        const QString keepers = makeRole(owner, QStringLiteral("Vault ") + QString::number(QDateTime::currentMSecsSinceEpoch() % 100000), 0);
        struct RoleGone { TestProtocol& t; ProtocolClient& o; QString id; ~RoleGone() { t.dropRoles(o, { id }); } } roleGone{ *this, owner, keepers };
        QVERIFY(setRole(owner, idA_, keepers, true));
        QVERIFY(channelBatch(owner, {
            QJsonObject{ {"type", "set_permissions"}, {"id", vault}, {"kind", "channel"}, {"roleId", QString::number(kEveryoneRoleId)},
                         {"allow", "0"}, {"deny", QString::number(ViewChannel)} },
            QJsonObject{ {"type", "set_permissions"}, {"id", vault}, {"kind", "channel"}, {"roleId", keepers},
                         {"allow", QString::number(ViewChannel)}, {"deny", "0"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QVERIFY(everyoneAlso(owner, CreateMedia));
        EveryoneBack everyoneBack{ *this, owner };

        a.collect(800);
        QString error;
        auto post = [&](const QString& channel, const QString& kind, const QStringList& files) {
            a.collect(200); a.forget();
            a.send(MAGIC_CHAT_SEND, { {"content", QStringLiteral("sealed")}, {"channelId", channel}, {"kind", "media"}, {"media", kind},
                                      {"attachments", QJsonArray::fromStringList(files)} });
            Frame seen;
            for (int i = 0; i < 6 && a.await(MAGIC_CHAT_MESSAGE, &seen); ++i)
                if (seen.payload.value("message").toObject().value("channelId").toString() == channel)
                    return seen.payload.value("message").toObject().value("id").toString();
            return QString();
        };
        const QString video = post(clips, QStringLiteral("video"), { uploadBlob(a, QByteArray(700, 'v'), QString(), &error) });
        const QString picture = post(clips, QStringLiteral("picture"), { uploadBlob(a, QByteArray(300, 'p'), QString(), &error) });
        const QString hidden = post(vault, QStringLiteral("video"), { uploadBlob(a, QByteArray(700, 'h'), QString(), &error) });
        QVERIFY2(!video.isEmpty() && !picture.isEmpty() && !hidden.isEmpty(), qPrintable(error));

        const auto ask = [&](ProtocolClient& c, quint32 magic, quint32 answer, QJsonObject body) {
            body["channelId"] = place->streaming;
            return callAsk(c, magic, answer, body);
        };
        const auto start = [&](ProtocolClient& c, const QString& source, const QString& item, double ms = 60000) {
            return ask(c, MAGIC_WATCH_START, MAGIC_WATCH_START_RESPONSE, { {"sourceChannelId", source}, {"itemId", item}, {"durationMs", ms} });
        };
        const auto control = [&](ProtocolClient& c, const char* action, double at = -1) {
            QJsonObject body{ {"action", action} };
            if (at >= 0) body["positionMs"] = at;
            return ask(c, MAGIC_WATCH_CONTROL, MAGIC_WATCH_CONTROL_RESPONSE, body);
        };
        // The first state told to @p c that @p wanted holds for: states come in order, so earlier ones are passed over.
        const auto stateWhere = [&](ProtocolClient& c, const std::function<bool(const QJsonObject&)>& wanted) {
            Frame fr;
            for (int i = 0; i < 12 && c.await(MAGIC_WATCH_STATE, &fr, 3000); ++i)
                if (wanted(fr.payload)) return fr.payload;
            return QJsonObject{ {"none", true} };
        };

        // Only from inside the call.
        QCOMPARE(start(a, clips, video).value("error").toString(), QStringLiteral("NOT_IN_CALL"));
        QCOMPARE(joinCall(a, place->streaming, idA_).value("status").toString(), QStringLiteral("success"));
        QCOMPARE(joinCall(b, place->streaming, idB_).value("status").toString(), QStringLiteral("success"));
        struct Leave { ProtocolClient& a; ProtocolClient& b; ~Leave() { for (ProtocolClient* c : { &a, &b }) callAsk(*c, MAGIC_CALL_LEAVE, MAGIC_CALL_LEAVE_RESPONSE, {}); } } leave{ a, b };
        QCOMPARE(ask(owner, MAGIC_WATCH_GET, MAGIC_WATCH_GET_RESPONSE, {}).value("error").toString(), QStringLiteral("NOT_IN_CALL"));

        // Only by someone who may show something there.
        QCOMPARE(start(a, clips, video).value("error").toString(), QStringLiteral("FORBIDDEN"));
        QVERIFY(everyoneAlso(owner, CreateMedia | ShareScreen));

        // A video of a media channel, nothing else, within a day.
        QCOMPARE(start(a, clips, picture).value("error").toString(), QStringLiteral("ITEM_NOT_FOUND"));
        QCOMPARE(start(a, vault, video).value("error").toString(), QStringLiteral("ITEM_NOT_FOUND"));
        QCOMPARE(start(a, place->text, video).value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
        QCOMPARE(start(a, clips, video, 25.0 * 3600 * 1000).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(start(b, vault, hidden).value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        // Started: everyone in the call is told, with the item to fetch.
        for (ProtocolClient* c : { &a, &b }) { c->collect(200); c->forget(); }
        QCOMPARE(start(a, clips, video).value("status").toString(), QStringLiteral("success"));
        QJsonObject state = stateWhere(b, [](const QJsonObject& st) { return st.value("active").toBool(); });
        QCOMPARE(state.value("active").toBool(), true);
        QCOMPARE(state.value("hostId").toString(), idA_);
        QCOMPARE(state.value("itemId").toString(), video);
        QCOMPARE(state.value("item").toObject().value("id").toString(), video);
        QCOMPARE(state.value("playing").toBool(), true);

        // Nobody else takes it over; the host steers, and the switch lets others pause and play but not seek.
        QCOMPARE(start(b, clips, video).value("error").toString(), QStringLiteral("SESSION_EXISTS"));
        QCOMPARE(control(b, "pause").value("error").toString(), QStringLiteral("FORBIDDEN"));
        QCOMPARE(ask(b, MAGIC_WATCH_SETTINGS, MAGIC_WATCH_SETTINGS_RESPONSE, { {"everyonePause", true} }).value("error").toString(),
                 QStringLiteral("FORBIDDEN"));
        QCOMPARE(ask(a, MAGIC_WATCH_SETTINGS, MAGIC_WATCH_SETTINGS_RESPONSE, { {"everyonePause", true} }).value("status").toString(),
                 QStringLiteral("success"));
        QCOMPARE(control(b, "pause").value("status").toString(), QStringLiteral("success"));
        state = stateWhere(b, [](const QJsonObject& st) { return !st.value("playing").toBool(true); });
        QCOMPARE(state.value("playing").toBool(), false);
        QCOMPARE(control(b, "seek", 5000).value("error").toString(), QStringLiteral("FORBIDDEN"));
        QCOMPARE(control(a, "seek", 5000).value("status").toString(), QStringLiteral("success"));
        state = stateWhere(b, [](const QJsonObject& st) { return qint64(st.value("positionMs").toDouble()) == 5000; });
        QCOMPARE(qint64(state.value("positionMs").toDouble()), qint64(5000));
        QCOMPARE(control(a, "rewind").value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // How far each copy is.
        QCOMPARE(ask(b, MAGIC_WATCH_STATUS, MAGIC_WATCH_STATUS_RESPONSE, { {"load", "loading"}, {"percent", 40} }).value("status").toString(),
                 QStringLiteral("success"));
        state = stateWhere(a, [this](const QJsonObject& st) { return st.value("viewers").toObject().contains(idB_); });
        QCOMPARE(state.value("viewers").toObject().value(idB_).toObject().value("percent").toInt(), 40);
        QCOMPARE(ask(b, MAGIC_WATCH_STATUS, MAGIC_WATCH_STATUS_RESPONSE, { {"load", "done"} }).value("error").toString(),
                 QStringLiteral("INVALID_FORMAT"));

        // Another pick by the host, from a channel the other may not see: told of it, but not given it.
        for (ProtocolClient* c : { &a, &b }) { c->collect(200); c->forget(); }
        QCOMPARE(start(a, vault, hidden).value("status").toString(), QStringLiteral("success"));
        state = stateWhere(b, [](const QJsonObject& st) { return st.value("active").toBool() && st.contains("mayView") && !st.value("mayView").toBool(); });
        QCOMPARE(state.value("active").toBool(), true);
        QCOMPARE(state.value("mayView").toBool(), false);
        QVERIFY2(!state.contains("item"), "a video from a channel they cannot see was sent to them");
        QVERIFY2(!state.contains("itemId") && !state.contains("sourceChannelId"), "the ids of what they cannot see were sent to them");
        QCOMPARE(stateWhere(a, [hidden](const QJsonObject& st) { return st.value("itemId").toString() == hidden; }).value("mayView").toBool(), true);

        // Not the other's to stop; the host's leaving ends it.
        QCOMPARE(ask(b, MAGIC_WATCH_STOP, MAGIC_WATCH_STOP_RESPONSE, {}).value("error").toString(), QStringLiteral("FORBIDDEN"));
        b.collect(200); b.forget();
        QCOMPARE(callAsk(a, MAGIC_CALL_LEAVE, MAGIC_CALL_LEAVE_RESPONSE, {}).value("status").toString(), QStringLiteral("success"));
        QCOMPARE(stateWhere(b, [](const QJsonObject& st) { return !st.value("active").toBool(true); }).value("active").toBool(), false);

        // Back, and a deleted item ends the session showing it.
        QCOMPARE(joinCall(a, place->streaming, idA_).value("status").toString(), QStringLiteral("success"));
        QCOMPARE(start(a, clips, video).value("status").toString(), QStringLiteral("success"));
        b.collect(300); b.forget();
        a.send(MAGIC_MSG_DELETE, { {"messageId", video}, {"channelId", clips} });
        QCOMPARE(stateWhere(b, [](const QJsonObject& st) { return !st.value("active").toBool(true); }).value("active").toBool(), false);
        QCOMPARE(ask(a, MAGIC_WATCH_GET, MAGIC_WATCH_GET_RESPONSE, {}).value("active").toBool(), false);
    }

    void aStageRoomGivesAMicrophoneOnlyToItsSpeakers() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        const auto place = makeCallPlace(owner, "stage");
        QVERIFY(place);
        const QString hosts = makeRole(owner, QStringLiteral("Hosts ") + QString::number(QDateTime::currentMSecsSinceEpoch() % 100000), 0);
        QVERIFY(!hosts.isEmpty());
        struct RoleGone { TestProtocol& t; ProtocolClient& o; QString id; ~RoleGone() { t.dropRoles(o, { id }); } } roleGone{ *this, owner, hosts };
        QVERIFY(setRole(owner, idA_, hosts, true));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        auto save = [&](const QJsonObject& extra) {
            QJsonObject body{ {"channelId", place->voice}, {"roomId", "0"}, {"name", "Town hall"}, {"limit", 40}, {"roles", QJsonArray{}},
                              {"pttOnly", false}, {"stage", true}, {"speakerRoles", QJsonArray{ hosts }}, {"maxSpeakers", 1}, {"hands", true} };
            for (auto it = extra.constBegin(); it != extra.constEnd(); ++it) body[it.key()] = it.value();
            return callAsk(owner, MAGIC_CALL_ROOM_SAVE, MAGIC_CALL_ROOM_SAVE_RESPONSE, body);
        };

        // A stage's audience is bounded, up to two hundred, and so is its stage.
        QCOMPARE(save({ {"limit", 0} }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(save({ {"limit", 201} }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(save({ {"maxSpeakers", 9} }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        const QJsonObject made = save({});
        const QString hall = made.value("roomId").toString();
        QVERIFY2(!hall.isEmpty(), qPrintable(made.value("error").toString()));
        const QJsonObject listed = callAsk(a, MAGIC_CALL_ROOMS, MAGIC_CALL_ROOMS_RESPONSE, { {"channelId", place->voice} });
        QCOMPARE(listed.value("rooms").toArray().first().toObject().value("stage").toBool(), true);
        QCOMPARE(listed.value("rooms").toArray().first().toObject().value("maxSpeakers").toInt(), 1);

        // What LiveKit was told last about someone's microphone.
        const auto canSpeak = [&](const QString& userId) {
            const auto told = liveKit_.callsOf("UpdateParticipant", "u" + userId);
            return told.isEmpty() ? std::optional<bool>() : std::optional<bool>(told.last().body.value("permission").toObject().value("canPublish").toBool());
        };
        const auto move = [&](ProtocolClient& c) {
            return callAsk(c, MAGIC_CALL_MOVE, MAGIC_CALL_MOVE_RESPONSE, { {"channelId", place->voice}, {"roomId", hall} });
        };
        const auto hand = [&](ProtocolClient& c, const char* action) {
            return callAsk(c, MAGIC_CALL_HAND, MAGIC_CALL_HAND_RESPONSE, { {"action", action} });
        };
        const auto stage = [&](const QString& userId, const char* action) {
            return callAsk(owner, MAGIC_CALL_MODERATE, MAGIC_CALL_MODERATE_RESPONSE,
                           { {"channelId", place->voice}, {"userId", userId}, {"action", action} });
        };

        QCOMPARE(joinCall(a, place->voice, idA_).value("status").toString(), QStringLiteral("success"));
        QCOMPARE(joinCall(b, place->voice, idB_).value("status").toString(), QStringLiteral("success"));
        liveKit_.forget();

        // The host goes on stage for their role and keeps the microphone; the other joins the floor without one.
        QCOMPARE(move(a).value("status").toString(), QStringLiteral("success"));
        QCOMPARE(move(b).value("status").toString(), QStringLiteral("success"));
        QVERIFY(!canSpeak(idA_).has_value() || *canSpeak(idA_));
        QCOMPARE(canSpeak(idB_), std::optional<bool>(false));

        // From the floor: no whisper, a hand at a time and not too often.
        QCOMPARE(callAsk(b, MAGIC_CALL_TALK, MAGIC_CALL_TALK_RESPONSE, { {"mode", "broadcast"} }).value("error").toString(),
                 QStringLiteral("NOT_ON_STAGE"));
        QCOMPARE(hand(b, "raise").value("status").toString(), QStringLiteral("success"));
        QCOMPARE(hand(b, "lower").value("status").toString(), QStringLiteral("success"));
        QCOMPARE(hand(b, "raise").value("error").toString(), QStringLiteral("RATE_LIMITED"));
        QCOMPARE(hand(a, "raise").value("error").toString(), QStringLiteral("ON_STAGE"));
        QCOMPARE(hand(b, "leave").value("error").toString(), QStringLiteral("NOT_ON_STAGE"));

        // One seat: full until the host goes down; then the other comes up with a microphone, and the host has none.
        QCOMPARE(stage(idB_, "stage_up").value("error").toString(), QStringLiteral("STAGE_FULL"));
        QCOMPARE(stage(idA_, "stage_down").value("status").toString(), QStringLiteral("success"));
        QCOMPARE(canSpeak(idA_), std::optional<bool>(false));
        QCOMPARE(stage(idB_, "stage_up").value("status").toString(), QStringLiteral("success"));
        QCOMPARE(canSpeak(idB_), std::optional<bool>(true));

        // Not for anyone without Mute members, and not done to oneself but taking the stage.
        QCOMPARE(callAsk(a, MAGIC_CALL_MODERATE, MAGIC_CALL_MODERATE_RESPONSE,
                         { {"channelId", place->voice}, {"userId", idB_}, {"action", "stage_down"} }).value("error").toString(),
                 QStringLiteral("FORBIDDEN"));

        // Off the stage of their own accord, and the microphone goes with it.
        QCOMPARE(hand(b, "leave").value("status").toString(), QStringLiteral("success"));
        QCOMPARE(canSpeak(idB_), std::optional<bool>(false));

        // The owner is a speaker of every stage, holding no speaker role and with every seat taken; nobody sends them down.
        QCOMPARE(stage(idA_, "stage_up").value("status").toString(), QStringLiteral("success"));
        QCOMPARE(joinCall(owner, place->voice, ownerId_).value("status").toString(), QStringLiteral("success"));
        liveKit_.forget();
        QCOMPARE(move(owner).value("status").toString(), QStringLiteral("success"));
        QVERIFY(!canSpeak(ownerId_).has_value() || *canSpeak(ownerId_));
        QCOMPARE(callAsk(a, MAGIC_CALL_MODERATE, MAGIC_CALL_MODERATE_RESPONSE,
                         { {"channelId", place->voice}, {"userId", ownerId_}, {"action", "stage_down"} }).value("error").toString(),
                 QStringLiteral("FORBIDDEN"));
        callAsk(owner, MAGIC_CALL_LEAVE, MAGIC_CALL_LEAVE_RESPONSE, {});

        // Every stage change by a moderator is in the log.
        QVERIFY(auditPage(owner, { {"action", "member.call_stage_up"} }, &f));
        QVERIFY(!f.payload.value("entries").toArray().isEmpty());

        for (ProtocolClient* c : { &a, &b }) callAsk(*c, MAGIC_CALL_LEAVE, MAGIC_CALL_LEAVE_RESPONSE, {});
    }

    // --- MAGIC_ROLEMENU_*: Roles channels, where members pick roles for themselves ---

    void aRolesChannelHandsOutOnlyEverydayRolesWithinEachGroupsLimit() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Picks"}, {"client_id", "temp-pc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "pick-your-roles"}, {"client_id", "temp-pr"}, {"category_id", "temp-pc"},
                                {"channel_type", "roles"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "chat"}, {"client_id", "temp-pt"}, {"category_id", "temp-pc"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-pc").toString(), page = ids.value("temp-pr").toString(), chat = ids.value("temp-pt").toString();

        QStringList made;
        struct Cleanup {
            TestProtocol& test; ProtocolClient& owner; QString category; QStringList& roles;
            ~Cleanup() {
                owner.send(MAGIC_CHANNEL_UPDATE, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(MAGIC_CHANNEL_RESPONSE, &done);
                test.dropRoles(owner, roles);
            }
        } cleanup{ *this, owner, category, made };

        const auto role = [&](const QString& name, quint64 permissions) {
            const QString id = makeRole(owner, name + QStringLiteral(" ") + QString::number(QDateTime::currentMSecsSinceEpoch() % 100000), permissions);
            made << id;
            return id;
        };
        const QString she = role(QStringLiteral("she"), 0), he = role(QStringLiteral("he"), 0);
        const QString gaming = role(QStringLiteral("Gaming"), 0), music = role(QStringLiteral("Music"), 0), art = role(QStringLiteral("Art"), 0);
        const QString mod = role(QStringLiteral("Helper"), KickMembers);
        for (const QString& id : made) QVERIFY(!id.isEmpty());

        const auto flag = [&](const QString& id, bool on) {
            owner.forget();
            owner.send(MAGIC_ROLE_MANAGE, { {"action", "update"}, {"roleId", id}, {"selfAssignable", on} });
            Frame r;
            if (!owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &r)) return QStringLiteral("NO_ANSWER");
            owner.collect(200); owner.forget();
            return r.status == 0 ? QString() : r.payload.value("error").toString();
        };
        const auto group = [](const QString& name, const QString& mode, const QStringList& roles, int max = 0) {
            QJsonArray list;
            for (const QString& id : roles) list.append(QJsonObject{ {"id", id}, {"about", "A line"} });
            QJsonObject g{ {"name", name}, {"mode", mode}, {"roles", list} };
            if (max > 0) g["max"] = max;
            return g;
        };
        const auto save = [&](ProtocolClient& c, const QJsonArray& groups) {
            c.forget();
            c.send(MAGIC_ROLEMENU_SAVE, { {"channelId", page}, {"title", "Choose your colours"}, {"description", "Pick roles"}, {"groups", groups} });
            Frame r;
            if (!c.await(MAGIC_ROLEMENU_SAVE_RESPONSE, &r)) return QStringLiteral("NO_ANSWER");
            return r.status == 0 ? QString() : r.payload.value("error").toString();
        };
        const auto pick = [&](ProtocolClient& c, const QString& id, bool on, const QString& where = QString()) {
            c.forget();
            c.send(MAGIC_ROLEMENU_PICK, { {"channelId", where.isEmpty() ? page : where}, {"roleId", id}, {"on", on} });
            Frame r;
            if (!c.await(MAGIC_ROLEMENU_PICK_RESPONSE, &r)) return QJsonObject{ {"error", "NO_ANSWER"} };
            return r.payload;
        };
        const auto get = [&](ProtocolClient& c) {
            c.forget();
            c.send(MAGIC_ROLEMENU_GET, { {"channelId", page} });
            Frame r;
            c.await(MAGIC_ROLEMENU_GET_RESPONSE, &r);
            return r.payload;
        };

        // Only a role that allows everyday things may be one members pick; a page names only those.
        QCOMPARE(flag(mod, true), QStringLiteral("NOT_EVERYDAY"));
        const QJsonArray groups{ group("Pronouns", "one", { she, he }), group("Interests", "upto", { gaming, music, art }, 2) };
        QCOMPARE(save(owner, groups), QStringLiteral("NOT_SELF_ASSIGNABLE"));
        for (const QString& id : { she, he, gaming, music, art }) QCOMPARE(flag(id, true), QString());
        QCOMPARE(save(owner, QJsonArray{ group("Staff", "many", { mod }) }), QStringLiteral("NOT_SELF_ASSIGNABLE"));
        QCOMPARE(save(owner, groups), QString());

        // Not a page for a text channel.
        owner.forget();
        owner.send(MAGIC_ROLEMENU_SAVE, { {"channelId", chat}, {"description", ""}, {"groups", QJsonArray()} });
        QVERIFY(owner.await(MAGIC_ROLEMENU_SAVE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        QString aName, aPass, aId, bName, bPass, bId;
        QVERIFY(registerThrowaway(QStringLiteral("picka"), &aName, &aPass, &aId));
        QVERIFY(registerThrowaway(QStringLiteral("pickb"), &bName, &bPass, &bId));
        ProtocolClient a, b;
        QVERIFY(loginAs(a, aName, aPass) && loginAs(b, bName, bPass));
        a.collect(300); a.forget(); b.collect(300); b.forget();

        // A member sees the page and may pick; edits are for Manage Channels and Manage Roles together.
        QJsonObject seen = get(a);
        QCOMPARE(seen.value("status").toString(), QStringLiteral("success"));
        QVERIFY(seen.value("mayPick").toBool());
        QVERIFY(!seen.value("canEdit").toBool());
        QCOMPARE(seen.value("groups").toArray().size(), 2);
        QCOMPARE(seen.value("title").toString(), QStringLiteral("Choose your colours"));
        QCOMPARE(seen.value("counts").toObject().value(she).toInt(), 0);
        QCOMPARE(save(a, groups), QStringLiteral("FORBIDDEN"));
        QVERIFY(get(owner).value("canEdit").toBool());

        // Pick one: the second replaces the first.
        QJsonObject r = pick(a, she, true);
        QCOMPARE(r.value("status").toString(), QStringLiteral("success"));
        r = pick(a, he, true);
        QCOMPARE(r.value("status").toString(), QStringLiteral("success"));
        QCOMPARE(r.value("dropped").toArray(), (QJsonArray{ she }));
        seen = get(a);
        QCOMPARE(seen.value("counts").toObject().value(she).toInt(), 0);
        QCOMPARE(seen.value("counts").toObject().value(he).toInt(), 1);

        // Up to two: a third is refused until one goes.
        QCOMPARE(pick(a, gaming, true).value("status").toString(), QStringLiteral("success"));
        QCOMPARE(pick(a, music, true).value("status").toString(), QStringLiteral("success"));
        QCOMPARE(pick(a, art, true).value("error").toString(), QStringLiteral("GROUP_FULL"));
        QCOMPARE(pick(a, music, false).value("status").toString(), QStringLiteral("success"));
        QCOMPARE(pick(a, art, true).value("status").toString(), QStringLiteral("success"));
        QCOMPARE(pick(a, art, true).value("error").toString(), QStringLiteral("ALREADY_HELD"));
        QCOMPARE(pick(a, music, false).value("error").toString(), QStringLiteral("NOT_HELD"));

        // Nothing off the page, and not through another channel.
        QCOMPARE(pick(a, mod, true).value("error").toString(), QStringLiteral("ROLE_NOT_FOUND"));
        QCOMPARE(pick(a, gaming, true, chat).value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        // Given more than everyday things in an overwrite, a role stops being one to pick, whatever the page says.
        QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "set_permissions"}, {"id", chat}, {"kind", "channel"},
                                                             {"roleId", music}, {"allow", QString::number(ManageMessages)}, {"deny", "0"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QCOMPARE(pick(b, music, true).value("error").toString(), QStringLiteral("NOT_SELF_ASSIGNABLE"));
        bool locked = false;
        for (const QJsonValue& g : get(b).value("groups").toArray())
            for (const QJsonValue& entry : g.toObject().value("roles").toArray())
                if (entry.toObject().value("id").toString() == music) locked = entry.toObject().value("locked").toBool();
        QVERIFY(locked);
        QCOMPARE(flag(music, true), QStringLiteral("NOT_EVERYDAY"));

        // Likewise given a stronger permission on the role itself: the flag goes, and the page can't be saved with it.
        owner.forget();
        owner.send(MAGIC_ROLE_MANAGE, { {"action", "update"}, {"roleId", gaming}, {"permissions", QString::number(MentionEveryone)} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(pick(b, gaming, true).value("error").toString(), QStringLiteral("NOT_SELF_ASSIGNABLE"));
        QCOMPARE(save(owner, groups), QStringLiteral("NOT_SELF_ASSIGNABLE"));

        // A role a lock leaves its channel open to is not one to pick while the lock holds.
        QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "set_lock"}, {"id", chat}, {"locked", true}, {"minutes", 10},
                                                             {"exempt", QJsonArray{ she }} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QCOMPARE(pick(b, she, true).value("error").toString(), QStringLiteral("LOCK_EXEMPT"));
        QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "set_lock"}, {"id", chat}, {"locked", false}, {"minutes", 0},
                                                             {"exempt", QJsonArray()} } }, &f));
        QCOMPARE(pick(b, she, true).value("status").toString(), QStringLiteral("success"));

        // In the log under picks, and not in the whole log.
        owner.forget();
        QVERIFY(auditPage(owner, { {"group", "picks"} }, &f));
        // Picks of one role by one member within minutes fold into one row, which counts them.
        int picks = 0;
        for (const QJsonValue& v : f.payload.value("entries").toArray())
            if (v.toObject().value("actor").toObject().value("id").toString() == aId)
                picks += std::max(1, v.toObject().value("details").toObject().value("count").toInt(1));
        QVERIFY2(picks >= 6, qPrintable(QString::number(picks)));
        QVERIFY(auditPage(owner, QJsonObject{}, &f));
        for (const QJsonValue& v : f.payload.value("entries").toArray())
            QVERIFY(!v.toObject().value("action").toString().startsWith(QLatin1String("pick.")));
    }

    void reflexesMakeChannelsOnlyWhenTheOwnerSaysSoAndCloseOnlyTheirOwn() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        const auto setSetting = [&](const QString& name, int value) {
            owner.forget();
            owner.send(MAGIC_SETTINGS_UPDATE, { {"name", name}, {"value", value} });
            Frame r;
            return owner.await(MAGIC_SETTINGS_UPDATE_RESPONSE, &r) && r.status == 0;
        };
        struct Settings {
            decltype(setSetting)& set;
            ~Settings() {
                set(QStringLiteral("reflexChannels"), 0);
                set(QStringLiteral("reflexChannelsServer"), 200);
                set(QStringLiteral("reflexChannelsPerReflex"), 50);
                set(QStringLiteral("reflexChannelWait"), 30);
            }
        } settingsBack{ setSetting };

        // Everything a client hears for a while: the last tree, and what was said privately.
        struct Heard { QJsonArray tree; QList<QJsonObject> notices; };
        QHash<const ProtocolClient*, QJsonArray> known;   // each one's tree as last told, kept while nothing new comes
        const auto listen = [&known](ProtocolClient& c, int ms) {
            Heard heard;
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < ms) {
                for (const Frame& fr : c.collect(150)) {
                    if (fr.magic == MAGIC_CHANNEL_STRUCTURE) known[&c] = fr.payload.value("channels").toArray();
                    if (fr.magic == MAGIC_REFLEX_EPHEMERAL) heard.notices << fr.payload;
                }
            }
            heard.tree = known.value(&c);
            return heard;
        };
        const auto tickets = [](const QJsonArray& tree) {
            QList<QJsonObject> out;
            for (const QJsonValue& cat : tree)
                for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                    if (ch.toObject().value("name").toString().startsWith(QStringLiteral("ticket-"))) out << ch.toObject();
            return out;
        };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("help-desk"), &category, &key);
        const QString staff = makeRole(owner, QStringLiteral("Ticket staff"), 0);
        QVERIFY(!room.isEmpty() && !staff.isEmpty());

        // A command that makes a private channel for whoever used it, with a button in it that closes it.
        const QJsonObject ticket{
            {"name", "Ticket"}, {"persona", "Helpdesk"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "ticket"}, {"description", "Open a ticket"}, {"roles", QJsonArray{ "1" }} }},
            {"steps", QJsonArray{
                QJsonObject{ {"kind", "create_channel"}, {"name", "ticket-{member.name}"}, {"category", category}, {"type", "text"},
                             {"roles", QJsonArray{ staff }}, {"perMember", 1}, {"idleDays", 7} },
                QJsonObject{ {"kind", "post"}, {"into", "new"}, {"text", "Hi {member.mention}"}, {"pings", "none"},
                             {"buttons", QJsonArray{ QJsonObject{ {"label", "Close"}, {"again", true}, {"steps", QJsonArray{
                                 QJsonObject{ {"kind", "delete_channel"}, {"into", "here"} } }} } }} },
                QJsonObject{ {"kind", "reply"}, {"text", "Opened: {new.channel}"} } }} };

        // For anyone to use, so whoever saves it confirms what it lets them do.
        QCOMPARE(saveReflex(owner, ticket).value("error").toString(), QStringLiteral("NEEDS_CONFIRM"));
        const auto saveConfirmed = [&](const QJsonObject& definition) {
            return reflexAsk(owner, MAGIC_REFLEX_SAVE, MAGIC_REFLEX_SAVE_RESPONSE,
                             { {"definition", definition}, {"enabled", true}, {"confirmEveryone", true} });
        };
        const QJsonObject saved = saveConfirmed(ticket);
        QVERIFY2(!saved.value("id").toString().isEmpty(), qPrintable(saved.value("error").toString() + " " + saved.value("where").toString()));

        // Another reflex that tries to close whatever channel it is used in.
        const QJsonObject sweeper{
            {"name", "Sweeper"}, {"persona", "Sweeper"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "sweep"}, {"description", "Close this"}, {"roles", QJsonArray{ "1" }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "delete_channel"}, {"into", "here"} } }} };
        const QJsonObject sweeperSaved = saveConfirmed(sweeper);
        QVERIFY2(!sweeperSaved.value("id").toString().isEmpty(), qPrintable(sweeperSaved.value("error").toString()));

        QString aName, aPass, aId, bName, bPass, bId, cName, cPass, cId;
        QVERIFY(registerThrowaway(QStringLiteral("tixa"), &aName, &aPass, &aId));
        QVERIFY(registerThrowaway(QStringLiteral("tixb"), &bName, &bPass, &bId));
        QVERIFY(registerThrowaway(QStringLiteral("tixc"), &cName, &cPass, &cId));
        ProtocolClient a, b, c;
        QVERIFY(loginAs(a, aName, aPass) && loginAs(b, bName, bPass) && loginAs(c, cName, cPass));
        QVERIFY(setRole(owner, cId, staff, true));
        a.collect(300); a.forget(); b.collect(300); b.forget(); c.collect(300); c.forget();

        // Off until the owner says so: a private answer, and nothing made.
        quint8 status = 1;
        useCommand(a, room, QStringLiteral("ticket"), {}, &status);
        QCOMPARE(status, quint8(0));
        Heard heard = listen(a, 1500);
        QVERIFY2(!heard.notices.isEmpty(), "no answer came");
        QCOMPARE(heard.notices.first().value("notice").toString(), QStringLiteral("CHANNELS_OFF"));
        QVERIFY(tickets(listen(owner, 300).tree).isEmpty());

        // The owner's alone, an Administrator's too little.
        QString why;
        QVERIFY2(changeRole(bId, QStringLiteral("Administrator"), true, &why), qPrintable(why));
        b.forget();
        b.send(MAGIC_SETTINGS_UPDATE, { {"name", "reflexChannels"}, {"value", 1} });
        QVERIFY(b.await(MAGIC_SETTINGS_UPDATE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        QVERIFY2(changeRole(bId, QStringLiteral("Administrator"), false, &why), qPrintable(why));
        QVERIFY(setSetting(QStringLiteral("reflexChannels"), 1));
        QVERIFY(setSetting(QStringLiteral("reflexChannelWait"), 5));
        owner.collect(300); owner.forget(); a.collect(300); a.forget(); b.collect(300); b.forget(); c.collect(300); c.forget();

        // On: the channel is made, private to them, the staff and the administrators, and the owner's tree names the reflex.
        useCommand(a, room, QStringLiteral("ticket"), {}, &status);
        QCOMPARE(status, quint8(0));
        heard = listen(a, 2500);
        QList<QJsonObject> mine = tickets(heard.tree);
        QCOMPARE(mine.size(), 1);
        const QString made = mine.first().value("id").toString();
        QVERIFY(mine.first().value("name").toString().startsWith(QStringLiteral("ticket-")));
        QVERIFY(!mine.first().value("name").toString().contains(QLatin1Char(' ')));
        QVERIFY(hasPermission(mine.first().value("permissions").toString().toULongLong(), SendMessages));
        QVERIFY(tickets(listen(b, 300).tree).isEmpty());
        QCOMPARE(tickets(listen(c, 300).tree).size(), 1);
        const QList<QJsonObject> seen = tickets(listen(owner, 300).tree);
        QCOMPARE(seen.size(), 1);
        QCOMPARE(seen.first().value("reflex").toString(), saved.value("id").toString());

        // One open at a time for a member; told so, with where it is.
        useCommand(a, room, QStringLiteral("ticket"), {}, &status);
        heard = listen(a, 1500);
        QVERIFY(!heard.notices.isEmpty());
        QCOMPARE(heard.notices.last().value("notice").toString(), QStringLiteral("ALREADY_OPEN"));
        QCOMPARE(heard.notices.last().value("channel").toString(), made);
        QCOMPARE(tickets(listen(owner, 300).tree).size(), 1);

        // Made in its own channel, a command never makes another: no chains.
        owner.forget();
        c.forget();
        useCommand(c, made, QStringLiteral("ticket"), {}, &status);
        heard = listen(c, 1500);
        QVERIFY2(heard.notices.isEmpty(), "a reflex made a channel from a channel it had made");
        QCOMPARE(tickets(listen(owner, 300).tree).size(), 1);

        // Only the reflex that made it closes it: another one's step is refused, in this channel and in any other.
        useCommand(a, made, QStringLiteral("sweep"), {}, &status);
        QCOMPARE(status, quint8(0));
        useCommand(a, room, QStringLiteral("sweep"), {}, &status);
        QTest::qWait(1500);
        const QJsonArray runs = reflexAsk(owner, MAGIC_REFLEX_HISTORY, MAGIC_REFLEX_HISTORY_RESPONSE, { {"id", sweeperSaved.value("id").toString()} }).value("runs").toArray();
        QVERIFY(!runs.isEmpty());
        for (const QJsonValue& run : runs) QCOMPARE(run.toObject().value("reason").toString(), QStringLiteral("NOT_MINE"));
        QCOMPARE(tickets(listen(owner, 300).tree).size(), 1);

        // Its permissions are the reflex's, until taken over; never by someone without Manage Channels.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "set_permissions"}, {"kind", "channel"}, {"id", made}, {"roleId", staff},
                                                   {"allow", "0"}, {"deny", QString::number(SendMessages)} } }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("REFLEX_CHANNEL"));
        QCOMPARE(reflexAsk(a, MAGIC_REFLEX_CHANNEL_TAKEOVER, MAGIC_REFLEX_CHANNEL_TAKEOVER_RESPONSE, { {"channelId", made} }).value("error").toString(),
                 QStringLiteral("FORBIDDEN"));
        QCOMPARE(reflexAsk(owner, MAGIC_REFLEX_CHANNEL_TAKEOVER, MAGIC_REFLEX_CHANNEL_TAKEOVER_RESPONSE, { {"channelId", "1"} }).value("error").toString(),
                 QStringLiteral("NOT_FOUND"));
        const QJsonObject taken = reflexAsk(owner, MAGIC_REFLEX_CHANNEL_TAKEOVER, MAGIC_REFLEX_CHANNEL_TAKEOVER_RESPONSE, { {"channelId", made} });
        QVERIFY2(!taken.contains("error"), qPrintable(taken.value("error").toString()));
        QCOMPARE(reflexAsk(owner, MAGIC_REFLEX_CHANNEL_TAKEOVER, MAGIC_REFLEX_CHANNEL_TAKEOVER_RESPONSE, { {"channelId", made} }).value("error").toString(),
                 QStringLiteral("NOT_FOUND"));
        QVERIFY(auditPage(owner, { {"action", "channel.takeover"} }, &f));
        QVERIFY(!aboutTarget(f, made).isEmpty());
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "clear_permissions"}, {"kind", "channel"}, {"id", made}, {"roleId", staff} } }, &f));
        QVERIFY(f.payload.value("success").toBool());

        // Taken over, it is an ordinary channel: the member can open another one, and the first is left to the administrators.
        owner.collect(300); owner.forget(); a.collect(300); a.forget();
        QTest::qWait(5200);   // the wait between two for one member
        useCommand(a, room, QStringLiteral("ticket"), {}, &status);
        heard = listen(a, 2500);
        QCOMPARE(tickets(heard.tree).size(), 2);

        // Closed from its own button: gone with what was said in it, in the log with the reflex.
        QString second;
        for (const QJsonObject& ch : tickets(heard.tree))
            if (ch.value("id").toString() != made) second = ch.value("id").toString();
        QVERIFY(!second.isEmpty());
        const QJsonObject post = reflexPostIn(owner, second, 3000);
        QVERIFY2(!post.isEmpty(), "the post with the button never came");
        owner.forget();
        QVERIFY(!reflexAsk(owner, MAGIC_REFLEX_BUTTON, MAGIC_REFLEX_BUTTON_RESPONSE, { {"messageId", post.value("id").toString()}, {"button", 0} }).contains("error"));
        heard = listen(owner, 2500);
        QCOMPARE(tickets(heard.tree).size(), 1);
        QCOMPARE(tickets(heard.tree).first().value("id").toString(), made);
        QVERIFY(auditPage(owner, { {"action", "channel.delete"} }, &f));
        const QList<QJsonObject> deleted = aboutTarget(f, second);
        QVERIFY(!deleted.isEmpty());
        QCOMPARE(deleted.first().value("details").toObject().value("reflex").toObject().value("id").toString(), saved.value("id").toString());

        // Capped: one for the whole reflex, and the second member is told so.
        QVERIFY(setSetting(QStringLiteral("reflexChannelsPerReflex"), 1));
        useCommand(c, room, QStringLiteral("ticket"), {}, &status);
        QCOMPARE(tickets(listen(c, 2500).tree).size(), 1);   // theirs; the first is no longer theirs to see
        QCOMPARE(tickets(listen(owner, 300).tree).size(), 2);
        b.collect(300); b.forget();
        useCommand(b, room, QStringLiteral("ticket"), {}, &status);
        heard = listen(b, 1500);
        QVERIFY(!heard.notices.isEmpty());
        QCOMPARE(heard.notices.last().value("notice").toString(), QStringLiteral("CHANNEL_LIMIT"));

        // What is left is swept away by the owner, as any channel is.
        for (const QJsonObject& ch : tickets(listen(owner, 300).tree))
            channelBatch(owner, { QJsonObject{ {"type", "delete_channel"}, {"id", ch.value("id").toString()} } }, &f);
        dropRoles(owner, { staff });
    }

    void aChannelAReflexMadeIsClosedWhenItsTimeComes() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };
        const auto setSetting = [&](const QString& name, int value) {
            owner.forget();
            owner.send(MAGIC_SETTINGS_UPDATE, { {"name", name}, {"value", value} });
            Frame r;
            return owner.await(MAGIC_SETTINGS_UPDATE_RESPONSE, &r) && r.status == 0;
        };
        struct Off {
            decltype(setSetting)& set;
            ~Off() { set(QStringLiteral("reflexChannels"), 0); }
        } off{ setSetting };
        QVERIFY(setSetting(QStringLiteral("reflexChannels"), 1));

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("brief-desk"), &category, &key);
        QVERIFY(!room.isEmpty());
        const QJsonObject brief{
            {"name", "Brief"}, {"persona", "Brief"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "brief"}, {"description", "A short-lived room"}, {"roles", QJsonArray{ "1" }} }},
            {"steps", QJsonArray{
                QJsonObject{ {"kind", "create_channel"}, {"name", "brief-{member.name}"}, {"category", category}, {"type", "text"} },
                QJsonObject{ {"kind", "delete_channel"}, {"into", "new"}, {"minutes", 1} } }} };
        const QJsonObject saved = reflexAsk(owner, MAGIC_REFLEX_SAVE, MAGIC_REFLEX_SAVE_RESPONSE,
                                            { {"definition", brief}, {"enabled", true}, {"confirmEveryone", true} });
        QVERIFY2(!saved.value("id").toString().isEmpty(), qPrintable(saved.value("error").toString() + " " + saved.value("where").toString()));

        owner.collect(300); owner.forget();
        quint8 status = 1;
        useCommand(owner, room, QStringLiteral("brief"), {}, &status);
        QCOMPARE(status, quint8(0));

        // Made now, gone within about two minutes: the sweep runs every minute.
        const auto briefs = [](const QJsonArray& tree) {
            int n = 0;
            for (const QJsonValue& cat : tree)
                for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                    if (ch.toObject().value("name").toString().startsWith(QStringLiteral("brief-")) && ch.toObject().value("name").toString() != QLatin1String("brief-desk")) ++n;
            return n;
        };
        QJsonArray tree;
        bool appeared = false, gone2 = false;
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 150000 && !gone2) {
            for (const Frame& fr : owner.collect(500))
                if (fr.magic == MAGIC_CHANNEL_STRUCTURE) {
                    tree = fr.payload.value("channels").toArray();
                    const int n = briefs(tree);
                    appeared |= n > 0;
                    gone2 = appeared && n == 0;
                }
        }
        QVERIFY2(appeared, "the channel was never made");
        QVERIFY2(gone2, "the channel was not closed when its time came");
        QVERIFY(auditPage(owner, { {"action", "channel.delete"} }, &f));
        bool byReflex = false;
        for (const QJsonValue& e : f.payload.value("entries").toArray())
            byReflex |= e.toObject().value("details").toObject().value("reason").toString() == QLatin1String("reflex")
                     && e.toObject().value("details").toObject().value("reflex").toObject().value("id").toString() == saved.value("id").toString();
        QVERIFY(byReflex);
    }

    void reflexEventPickerFires() {
        REQUIRE_SERVER();
        using namespace synapsys::model;
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("fire-room"), &category, &key);
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "create_channel"}, {"name", "fires"}, {"client_id", "temp-cal"},
                                                   {"category_id", category}, {"channel_type", "calendar"} } }, &f));
        const QString calendar = f.payload.value("mappings").toObject().value("temp-cal").toString();
        QVERIFY(!room.isEmpty() && !calendar.isEmpty());
        Frame tree;
        QVERIFY(owner.await(MAGIC_CHANNEL_STRUCTURE, &tree));
        const uint32_t calendarKey = keyIn(tree, calendar);
        QVERIFY(calendarKey != 0);
        auto seal = [calendarKey](const QString& text) { return QString::fromStdString(NCCrypt(calendarKey).msgEncrypt(text.toStdString())); };
        owner.collect(500); owner.forget();

        // Two events half an hour away; the reminder, an hour ahead, names only the first.
        const qint64 start = QDateTime::currentMSecsSinceEpoch() + 30 * 60 * 1000;
        auto make = [&](const char* title) {
            owner.send(MAGIC_EVENT_CREATE, QJsonObject{ {"channelId", calendar}, {"title", seal(QString::fromLatin1(title))},
                                                        {"content", seal(QStringLiteral("{}"))},
                                                        {"start", start}, {"end", start + 3600 * 1000}, {"allDay", false},
                                                        {"repeat", "none"}, {"zone", "Europe/Berlin"}, {"colour", 1} });
            Frame made;
            return owner.await(MAGIC_EVENT_CREATE_RESPONSE, &made) && made.status == 0 ? made.payload.value("eventId").toString() : QString();
        };
        const QString first = make("first"), second = make("second");
        QVERIFY(!first.isEmpty() && !second.isEmpty());

        const QJsonObject reminder{
            {"name", "Picked reminder"}, {"persona", "Calendar"},
            {"trigger", QJsonObject{ {"kind", "event_soon"}, {"channels", QJsonArray{ calendar }}, {"minutes", 60},
                                     {"events", QJsonArray{ first }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "post"}, {"channel", room}, {"pings", "none"}, {"text", "Soon!"} } }} };
        QVERIFY(!saveReflex(owner, reminder).value("id").toString().isEmpty());

        // Exactly one reminder comes, though two events are due.
        int posts = 0;
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 9000) {
            for (const Frame& fr : owner.collect(200)) {
                const QJsonObject msg = fr.payload.value("message").toObject();
                if (fr.magic == MAGIC_CHAT_MESSAGE && msg.value("channelId").toString() == room && msg.contains("reflex")) ++posts;
            }
        }
        QCOMPARE(posts, 1);
    }

};

QTEST_MAIN(TestProtocol)
#include "tst_protocol.moc"
