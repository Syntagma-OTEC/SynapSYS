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
    // --- Magic::ChatSend / Magic::ChatMessage / Magic::ChannelHistory ---

    void chatMessageReachesTheOtherClient() { ProtocolCase::chatMessageReachesTheOtherClient(); }

    // --- Magic::PinSet / Magic::PinList / Magic::Settings* ---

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
        a.send(Magic::ChannelHistory, { {"channelId", channelId_} });
        QVERIFY(a.await(Magic::ChannelHistory, &f));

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
            a.send(Magic::ChatSend, { {"content", QStringLiteral("pin me %1").arg(i)}, {"channelId", channelId_} });
            QVERIFY(b.await(Magic::ChatMessage, &f));
            ids << f.payload.value("message").toObject().value("id").toString();
        }

        a.collect(300); a.forget();

        // Not everyone may pin; and a request has to say what it means.
        a.send(Magic::PinSet, { {"messageId", ids[0]}, {"pinned", true} });
        QVERIFY(a.await(Magic::PinSetResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(Magic::PinSet, { {"messageId", QStringLiteral("abc")}, {"pinned", true} });
        QVERIFY(owner.await(Magic::PinSetResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        owner.send(Magic::PinSet, { {"messageId", ids[0]}, {"pinned", QStringLiteral("yes")} });
        QVERIFY(owner.await(Magic::PinSetResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        owner.send(Magic::PinSet, { {"messageId", QStringLiteral("999999999999")}, {"pinned", true} });
        QVERIFY(owner.await(Magic::PinSetResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MESSAGE_NOT_FOUND"));

        owner.send(Magic::PinSet, { {"messageId", ids[0]}, {"pinned", true} });
        QVERIFY(owner.await(Magic::PinSetResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        QVERIFY2(b.await(Magic::PinBroadcast, &f), "the pin was not told to the channel");
        QCOMPARE(f.payload.value("messageId").toString(), ids[0]);
        QVERIFY(f.payload.value("pinned").toBool());
        QCOMPARE(f.payload.value("pinnedBy").toString(), ownerId);

        QVERIFY2(b.await(Magic::ChatMessage, &f), "no notice of the pin");
        const QJsonObject notice = f.payload.value("message").toObject();
        QCOMPARE(notice.value("kind").toString(), QStringLiteral("pin"));
        QCOMPARE(notice.value("target").toString(), ids[0]);
        QCOMPARE(notice.value("content").toString(), QString());

        const QString noticeId = notice.value("id").toString();

        owner.send(Magic::PinSet, { {"messageId", ids[1]}, {"pinned", true} });
        QVERIFY(owner.await(Magic::PinSetResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        owner.send(Magic::PinSet, { {"messageId", ids[2]}, {"pinned", true} });
        QVERIFY(owner.await(Magic::PinSetResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        // A notice is nobody's message to pin.
        owner.send(Magic::PinSet, { {"messageId", noticeId}, {"pinned", true} });
        QVERIFY(owner.await(Magic::PinSetResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MESSAGE_NOT_FOUND"));
        b.collect(800); b.forget();

        // Pinning what is pinned changes nothing, and tells nobody.
        owner.send(Magic::PinSet, { {"messageId", ids[0]}, {"pinned", true} });
        QVERIFY(owner.await(Magic::PinSetResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        for (const Frame& fr : b.collect(800)) {
            QVERIFY2(fr.magic != Magic::PinBroadcast, "an unchanged pin was told to the channel");
            QVERIFY2(fr.magic != Magic::ChatMessage, "an unchanged pin wrote a notice");
        }

        // Listed a page at a time, newest pin first, and carried by the messages themselves.
        b.send(Magic::PinList, { {"channelId", channelId_} });
        QVERIFY(b.await(Magic::PinListResponse, &f));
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
        b.send(Magic::PinList, { {"channelId", channelId_}, {"beforeAt", pins.at(0).toObject().value("pinnedAt").toString()},
                                 {"beforeId", ids[2]} });
        QVERIFY(b.await(Magic::PinListResponse, &f));
        QCOMPARE(f.payload.value("messages").toArray().size(), 2);
        QCOMPARE(f.payload.value("messages").toArray().at(0).toObject().value("id").toString(), ids[1]);
        QVERIFY(!f.payload.value("first").toBool());
        QVERIFY(!f.payload.contains("total"));

        // A cursor is both halves, well formed, or nothing.
        for (const QJsonObject& bad : { QJsonObject{ {"channelId", channelId_}, {"beforeAt", "yesterday"}, {"beforeId", ids[2]} },
                                        QJsonObject{ {"channelId", channelId_}, {"beforeAt", pins.at(0).toObject().value("pinnedAt").toString()} },
                                        QJsonObject{ {"channelId", channelId_}, {"beforeId", ids[2]} } }) {
            b.send(Magic::PinList, bad);
            QVERIFY(b.await(Magic::PinListResponse, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        }

        b.send(Magic::ChannelHistory, { {"channelId", channelId_} });
        QVERIFY(b.await(Magic::ChannelHistory, &f));

        bool sawPinned = false, sawNotice = false;
        for (const QJsonValue& v : f.payload.value("messages").toArray()) {
            const QJsonObject m = v.toObject();
            if (m.value("id").toString() == ids[0]) sawPinned = m.contains("pinnedAt");
            if (m.value("id").toString() == noticeId) sawNotice = m.value("kind").toString() == QLatin1String("pin");
        }
        QVERIFY2(sawPinned, "history did not say the message is pinned");
        QVERIFY2(sawNotice, "history did not keep the notice");

        // The notice has no text for its author to give it.
        owner.send(Magic::MsgEdit, { {"messageId", noticeId}, {"channelId", channelId_}, {"content", QStringLiteral("now with words")} });
        QVERIFY(owner.await(Magic::MsgEdit, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("EDIT_FAILED"));

        // Unpinned: told. Deleted: the pin and its notice go with it.
        owner.send(Magic::PinSet, { {"messageId", ids[1]}, {"pinned", false} });
        QVERIFY(owner.await(Magic::PinSetResponse, &f));

        QVERIFY(b.await(Magic::PinBroadcast, &f));
        QCOMPARE(f.payload.value("messageId").toString(), ids[1]);
        QVERIFY(!f.payload.value("pinned").toBool());

        b.collect(500); b.forget();
        owner.send(Magic::PinSet, { {"messageId", ids[2]}, {"pinned", false} });
        QVERIFY(owner.await(Magic::PinSetResponse, &f));

        b.collect(500); b.forget();
        a.send(Magic::MsgDelete, { {"messageId", ids[0]}, {"channelId", channelId_} });
        QSet<QString> gone;
        for (const Frame& fr : b.collect(1500))
            if (fr.magic == Magic::MsgDeleteBroadcast) gone.insert(fr.payload.value("messageId").toString());
        QVERIFY2(gone.contains(ids[0]), "the deletion was not told");
        QVERIFY2(gone.contains(noticeId), "the notice of a deleted message stayed");

        b.send(Magic::PinList, { {"channelId", channelId_} });
        QVERIFY(b.await(Magic::PinListResponse, &f));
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
        a.send(Magic::SettingsRequest, {});
        QVERIFY(a.await(Magic::SettingsResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(Magic::SettingsUpdate, { {"name", "maxStickers"}, {"value", 3} });
        QVERIFY(a.await(Magic::SettingsUpdateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        owner.send(Magic::SettingsRequest, {});
        QVERIFY(owner.await(Magic::SettingsResponse, &f));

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
                                        QJsonObject{ {"name", "maxStickers"}, {"value", 1e12} },
                                        QJsonObject{ {"name", "maxStickers"}, {"value", -1e12} },
                                        QJsonObject{ {"name", "maxStickers"}, {"value", 4294967303.0} },
                                        QJsonObject{ {"name", "maxPinsPerChannel"}, {"value", 5} },
                                        QJsonObject{ {"name", "noSuchSetting"}, {"value", 5} },
                                        QJsonObject{} }) {
            owner.send(Magic::SettingsUpdate, bad);
            QVERIFY(owner.await(Magic::SettingsUpdateResponse, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        }

        // Kept in the database, so a value set from the app outlives the session that set it.
        owner.send(Magic::SettingsUpdate, { {"name", "maxStickers"}, {"value", 7} });
        QVERIFY(owner.await(Magic::SettingsUpdateResponse, &f));

        QString why;
        const auto rows = server_.query(QStringLiteral("SELECT value FROM server_settings WHERE name = 'maxStickers'"), &why);
        QVERIFY2(rows.size() == 1, qPrintable(why));
        QCOMPARE(rows.first().at(0).toString(), QStringLiteral("7"));

        ProtocolClient again;
        QVERIFY(login(again, userB_, passB_, &f));
        QCOMPARE(f.payload.value("limits").toObject().value("maxStickers").toInt(), 7);

        owner.send(Magic::SettingsUpdate, { {"name", "maxStickers"}, {"value", 30} });
        QVERIFY(owner.await(Magic::SettingsUpdateResponse, &f));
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
        a.send(Magic::ServerProfileUpdate, { {"name", "Taken over"} });
        QVERIFY(a.await(Magic::ServerProfileUpdateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        const auto refused = [&](const QJsonObject& body) {
            owner.send(Magic::ServerProfileUpdate, body);
            Frame answer;
            return owner.await(Magic::ServerProfileUpdateResponse, &answer) ? answer.payload.value("error").toString() : QStringLiteral("NO ANSWER");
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
        owner.send(Magic::ServerProfileUpdate, { {"name", QStringLiteral("  New \u202ename  ")}, {"motd", QStringLiteral("Hello\nthere")},
                                                  {"picture", png} });
        QVERIFY(owner.await(Magic::ServerProfileUpdateResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(b.await(Magic::ServerProfileChanged, &f));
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
        stranger.send(Magic::ServerInfoRequest, {});
        Frame again;
        QVERIFY2(stranger.await(Magic::ServerInfo, &again), "asked again before login, it was not answered");
        QVERIFY(again.payload.value("icon").toString().isEmpty());
        QCOMPARE(QByteArray::fromBase64(again.payload.value("identityKey").toString().toLatin1()), stranger.serverIdentityKey());
        QCOMPARE(again.payload.value("serverName").toString(), stranger.serverName());
        QCOMPARE(QByteArray::fromBase64(again.payload.value("signature").toString().toLatin1()), stranger.serverSignature());
        QVERIFY(stranger.connected());

        // An animated picture: its still frame for everyone, the GIF itself by its hash, to those signed in.
        b.forget();
        owner.send(Magic::ServerProfileUpdate, { {"picture", gif}, {"still", png} });
        QVERIFY(owner.await(Magic::ServerProfileUpdateResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(b.await(Magic::ServerProfileChanged, &f));
        const QString hash = f.payload.value("animated").toString();
        QCOMPARE(hash.size(), 64);
        b.send(Magic::ServerPictureRequest, { {"hash", hash} });
        QVERIFY(b.await(Magic::ServerPictureResponse, &f));
        QVERIFY(QByteArray::fromBase64(f.payload.value("gif").toString().toLatin1()).startsWith("GIF89a"));
        // Once a connection: asked again, it is not sent again.
        b.send(Magic::ServerPictureRequest, { {"hash", hash} });
        QVERIFY(b.await(Magic::ServerPictureResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ALREADY_SENT"));
        QVERIFY(!f.payload.contains("gif"));
        b.send(Magic::ServerPictureRequest, { {"hash", QString(64, QLatin1Char('0'))} });
        QVERIFY(b.await(Magic::ServerPictureResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_FOUND"));

        // Only the message changed: the picture does not come with it.
        b.forget();
        owner.send(Magic::ServerProfileUpdate, { {"motd", QStringLiteral("Just words")} });
        QVERIFY(owner.await(Magic::ServerProfileUpdateResponse, &f));
        QVERIFY(b.await(Magic::ServerProfileChanged, &f));
        QCOMPARE(f.payload.value("motd").toString(), QStringLiteral("Just words"));
        QVERIFY(!f.payload.contains("icon"));
        QCOMPARE(f.payload.value("animated").toString(), hash);

        // Taken away: no picture at all, still or moving.
        b.forget();
        owner.send(Magic::ServerProfileUpdate, { {"picture", QString()} });
        QVERIFY(owner.await(Magic::ServerProfileUpdateResponse, &f));
        QVERIFY(b.await(Magic::ServerProfileChanged, &f));
        QVERIFY(f.payload.contains("icon"));
        QVERIFY(f.payload.value("icon").toString().isEmpty());
        QVERIFY(f.payload.value("animated").toString().isEmpty());

        // In the audit log as the owner's.
        owner.send(Magic::AuditLogRequest, { {"action", "settings.server_profile"} });
        QVERIFY(owner.await(Magic::AuditLogResponse, &f));
        QVERIFY(!f.payload.value("entries").toArray().isEmpty());

        // As it was, for the cases after this one.
        owner.send(Magic::ServerProfileUpdate, { {"name", "TestServer"}, {"motd", "Welcome!"} });
        QVERIFY(owner.await(Magic::ServerProfileUpdateResponse, &f));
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

        a.send(Magic::ChatSend, { {"content", QStringLiteral("members only")}, {"channelId", channelId_} });
        Frame relayed;
        QVERIFY(b.await(Magic::ChatMessage, &relayed));

        a.send(Magic::TypingStart, { {"channelId", channelId_} });

        const auto frames = stranger.collect(1500);
        for (const Frame& f : frames)
            QVERIFY2(false, qPrintable(QStringLiteral("a connection that never logged in received magic 0x%1")
                                           .arg(quint32(f.magic), 8, 16, QLatin1Char('0'))));
    }

    void channelHistoryReturnsWhatWasSent() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(400); client.forget();

        client.send(Magic::ChannelHistory, { {"channelId", channelId_}, {"limit", 50} });

        Frame f;
        QVERIFY(client.await(Magic::ChannelHistory, &f));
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
            a.send(Magic::ChatSend, { {"content", QStringLiteral("order %1").arg(i)}, {"channelId", channelId_} });
            Frame relayed;
            QVERIFY(b.await(Magic::ChatMessage, &relayed));
            ids << relayed.payload.value("message").toObject().value("id").toString();
        }

        // The page nearest the cursor, oldest first: not the channel's first messages.
        a.send(Magic::ChannelHistory, { {"channelId", channelId_}, {"limit", 2} });
        Frame latest;
        QVERIFY(a.await(Magic::ChannelHistory, &latest));
        const QJsonArray page = latest.payload.value("messages").toArray();
        QCOMPARE(page.size(), 2);
        QCOMPARE(page.at(0).toObject().value("id").toString(), ids.at(1));
        QCOMPARE(page.at(1).toObject().value("id").toString(), ids.at(2));

        a.send(Magic::ChannelHistory, { {"channelId", channelId_}, {"limit", 2}, {"before", ids.at(2)} });
        Frame older;
        QVERIFY(a.await(Magic::ChannelHistory, &older));
        const QJsonArray olderPage = older.payload.value("messages").toArray();
        QCOMPARE(olderPage.size(), 2);
        QCOMPARE(olderPage.at(1).toObject().value("id").toString(), ids.at(1));
    }

    // --- Magic::ChannelUnreadQuery / Magic::MsgLookup ---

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

        x.send(Magic::ChatSend, { {"content", QStringLiteral("said before the rename")}, {"channelId", channelId_} });
        QVERIFY(x.await(Magic::ChatMessage, &f));
        const QString said = f.payload.value("message").toObject().value("id").toString();

        // Renamed: history and the roster both say the new name straight away,
        // read from memory that the rename kept up.
        const QString renamed = name + QStringLiteral("_r");
        x.send(Magic::Update, { {"username", renamed} });
        QVERIFY(x.await(Magic::UpdateResponse, &f));
        QCOMPARE(f.status, quint8(0));

        watcher.collect(200); watcher.forget();
        watcher.send(Magic::ChannelHistory, { {"channelId", channelId_}, {"limit", 100} });
        QVERIFY(watcher.await(Magic::ChannelHistory, &f));
        QString shownAs;
        for (const QJsonValue& v : f.payload.value("messages").toArray())
            if (v.toObject().value("id").toString() == said) shownAs = v.toObject().value("username").toString();
        QCOMPARE(shownAs, renamed);
        QVERIFY(awaitRosterShowing(watcher, renamed, QStringLiteral("online")));

        // Deleted: it leaves the roster altogether.
        x.send(Magic::AccountDelete, { {"current", pass} });
        QVERIFY(x.await(Magic::AccountDeleteResponse, &f));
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
            c.send(Magic::ChannelHistory, { {"channelId", channelId_}, {"limit", 1} });
            if (i % 50 == 49)
                for (const Frame& fr : c.collect(50))
                    if (fr.magic == Magic::ChannelHistory && fr.payload.value("error").toString() == QLatin1String("RATE_LIMITED"))
                        refusal = fr.payload;
        }
        for (const Frame& fr : c.collect(1500))
            if (refusal.isEmpty() && fr.magic == Magic::ChannelHistory && fr.payload.value("error").toString() == QLatin1String("RATE_LIMITED"))
                refusal = fr.payload;
        QVERIFY2(!refusal.isEmpty(), "six hundred history pages at once were never refused");

        // It says which request it refuses, and how soon to ask again: the
        // next one back, not a window's worth.
        QCOMPARE(refusal.value("channelId").toString(), channelId_);
        const int wait = refusal.value("retryAfterSeconds").toInt();
        QVERIFY2(wait >= 1 && wait <= 2, qPrintable(QString::number(wait)));

        QTest::qWait(wait * 1000 + 300);
        c.forget();
        c.send(Magic::ChannelHistory, { {"channelId", channelId_}, {"limit", 1} });
        Frame f;
        QVERIFY(c.await(Magic::ChannelHistory, &f));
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
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t key = keyIn(tree, inner);

        QString why;
        ProtocolClient b;
        QVERIFY(login(b, userB_, passB_, &f));
        QVERIFY2(changeRole(idB_, QStringLiteral("Insiders"), true, &why), qPrintable(why));
        for (ProtocolClient* c : { &owner, &b }) { c->collect(600); c->forget(); }

        auto say = [&](const char* text) {
            owner.send(Magic::ChatSend, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(text))}, {"channelId", inner} });
            QVERIFY(owner.await(Magic::ChatMessage, &f));
        };

        // Holding the role, it is heard.
        say("while inside");
        QVERIFY2(b.await(Magic::ChatMessage, &f), "a member holding the role was not sent the message");

        // The role taken away, the very next message is not: nothing remembered from before counts.
        QVERIFY2(changeRole(idB_, QStringLiteral("Insiders"), false, &why), qPrintable(why));
        b.forget();
        say("once outside");
        for (const Frame& fr : b.collect(1000))
            QVERIFY2(fr.magic != Magic::ChatMessage, "a member was sent a message in a channel they no longer see");

        // And given back, the next one is.
        QVERIFY2(changeRole(idB_, QStringLiteral("Insiders"), true, &why), qPrintable(why));
        b.forget();
        say("inside again");
        QVERIFY2(b.await(Magic::ChatMessage, &f), "a member given the role back was not sent the message");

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
            a.send(Magic::ChatSend, { {"content", QStringLiteral("unread %1").arg(i)}, {"channelId", channelId_} });
            Frame relayed;
            QVERIFY(b.await(Magic::ChatMessage, &relayed));
            ids << relayed.payload.value("message").toObject().value("id").toString();
        }

        // The same channel twice is answered once, as first asked.
        const QString nowhere = QStringLiteral("999999999999");
        b.send(Magic::ChannelUnreadQuery, { {"channels", QJsonArray{
            QJsonObject{ {"channelId", channelId_}, {"after", ids.at(0)} },
            QJsonObject{ {"channelId", channelId_}, {"after", QString()} },
            QJsonObject{ {"channelId", nowhere},    {"after", ids.at(0)} },
        }} });

        Frame f;
        QVERIFY(b.await(Magic::ChannelUnreadResponse, &f));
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
        b.send(Magic::ChannelUnreadQuery, { {"channels", QJsonArray{ QJsonObject{ {"channelId", channelId_}, {"after", QString()} } }} });
        QVERIFY(b.await(Magic::ChannelUnreadResponse, &f));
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
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t freshKey = keyIn(tree, fresh);
        QVERIFY(freshKey != 0);
        owner.collect(400); owner.forget();

        // One channel's answer, from where the asker read up to.
        auto ask = [&](const QString& channel, const QString& after) {
            owner.collect(200); owner.forget();
            owner.send(Magic::ChannelUnreadQuery, { {"channels", QJsonArray{ QJsonObject{ {"channelId", channel}, {"after", after} } }} });
            Frame answer;
            if (!owner.await(Magic::ChannelUnreadResponse, &answer)) return QJsonObject();
            return answer.payload.value("channels").toArray().at(0).toObject();
        };
        auto say = [&](const char* text) {
            owner.send(Magic::ChatSend, { {"content", QString::fromStdString(NCCrypt(freshKey).msgEncrypt(text))}, {"channelId", fresh} });
            Frame said;
            return owner.await(Magic::ChatMessage, &said) ? said.payload.value("message").toObject().value("id").toString() : QString();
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
        owner.send(Magic::MsgBulkMove, { {"targetChannelId", elsewhere}, {"items", QJsonArray{
            QJsonObject{ {"messageId", two}, {"content", QStringLiteral("x")} } }} });
        QVERIFY(owner.await(Magic::MsgBulkMoveBroadcast, &f));
        QCOMPARE(ask(fresh, QString()).value("newestId").toString(), one);
        QCOMPARE(ask(elsewhere, QString()).value("newestId").toString(), two);

        // Written again after the move: still kept up.
        const QString three = say("three");
        QVERIFY(!three.isEmpty());
        answer = ask(fresh, one);
        QCOMPARE(answer.value("newestId").toString(), three);
        QCOMPARE(answer.value("messages").toArray().size(), 1);

        owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(Magic::ChannelResponse, &f));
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
            owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "update_channel"}, {"id", channel},
                                                                                 {"name", QStringLiteral("burst-%1").arg(i)} } }} });
        for (int i = 0; i < kChanges; ++i) QVERIFY(owner.await(Magic::ChannelResponse, &f));

        QString lastName;
        int trees = 0;
        for (const Frame& fr : a.collect(2500)) {
            if (fr.magic != Magic::ChannelStructure) continue;
            ++trees;
            for (const QJsonValue& cat : fr.payload.value("channels").toArray())
                for (const QJsonValue& ch : cat.toObject().value("channels").toArray())
                    if (ch.toObject().value("id").toString() == channel) lastName = ch.toObject().value("name").toString();
        }
        qInfo("a burst of %d changes reached a member as %d trees", kChanges, trees);
        QVERIFY(trees >= 1 && trees <= kChanges);
        QCOMPARE(lastName, QStringLiteral("burst-%1").arg(kChanges - 1));

        owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(Magic::ChannelResponse, &f));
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
        a.send(Magic::ChannelUnreadQuery, { {"channels", tooMany} });

        Frame f;
        QVERIFY(a.await(Magic::ChannelUnreadResponse, &f));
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

        a.send(Magic::ChatSend, { {"content", QStringLiteral("look me up")}, {"channelId", channelId_} });
        Frame relayed;
        QVERIFY(b.await(Magic::ChatMessage, &relayed));
        const QString id = relayed.payload.value("message").toObject().value("id").toString();

        const QString bogus = QStringLiteral("123");
        b.send(Magic::MsgLookup, { {"ids", QJsonArray{ id, bogus, QStringLiteral("not a number") }} });

        Frame f;
        QVERIFY(b.await(Magic::MsgLookupResponse, &f));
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
        b.send(Magic::MsgLookup, { {"ids", tooMany} });
        Frame refused;
        QVERIFY(b.await(Magic::MsgLookupResponse, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("TOO_MANY_IDS"));
    }

    // --- Magic::MsgEdit / Magic::MsgDelete and their broadcasts ---

    void editingAMessageIsBroadcast() {
        REQUIRE_SERVER();
        if (messageId_.isEmpty()) QSKIP("chat case did not run");

        ProtocolClient a, b;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        a.collect(400); a.forget();
        b.collect(400); b.forget();

        a.send(Magic::MsgEdit, { {"messageId", messageId_},
                                 {"content", QStringLiteral("edited by the test")},
                                 {"channelId", channelId_} });

        Frame f;
        QVERIFY2(b.await(Magic::MsgEditBroadcast, &f), "the edit was never broadcast");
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

        b.send(Magic::MsgDelete, { {"messageId", messageId_}, {"channelId", channelId_} });

        Frame f;
        QVERIFY(b.await(Magic::MsgDelete, &f));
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

        a.send(Magic::MsgDelete, { {"messageId", messageId_}, {"channelId", channelId_} });

        Frame f;
        QVERIFY2(b.await(Magic::MsgDeleteBroadcast, &f), "the deletion was never broadcast");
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
            a.send(Magic::ChatSend, { {"content", QStringLiteral("bulk %1").arg(i)},
                                      {"channelId", channelId_} });
            Frame relayed;
            QVERIFY(b.await(Magic::ChatMessage, &relayed));
            ids << relayed.payload.value("message").toObject().value("id").toString();
        }

        QJsonArray toDelete;
        for (const QString& id : ids) toDelete.append(id);

        a.send(Magic::MsgBulkDelete, { {"channelId", channelId_}, {"messageIds", toDelete} });

        Frame f;
        QVERIFY2(b.await(Magic::MsgBulkDeleteBroadcast, &f), "bulk delete was never broadcast");
        QCOMPARE(f.payload.value("channelId").toString(), channelId_);
    }

    // --- Magic::TypingStart / Magic::TypingStop / Magic::TypingIndicator ---

    void typingIsRelayedToOthersAndNotToYourself() {
        REQUIRE_SERVER();
        if (channelId_.isEmpty()) QSKIP("channel creation case did not run");

        ProtocolClient a, b, elsewhere;
        Frame ignored;
        QVERIFY(login(a, userA_, passA_, &ignored));
        QVERIFY(login(b, userB_, passB_, &ignored));
        QVERIFY(login(elsewhere, userB_, passB_, &ignored));

        // Typing reaches the sessions showing the channel, and no other.
        a.send(Magic::Viewing, { {"channelId", channelId_} });
        b.send(Magic::Viewing, { {"channelId", channelId_} });
        elsewhere.send(Magic::Viewing, { {"channelId", "0"} });
        for (ProtocolClient* c : { &a, &b, &elsewhere }) { c->collect(400); c->forget(); }

        a.send(Magic::TypingStart, { {"channelId", channelId_} });

        Frame f;
        QVERIFY2(b.await(Magic::TypingIndicator, &f), "typing was not relayed");
        QCOMPARE(f.payload.value("isTyping").toBool(), true);

        a.collect(300);
        QVERIFY2(!a.sawAny(Magic::TypingIndicator), "the sender was told about their own typing");
        elsewhere.collect(300);
        QVERIFY2(!elsewhere.sawAny(Magic::TypingIndicator), "typing reached a session showing another channel");

        a.send(Magic::TypingStop, { {"channelId", channelId_} });
        Frame stop;
        QVERIFY(b.await(Magic::TypingIndicator, &stop));
        QCOMPARE(stop.payload.value("isTyping").toBool(), false);
    }
};

QTEST_MAIN(TestProtocolChat)
#include "tst_protocol_chat.moc"
