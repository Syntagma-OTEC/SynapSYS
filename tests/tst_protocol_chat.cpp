/**
 * @file tst_protocol_chat.cpp
 * @brief Chat, pins and server settings, unread and lookups, edits and deletes, typing.
 *
 * One part of the protocol tests, against a real server of its own. See
 * support/ProtocolCase.h for what every part shares.
 */

#include "support/ProtocolCase.h"

/**
 * @class TestProtocolChat
 * @brief Chat, pins and server settings, unread and lookups, edits and deletes, typing.
 */
class TestProtocolChat : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolChat() : ProtocolCase(Setup::Channel) {}

private slots:
    // --- MAGIC_CHAT_SEND / MAGIC_CHAT_MESSAGE / MAGIC_CHANNEL_HISTORY ---

    void chatMessageReachesTheOtherClient() { ProtocolCase::chatMessageReachesTheOtherClient(); }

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
        // Copies the server never sealed are not served at all.
        QCOMPARE(movedText, QStringLiteral("absent"));
        QCOMPARE(forgedText, QStringLiteral("absent"));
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
        QCOMPARE(refused({ {"name", QStringLiteral("\u202e\u200b\u200b")} }), QStringLiteral("NAME_INVALID"));
        QCOMPARE(refused({ {"motd", QString(201, QLatin1Char('m'))} }), QStringLiteral("MOTD_TOO_LONG"));
        QCOMPARE(refused({ {"picture", "not a picture"} }), QStringLiteral("PICTURE_INVALID"));
        // A GIF goes only with the still frame shown before sign-in, and that frame is no GIF.
        QCOMPARE(refused({ {"picture", gif} }), QStringLiteral("PICTURE_INVALID"));
        QCOMPARE(refused({ {"picture", gif}, {"still", gif} }), QStringLiteral("PICTURE_INVALID"));
        b.collect(200);
        b.forget();

        // Cleaned, saved and told to everyone online: one line, nothing invisible.
        owner.send(MAGIC_SERVER_PROFILE_UPDATE, { {"name", QStringLiteral("  New \u202ename  ")}, {"motd", QStringLiteral("Hello\nthere")},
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

        // Before any login the picture comes with the first answer only; asked again, the rest comes, signed the same.
        ProtocolClient stranger;
        QString error;
        QVERIFY2(stranger.open(server_.port(), &error), qPrintable(error));
        QVERIFY(QByteArray::fromBase64(stranger.serverIconBase64().toLatin1()).startsWith("\x89PNG"));
        stranger.forget();
        stranger.send(MAGIC_SERVER_INFO_REQUEST, {});
        Frame again;
        QVERIFY2(stranger.await(MAGIC_SERVER_INFO, &again), "asked again before login, it was not answered");
        QVERIFY(again.payload.value("icon").toString().isEmpty());
        QCOMPARE(QByteArray::fromBase64(again.payload.value("identityKey").toString().toLatin1()), stranger.serverIdentityKey());
        QCOMPARE(again.payload.value("serverName").toString(), stranger.serverName());
        QCOMPARE(QByteArray::fromBase64(again.payload.value("signature").toString().toLatin1()), stranger.serverSignature());
        QVERIFY(stranger.connected());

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
        // Once a connection: asked again, it is not sent again.
        b.send(MAGIC_SERVER_PICTURE_REQUEST, { {"hash", hash} });
        QVERIFY(b.await(MAGIC_SERVER_PICTURE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ALREADY_SENT"));
        QVERIFY(!f.payload.contains("gif"));
        b.send(MAGIC_SERVER_PICTURE_REQUEST, { {"hash", QString(64, QLatin1Char('0'))} });
        QVERIFY(b.await(MAGIC_SERVER_PICTURE_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_FOUND"));

        // Only the message changed: the picture does not come with it.
        b.forget();
        owner.send(MAGIC_SERVER_PROFILE_UPDATE, { {"motd", QStringLiteral("Just words")} });
        QVERIFY(owner.await(MAGIC_SERVER_PROFILE_UPDATE_RESPONSE, &f));
        QVERIFY(b.await(MAGIC_SERVER_PROFILE_CHANGED, &f));
        QCOMPARE(f.payload.value("motd").toString(), QStringLiteral("Just words"));
        QVERIFY(!f.payload.contains("icon"));
        QCOMPARE(f.payload.value("animated").toString(), hash);

        // Taken away: no picture at all, still or moving.
        b.forget();
        owner.send(MAGIC_SERVER_PROFILE_UPDATE, { {"picture", QString()} });
        QVERIFY(owner.await(MAGIC_SERVER_PROFILE_UPDATE_RESPONSE, &f));
        QVERIFY(b.await(MAGIC_SERVER_PROFILE_CHANGED, &f));
        QVERIFY(f.payload.contains("icon"));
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
};

QTEST_MAIN(TestProtocolChat)
#include "tst_protocol_chat.moc"
