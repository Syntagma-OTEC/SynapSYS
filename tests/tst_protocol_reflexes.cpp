/**
 * @file tst_protocol_reflexes.cpp
 * @brief Time-outs, slow mode, channel locks and the invite pause; reflexes and their commands.
 *
 * One part of the protocol tests, against a real server of its own. See
 * support/ProtocolCase.h for what every part shares.
 */

#include "support/ProtocolCase.h"

/**
 * @class TestProtocolReflexes
 * @brief Time-outs, slow mode, channel locks and the invite pause; reflexes and their commands.
 */
class TestProtocolReflexes : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolReflexes() : ProtocolCase(Setup::Message) {}

private slots:
    // --- Phase 11a: time-outs, slow mode, channel locks, the invite pause ---

    /**
     * @brief Sends a message and says what became of it.
     * @return "OK" when the sender heard it back, the error code when refused, empty when nothing came.
     */
    static QString trySend(ProtocolClient& c, const QString& channel, const QString& text, int* retryAfter = nullptr) {
        c.forget();
        c.send(Magic::ChatSend, { {"content", text}, {"channelId", channel} });
        for (const Frame& fr : c.collect(1500)) {
            if (fr.magic == Magic::Error) {
                if (retryAfter) *retryAfter = fr.payload.value("retryAfterSeconds").toInt();
                return fr.payload.value("error").toString();
            }
            if (fr.magic == Magic::ChatMessage && fr.payload.value("message").toObject().value("channelId").toString() == channel)
                return QStringLiteral("OK");
        }
        return {};
    }

    /** @brief One user management action as @p c; @return the error code, empty on success. */
    static QString userAction(ProtocolClient& c, const QJsonObject& body) {
        c.forget();
        c.send(Magic::UserMgmtAction, body);
        Frame f;
        if (!c.await(Magic::UserMgmtActionResponse, &f)) return QStringLiteral("NO_ANSWER");
        return f.status == 0 ? QString() : f.payload.value("error").toString();
    }

    /** @brief A channel batch's error code, empty on success. */
    static QString batchError(ProtocolClient& c, const QJsonArray& ops) {
        Frame f;
        if (!channelBatch(c, ops, &f)) return QStringLiteral("NO_ANSWER");
        return f.payload.value("success").toBool() ? QString() : f.payload.value("error").toString();
    }

    /** @brief The newest tree in what @p c was sent within @p ms, or an empty frame. */
    static Frame newestTree(ProtocolClient& c, int ms) {
        Frame tree;
        for (const Frame& fr : c.collect(ms))
            if (fr.magic == Magic::ChannelStructure) tree = fr;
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
            owner.send(Magic::ChatSend, { {"content", QStringLiteral("react to me")}, {"channelId", room} });
            Frame heard;
            return owner.await(Magic::ChatMessage, &heard) ? heard.payload.value("message").toObject().value("id").toString() : QString();
        }();
        QVERIFY(!ownerMessage.isEmpty());
        m.forget();
        m.send(Magic::ReactionSet, { {"messageId", ownerMessage}, {"key", QStringLiteral("\U0001F44D")}, {"on", true} });
        QVERIFY(m.await(Magic::ReactionSetResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TIMED_OUT"));

        m.send(Magic::ThreadCreate, { {"channelId", room}, {"name", QStringLiteral("muted thread")} });
        QVERIFY(m.await(Magic::ThreadCreateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TIMED_OUT"));

        m.send(Magic::Update, { {"username", mName}, {"bio", QStringLiteral("buy my stuff")} });
        QVERIFY(m.await(Magic::UpdateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TIMED_OUT"));

        // A request goes from a named device to a listed one (protocol 54): both are named first.
        rememberDmAccount(ownerId, QStringLiteral("admin"), ownerPass_);
        rememberDmAccount(mId, mName, mPass);
        ProtocolClient ownerDevice;
        QVERIFY(loginOwner(ownerDevice, &f));
        QVERIFY2(bindDevice(ownerDevice, ownerId, 0, &why), qPrintable(why));
        QVERIFY2(bindDevice(m, mId, 0, &why), qPrintable(why));
        m.forget();
        m.send(Magic::DmRequest, dmRequest(ownerId, ownerDevice.deviceId, false));
        QVERIFY(m.await(Magic::Error, &f));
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
        owner.send(Magic::ChatSend, { {"content", QStringLiteral("react to me")}, {"channelId", room} });
        QVERIFY(owner.await(Magic::ChatMessage, &f));
        const QString ownerMessage = f.payload.value("message").toObject().value("id").toString();
        m.forget();
        m.send(Magic::ReactionSet, { {"messageId", ownerMessage}, {"key", QStringLiteral("\U0001F44D")}, {"on", true} });
        QVERIFY(m.await(Magic::ReactionSetResponse, &f));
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
                if (fr.magic == Magic::ChannelStructure && (permsIn(fr, room) & SendMessages) && !channelIn(fr, room).contains("lock"))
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
            c.send(Magic::InvitePause, body);
            return c.await(Magic::InvitePauseResponse, answer);
        };

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("nopause"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        QVERIFY(pause(m, { {"action", "pause"}, {"minutes", 15} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        m.send(Magic::InvitePauseGet, QJsonObject{});
        QVERIFY(m.await(Magic::InvitePauseGetResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        QVERIFY(pause(owner, { {"action", "pause"}, {"minutes", 24 * 60 + 1} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_DURATION"));
        QVERIFY(pause(owner, { {"action", "pause"}, {"minutes", QStringLiteral("5")} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_DURATION"));
        // Huge, negative and fractional numbers too: 2^32 + 15 is not 15 minutes.
        for (const double wrong : { 1e10, -1.0, 1.5, 4294967311.0 }) {
            QVERIFY(pause(owner, { {"action", "pause"}, {"minutes", wrong} }, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_DURATION"));
        }
        QVERIFY(pause(owner, { {"action", "stop"} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QVERIFY(pause(owner, { {"action", "resume"} }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_PAUSED"));

        owner.send(Magic::InviteCreate, { {"hours", 1} });
        QVERIFY(owner.await(Magic::InviteCreateResponse, &f));
        const QString invite = f.payload.value("code").toString();
        QVERIFY(!invite.isEmpty());

        QVERIFY(pause(owner, { {"action", "pause"}, {"minutes", 0} }, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(f.payload.value("paused").toBool());
        QVERIFY(f.payload.value("indefinite").toBool());
        Frame changed;
        QVERIFY2(owner.await(Magic::InvitePauseChanged, &changed), "the pause was not sent to whoever sees the Invites page");
        QVERIFY(changed.payload.value("paused").toBool());

        // Refused before the invite is looked at: it is not spent.
        const QString name = QStringLiteral("paused%1").arg(QDateTime::currentMSecsSinceEpoch());
        const QString pass = sha256Hex(name + QStringLiteral(" password"));
        {
            ProtocolClient c;
            QString error;
            QVERIFY(c.open(server_.port(), &error));
            c.send(Magic::Register, registration(name, pass, invite));
            QVERIFY(c.await(Magic::RegisterResponse, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVITES_PAUSED"));
        }

        owner.send(Magic::InvitePauseGet, QJsonObject{});
        QVERIFY(owner.await(Magic::InvitePauseGetResponse, &f));
        QVERIFY(f.payload.value("paused").toBool());

        QVERIFY(pause(owner, { {"action", "resume"} }, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(!f.payload.value("paused").toBool());
        {
            ProtocolClient c;
            QString error;
            QVERIFY(c.open(server_.port(), &error));
            c.send(Magic::Register, registration(name, pass, invite));
            QVERIFY(c.await(Magic::RegisterResponse, &f));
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
        QCOMPARE(reflexAsk(m, Magic::ReflexList, Magic::ReflexListResponse, {}, &status).value("error").toString(), QStringLiteral("FORBIDDEN"));
        QCOMPARE(saveReflex(m, greeting(QStringLiteral("Sneaky"), room, QStringLiteral("hi"))).value("error").toString(),
                 QStringLiteral("FORBIDDEN"));

        const QJsonObject list = reflexAsk(owner, Magic::ReflexList, Magic::ReflexListResponse, {}, &status);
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
        QCOMPARE(reflexAsk(owner, Magic::ReflexGet, Magic::ReflexGetResponse, { {"id", "123"} }).value("error").toString(),
                 QStringLiteral("NOT_FOUND"));
        QCOMPARE(reflexAsk(owner, Magic::ReflexEnable, Magic::ReflexEnableResponse, { {"id", "123"}, {"enabled", true} })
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
        QVERIFY(owner.await(Magic::ReflexChanged, &changed));
        const QJsonObject summary = reflexIn(changed.payload.value("reflexes").toArray(), id);
        QCOMPARE(summary.value("persona").toString(), QStringLiteral("Welcome"));
        QVERIFY(summary.value("enabled").toBool());
        QCOMPARE(summary.value("steps").toArray().at(0).toObject().value("channel").toString(), room);
        QVERIFY(!summary.value("steps").toArray().at(0).toObject().contains("text"));
        const QString picture = summary.value("picture").toString();
        QCOMPARE(picture.size(), 64);

        const QJsonObject got = reflexAsk(owner, Magic::ReflexGet, Magic::ReflexGetResponse, { {"id", id} });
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
        owner.send(Magic::AvatarRequest, { {"hashes", QJsonArray{ picture }} });
        QVERIFY(owner.await(Magic::AvatarResponse, &f));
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
        reflexAsk(owner, Magic::ReflexEnable, Magic::ReflexEnableResponse, { {"id", id}, {"enabled", false} }, &status);
        QCOMPARE(status, quint8(0));
        QString xName, xPass, xId;
        owner.forget();
        QVERIFY(registerThrowaway(QStringLiteral("unseen"), &xName, &xPass, &xId));
        QVERIFY2(reflexPostIn(owner, room, 1500).isEmpty(), "a reflex switched off still ran");

        reflexAsk(owner, Magic::ReflexEnable, Magic::ReflexEnableResponse, { {"id", id}, {"enabled", true} });
        reflexAsk(owner, Magic::ReflexPauseAll, Magic::ReflexPauseAllResponse, { {"paused", true} }, &status);
        QCOMPARE(status, quint8(0));
        QVERIFY(reflexAsk(owner, Magic::ReflexList, Magic::ReflexListResponse, {}).value("pausedAll").toBool());
        owner.forget();
        QVERIFY(registerThrowaway(QStringLiteral("unseen"), &xName, &xPass, &xId));
        QVERIFY2(reflexPostIn(owner, room, 1500).isEmpty(), "a reflex ran with every reflex paused");
        reflexAsk(owner, Magic::ReflexPauseAll, Magic::ReflexPauseAllResponse, { {"paused", false} });

        // Deleted, it is gone, and its posts keep its name.
        reflexAsk(owner, Magic::ReflexDelete, Magic::ReflexDeleteResponse, { {"id", id} }, &status);
        QCOMPARE(status, quint8(0));
        QCOMPARE(reflexAsk(owner, Magic::ReflexGet, Magic::ReflexGetResponse, { {"id", id} }).value("error").toString(),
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
        owner.send(Magic::AttachRelease, { {"attachmentId", picture} });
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
        reflexAsk(owner, Magic::ReflexDelete, Magic::ReflexDeleteResponse, { {"id", id} }, &status);
        QCOMPARE(status, quint8(0));
        QCOMPARE(fetchBlob(member, picture, &error), blob);

        // The post deleted, nothing keeps it: gone, for its uploader too.
        owner.send(Magic::MsgDelete, { {"messageId", post.value("id").toString()}, {"channelId", room} });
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
        QVERIFY2(owner.await(Magic::ReflexNotice, &notice), "nobody was told the reflex paused");
        QCOMPARE(notice.payload.value("id").toString(), a);
        QCOMPARE(notice.payload.value("reason").toString(), QStringLiteral("SAVER_LOST"));
        QCOMPARE(notice.payload.value("args").toObject().value("permission").toString(), QStringLiteral("manage_reflexes"));
        QJsonObject listed = reflexIn(reflexAsk(owner, Magic::ReflexList, Magic::ReflexListResponse, {}).value("reflexes").toArray(), a);
        QCOMPARE(listed.value("pause").toObject().value("reason").toString(), QStringLiteral("SAVER_LOST"));
        QVERIFY(!rosterEntryOf(owner, yId).value("roles").toArray().contains(QJsonValue(marked)));

        // Saved again, by someone who may: it acts as them, and runs.
        const QJsonObject definition = reflexAsk(owner, Magic::ReflexGet, Magic::ReflexGetResponse, { {"id", a} }).value("definition").toObject();
        QCOMPARE(saveReflex(owner, definition, true, a).value("id").toString(), a);
        listed = reflexIn(reflexAsk(owner, Magic::ReflexList, Magic::ReflexListResponse, {}).value("reflexes").toArray(), a);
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
            x.send(Magic::AccountDelete, { {"current", xPass}, {"removeMessages", false}, {"removeMetadata", false} });
            QVERIFY(x.await(Magic::AccountDeleteResponse, &f));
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
            z.send(Magic::AccountDelete, { {"current", zPass}, {"removeMessages", false}, {"removeMetadata", true} });
            QVERIFY(z.await(Magic::AccountDeleteResponse, &f));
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

        // A channel they cannot see answers as missing before the command's channel list is looked at.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "set_permissions"}, {"id", elsewhere}, {"kind", "channel"},
            {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} } }, &f));
        m.collect(400); m.forget();
        QCOMPARE(useCommand(m, elsewhere, QStringLiteral("hug"), { {"who", ownerId_} }).value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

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
        QVERIFY2(m.await(Magic::ReflexEphemeral, &ephemeral), "the private answer never came");
        QCOMPARE(ephemeral.payload.value("channelId").toString(), room);
        QVERIFY(ephemeral.payload.value("text").toString().startsWith(QStringLiteral("Hugged ")));
        QCOMPARE(ephemeral.payload.value("reflex").toObject().value("name").toString(), QStringLiteral("Hugger"));
        QCOMPARE(ephemeral.payload.value("invocation").toObject().value("name").toString(), QStringLiteral("/hug"));
        bool ownerSawIt = false;
        for (const Frame& fr : owner.collect(500)) ownerSawIt |= fr.magic == Magic::ReflexEphemeral;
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
        const QJsonObject saved = reflexAsk(owner, Magic::ReflexSave, Magic::ReflexSaveResponse, body);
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
        QVERIFY(m.await(Magic::ReflexEphemeral, &ephemeral));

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
        const QJsonObject actions = reflexAsk(m, Magic::ReflexActions, Magic::ReflexActionsResponse, {});
        QCOMPARE(actions.value("messages").toArray().size(), 1);
        QCOMPARE(actions.value("messages").toArray().at(0).toObject().value("label").toString(), QStringLiteral("Report"));
        QCOMPARE(actions.value("members").toArray().size(), 1);

        // The owner says something; the member reports it.
        owner.forget();
        const std::string said = NCCrypt(key).msgEncrypt("Read **this** <@everyone>");
        owner.send(Magic::ChatSend, { {"content", QString::fromStdString(said)}, {"channelId", room} });
        QVERIFY(owner.await(Magic::ChatMessage, &f));
        const QString messageId = f.payload.value("message").toObject().value("id").toString();
        QVERIFY(!messageId.isEmpty());
        owner.collect(300); owner.forget();
        m.collect(300); m.forget();

        const auto act = [&](const QJsonObject& body) {
            quint8 st = 1;
            const QJsonObject a = reflexAsk(m, Magic::ReflexAction, Magic::ReflexActionResponse, body, &st);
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
        QVERIFY(m.await(Magic::ReflexEphemeral, &ephemeral));
        QCOMPARE(ephemeral.payload.value("channelId").toString(), room);

        // On a member.
        owner.forget();
        QCOMPARE(act({ {"id", greetId}, {"userId", ownerId_} }), QStringLiteral("ok"));
        const QJsonObject waved = reflexPostIn(owner, room, 5000);
        QVERIFY(!waved.isEmpty());
        QCOMPARE(QString::fromStdString(NCCrypt(key).msgDecrypt(waved.value("content").toString().toStdString())),
                 QStringLiteral("%1 waves at <@%2>").arg(mName, ownerId_));
    }

    // A run kept as servers before 1.0 first kept them (owner, time and data, no shape): the server does not start on it.
    void rowsOfTheFirstReflexShapeStopTheServer() {
        REQUIRE_SERVER();
        if (server_.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");
        QCOMPARE(server_.mongoEval("d.reflex_runs.insertOne({_id: NumberLong('7'), owner: NumberLong('1'), at: NumberLong('1'), data: '{}'}); print('ok')"),
                 QStringLiteral("ok"));
        QString why;
        QVERIFY(!server_.restart(&why));
        QVERIFY2(why.contains(QLatin1String("reflex rows in a shape from before 1.0")), qPrintable(why.right(1500)));

        // Brought up to date (here: gone), it starts as before.
        QCOMPARE(server_.mongoEval("d.reflex_runs.deleteOne({_id: NumberLong('7')}); print('ok')"), QStringLiteral("ok"));
        QVERIFY2(server_.restart(&why), qPrintable(why));
        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QCOMPARE(f.status, quint8(0));
    }
};

QTEST_MAIN(TestProtocolReflexes)
#include "tst_protocol_reflexes.moc"
