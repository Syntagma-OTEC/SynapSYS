/**
 * @file tst_protocol_members.cpp
 * @brief Pins what each member path does (ban, unban, kick, roles, owner, delete, erase), the differences kept on purpose included.
 *
 * One part of the protocol tests, against a real server of its own (armed for Apoptosis Codes, with the test hooks
 * that run console lines) and, for the hub case, a second server linked with it. See support/ProtocolCase.h.
 */

#include "support/ProtocolCase.h"
#include "support/PlexusFixture.h"
#include "support/PlexusDmSide.h"
#include "src/shared/Zip.h"

#include <QBuffer>
#include <QScopeGuard>
#include <QThread>

using synapsys::test::DmSide;
using synapsys::test::ExtraServer;
using synapsys::test::ownFingerprint;
using synapsys::test::freshSeed;
using synapsys::test::ask;
using synapsys::test::waitUntil;
using synapsys::test::listed;
using synapsys::test::fpOf;

namespace {
    /** @brief Test hooks only: runs one console line on the console's own path, answered once it ran. */
    constexpr Magic kConsoleLine = static_cast<Magic>(0x001C00F5);
    constexpr Magic kConsoleLineAnswer = static_cast<Magic>(0x101C00F5);

    bool any(const QVector<Frame>& frames, Magic magic) {
        return std::any_of(frames.begin(), frames.end(), [magic](const Frame& f) { return f.magic == magic; });
    }

    // An entry's details without the null keys the audit page adds to every one.
    QJsonObject detailsOf(const QJsonObject& entry) {
        QJsonObject details = entry.value("details").toObject();
        for (const QString& key : details.keys())
            if (details.value(key).isNull()) details.remove(key);
        return details;
    }

    bool listsUser(const QJsonArray& entries, const QString& userId) {
        return std::any_of(entries.begin(), entries.end(), [&](const QJsonValue& v) { return v.toObject().value("userId").toString() == userId; });
    }
}

/**
 * @class TestProtocolMembers
 * @brief Every member path as the server takes it today, each difference between paths pinned as it is.
 */
class TestProtocolMembers : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolMembers() : ProtocolCase(Setup::Owner) {
        envOverrides_.insert(QStringLiteral("PLEXUS_TEST_HOOKS"), QStringLiteral("1"));
        envOverrides_.insert(QStringLiteral("SYNAPSYS_APOPTOSIS"), QStringLiteral("on"));
        envOverrides_.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
        envOverrides_.insert(QStringLiteral("QUERY_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("MAX_CONNECTIONS_PER_ADDRESS"), QStringLiteral("60"));
        envOverrides_.insert(QStringLiteral("MAX_PRELOGIN_PER_ADDRESS"), QStringLiteral("40"));
    }

private:
    QString room_;       ///< Where the reflexes of these cases post.
    QString saverRole_;  ///< Lets a member save reflexes.
    QString pinRole_;    ///< The role the role cases give and take.

    /** @brief A member a case acts on. */
    struct Target {
        QString name, pass, id;
    };

#define REQUIRE_PINS()                                                                  \
    do {                                                                                \
        REQUIRE_SERVER();                                                               \
        if (room_.isEmpty()) QSKIP("the shared room and roles were not made");          \
    } while (false)

    bool newTarget(const QString& prefix, Target* t) { return registerThrowaway(prefix, &t->name, &t->pass, &t->id); }

    bool ownerIn(ProtocolClient& c) { return loginAs(c, QStringLiteral("admin"), ownerPass_); }

    /** @brief One user management action; @return the error, empty on success. */
    static QString userAction(ProtocolClient& actor, const QString& action, const QString& userId, const QString& roleId = QString()) {
        QJsonObject body{ {"action", action}, {"userId", userId} };
        if (!roleId.isEmpty()) body["roleId"] = roleId;
        actor.forget();
        actor.send(Magic::UserMgmtAction, body);
        Frame f;
        if (!actor.await(Magic::UserMgmtActionResponse, &f)) return QStringLiteral("NO_ANSWER");
        return f.status == 0 ? QString() : f.payload.value("error").toString();
    }

    /** @brief Runs one console line through the test hook on @p op; @return whether the server took it. */
    static bool consoleLine(ProtocolClient& op, const QString& line) {
        op.forget();
        op.send(kConsoleLine, { {"line", line} });
        Frame f;
        return op.await(kConsoleLineAnswer, &f) && f.status == 0;
    }

    /** @brief The reason a session was told before it was cut, with a note if it stayed connected. */
    static QString endedBy(ProtocolClient& s) {
        Frame f;
        const QString reason = s.await(Magic::Error, &f, 5000) ? f.payload.value("error").toString() : QStringLiteral("NO_NOTICE");
        return s.awaitDisconnect(5000) ? reason : reason + QStringLiteral(" (still connected)");
    }

    /** @brief The entries of one action about @p id, newest first. */
    static QList<QJsonObject> logged(ProtocolClient& reader, const QString& action, const QString& id) {
        Frame f;
        if (!auditPage(reader, { {"action", action}, {"limit", 100} }, &f) || f.status != 0) return {};
        return aboutTarget(f, id);
    }

    /** @brief The newest entry of a group, as its id. */
    static QString newestIn(ProtocolClient& reader, const QString& group) {
        Frame f;
        if (!auditPage(reader, { {"group", group}, {"limit", 1} }, &f) || f.status != 0) return {};
        const QJsonArray entries = f.payload.value("entries").toArray();
        return entries.isEmpty() ? QString() : entries.first().toObject().value("id").toString();
    }

    /** @brief How many members entries still name @p id as their target. */
    static int namedInMembersLog(ProtocolClient& reader, const QString& id) {
        Frame f;
        if (!auditPage(reader, { {"group", "members"}, {"limit", 100} }, &f) || f.status != 0) return -1;
        return static_cast<int>(aboutTarget(f, id).size());
    }

    QJsonObject ownerActor() const { return { {"id", ownerId_}, {"name", "admin"} }; }

    // The console's actor id is model::kAuditConsole on the server.
    static QJsonObject consoleActor() { return { {"id", "2"}, {"console", true} }; }

    /** @return "active" or "banned" as @p c's roster shows @p id, empty when it does not list them. */
    static QString shownAs(const ProtocolClient& c, const QString& id) {
        const QJsonObject e = rosterEntryOf(c, id);
        if (e.isEmpty()) return {};
        return e.value("isActive").toBool() ? QStringLiteral("active") : QStringLiteral("banned");
    }

    static bool rosterRoleOf(const ProtocolClient& c, const QString& id, const QString& role) {
        return rosterEntryOf(c, id).value("roles").toArray().contains(QJsonValue(role));
    }

    /** @brief Waits until @p c heard no roster change for 1.5 s (10 s at most), so the next one is the case's own. */
    static void settle(ProtocolClient& c) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 10000 && c.awaitRosterChange(1500)) {}
    }

    /** @brief A fresh owner session's roster, once it came. */
    bool freshRoster(ProtocolClient& fresh) {
        return ownerIn(fresh) && rosterUntil(fresh, [&] { return !fresh.roster().isEmpty(); });
    }

    static QJsonObject post(const QString& channel, const QString& text) {
        return { {"kind", "post"}, {"channel", channel}, {"text", text}, {"pings", "none"} };
    }

    QJsonObject goodbye() const {
        return { {"name", "Goodbye"}, {"persona", "Farewell"}, {"trigger", QJsonObject{ {"kind", "member_leave"} }},
                 {"steps", QJsonArray{ post(room_, QStringLiteral("{member.name} has left.")) }} };
    }

    QJsonObject roleTeller(const QString& name, const QString& kind) const {
        return { {"name", name}, {"persona", "Teller"}, {"trigger", QJsonObject{ {"kind", kind}, {"role", pinRole_} }},
                 {"steps", QJsonArray{ post(room_, QStringLiteral("{member.name} ") + name) }} };
    }

    /** @brief A reflex a target saves, so what becomes of its saver shows. */
    QJsonObject welcome() const {
        return { {"name", "Welcome"}, {"persona", "Greeter"}, {"trigger", QJsonObject{ {"kind", "member_join"} }},
                 {"steps", QJsonArray{ post(room_, QStringLiteral("welcome")) }} };
    }

    /** @brief Gives @p t the saver role, logs them in twice and saves a reflex from the first session; @return its id. */
    QString inTwiceWithAReflex(ProtocolClient& owner, const Target& t, ProtocolClient& s1, ProtocolClient& s2) {
        if (!setRole(owner, t.id, saverRole_, true) || !loginAs(s1, t.name, t.pass) || !loginAs(s2, t.name, t.pass)) return {};
        const QString id = saveReflex(s1, welcome()).value("id").toString();
        s1.collect(300); s1.forget();
        s2.collect(100); s2.forget();
        return id;
    }

    /** @brief Why a reflex is paused, empty when it is not. */
    static QString pauseOf(ProtocolClient& owner, const QString& id) {
        return reflexIn(reflexAsk(owner, Magic::ReflexList, Magic::ReflexListResponse, {}).value("reflexes").toArray(), id)
            .value("pause").toObject().value("reason").toString();
    }

    /** @brief Logs in with fields beyond the name and credential. */
    bool loginWith(ProtocolClient& c, const QString& name, const QString& credential, const QJsonObject& extra, Frame* out) {
        QString why;
        if (!c.open(server_.port(), &why)) return false;
        QJsonObject request = extra;
        request["username"] = name;
        request["password"] = credential;
        c.send(Magic::Login, request);
        return c.await(Magic::LoginResponse, out);
    }

    // --- Hubs on a linked server -----------------------------------------------------------------------------

    static QString linkState(ProtocolClient& c, const QString& alias) {
        c.forget();
        for (const QJsonValue& v : ask(c, Magic::PlexusLinksFetch, Magic::PlexusLinksFetchResponse, {}).payload.value("links").toArray())
            if (v.toObject().value("alias").toString() == alias) return v.toObject().value("state").toString();
        return {};
    }

    /** @brief How the host's operator page lists server @p fp in its hub. */
    static QString takingPart(ProtocolClient& host, const QString& hub, const QString& fp) {
        for (const QJsonValue& h : ask(host, Magic::HubAdminFetch, Magic::HubAdminFetchResponse, {}).payload.value("hosted").toArray()) {
            if (h.toObject().value("hub").toString() != hub) continue;
            for (const QJsonValue& s : h.toObject().value("servers").toArray())
                if (s.toObject().value("fp").toString() == fp) return s.toObject().value("state").toString();
        }
        return {};
    }

    static bool joined(ProtocolClient& c, const QString& hostFp, const QString& hub) {
        if (ask(c, Magic::HubJoin, Magic::HubJoinResponse, { {"hostFp", hostFp}, {"hub", hub} }).status != 0) return false;
        return waitUntil([&] { return listed(c, hub).value("joined").toBool(); }, 30000);
    }

    /** @brief The reason of the hub's "left" event for a member of server @p fp, as @p watcher hears it. */
    static QString leftWith(ProtocolClient& watcher, const QString& fp, const QString& userId) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 30000) {
            Frame e;
            if (!watcher.await(Magic::HubEvent, &e, 1000)) continue;
            const QJsonObject who = e.payload.value("target").toObject();
            if (e.payload.value("kind").toString() == QLatin1String("left") && who.value("fp").toString() == fp
                && who.value("userId").toString() == userId)
                return e.payload.value("reason").toString();
        }
        return QStringLiteral("NO_EVENT");
    }

    static QHash<QString, QString> linkedServerEnv() {
        return {
            {"PLEXUS_TEST_HOOKS", "1"}, {"SEND_STALL_SECS", "3"}, {"MAX_CONNECTIONS_PER_ADDRESS", "60"},
            {"MAX_SESSIONS_PER_ACCOUNT", "12"}, {"MAX_PRELOGIN_PER_ADDRESS", "40"}, {"ACCEPT_RATE_LIMIT", "100000"},
            {"LOGIN_RATE_LIMIT", "100000"}, {"PASSWORD_OP_RATE_LIMIT", "100000"}, {"QUERY_RATE_LIMIT", "100000"},
            {"CHAT_RATE_LIMIT", "400"}, {"SERVER_IDENTITY_SEED_B64", freshSeed()},
        };
    }

private slots:
    void theRoomAndRolesThePinsShareAreMade() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        QVERIFY(ownerIn(owner));
        QString category;
        const QString room = makeRoom(owner, QStringLiteral("pins-room"), &category);
        saverRole_ = makeRole(owner, QStringLiteral("Reflexer"), static_cast<quint64>(synapsys::model::ManageReflexes));
        pinRole_ = makeRole(owner, QStringLiteral("Pinned"), 0);
        QVERIFY(!room.isEmpty() && !saverRole_.isEmpty() && !pinRole_.isEmpty());
        room_ = room;
    }

    void aClientBanEndsEverySessionAndPausesTheTargetsReflexes() {
        REQUIRE_PINS();
        ProtocolClient owner;
        QVERIFY(ownerIn(owner));
        ReflexesGone gone{ *this, owner };
        QVERIFY(!saveReflex(owner, goodbye()).value("id").toString().isEmpty());

        Target t;
        QVERIFY(newTarget(QStringLiteral("handban"), &t));
        ProtocolClient s1, s2;
        const QString saved = inTwiceWithAReflex(owner, t, s1, s2);
        QVERIFY(!saved.isEmpty());

        QCOMPARE(userAction(owner, QStringLiteral("ban"), t.id), QString());
        QCOMPARE(endedBy(s1), QStringLiteral("BANNED_BY_ADMIN"));
        QCOMPARE(endedBy(s2), QStringLiteral("BANNED_BY_ADMIN"));

        const QList<QJsonObject> entries = logged(owner, QStringLiteral("member.ban"), t.id);
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().value("actor").toObject(), ownerActor());
        QCOMPARE(entries.first().value("target").toObject(), (QJsonObject{ {"id", t.id}, {"name", t.name} }));
        QCOMPARE(entries.first().value("targetKind").toInt(), 1);
        QVERIFY(detailsOf(entries.first()).isEmpty());

        // A member left, banned: the goodbye is said and the target's own reflex pauses for the ban.
        QVERIFY2(!reflexPostIn(owner, room_, 5000).isEmpty(), "no goodbye for a ban from a client");
        QTRY_COMPARE_WITH_TIMEOUT(pauseOf(owner, saved), QStringLiteral("SAVER_BANNED"), 5000);

        // An unban leaves the target's reflex paused for the ban.
        QCOMPARE(userAction(owner, QStringLiteral("unban"), t.id), QString());
        QTest::qWait(1000);
        QCOMPARE(pauseOf(owner, saved), QStringLiteral("SAVER_BANNED"));
    }

    void aConsoleBanDoesWhatAClientBanDoesAndRefusesTheOwner() {
        REQUIRE_PINS();
        ProtocolClient owner;
        QVERIFY(ownerIn(owner));
        ReflexesGone gone{ *this, owner };
        QVERIFY(!saveReflex(owner, goodbye()).value("id").toString().isEmpty());

        Target t;
        QVERIFY(newTarget(QStringLiteral("consoleban"), &t));
        ProtocolClient s1, s2;
        const QString saved = inTwiceWithAReflex(owner, t, s1, s2);
        QVERIFY(!saved.isEmpty());

        // Only the owner runs console lines, test hooks or not.
        QVERIFY(!consoleLine(s1, QStringLiteral("/ban ") + t.name));
        QVERIFY(consoleLine(owner, QStringLiteral("/ban ") + t.name));
        QCOMPARE(endedBy(s1), QStringLiteral("BANNED_BY_ADMIN"));
        QCOMPARE(endedBy(s2), QStringLiteral("BANNED_BY_ADMIN"));
        QVERIFY(server_.serverOutput().contains(QStringLiteral("[INFO] Banned %1 (2 session(s) ended)").arg(t.name)));

        // Audited with the console as the actor.
        const QList<QJsonObject> entries = logged(owner, QStringLiteral("member.ban"), t.id);
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().value("actor").toObject(), consoleActor());
        QCOMPARE(entries.first().value("target").toObject(), (QJsonObject{ {"id", t.id}, {"name", t.name} }));
        QVERIFY(detailsOf(entries.first()).isEmpty());

        QVERIFY2(!reflexPostIn(owner, room_, 5000).isEmpty(), "no goodbye for a ban at the console");
        QTRY_COMPARE_WITH_TIMEOUT(pauseOf(owner, saved), QStringLiteral("SAVER_BANNED"), 5000);

        // The owner is refused by name at the console.
        QVERIFY(consoleLine(owner, QStringLiteral("/ban admin")));
        QVERIFY(server_.serverOutput().contains(QStringLiteral("[ERR] The owner cannot be banned; transfer ownership first")));
        QVERIFY(logged(owner, QStringLiteral("member.ban"), ownerId_).isEmpty());
    }

    void aConsoleRestrictKeepsTheAccountButStopsItSigningIn() {
        REQUIRE_PINS();
        ProtocolClient owner, s1;
        QVERIFY(ownerIn(owner));
        Target t;
        QVERIFY(newTarget(QStringLiteral("restricted"), &t));
        QVERIFY(loginAs(s1, t.name, t.pass));

        QVERIFY(consoleLine(owner, QStringLiteral("/restrict ") + t.name));
        QCOMPARE(endedBy(s1), QStringLiteral("ACCOUNT_RESTRICTED"));
        QVERIFY(server_.serverOutput().contains(QStringLiteral("[INFO] Restricted %1 (1 session(s) ended)").arg(t.name)));
        ProtocolClient refused;
        QVERIFY(!loginAs(refused, t.name, t.pass));

        const QList<QJsonObject> entries = logged(owner, QStringLiteral("member.restrict"), t.id);
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().value("actor").toObject(), consoleActor());

        QVERIFY(consoleLine(owner, QStringLiteral("/restrict admin")));
        QVERIFY(server_.serverOutput().contains(QStringLiteral("[ERR] The owner cannot be restricted; transfer ownership first")));

        QVERIFY(consoleLine(owner, QStringLiteral("/unrestrict ") + t.name));
        ProtocolClient back;
        QVERIFY(loginAs(back, t.name, t.pass));
        QCOMPARE(logged(owner, QStringLiteral("member.unrestrict"), t.id).size(), 1);
    }

    void aConsoleExportWritesTheMembersDataReadable() {
        REQUIRE_PINS();
        ProtocolClient owner, member;
        QVERIFY(ownerIn(owner));
        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("export-room"), &category, &key);
        QVERIFY(!room.isEmpty());
        Target t;
        QVERIFY(newTarget(QStringLiteral("exported"), &t));
        QVERIFY(loginAs(member, t.name, t.pass));

        const QString words = QStringLiteral("words only the export opens");
        member.send(Magic::ChatSend, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(words.toStdString()))},
                                       {"channelId", room} });
        QVERIFY(owner.await(Magic::ChatMessage, nullptr));

        QVERIFY(consoleLine(owner, QStringLiteral("/export ") + t.name));
        const QString said = QStringLiteral("[INFO] Exported %1 to ").arg(t.name);
        QTRY_VERIFY2_WITH_TIMEOUT(server_.serverOutput().contains(said), qPrintable(server_.serverOutput().right(1500)), 15000);
        const QString output = server_.serverOutput();
        const qsizetype from = output.indexOf(said) + said.size();
        const QString path = output.mid(from, output.indexOf(QLatin1Char('\n'), from) - from).trimmed();
        auto removed = qScopeGuard([&] { QFile::remove(path); });

        QFile file(path);
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(path));
        QCOMPARE(file.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther), QFileDevice::Permissions());
        const auto entries = synapsys::zip::zipEntries(file);
        QVERIFY(entries);
        QHash<QString, QByteArray> read;
        for (const synapsys::zip::ZipEntry& e : *entries) {
            file.seek(qint64(e.dataOffset));
            read.insert(e.name, file.read(qint64(e.size)));
        }
        QVERIFY(read.value("README.html").contains(t.name.toUtf8()));
        QCOMPARE(QJsonDocument::fromJson(read.value("data/account.json")).object().value("username").toString(), t.name);
        const QJsonArray messages = QJsonDocument::fromJson(read.value("data/messages.json")).array();
        QCOMPARE(messages.size(), 1);
        QCOMPARE(messages.first().toObject().value("content").toString(), words);
        QCOMPARE(messages.first().toObject().value("channelId").toString(), room);
        QVERIFY(read.contains("data/files.json") && read.contains("data/invites.json"));

        const QList<QJsonObject> audited = logged(owner, QStringLiteral("member.export"), t.id);
        QCOMPARE(audited.size(), 1);
        QCOMPARE(audited.first().value("actor").toObject(), consoleActor());
    }

    void aMemberDownloadsTheirOwnDataOnceADay() {
        REQUIRE_PINS();
        ProtocolClient owner, member, otherDevice, stranger;
        QVERIFY(ownerIn(owner));
        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("download-room"), &category, &key);
        QVERIFY(!room.isEmpty());
        Target t;
        QVERIFY(newTarget(QStringLiteral("downloads"), &t));
        QVERIFY(loginAs(member, t.name, t.pass));
        QVERIFY(loginAs(otherDevice, t.name, t.pass));
        QVERIFY(loginAs(stranger, userB_, passB_));

        const QString words = QStringLiteral("words for the download");
        member.send(Magic::ChatSend, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(words.toStdString()))}, {"channelId", room} });
        QVERIFY(owner.await(Magic::ChatMessage, nullptr));

        // Only with the password.
        ProtocolClient::Frame f;
        member.send(Magic::DataExport, { {"current", sha256Hex("not it")} });
        QVERIFY(member.await(Magic::DataExportResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("WRONG_PASSWORD"));

        member.send(Magic::DataExport, { {"current", t.pass} });
        QVERIFY(member.await(Magic::DataExportResponse, &f));
        QVERIFY2(f.payload.value("building").toBool(), qPrintable(QJsonDocument(f.payload).toJson()));

        // Every session hears of it, the one that did not ask too, and then that it is ready.
        QVERIFY(otherDevice.await(Magic::DataExportNotice, &f));
        QCOMPARE(f.payload.value("state").toString(), QStringLiteral("building"));
        QVERIFY(otherDevice.await(Magic::DataExportNotice, &f, 30000));
        QCOMPARE(f.payload.value("state").toString(), QStringLiteral("ready"));
        ProtocolClient::Frame ready;
        QVERIFY(member.await(Magic::DataExportNotice, &ready) && ready.payload.value("state") == QStringLiteral("building"));
        QVERIFY(member.await(Magic::DataExportNotice, &ready, 30000));
        const QString id = ready.payload.value("exportId").toString();
        const int chunks = ready.payload.value("chunkCount").toInt();
        QVERIFY(id.size() == 32 && chunks > 0);

        // Nobody else's to fetch.
        stranger.send(Magic::AttachFetch, { {"attachmentId", id}, {"index", 0} });
        QVERIFY(stranger.await(Magic::AttachFetchResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_FOUND"));

        QByteArray archive;
        for (int i = 0; i < chunks; ++i) {
            member.send(Magic::AttachFetch, { {"attachmentId", id}, {"index", i} });
            QVERIFY(member.await(Magic::AttachFetchResponse, &f));
            QCOMPARE(f.payload.value("index").toInt(), i);
            archive += QByteArray::fromBase64(f.payload.value("data").toString().toLatin1());
        }
        QCOMPARE(qint64(archive.size()), qint64(ready.payload.value("size").toDouble()));
        QBuffer buffer(&archive);
        QVERIFY(buffer.open(QIODevice::ReadOnly));
        const auto entries = synapsys::zip::zipEntries(buffer);
        QVERIFY(entries);
        QByteArray messages;
        for (const synapsys::zip::ZipEntry& e : *entries)
            if (e.name == QLatin1String("data/messages.json")) messages = archive.mid(qsizetype(e.dataOffset), qsizetype(e.size));
        QCOMPARE(QJsonDocument::fromJson(messages).array().first().toObject().value("content").toString(), words);

        // Released, it is gone; asked again the same day, it is refused with the wait.
        member.send(Magic::AttachRelease, { {"attachmentId", id} });
        member.send(Magic::AttachFetch, { {"attachmentId", id}, {"index", 0} });
        QVERIFY(member.await(Magic::AttachFetchResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_FOUND"));
        member.send(Magic::DataExport, { {"current", t.pass} });
        QVERIFY(member.await(Magic::DataExportResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RATE_LIMITED"));
        QVERIFY(f.payload.value("retryAfterSeconds").toInt() > 23 * 3600);

        const QList<QJsonObject> audited = logged(owner, QStringLiteral("member.export"), t.id);
        QCOMPARE(audited.size(), 1);
        QCOMPARE(audited.first().value("actor").toObject().value("id").toString(), t.id);
    }

    void everyBanAndUnbanRefreshesTheRosterOfAnOfflineMember() {
        REQUIRE_PINS();
        Target t;
        QVERIFY(newTarget(QStringLiteral("offline"), &t));
        ProtocolClient owner, observer;
        QVERIFY(ownerIn(owner));
        QVERIFY(loginAs(observer, userB_, passB_));
        QVERIFY(rosterUntil(observer, [&] { return shownAs(observer, t.id) == QLatin1String("active"); }));
        settle(observer);

        // A client's ban refreshes everyone's roster.
        QCOMPARE(userAction(owner, QStringLiteral("ban"), t.id), QString());
        QVERIFY2(rosterUntil(observer, [&] { return shownAs(observer, t.id) == QLatin1String("banned"); }), "a client's ban left the roster as it was");
        settle(observer);

        // So do the console's unban and ban.
        QVERIFY(consoleLine(owner, QStringLiteral("/unban ") + t.name));
        QVERIFY(server_.serverOutput().contains(QStringLiteral("[INFO] Unbanned ") + t.name));
        QVERIFY2(rosterUntil(observer, [&] { return shownAs(observer, t.id) == QLatin1String("active"); }), "the console's unban left the roster as it was");
        settle(observer);

        QVERIFY(consoleLine(owner, QStringLiteral("/ban ") + t.name));
        QVERIFY(server_.serverOutput().contains(QStringLiteral("[INFO] Banned %1 (0 session(s) ended)").arg(t.name)));
        QVERIFY2(rosterUntil(observer, [&] { return shownAs(observer, t.id) == QLatin1String("banned"); }), "the console's ban left the roster as it was");
        settle(observer);

        // A client's unban refreshes it.
        QCOMPARE(userAction(owner, QStringLiteral("unban"), t.id), QString());
        QVERIFY2(rosterUntil(observer, [&] { return shownAs(observer, t.id) == QLatin1String("active"); }), "a client's unban left the roster as it was");

        const QList<QJsonObject> unbans = logged(owner, QStringLiteral("member.unban"), t.id);
        QCOMPARE(unbans.size(), 2);
        QCOMPARE(unbans.at(0).value("actor").toObject(), ownerActor());
        QCOMPARE(unbans.at(1).value("actor").toObject(), consoleActor());
        QVERIFY(detailsOf(unbans.at(0)).isEmpty());
        const QList<QJsonObject> bans = logged(owner, QStringLiteral("member.ban"), t.id);
        QCOMPARE(bans.size(), 2);
        QCOMPARE(bans.at(0).value("actor").toObject(), consoleActor());
        QCOMPARE(bans.at(1).value("actor").toObject(), ownerActor());
    }

    void aClientOrConsoleKickTakesAnyMember() {
        REQUIRE_PINS();
        ProtocolClient owner;
        QVERIFY(ownerIn(owner));
        ReflexesGone gone{ *this, owner };
        QVERIFY(!saveReflex(owner, goodbye()).value("id").toString().isEmpty());

        Target t;
        QVERIFY(newTarget(QStringLiteral("kicked"), &t));
        {
            ProtocolClient s1, s2;
            QVERIFY(loginAs(s1, t.name, t.pass) && loginAs(s2, t.name, t.pass));
            QCOMPARE(userAction(owner, QStringLiteral("kick"), t.id), QString());
            QCOMPARE(endedBy(s1), QStringLiteral("KICKED_BY_ADMIN"));
            QCOMPARE(endedBy(s2), QStringLiteral("KICKED_BY_ADMIN"));
        }
        // A kick is not leaving: no goodbye.
        QVERIFY2(reflexPostIn(owner, room_, 1500).isEmpty(), "a kick said goodbye");
        QList<QJsonObject> entries = logged(owner, QStringLiteral("member.kick"), t.id);
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().value("actor").toObject(), ownerActor());
        QVERIFY(detailsOf(entries.first()).isEmpty());

        // Offline: a client's kick still succeeds and is audited.
        QCOMPARE(userAction(owner, QStringLiteral("kick"), t.id), QString());
        QCOMPARE(logged(owner, QStringLiteral("member.kick"), t.id).size(), 2);

        // Offline: so does the console's, and it names the member only to the operator.
        QVERIFY(consoleLine(owner, QStringLiteral("/kick ") + t.name));
        QVERIFY(server_.serverOutput().contains(QStringLiteral("[INFO] Kicked a user (0 session(s))")));
        QVERIFY(server_.operatorSecrets().contains(QStringLiteral("[INFO] Kicked: ") + t.name));
        QCOMPARE(logged(owner, QStringLiteral("member.kick"), t.id).size(), 3);

        // Online: the console's kick ends every session.
        {
            ProtocolClient s3, s4;
            QVERIFY(loginAs(s3, t.name, t.pass) && loginAs(s4, t.name, t.pass));
            QVERIFY(consoleLine(owner, QStringLiteral("/kick ") + t.name));
            QCOMPARE(endedBy(s3), QStringLiteral("KICKED_BY_ADMIN"));
            QCOMPARE(endedBy(s4), QStringLiteral("KICKED_BY_ADMIN"));
        }
        QVERIFY(server_.serverOutput().contains(QStringLiteral("[INFO] Kicked a user (2 session(s))")));
        QVERIFY2(reflexPostIn(owner, room_, 1500).isEmpty(), "a console kick said goodbye");
        entries = logged(owner, QStringLiteral("member.kick"), t.id);
        QCOMPARE(entries.size(), 4);
        QCOMPARE(entries.first().value("actor").toObject(), consoleActor());
    }

    void aRoleChangeTellsTheTargetAndTheRosterWhoeverMakesIt() {
        REQUIRE_PINS();
        ProtocolClient owner;
        QVERIFY(ownerIn(owner));
        ReflexesGone gone{ *this, owner };
        const QString givenId = saveReflex(owner, roleTeller(QStringLiteral("Given"), QStringLiteral("role_given"))).value("id").toString();
        const QString takenId = saveReflex(owner, roleTeller(QStringLiteral("Taken"), QStringLiteral("role_taken"))).value("id").toString();
        QVERIFY(!givenId.isEmpty() && !takenId.isEmpty());

        Target t;
        QVERIFY(newTarget(QStringLiteral("roled"), &t));
        ProtocolClient ts, observer;
        QVERIFY(loginAs(ts, t.name, t.pass));
        QVERIFY(loginAs(observer, userB_, passB_));
        const QJsonObject role{ {"id", pinRole_}, {"name", "Pinned"} };
        const auto quiet = [&] {
            for (ProtocolClient* c : { &owner, &ts, &observer }) { c->collect(300); c->forget(); }
        };
        Frame f;

        // Given and taken from a client, then from the console; each audit entry is the newest of its kind.
        for (const bool console : { false, true }) {
            for (const bool give : { true, false }) {
                const QString action = give ? QStringLiteral("member.role_add") : QStringLiteral("member.role_remove");
                quiet();
                if (console) {
                    QVERIFY(consoleLine(owner, (give ? QStringLiteral("/promote ") : QStringLiteral("/demote ")) + t.name + QStringLiteral(" Pinned")));
                    QVERIFY(server_.serverOutput().contains(QStringLiteral("[INFO] ") + t.name
                                                            + (give ? QStringLiteral(" now has Pinned") : QStringLiteral(" no longer has Pinned"))));
                } else {
                    QCOMPARE(userAction(owner, give ? QStringLiteral("add_role") : QStringLiteral("remove_role"), t.id, pinRole_), QString());
                }

                // The target gets its tree; nobody else gets the role list or a tree.
                QVERIFY2(ts.await(Magic::ChannelStructure, &f, 5000), "the target's tree did not come");
                const QVector<Frame> seen = observer.collect(1500);
                QVERIFY(!any(seen, Magic::RoleList));
                QVERIFY(!any(seen, Magic::ChannelStructure));
                QVERIFY(rosterUntil(observer, [&] { return rosterRoleOf(observer, t.id, pinRole_) == give; }));

                const QList<QJsonObject> entries = logged(owner, action, t.id);
                QCOMPARE(entries.size(), console ? 2 : 1);
                QCOMPARE(entries.first().value("actor").toObject(), console ? consoleActor() : ownerActor());
                QCOMPARE(detailsOf(entries.first()), (QJsonObject{ {"role", role} }));
                QCOMPARE(reflexPostIn(owner, room_, 5000).value("reflex").toObject().value("id").toString(), give ? givenId : takenId);
            }
        }
    }

    void aRoleGivenByAReflexSetsNoRoleReflexOff() {
        REQUIRE_PINS();
        ProtocolClient owner;
        QVERIFY(ownerIn(owner));
        ReflexesGone gone{ *this, owner };
        const QJsonObject giver{ {"name", "Giver"}, {"persona", "Giver"}, {"trigger", QJsonObject{ {"kind", "member_join"} }},
                                 {"steps", QJsonArray{ QJsonObject{ {"kind", "give_role"}, {"role", pinRole_}, {"seconds", 0} } }} };
        const QString giverId = saveReflex(owner, giver).value("id").toString();
        QVERIFY(!giverId.isEmpty());
        QVERIFY(!saveReflex(owner, roleTeller(QStringLiteral("Given"), QStringLiteral("role_given"))).value("id").toString().isEmpty());
        owner.forget();

        Target x;
        QVERIFY(newTarget(QStringLiteral("joined"), &x));
        QVERIFY2(rosterUntil(owner, [&] { return rosterRoleOf(owner, x.id, pinRole_); }, 8000), "the reflex never gave the role");

        // The step tells no role reflex (a client and the console do), and is audited as its saver, naming the reflex.
        QVERIFY2(reflexPostIn(owner, room_, 2000).isEmpty(), "a role given by a reflex set a role reflex off");
        const QList<QJsonObject> entries = logged(owner, QStringLiteral("member.role_add"), x.id);
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().value("actor").toObject(), ownerActor());
        QCOMPARE(detailsOf(entries.first()),
                 (QJsonObject{ {"role", QJsonObject{ {"id", pinRole_}, {"name", "Pinned"} }}, {"reflex", QJsonObject{ {"id", giverId}, {"name", "Giver"} }} }));
    }

    void aModeratorDeleteAndASelfDeleteBothRefreshTheRoster() {
        REQUIRE_PINS();
        Target t1, t2, t3, t4;
        QVERIFY(newTarget(QStringLiteral("modgone"), &t1) && newTarget(QStringLiteral("quietgone"), &t2) && newTarget(QStringLiteral("selfgone"), &t3)
                && newTarget(QStringLiteral("tracegone"), &t4));
        ProtocolClient owner, observer;
        QVERIFY(ownerIn(owner));
        ReflexesGone gone{ *this, owner };
        QVERIFY(!saveReflex(owner, goodbye()).value("id").toString().isEmpty());
        QVERIFY(loginAs(observer, userB_, passB_));
        QCOMPARE(ask(observer, Magic::BlockSet, Magic::BlockSetResponse, { {"userId", t1.id}, {"blocked", true} }).status, quint8(0));

        // A moderator's delete of a member online twice: both sessions end, audited by the moderator, the goodbye said.
        {
            ProtocolClient s1, s2;
            const QString saved = inTwiceWithAReflex(owner, t1, s1, s2);
            QVERIFY(!saved.isEmpty());
            const int namedBefore = namedInMembersLog(owner, t1.id);
            QCOMPARE(userAction(owner, QStringLiteral("delete"), t1.id), QString());
            QCOMPARE(endedBy(s1), QStringLiteral("ACCOUNT_DELETED"));
            QCOMPARE(endedBy(s2), QStringLiteral("ACCOUNT_DELETED"));
            const QList<QJsonObject> entries = logged(owner, QStringLiteral("member.delete"), t1.id);
            QCOMPARE(entries.size(), 1);
            QCOMPARE(entries.first().value("actor").toObject(), ownerActor());
            QCOMPARE(entries.first().value("target").toObject(), (QJsonObject{ {"id", t1.id}, {"deleted", true} }));
            QVERIFY(detailsOf(entries.first()).isEmpty());
            QVERIFY2(!reflexPostIn(owner, room_, 5000).isEmpty(), "no goodbye for a moderator's delete");
            QTRY_COMPARE_WITH_TIMEOUT(pauseOf(owner, saved), QStringLiteral("SAVER_LEFT"), 5000);

            // Its earlier entries keep naming it, the delete's added.
            QVERIFY(namedBefore > 0);
            QCOMPARE(namedInMembersLog(owner, t1.id), namedBefore + 1);
        }

        // Others' blocks of the deleted account go with it.
        {
            ProtocolClient again;
            Frame f;
            QVERIFY(login(again, userB_, passB_, &f));
            QVERIFY2(!listsUser(f.payload.value("blocks").toArray(), t1.id), "a block of a deleted account stayed");
        }

        // A moderator's delete of a member offline still refreshes the roster.
        QVERIFY(rosterUntil(observer, [&] { return shownAs(observer, t2.id) == QLatin1String("active"); }));
        settle(observer);
        QCOMPARE(userAction(owner, QStringLiteral("delete"), t2.id), QString());
        QVERIFY2(rosterUntil(observer, [&] { return shownAs(observer, t2.id).isEmpty(); }), "a moderator's delete left the roster as it was");

        // A self delete from its only session: answered, the goodbye said, the roster refreshed as its connection closes.
        ProtocolClient s3;
        QVERIFY(loginAs(s3, t3.name, t3.pass));
        QVERIFY(rosterUntil(observer, [&] { return shownAs(observer, t3.id) == QLatin1String("active"); }));
        settle(observer);
        owner.forget();
        QCOMPARE(ask(s3, Magic::AccountDelete, Magic::AccountDeleteResponse, { {"current", t3.pass} }).status, quint8(0));
        QVERIFY(!any(s3.collect(500), Magic::Error));
        QVERIFY2(!reflexPostIn(owner, room_, 5000).isEmpty(), "no goodbye for a self delete");
        QVERIFY2(rosterUntil(observer, [&] { return shownAs(observer, t3.id).isEmpty(); }), "a self delete left the roster as it was");
        {
            ProtocolClient fresh;
            QVERIFY(freshRoster(fresh));
            QVERIFY(shownAs(fresh, t3.id).isEmpty());
        }

        const QList<QJsonObject> entries = logged(owner, QStringLiteral("member.self_delete"), t3.id);
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().value("actor").toObject(), (QJsonObject{ {"id", t3.id}, {"deleted", true} }));
        QCOMPARE(entries.first().value("target").toObject(), (QJsonObject{ {"id", t3.id}, {"deleted", true} }));

        // A self delete that leaves no trace: no goodbye, and no entry names the account any more.
        ProtocolClient s4;
        QVERIFY(loginAs(s4, t4.name, t4.pass));
        owner.forget();
        QCOMPARE(ask(s4, Magic::AccountDelete, Magic::AccountDeleteResponse, { {"current", t4.pass}, {"removeMetadata", true} }).status, quint8(0));
        QVERIFY2(reflexPostIn(owner, room_, 2000).isEmpty(), "a self delete without a trace said goodbye");
        QCOMPARE(namedInMembersLog(owner, t4.id), 0);
    }

    void anApoptosisEraseKeepsRolesAndOthersBlocksAndLeavesNoAuditOrGoodbye() {
        REQUIRE_PINS();
        ProtocolClient owner, observer;
        QVERIFY(ownerIn(owner));
        ReflexesGone gone{ *this, owner };
        QVERIFY(!saveReflex(owner, goodbye()).value("id").toString().isEmpty());

        Target t;
        QVERIFY(newTarget(QStringLiteral("erased"), &t));
        QVERIFY(setRole(owner, t.id, pinRole_, true));
        const QString code = sha256Hex(t.name + QStringLiteral(" code"));
        ProtocolClient s1;
        Frame f;
        QVERIFY(loginWith(s1, t.name, t.pass, { {"apoptosis", code}, {"apoptosisOwn", true} }, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("apoptosis").toObject().value("state").toString(), QStringLiteral("code"));
        s1.collect(300); s1.forget();

        // Each blocks the other.
        QCOMPARE(ask(s1, Magic::BlockSet, Magic::BlockSetResponse, { {"userId", idB_}, {"blocked", true} }).status, quint8(0));
        QVERIFY(loginAs(observer, userB_, passB_));
        QCOMPARE(ask(observer, Magic::BlockSet, Magic::BlockSetResponse, { {"userId", t.id}, {"blocked", true} }).status, quint8(0));
        auto unblock = qScopeGuard([&] { ask(observer, Magic::BlockSet, Magic::BlockSetResponse, { {"userId", t.id}, {"blocked", false} }); });

        QVERIFY(namedInMembersLog(owner, t.id) > 0);
        const QString newest = newestIn(owner, QStringLiteral("members"));
        QVERIFY(!newest.isEmpty());

        // The code where the password goes: the other session is revoked, as no other path ends it.
        owner.forget();
        ProtocolClient erasing;
        QVERIFY(loginWith(erasing, t.name, code, {}, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("localPurge").toInt(-1), 1);
        QCOMPARE(endedBy(s1), QStringLiteral("SESSION_REVOKED"));

        // No entry of its own, and the log forgets the account in the ones there were.
        QTRY_COMPARE_WITH_TIMEOUT(namedInMembersLog(owner, t.id), 0, 15000);
        QCOMPARE(newestIn(owner, QStringLiteral("members")), newest);
        QVERIFY2(reflexPostIn(owner, room_, 1500).isEmpty(), "an erase said goodbye");

        // Its roles stay; its own blocks go, others' blocks of it stay (a delete takes those too).
        ProtocolClient again;
        QVERIFY(loginWith(again, t.name, code, {}, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(f.payload.value("user").toObject().value("roles").toArray().contains(QJsonValue(pinRole_)));
        QVERIFY(!listsUser(f.payload.value("blocks").toArray(), idB_));
        ProtocolClient other;
        QVERIFY(login(other, userB_, passB_, &f));
        QVERIFY2(listsUser(f.payload.value("blocks").toArray(), t.id), "a block of an erased account went");
    }

    void aConsoleOwnerMoveTellsEveryoneAndIsAuditedAsTheConsole() {
        REQUIRE_PINS();
        Target t;
        QVERIFY(newTarget(QStringLiteral("heir"), &t));
        ProtocolClient owner, observer, ts;
        QVERIFY(ownerIn(owner));
        QVERIFY(loginAs(ts, t.name, t.pass));
        QVERIFY(loginAs(observer, userB_, passB_));
        observer.collect(500); observer.forget();
        ts.collect(300); ts.forget();
        // Console lines are the owner's: the heir moves it back.
        auto back = qScopeGuard([&] { consoleLine(ts, QStringLiteral("/owner admin")); });
        const QString ownerRole = QString::number(synapsys::model::kOwnerRoleId);
        Frame f;

        QVERIFY(consoleLine(owner, QStringLiteral("/owner ") + t.name));
        QVERIFY(server_.serverOutput().contains(QStringLiteral("[INFO] ") + t.name + QStringLiteral(" is now the owner")));
        QVERIFY2(observer.await(Magic::RoleList, &f, 5000), "the owner move sent no role list");
        QVERIFY2(observer.await(Magic::ChannelStructure, &f, 5000), "the owner move sent no tree to everyone");
        QVERIFY(ts.await(Magic::ChannelStructure, &f, 5000));
        QVERIFY(rosterUntil(observer, [&] { return rosterRoleOf(observer, t.id, ownerRole); }));

        QVERIFY(!consoleLine(owner, QStringLiteral("/owner admin")));
        QVERIFY(consoleLine(ts, QStringLiteral("/owner admin")));
        back.dismiss();
        ProtocolClient fresh;
        QVERIFY(loginOwner(fresh, &f));
        QVERIFY(f.payload.value("user").toObject().value("roles").toArray().contains(QJsonValue(ownerRole)));

        const QList<QJsonObject> moved = logged(fresh, QStringLiteral("member.owner"), t.id);
        QCOMPARE(moved.size(), 1);
        QCOMPARE(moved.first().value("actor").toObject(), consoleActor());
        QVERIFY(detailsOf(moved.first()).isEmpty());
        const QList<QJsonObject> movedBack = logged(fresh, QStringLiteral("member.owner"), ownerId_);
        QVERIFY(!movedBack.isEmpty());
        QCOMPARE(movedBack.first().value("actor").toObject(), consoleActor());
    }

    void aHubMemberOnALinkedServerLeavesWhenTheAccountGoes() {
        REQUIRE_PINS();
        ExtraServer b;
        QString why;
        QVERIFY2(b.start(linkedServerEnv(), &why), qPrintable(why));
        ProtocolClient adminA, adminB;
        QVERIFY(ownerIn(adminA));
        QVERIFY2(b.loginOwner(adminB, &why), qPrintable(why));
        adminB.collect(300);
        const QString hexA = fpOf(adminA.serverIdentityKey());
        const QString hexB = fpOf(adminB.serverIdentityKey());

        // Linked both ways; B hosts a hub A takes part in.
        const QString fpA = ownFingerprint(adminA);
        const QString fpB = ownFingerprint(adminB);
        QCOMPARE(ask(adminA, Magic::PlexusLinkAdd, Magic::PlexusLinkAddResponse,
                     { {"alias", "east"}, {"address", QStringLiteral("127.0.0.1:%1").arg(b.port())}, {"fingerprint", fpB} }).status, quint8(0));
        QCOMPARE(ask(adminB, Magic::PlexusLinkAdd, Magic::PlexusLinkAddResponse,
                     { {"alias", "west"}, {"address", QStringLiteral("127.0.0.1:%1").arg(server_.port())}, {"fingerprint", fpA} }).status, quint8(0));
        QVERIFY(waitUntil([&] { return linkState(adminA, QStringLiteral("east")) == QLatin1String("up")
                                       && linkState(adminB, QStringLiteral("west")) == QLatin1String("up"); }, 60000));
        Frame f = ask(adminB, Magic::HubNew, Magic::HubNewResponse, { {"name", "Commons"}, {"description", ""} });
        QCOMPARE(f.status, quint8(0));
        const QString hub = f.payload.value("hub").toString();
        QCOMPARE(ask(adminB, Magic::HubInvite, Magic::HubInviteResponse, { {"hub", hub}, {"alias", "west"} }).status, quint8(0));
        QVERIFY(waitUntil([&] {
            return ask(adminA, Magic::HubAdminFetch, Magic::HubAdminFetchResponse, {}).payload.value("invites").toArray().size() == 1;
        }, 30000));
        QCOMPARE(ask(adminA, Magic::HubAnswer, Magic::HubAnswerResponse, { {"hostFp", hexB}, {"hub", hub}, {"accept", true} }).status, quint8(0));
        QVERIFY(waitUntil([&] { return takingPart(adminB, hub, hexA) == QLatin1String("member"); }, 30000));

        // A watcher at the host, and five members of A in the hub; the last with an Apoptosis Code.
        DmSide sideA(server_.port(), [this](ProtocolClient& c) { return ownerIn(c); });
        DmSide sideB(b.port(), [&b](ProtocolClient& c) { return b.loginOwner(c, nullptr); });
        DmSide::Account watcher;
        ProtocolClient watcherC;
        QVERIFY(sideB.registerAccount(QStringLiteral("watcher"), &watcher));
        QVERIFY2(sideB.connect(watcherC, watcher, 0, &why), qPrintable(why));
        QVERIFY(joined(watcherC, QString(), hub));

        DmSide::Account leaver[5];
        ProtocolClient leaverC[5];
        const char* const prefixes[5] = { "handban", "consoleban", "modgone", "selfgone", "erased" };
        for (int i = 0; i < 5; ++i) QVERIFY(sideA.registerAccount(QLatin1String(prefixes[i]), &leaver[i]));
        const QString code = sha256Hex(leaver[4].user + QStringLiteral(" code"));
        {
            ProtocolClient first;
            QVERIFY(loginWith(first, leaver[4].user, leaver[4].pass, { {"apoptosis", code}, {"apoptosisOwn", true} }, &f));
            QCOMPARE(f.payload.value("apoptosis").toObject().value("state").toString(), QStringLiteral("code"));
        }
        for (int i = 0; i < 5; ++i) QVERIFY2(sideA.connect(leaverC[i], leaver[i], 0, &why), qPrintable(why));
        QVERIFY(waitUntil([&] { return !listed(leaverC[0], hub).isEmpty(); }, 30000));
        for (int i = 0; i < 5; ++i) QVERIFY2(joined(leaverC[i], hexB, hub), prefixes[i]);

        // Banned at home: the host's members hear "left" (the ban's own reason stops at the home server).
        QCOMPARE(userAction(adminA, QStringLiteral("ban"), leaver[0].userId), QString());
        QCOMPARE(leftWith(watcherC, hexA, leaver[0].userId), QStringLiteral("left"));
        QVERIFY(consoleLine(adminA, QStringLiteral("/ban ") + leaver[1].user));
        QCOMPARE(leftWith(watcherC, hexA, leaver[1].userId), QStringLiteral("left"));

        // Deleted by a moderator, by themselves, or erased by a code: "deleted".
        QCOMPARE(userAction(adminA, QStringLiteral("delete"), leaver[2].userId), QString());
        QCOMPARE(leftWith(watcherC, hexA, leaver[2].userId), QStringLiteral("deleted"));
        QCOMPARE(ask(leaverC[3], Magic::AccountDelete, Magic::AccountDeleteResponse, { {"current", leaver[3].pass} }).status, quint8(0));
        QCOMPARE(leftWith(watcherC, hexA, leaver[3].userId), QStringLiteral("deleted"));
        ProtocolClient erasing;
        QVERIFY(loginWith(erasing, leaver[4].user, code, {}, &f));
        QCOMPARE(f.payload.value("localPurge").toInt(-1), 1);
        QCOMPARE(leftWith(watcherC, hexA, leaver[4].userId), QStringLiteral("deleted"));
    }
};

QTEST_MAIN(TestProtocolMembers)
#include "tst_protocol_members.moc"
