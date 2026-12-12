/**
 * @file tst_protocol_calls.cpp
 * @brief Calls against FakeLiveKit, galleries and covers, stage rooms.
 *
 * One part of the protocol tests, against a real server of its own. See
 * support/ProtocolCase.h for what every part shares.
 */

#include "support/ProtocolCase.h"

/**
 * @class TestProtocolCalls
 * @brief Calls against FakeLiveKit, galleries and covers, stage rooms.
 */
class TestProtocolCalls : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolCalls() : ProtocolCase(Setup::Channel) {}

private slots:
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
            a.send(Magic::CallTicket, { {"channelId", place->streaming}, {"voice", false} });
            Frame watch;
            QVERIFY(a.await(Magic::CallTicketResponse, &watch));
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
            c.send(Magic::CallDmTicket, { {"peerId", peer} });
            Frame g;
            return c.await(Magic::CallDmTicketResponse, &g) ? g.payload : QJsonObject{ {"error", "NO_ANSWER"} };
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
        // One identity per device (linked devices): the account and the device that asked, named on the ticket too.
        QCOMPARE(claims.value("sub").toString(), "u" + idA_ + "." + a.deviceId);
        QCOMPARE(mine.value("deviceId").toString(), a.deviceId);
        QCOMPARE(mine.value("identity").toString(), "u" + idA_ + "." + a.deviceId);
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
            TestProtocolCalls& t;
            ~Unblock() {
                ProtocolClient c;
                Frame g;
                if (!t.login(c, t.userA_, t.passA_, &g)) return;
                c.send(Magic::BlockSet, { {"userId", t.idB_}, {"blocked", false} });
                c.await(Magic::BlockSetResponse, &g);
            }
        } unblock{ *this };
        a.send(Magic::BlockSet, { {"userId", idB_}, {"blocked", true} });
        QVERIFY(a.await(Magic::BlockSetResponse, &f));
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
        QVERIFY(owner.await(Magic::CallUpdate, &f));
        QCOMPARE(f.payload.value("channelId").toString(), place->voice);
        QCOMPARE(memberIds(f.payload.value("members").toArray()), QStringList{ idA_ });

        // A second member gets the same key; nobody's key changes when someone comes.
        const QJsonObject joinedB = joinCall(b, place->voice, idB_);
        QVERIFY2(!joinedB.contains("error"), qPrintable(joinedB.value("error").toString()));
        QCOMPARE(QByteArray::fromBase64(joinedB.value("key").toString().toLatin1()), key);
        QCOMPARE(memberIds(joinedB.value("members").toArray()), (QStringList{ idA_, idB_ }));

        owner.send(Magic::CallList, {});
        QVERIFY(owner.await(Magic::CallListResponse, &f));
        bool listed = false;
        for (const QJsonValue& c : f.payload.value("calls").toArray())
            if (c.toObject().value("channelId").toString() == place->voice) listed = memberIds(c.toObject().value("members").toArray()).size() == 2;
        QVERIFY(listed);

        // Their own mute is shown to the rest; it must be two booleans.
        a.send(Magic::CallSelf, { {"muted", "yes"}, {"deafened", false} });
        QVERIFY(a.await(Magic::CallSelfResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        b.collect(300); b.forget();
        a.send(Magic::CallSelf, { {"muted", true}, {"deafened", false} });
        QVERIFY(a.await(Magic::CallSelfResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(b.await(Magic::CallUpdate, &f));
        QVERIFY(f.payload.value("members").toArray().at(0).toObject().value("muted").toBool());

        // Leaving: out at LiveKit, and the one left gets a new key at the next index.
        liveKit_.forget();
        b.forget();
        a.send(Magic::CallLeave, {});
        QVERIFY(a.await(Magic::CallLeaveResponse, &f));
        QVERIFY(b.await(Magic::CallKey, &f));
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
        owner.send(Magic::CallList, {});
        QVERIFY(owner.await(Magic::CallListResponse, &f));
        for (const QJsonValue& c : f.payload.value("calls").toArray())
            QVERIFY(c.toObject().value("channelId").toString() != place->voice);
    }

    void aStrayAtLiveKitIsRemovedWhileAHeldMemberStays() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        const auto place = makeCallPlace(owner, "strays");
        QVERIFY(place);
        a.collect(400); a.forget();

        // a in the call; at LiveKit also a member nobody let in, and an identity that is not a member's.
        const QString room = "c" + place->voice, ghost = QStringLiteral("u987654321"), other = QStringLiteral("hub-guest");
        QVERIFY(!joinCall(a, place->voice, idA_).contains("error"));
        liveKit_.admit(room, ghost);
        liveKit_.admit(room, other);
        liveKit_.forget();

        // A role change brings the sweep forward: the stray goes, the held member and the other identity stay.
        const QString role = makeRole(owner, QStringLiteral("Sweep %1").arg(QDateTime::currentMSecsSinceEpoch() % 100000), 0);
        QVERIFY(!role.isEmpty());
        dropRoles(owner, { role });
        QVERIFY(awaitLiveKitCall("RemoveParticipant", ghost, 35000));
        QVERIFY(!liveKit_.isIn(room, ghost));
        QVERIFY(liveKit_.isIn(room, "u" + idA_));
        QVERIFY(liveKit_.isIn(room, other));
        QVERIFY(liveKit_.callsOf("RemoveParticipant", "u" + idA_).isEmpty());

        a.send(Magic::CallLeave, {});
        QVERIFY(a.await(Magic::CallLeaveResponse, &f));
        liveKit_.leave(room, other);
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
        QVERIFY(b.await(Magic::CallKey, &f));
        QCOMPARE(f.payload.value("channelId").toString(), place->voice);
        QCOMPARE(liveKit_.callsOf("RemoveParticipant", "u" + idA_).size(), 1);
        QCOMPARE(liveKit_.callsOf("RemoveParticipant", "u" + idA_).first().room, "c" + place->voice);

        // Connect taken away where b is: the sweep takes b out within moments.
        b.forget();
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "set_permissions"}, {"id", place->voice}, {"kind", "channel"},
            {"roleId", QString::number(synapsys::model::kEveryoneRoleId)}, {"allow", "0"},
            {"deny", QString::number(synapsys::model::Connect)} } }, &f));
        QVERIFY(b.await(Magic::CallEnded, &f, 8000));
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

        a.send(Magic::CallLeave, {});
        QVERIFY(a.await(Magic::CallLeaveResponse, &f));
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
                if (fr.magic == Magic::CallUpdate && fr.payload.value("channelId").toString() == place->streaming)
                    members = fr.payload.value("members").toArray();
            return members;
        };
        auto memberOf = [](const QJsonArray& members, const QString& id) {
            for (const QJsonValue& m : members)
                if (m.toObject().value("id").toString() == id) return m.toObject();
            return QJsonObject();
        };

        // a only watches: in the call, not in its talk.
        a.send(Magic::CallTicket, { {"channelId", place->streaming}, {"voice", false} });
        QVERIFY(a.await(Magic::CallTicketResponse, &f));
        liveKit_.admit("c" + place->streaming, "u" + idA_);
        const QJsonObject joined = callJoined(a, place->streaming);
        QVERIFY2(!joined.contains("error"), qPrintable(joined.value("error").toString()));
        QCOMPARE(memberOf(joined.value("members").toArray(), idA_).value("voice").toBool(true), false);

        // Going live needs Share screen (or Camera) in the channel.
        QCOMPARE(callAsk(a, Magic::CallStream, Magic::CallStreamResponse, { {"screen", true}, {"camera", false} })
                     .value("error").toString(), QStringLiteral("FORBIDDEN"));
        QVERIFY(everyoneAlso(owner, synapsys::model::ShareScreen | synapsys::model::Camera));
        a.collect(300); a.forget();

        // A title too long is refused; a fitting one is shown with the stream.
        QCOMPARE(callAsk(a, Magic::CallStream, Magic::CallStreamResponse, { {"screen", true}, {"camera", false}, {"title", QString(65, 'x')} })
                     .value("error").toString(), QStringLiteral("INVALID_NAME"));
        const QJsonObject live = callAsk(a, Magic::CallStream, Magic::CallStreamResponse,
                                         { {"screen", true}, {"camera", false}, {"title", "Patch review"} });
        QVERIFY2(!live.contains("error"), qPrintable(live.value("error").toString()));
        QVERIFY(awaitLiveKitCall(QStringLiteral("UpdateParticipant"), "u" + idA_));
        const QJsonObject aLive = memberOf(lastMembers(a), idA_);
        QVERIFY(aLive.value("screen").toBool());
        QCOMPARE(aLive.value("title").toString(), QStringLiteral("Patch review"));
        QVERIFY(aLive.value("liveSince").toInteger() > 0);

        // One live at a time in this channel: b is refused until a stops.
        QVERIFY(callAsk(owner, Magic::CallVoiceSettings, Magic::CallVoiceSettingsResponse,
                        { {"channelId", place->streaming}, {"bitrate", 96}, {"tempRooms", true}, {"maxRooms", 25},
                          {"defaultLimit", 0}, {"videoCap", 1}, {"maxStreams", 1} }).value("status").toString() == "success");
        QCOMPARE(callAsk(owner, Magic::CallVoiceSettings, Magic::CallVoiceSettingsResponse,
                         { {"channelId", place->streaming}, {"bitrate", 96}, {"tempRooms", true}, {"maxRooms", 25},
                           {"defaultLimit", 0}, {"videoCap", 3}, {"maxStreams", 1} }).value("error").toString(),
                 QStringLiteral("INVALID_SETTINGS"));
        const QJsonObject bIn = joinCall(b, place->streaming, idB_);
        QVERIFY2(!bIn.contains("error"), qPrintable(bIn.value("error").toString()));
        QCOMPARE(callAsk(b, Magic::CallStream, Magic::CallStreamResponse, { {"screen", false}, {"camera", true} })
                     .value("error").toString(), QStringLiteral("STREAMS_FULL"));

        // A moderator stops a's stream; then b may go live.
        const QJsonObject stopped = callAsk(owner, Magic::CallModerate, Magic::CallModerateResponse,
                                            { {"channelId", place->streaming}, {"userId", idA_}, {"action", "stopstream"} });
        QVERIFY2(!stopped.contains("error"), qPrintable(stopped.value("error").toString()));
        QVERIFY(!memberOf(lastMembers(a), idA_).value("screen").toBool());
        QVERIFY(!callAsk(b, Magic::CallStream, Magic::CallStreamResponse, { {"screen", false}, {"camera", true} }).contains("error"));

        // a joins the talk after all; a voice channel's call has no watching, and no camera (protocol 51: a screen for one's room).
        QVERIFY(!callAsk(a, Magic::CallVoice, Magic::CallVoiceResponse, { {"on", true} }).contains("error"));
        QVERIFY(memberOf(lastMembers(a), idA_).value("voice").toBool(true));
        QVERIFY(!joinCall(a, place->voice, idA_).contains("error"));
        QCOMPARE(callAsk(a, Magic::CallVoice, Magic::CallVoiceResponse, { {"on", false} }).value("error").toString(),
                 QStringLiteral("FORBIDDEN"));
        QCOMPARE(callAsk(a, Magic::CallStream, Magic::CallStreamResponse, { {"screen", false}, {"camera", true} })
                     .value("error").toString(), QStringLiteral("FORBIDDEN"));

        callAsk(a, Magic::CallLeave, Magic::CallLeaveResponse, {});
        callAsk(b, Magic::CallLeave, Magic::CallLeaveResponse, {});
    }

    void aVoiceRoomSharesOneScreenWithItsRoom() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        auto place = makeCallPlace(owner, QStringLiteral("roomshare"));
        QVERIFY(place);
        EveryoneBack back{ *this, owner };

        auto lastMembers = [&](ProtocolClient& c) {
            QJsonArray members;
            for (const Frame& fr : c.collect(600))
                if (fr.magic == Magic::CallUpdate && fr.payload.value("channelId").toString() == place->voice)
                    members = fr.payload.value("members").toArray();
            return members;
        };
        auto memberOf = [](const QJsonArray& members, const QString& id) {
            for (const QJsonValue& m : members)
                if (m.toObject().value("id").toString() == id) return m.toObject();
            return QJsonObject();
        };
        auto move = [&place](ProtocolClient& c, const QString& roomId) {
            const QJsonObject answer = callAsk(c, Magic::CallMove, Magic::CallMoveResponse,
                                               { {"channelId", place->voice}, {"roomId", roomId}, {"userId", "0"} });
            return answer.contains("error") ? answer.value("error").toString() : answer.value("status").toString();
        };
        auto share = [](ProtocolClient& c, bool screen, bool camera = false) {
            const QJsonObject answer = callAsk(c, Magic::CallStream, Magic::CallStreamResponse, { {"screen", screen}, {"camera", camera} });
            return answer.contains("error") ? answer.value("error").toString() : answer.value("status").toString();
        };
        auto watch = [](ProtocolClient& c, const QString& who) {
            const QJsonObject answer = callAsk(c, Magic::CallWatch, Magic::CallWatchResponse, { {"userId", who} });
            return answer.contains("error") ? answer.value("error").toString() : answer.value("status").toString();
        };

        const QJsonObject made = callAsk(owner, Magic::CallRoomSave, Magic::CallRoomSaveResponse, {
            {"channelId", place->voice}, {"roomId", "0"}, {"name", "Raid team"}, {"limit", 0}, {"roles", QJsonArray{}},
            {"pttOnly", false} });
        const QString room = made.value("roomId").toString();
        QVERIFY(!room.isEmpty());
        QVERIFY(!joinCall(a, place->voice, idA_).contains("error"));
        QVERIFY(!joinCall(b, place->voice, idB_).contains("error"));
        QCOMPARE(move(a, room), QStringLiteral("success"));
        QCOMPARE(move(b, room), QStringLiteral("success"));

        // Share screen counts in a voice channel now; a camera never does.
        QCOMPARE(share(a, true), QStringLiteral("FORBIDDEN"));
        QVERIFY(everyoneAlso(owner, synapsys::model::ShareScreen | synapsys::model::Camera));
        a.collect(300); a.forget();
        QCOMPARE(share(a, true, true), QStringLiteral("FORBIDDEN"));
        QCOMPARE(share(a, true), QStringLiteral("success"));
        QVERIFY(awaitLiveKitCall(QStringLiteral("UpdateParticipant"), "u" + idA_));
        QVERIFY(memberOf(lastMembers(a), idA_).value("screen").toBool());

        // One screen per room: b waits; b watches a's instead, and a sees it.
        QCOMPARE(share(b, true), QStringLiteral("ROOM_SHARE_TAKEN"));
        QCOMPARE(watch(b, idB_), QStringLiteral("NOT_SHARING"));
        QCOMPARE(watch(b, idA_), QStringLiteral("success"));
        QCOMPARE(memberOf(lastMembers(a), idB_).value("watching").toString(), idA_);

        // Out of the room, b watches no more and cannot watch from there; in the lobby, b may share.
        QCOMPARE(move(b, "0"), QStringLiteral("success"));
        QVERIFY(!memberOf(lastMembers(a), idB_).contains("watching"));
        QCOMPARE(watch(b, idA_), QStringLiteral("NOT_SHARING"));
        QCOMPARE(share(b, true), QStringLiteral("success"));

        // a's move into the lobby ends a's share; the lobby's place is b's.
        QCOMPARE(move(a, "0"), QStringLiteral("success"));
        QVERIFY(!memberOf(lastMembers(a), idA_).value("screen").toBool());
        QCOMPARE(share(a, true), QStringLiteral("ROOM_SHARE_TAKEN"));

        // A moderator stops b's share there too.
        const QJsonObject stopped = callAsk(owner, Magic::CallModerate, Magic::CallModerateResponse,
                                            { {"channelId", place->voice}, {"userId", idB_}, {"action", "stopstream"} });
        QVERIFY2(!stopped.contains("error"), qPrintable(stopped.value("error").toString()));
        QVERIFY(!memberOf(lastMembers(a), idB_).value("screen").toBool());

        // Share screen taken away: the sweep ends a share that is going on.
        QCOMPARE(share(b, true), QStringLiteral("success"));
        QVERIFY(memberOf(lastMembers(a), idB_).value("screen").toBool());
        QVERIFY(everyoneAlso(owner, 0));
        bool ended = false;
        for (int i = 0; i < 8 && !ended; ++i)
            for (const Frame& fr : a.collect(500))
                if (fr.magic == Magic::CallUpdate && fr.payload.value("channelId").toString() == place->voice)
                    ended = !memberOf(fr.payload.value("members").toArray(), idB_).value("screen").toBool();
        QVERIFY(ended);

        callAsk(a, Magic::CallLeave, Magic::CallLeaveResponse, {});
        callAsk(b, Magic::CallLeave, Magic::CallLeaveResponse, {});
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
        owner.send(Magic::ChatSend, { {"content", QStringLiteral("lobby is open")}, {"channelId", place->voice} });
        QVERIFY(b.await(Magic::ChatMessage, &f));
        QCOMPARE(f.payload.value("message").toObject().value("channelId").toString(), place->voice);

        // A streaming channel keeps one too, beside its streams.
        owner.collect(300); owner.forget();
        owner.send(Magic::ChatSend, { {"content", QStringLiteral("stream is up")}, {"channelId", place->streaming} });
        bool delivered = false;
        for (const Frame& seen : b.collect(800))
            if (seen.magic == Magic::ChatMessage && seen.payload.value("message").toObject().value("channelId").toString() == place->streaming)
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
            c.send(Magic::CallModerate, { {"channelId", channel}, {"userId", target}, {"action", action} });
            if (!c.await(Magic::CallModerateResponse, &f)) return QStringLiteral("no answer");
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
            if (update.magic != Magic::CallUpdate) continue;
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
        QVERIFY(a.await(Magic::CallEnded, &f));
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

        b.send(Magic::CallLeave, {});
        QVERIFY(b.await(Magic::CallLeaveResponse, &f));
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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t chatterKey = keyIn(tree, chatter), helpKey = keyIn(tree, help);
        QVERIFY(chatterKey != 0 && helpKey != 0);
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        // Said somewhere: its id, or the error it met.
        auto say = [&](ProtocolClient& who, const QString& channel, const QString& text) {
            const QString sealed = QString::fromStdString(NCCrypt(chatterKey).msgEncrypt(text.toStdString()));
            who.forget();
            who.send(Magic::ChatSend, { {"content", sealed}, {"channelId", channel} });
            for (const Frame& fr : who.collect(1500)) {
                if (fr.magic == Magic::Error) return QStringLiteral("error:") + fr.payload.value("error").toString();
                const QJsonObject m = fr.payload.value("message").toObject();
                if (fr.magic == Magic::ChatMessage && m.value("content").toString() == sealed) return m.value("id").toString();
            }
            return QString();
        };
        auto ask = [&](ProtocolClient& who, Magic magic, Magic answer, const QJsonObject& body) {
            who.send(magic, body);
            Frame got;
            who.await(answer, &got);
            return got.payload;
        };
        auto lock = [&](ProtocolClient& who, const QString& thread, bool on) {
            return ask(who, Magic::ThreadLock, Magic::ThreadLockResponse, { {"threadId", thread}, {"on", on} }).value("error").toString();
        };
        auto archive = [&](ProtocolClient& who, const QString& thread, bool on) {
            return ask(who, Magic::ThreadArchive, Magic::ThreadArchiveResponse, { {"threadId", thread}, {"on", on} }).value("error").toString();
        };

        // a's question, its thread, and an answer.
        const QString question = say(a, chatter, "Can someone explain the new rooms?");
        QVERIFY(!question.startsWith("error") && !question.isEmpty());
        const QString tid = ask(a, Magic::ThreadCreate, Magic::ThreadCreateResponse,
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
        owner.send(Magic::ThreadList, { {"channelId", chatter}, {"ids", QJsonArray{ tid }} });
        QVERIFY(owner.await(Magic::ThreadListResponse, &listed));
        QVERIFY(Thread::fromJson(listed.payload.value("threads").toArray().at(0).toObject()).archived);
        QCOMPARE(archive(a, tid, false), QString());

        // Renaming somebody else's is the new permission's now.
        QCOMPARE(ask(b, Magic::ThreadRename, Magic::ThreadRenameResponse, { {"threadId", tid}, {"name", "Mine now"} })
                     .value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Into a forum post: a manager's, into a forum, once.
        auto toForum = [&](ProtocolClient& who, const QString& forum) {
            return ask(who, Magic::ThreadToForum, Magic::ThreadToForumResponse,
                       { {"threadId", tid}, {"forumId", forum}, {"tags", QJsonArray{}} });
        };
        QCOMPARE(toForum(b, help).value("error").toString(), QStringLiteral("FORBIDDEN"));
        QCOMPARE(toForum(owner, chatter).value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));
        owner.forget();
        const QString post = toForum(owner, help).value("postId").toString();
        QVERIFY(!post.isEmpty());
        QCOMPARE(toForum(owner, help).value("error").toString(), QStringLiteral("ALREADY_MOVED"));
        QCOMPARE(lock(owner, tid, false), QStringLiteral("FORBIDDEN"));

        owner.send(Magic::ThreadList, { {"channelId", chatter}, {"ids", QJsonArray{ tid }} });
        QVERIFY(owner.await(Magic::ThreadListResponse, &listed));
        const Thread moved = Thread::fromJson(listed.payload.value("threads").toArray().at(0).toObject());
        QVERIFY(moved.locked && moved.lockedByManager);
        QCOMPARE(QString::number(moved.movedToPost), post);

        // The post: a's question by a, named as the thread, saying where it came from.
        owner.send(Magic::ChannelHistory, { {"channelId", help} });
        QVERIFY(owner.await(Magic::ChannelHistory, &f));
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
        owner.send(Magic::ChannelHistory, { {"channelId", replies} });
        QVERIFY(owner.await(Magic::ChannelHistory, &f));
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

        const QString other = ask(a, Magic::ThreadCreate, Magic::ThreadCreateResponse, { {"channelId", chatter}, {"name", "Printer jam"} })
                                  .value("thread").toObject().value("id").toString();
        QVERIFY(!other.isEmpty());
        QVERIFY(!say(a, other, "It works now, solved").startsWith("error"));
        QElapsedTimer clock;
        clock.start();
        bool archived = false;
        while (!archived && clock.elapsed() < 8000) {
            owner.collect(300); owner.forget();
            owner.send(Magic::ThreadList, { {"channelId", chatter}, {"ids", QJsonArray{ other }} });
            if (owner.await(Magic::ThreadListResponse, &listed))
                archived = Thread::fromJson(listed.payload.value("threads").toArray().at(0).toObject()).archived;
        }
        QVERIFY2(archived, "the reflex did not archive the thread it happened in");
        reflexAsk(owner, Magic::ReflexDelete, Magic::ReflexDeleteResponse, { {"id", kept.value("id").toString()} });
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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t hallKey = keyIn(tree, hall);
        QVERIFY(hallKey != 0);
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        auto seal = [&](const QString& text) { return QString::fromStdString(NCCrypt(hallKey).msgEncrypt(text.toStdString())); };
        auto say = [&](ProtocolClient& who, const QString& channel, const QString& text) {
            const QString sealed = seal(text);
            who.forget();
            who.send(Magic::ChatSend, { {"content", sealed}, {"channelId", channel} });
            for (const Frame& fr : who.collect(1500)) {
                if (fr.magic == Magic::Error) return QStringLiteral("error:") + fr.payload.value("error").toString();
                const QJsonObject m = fr.payload.value("message").toObject();
                if (fr.magic == Magic::ChatMessage && m.value("content").toString() == sealed) return m.value("id").toString();
            }
            return QString();
        };
        auto ask = [&](ProtocolClient& who, Magic magic, Magic answer, const QJsonObject& body) {
            who.send(magic, body);
            Frame got;
            who.await(answer, &got);
            return got.payload;
        };
        auto people = [&](ProtocolClient& who, const QString& thread, const QJsonObject& body) {
            QJsonObject o = body;
            o["threadId"] = thread;
            return ask(who, Magic::ThreadAudience, Magic::ThreadAudienceResponse, o).value("error").toString();
        };
        auto reads = [&](ProtocolClient& who, const QString& thread) {
            who.collect(200); who.forget();
            who.send(Magic::ChannelHistory, { {"channelId", thread} });
            for (const Frame& fr : who.collect(1500))
                if (fr.magic == Magic::ChannelHistory && !fr.payload.value("messages").toArray().isEmpty()) return true;
            return false;
        };
        auto heardIn = [&](const QVector<Frame>& frames, const QString& thread) {
            for (const Frame& fr : frames)
                if (fr.magic == Magic::ChatMessage && fr.payload.value("message").toObject().value("channelId").toString() == thread)
                    return true;
            return false;
        };

        // Only in a chat channel, with roles there are and never @everyone, and people who are not its starter.
        const QString starter = say(a, hall, "Planning the surprise");
        QVERIFY(!starter.startsWith("error") && !starter.isEmpty());
        auto create = [&](const QJsonObject& extra) {
            QJsonObject o{ {"channelId", hall}, {"name", "Surprise"}, {"messageId", starter}, {"private", true} };
            for (auto it = extra.begin(); it != extra.end(); ++it) o[it.key()] = it.value();
            return ask(a, Magic::ThreadCreate, Magic::ThreadCreateResponse, o);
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
            if (fr.magic != Magic::ThreadUpdate) continue;
            const QJsonObject t = fr.payload.value("thread").toObject();
            QVERIFY(!t.contains("name"));
            toldHidden |= t.value("id").toString() == tid && t.value("hidden").toBool();
        }
        QVERIFY2(toldHidden, "the channel's other viewers were not told a thread started from the message");

        Frame listed;
        b.send(Magic::ThreadList, { {"channelId", hall}, {"ids", QJsonArray{ tid }} });
        QVERIFY(b.await(Magic::ThreadListResponse, &listed));
        const QJsonObject seen = listed.payload.value("threads").toArray().at(0).toObject();
        QVERIFY(seen.value("hidden").toBool() && !seen.contains("name"));
        b.send(Magic::ThreadList, { {"channelId", hall}, {"offset", 0} });
        QVERIFY(b.await(Magic::ThreadListResponse, &listed));
        for (const QJsonValue& v : listed.payload.value("threads").toArray()) QVERIFY(v.toObject().value("id").toString() != tid);

        // What is said in it reaches a and the owner, who manages private threads, never b.
        b.forget();
        QVERIFY(!say(a, tid, "Cake on Friday").startsWith("error"));
        QVERIFY(!heardIn(b.collect(800), tid));
        QVERIFY(reads(owner, tid));
        QVERIFY(!reads(b, tid));
        QVERIFY(say(b, tid, "What surprise?").startsWith("error"));
        QCOMPARE(ask(b, Magic::ThreadFollow, Magic::ThreadFollowResponse, { {"threadId", tid}, {"on", true} }).value("error").toString(),
                 QStringLiteral("THREAD_NOT_FOUND"));
        QCOMPARE(people(b, tid, { {"roles", QJsonArray{}}, {"members", QJsonArray{ idB_ }} }), QStringLiteral("THREAD_NOT_FOUND"));

        // A mention of b reaches nobody, and the sender is told whom.
        const QString mention = seal(QStringLiteral("Should we ask <@%1>?").arg(idB_));
        a.forget();
        a.send(Magic::ChatSend, { {"content", mention}, {"channelId", tid} });
        QStringList unreached;
        for (const Frame& fr : a.collect(1500))
            if (fr.magic == Magic::ThreadUpdate && fr.payload.value("op").toString() == QLatin1String("unreached"))
                for (const QJsonValue& v : fr.payload.value("userIds").toArray()) unreached << v.toString();
        QCOMPARE(unreached, QStringList{ idB_ });

        // Search finds it for a, never for b.
        auto finds = [&](ProtocolClient& who) {
            Frame found;
            QElapsedTimer clock;
            clock.start();
            for (;;) {
                who.collect(100); who.forget();
                who.send(Magic::Search, { {"requestId", 7801}, {"text", QStringLiteral("cake")} });
                if (!who.await(Magic::SearchResponse, &found)) return false;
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
            if (fr.magic == Magic::ThreadUpdate && fr.payload.value("thread").toObject().value("name").toString() == QLatin1String("Surprise"))
                toldWhole = true;
        QVERIFY2(toldWhole, "the one put in was not told the thread");
        QVERIFY(reads(b, tid));
        QVERIFY(!say(b, tid, "Count me in").startsWith("error"));
        QCOMPARE(people(b, tid, { {"roles", QJsonArray{}}, {"members", QJsonArray{}} }), QStringLiteral("FORBIDDEN"));

        // Never a forum post; renaming and deleting it are the private permission's.
        QCOMPARE(ask(owner, Magic::ThreadToForum, Magic::ThreadToForumResponse,
                     { {"threadId", tid}, {"forumId", hall}, {"tags", QJsonArray{}} }).value("error").toString(),
                 QStringLiteral("PRIVATE_THREAD"));
        QCOMPARE(ask(b, Magic::ThreadRename, Magic::ThreadRenameResponse, { {"threadId", tid}, {"name", "Not a surprise"} })
                     .value("error").toString(), QStringLiteral("FORBIDDEN"));

        // b leaves, and is told it is gone for them; leaving twice is not theirs.
        b.collect(200); b.forget();
        QCOMPARE(people(b, tid, { {"leave", true} }), QString());
        bool toldGone = false;
        for (const Frame& fr : b.collect(1000))
            if (fr.magic == Magic::ThreadUpdate && fr.payload.value("op").toString() == QLatin1String("removed")) toldGone = true;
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
        b.send(Magic::ChatSend, { {"content", seal(QStringLiteral("I need a ticket please"))}, {"channelId", hall} });
        QString ticketId;
        QElapsedTimer clock;
        clock.start();
        while (ticketId.isEmpty() && clock.elapsed() < 8000)
            for (const Frame& fr : b.collect(300)) {
                const QJsonObject t = fr.payload.value("thread").toObject();
                if (fr.magic == Magic::ThreadUpdate && t.value("name").toString() == QLatin1String("Ticket")) ticketId = t.value("id").toString();
            }
        QVERIFY2(!ticketId.isEmpty(), "the member the reflex was about was not put in its private thread");
        QVERIFY(!reads(a, ticketId));
        reflexAsk(owner, Magic::ReflexDelete, Magic::ReflexDeleteResponse, { {"id", kept.value("id").toString()} });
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
        owner.send(Magic::CallRoomSave, { {"channelId", place->voice}, {"roomId", "0"}, {"name", "Raid team"}, {"limit", 0},
                                           {"roles", QJsonArray{}}, {"pttOnly", false}, {"temporary", false} });
        QVERIFY(owner.await(Magic::CallRoomSaveResponse, &f));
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
            owner.send(Magic::EventCreate, bad);
            QVERIFY(owner.await(Magic::EventCreateResponse, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("PLACE_NOT_FOUND"));
        }
        owner.send(Magic::EventCreate, event({ {"placeChannelId", place->voice}, {"placeRoomId", raid} }));
        QVERIFY(owner.await(Magic::EventCreateResponse, &f));
        const QString id = f.payload.value("eventId").toString();
        QVERIFY2(!id.isEmpty(), qPrintable(f.payload.value("error").toString()));

        auto get = [&](ProtocolClient& c) {
            c.send(Magic::EventGet, { {"eventId", id}, {"occurrence", start} });
            Frame got;
            c.await(Magic::EventGetResponse, &got);
            return got.payload;
        };
        QJsonObject got = get(a);
        QCOMPARE(got.value("event").toObject().value("placeRoomId").toString(), raid);
        QVERIFY(!got.value("event").toObject().contains("threadId"));
        QVERIFY(!got.contains("threadReplies"));

        // Its discussion: started by the first to ask, the same thread for everyone after.
        auto discuss = [&](ProtocolClient& c, const QString& event, const QString& name) {
            c.send(Magic::EventThread, { {"eventId", event}, {"name", name} });
            Frame answer;
            c.await(Magic::EventThreadResponse, &answer);
            return answer.payload;
        };
        QCOMPARE(discuss(a, id, QString()).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(discuss(a, "123456", "Raid night").value("error").toString(), QStringLiteral("EVENT_NOT_FOUND"));
        owner.forget();
        const QString thread = discuss(a, id, "Raid night").value("threadId").toString();
        QVERIFY(!thread.isEmpty());
        bool told = false;
        for (int i = 0; i < 4 && !told && owner.await(Magic::EventUpdate, &f); ++i)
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
        owner.send(Magic::EventEdit, edit);
        QVERIFY(owner.await(Magic::EventEditResponse, &f));
        QCOMPARE(f.status, quint32(0));
        got = get(owner);
        QVERIFY(!got.value("event").toObject().contains("placeRoomId"));
        QCOMPARE(got.value("event").toObject().value("threadId").toString(), thread);

        // Deleted, its discussion goes with it.
        owner.send(Magic::EventDelete, { {"eventId", id} });
        QVERIFY(owner.await(Magic::EventDeleteResponse, &f));
        QCOMPARE(f.status, quint32(0));
        owner.send(Magic::ThreadList, { {"channelId", calendar}, {"ids", QJsonArray{ thread }} });
        QVERIFY(owner.await(Magic::ThreadListResponse, &f));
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
            return callAsk(c, Magic::CallRooms, Magic::CallRoomsResponse, { {"channelId", channel} });
        };
        auto save = [](ProtocolClient& c, const QString& channel, const QJsonObject& room) {
            QJsonObject body = room;
            body["channelId"] = channel;
            return callAsk(c, Magic::CallRoomSave, Magic::CallRoomSaveResponse, body);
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
        QVERIFY(a.await(Magic::CallRoomsUpdate, &f));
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
            return callAsk(c, Magic::CallVoiceSettings, Magic::CallVoiceSettingsResponse,
                           { {"channelId", place->voice}, {"bitrate", bitrate}, {"tempRooms", tempRooms},
                             {"maxRooms", maxRooms}, {"defaultLimit", 0} });
        };
        QCOMPARE(settings(a, 128, true, 25).value("error").toString(), QStringLiteral("FORBIDDEN"));
        QCOMPARE(settings(owner, 100, true, 25).value("error").toString(), QStringLiteral("INVALID_SETTINGS"));
        QCOMPARE(settings(owner, 128, true, 26).value("error").toString(), QStringLiteral("INVALID_SETTINGS"));
        a.forget();
        QCOMPARE(settings(owner, 128, false, 2).value("status").toString(), QStringLiteral("success"));
        QVERIFY(a.await(Magic::CallRoomsUpdate, &f));
        QCOMPARE(f.payload.value("settings").toObject().value("bitrate").toInt(), 128);
        QCOMPARE(save(owner, place->voice, room("0", "Third", 0)).value("error").toString(), QStringLiteral("TOO_MANY_ROOMS"));

        // Deleting: one's own temporary room, or with Manage Channels any.
        auto drop = [&place](ProtocolClient& c, const QString& id) {
            return callAsk(c, Magic::CallRoomDelete, Magic::CallRoomDeleteResponse, { {"channelId", place->voice}, {"roomId", id} });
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

        const QJsonObject made = callAsk(owner, Magic::CallRoomSave, Magic::CallRoomSaveResponse, {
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
            const QJsonObject answer = callAsk(c, Magic::CallMove, Magic::CallMoveResponse,
                                               { {"channelId", place->voice}, {"roomId", roomId}, {"userId", who} });
            return answer.contains("error") ? answer.value("error").toString() : answer.value("status").toString();
        };

        // a goes into the room: a and the lobby no longer hear each other, and everyone sees where a is.
        QCOMPARE(move(a, "424242"), QStringLiteral("ROOM_NOT_FOUND"));
        QCOMPARE(move(a, room), QStringLiteral("success"));
        QVERIFY(owner.await(Magic::CallUpdate, &f));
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
            const QJsonObject answer = callAsk(c, Magic::CallTalk, Magic::CallTalkResponse,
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
            if (u.magic == Magic::CallUpdate)
                for (const QJsonValue& m : u.payload.value("members").toArray())
                    shown = shown || (m.toObject().value("id").toString() == ownerId_ && m.toObject().value("broadcasting").toBool());
        QVERIFY(shown || idsIn(lastRoute(b), "sources").contains(ownerId_));
        QCOMPARE(talk(owner, "normal"), QStringLiteral("success"));

        // The room goes: its people are back in the lobby.
        owner.forget();
        QCOMPARE(callAsk(owner, Magic::CallRoomDelete, Magic::CallRoomDeleteResponse,
                         { {"channelId", place->voice}, {"roomId", room} }).value("status").toString(), QStringLiteral("success"));
        QVERIFY(owner.await(Magic::CallUpdate, &f));
        QCOMPARE(roomOf(f.payload.value("members").toArray(), idA_), QStringLiteral("0"));
        QCOMPARE(roomOf(f.payload.value("members").toArray(), idB_), QStringLiteral("0"));

        for (ProtocolClient* c : { &owner, &a, &b }) {
            c->send(Magic::CallLeave, {});
            c->await(Magic::CallLeaveResponse, &f);
        }
    }

    void aJoinGoesStraightIntoTheRoomAskedFor() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        QVERIFY(login(b, userB_, passB_, &f));
        const auto place = makeCallPlace(owner, "straight in");
        QVERIFY(place);
        EveryoneBack restore{ *this, owner };
        for (ProtocolClient* c : { &a, &b }) { c->collect(400); c->forget(); }

        const QJsonObject made = callAsk(owner, Magic::CallRoomSave, Magic::CallRoomSaveResponse, {
            {"channelId", place->voice}, {"roomId", "0"}, {"name", "Just one"}, {"limit", 1}, {"roles", QJsonArray{}},
            {"pttOnly", false} });
        const QString room = made.value("roomId").toString();
        QVERIFY(!room.isEmpty());
        QVERIFY(!joinCall(owner, place->voice, ownerId_).contains("error"));
        owner.collect(300);
        owner.forget();

        auto joinInto = [&](ProtocolClient& c, const QString& userId, const QJsonValue& roomId) {
            if (callTicket(c, place->voice).contains("error")) return QJsonObject{ {"error", "no ticket"} };
            liveKit_.admit("c" + place->voice, "u" + userId);
            return callJoined(c, place->voice, { {"roomId", roomId} });
        };

        // Not a room's id: refused before anything.
        QCOMPARE(joinInto(b, idB_, QStringLiteral("room")).value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // a asks for the room with the join: in it at once, and never shown in the lobby on the way.
        const QJsonObject joined = joinInto(a, idA_, room);
        QVERIFY(!joined.contains("error"));
        QVERIFY(!joined.contains("roomError"));
        QCOMPARE(roomOf(joined.value("members").toArray(), idA_), room);
        bool seen = false;
        for (const Frame& u : owner.collect(400)) {
            if (u.magic != Magic::CallUpdate) continue;
            const QString where = roomOf(u.payload.value("members").toArray(), idA_);
            if (where.isEmpty()) continue;
            QCOMPARE(where, room);
            seen = true;
        }
        QVERIFY(seen);

        // b asks for it too, and it is full: in the call, in the lobby, and told why. A room that is not there: the same.
        QJsonObject full = joinInto(b, idB_, room);
        QCOMPARE(full.value("roomError").toString(), QStringLiteral("ROOM_FULL"));
        QCOMPARE(roomOf(full.value("members").toArray(), idB_), QStringLiteral("0"));
        b.send(Magic::CallLeave, {});
        QVERIFY(b.await(Magic::CallLeaveResponse, &f));
        full = joinInto(b, idB_, QStringLiteral("424242"));
        QCOMPARE(full.value("roomError").toString(), QStringLiteral("ROOM_NOT_FOUND"));
        QCOMPARE(roomOf(full.value("members").toArray(), idB_), QStringLiteral("0"));

        for (ProtocolClient* c : { &owner, &a, &b }) {
            c->send(Magic::CallLeave, {});
            c->await(Magic::CallLeaveResponse, &f);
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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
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
            c.send(Magic::ChatSend, request);
            return c.await(Magic::Error, answer, 1500);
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

        a.send(Magic::ChatSend, { {"content", seal("plain")}, {"channelId", showcase} });
        QVERIFY(a.await(Magic::Error, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // A picture, a video with its poster, and a link; each reaching whoever sees the channel.
        QVERIFY(!post(a, showcase, QStringLiteral("picture"), { loose }, &f));
        QVERIFY(b.await(Magic::ChatMessage, &f));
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
        QVERIFY(b.await(Magic::ChatMessage, &f));

        QVERIFY(!post(a, showcase, QStringLiteral("link"), {}, &f));
        QVERIFY(b.await(Magic::ChatMessage, &f));
        const QString link = f.payload.value("message").toObject().value("id").toString();

        // The gallery: newest first, all of it or one kind, a page from an item on.
        auto gallery = [&](const QJsonObject& request, QStringList* kinds) {
            b.send(Magic::MediaList, request);
            if (!b.await(Magic::MediaListResponse, &f)) return false;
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
        b.send(Magic::MsgDelete, { {"messageId", link}, {"channelId", showcase} });
        QVERIFY(b.await(Magic::MsgDelete, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(Magic::RoleManage, { {"action", QStringLiteral("update")}, {"roleId", keepers},
                                        {"permissions", QString::number(ManageMedia)} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.status, quint32(0));

        b.collect(300); b.forget();
        b.send(Magic::MsgDelete, { {"messageId", link}, {"channelId", showcase} });
        QVERIFY2(b.await(Magic::MsgDeleteBroadcast, &f), "a media manager could not delete an item");
        QCOMPARE(f.payload.value("messageId").toString(), link);

        QVERIFY2(changeRole(idB_, QStringLiteral("Gallery keepers"), false, &why), qPrintable(why));
        dropRoles(owner, { keepers });

        QVERIFY(gallery({ {"channelId", showcase}, {"filter", "all"} }, &kinds));
        QCOMPARE(kinds, QStringList({ "video", "picture" }));

        // Comments: a thread started from an item, never from nothing, kept out of the channel tree.
        b.send(Magic::ThreadCreate, { {"channelId", showcase}, {"name", "Loose talk"} });
        QVERIFY(b.await(Magic::ThreadCreateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        b.send(Magic::ThreadCreate, { {"channelId", showcase}, {"name", "Comments"}, {"messageId", picture} });
        QVERIFY(b.await(Magic::ThreadCreateResponse, &f));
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
        a.send(Magic::MsgDelete, { {"messageId", picture}, {"channelId", showcase} });

        bool threadGone = false;
        for (int i = 0; i < 6 && !threadGone && b.await(Magic::ThreadUpdate, &f); ++i)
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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t key = keyIn(tree, gallery);
        auto seal = [key](const QString& words) { return QString::fromStdString(NCCrypt(key).msgEncrypt(words.toStdString())); };
        QVERIFY(everyoneAlso(owner, CreateMedia));
        EveryoneBack everyoneBack{ *this, owner };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        QString error;
        auto upload = [&](const QByteArray& bytes) { return uploadBlob(a, bytes, QString(), &error); };
        auto post = [&](const QString& channel, const QString& kind, const QStringList& files) {
            a.send(Magic::ChatSend, { {"content", seal(QStringLiteral("{\"title\":\"t\",\"body\":\"\"}"))}, {"channelId", channel},
                                      {"kind", "media"}, {"media", kind}, {"attachments", QJsonArray::fromStringList(files)} });
            Frame refused;
            if (a.await(Magic::Error, &refused, 1500)) return QStringLiteral("!") + refused.payload.value("error").toString();
            Frame seen;
            if (!b.await(Magic::ChatMessage, &seen)) return QString();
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

        b.send(Magic::MediaList, { {"channelId", gallery}, {"filter", "audio"}, {"ref", "picker"} });
        QVERIFY(b.await(Magic::MediaListResponse, &f));
        QCOMPARE(f.payload.value("items").toArray().size(), 3);
        QCOMPARE(f.payload.value("ref").toString(), QStringLiteral("picker"));

        // An album: a sealed name, the channel's own sounds only, by whoever may add items.
        auto edit = [&](ProtocolClient& c, const QJsonObject& request) {
            c.send(Magic::MediaAlbumEdit, request);
            return c.await(Magic::MediaAlbumEditResponse, &f) && f.status == 0 ? QString() : f.payload.value("error").toString(QStringLiteral("?"));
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
        QVERIFY2(b.await(Magic::MediaAlbumUpdate, &f), "a new album was not told");
        QCOMPARE(f.payload.value("albumId").toString(), album);

        b.send(Magic::MediaAlbums, { {"channelId", gallery} });
        QVERIFY(b.await(Magic::MediaAlbumsResponse, &f));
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

        b.send(Magic::MediaAlbum, { {"albumId", album} });
        QVERIFY(b.await(Magic::MediaAlbumResponse, &f));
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
        a.send(Magic::MsgDelete, { {"messageId", third}, {"channelId", gallery} });
        QVERIFY2(b.await(Magic::MediaAlbumUpdate, &f), "an album that lost an item was not told");
        b.collect(300); b.forget();
        b.send(Magic::MediaAlbum, { {"albumId", album} });
        QVERIFY(b.await(Magic::MediaAlbumResponse, &f));
        QCOMPARE(f.payload.value("album").toObject().value("items").toArray(), (QJsonArray{ sound, second }));
        QCOMPARE(f.payload.value("album").toObject().value("coverId").toString(), QString());
        QCOMPARE(f.payload.value("mayEdit").toBool(), true);

        // Deleted by the manager; its items stay where they are.
        QCOMPARE(edit(b, { {"op", "delete"}, {"albumId", album} }), QString());
        QVERIFY(auditPage(owner, { {"action", "message.album_delete"} }, &f));
        QVERIFY(!aboutTarget(f, gallery).isEmpty());
        b.send(Magic::MediaAlbum, { {"albumId", album} });
        QVERIFY(b.await(Magic::MediaAlbumResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ALBUM_NOT_FOUND"));
        b.send(Magic::MediaList, { {"channelId", gallery}, {"filter", "all"} });
        QVERIFY(b.await(Magic::MediaListResponse, &f));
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
        b.send(Magic::MediaAlbum, { {"albumId", hidden} });
        QVERIFY(b.await(Magic::MediaAlbumResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ALBUM_NOT_FOUND"));
        b.send(Magic::MediaAlbums, { {"channelId", other} });
        QVERIFY(b.await(Magic::MediaAlbumsResponse, &f));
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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t key = keyIn(tree, gallery);
        auto seal = [key](const QString& words) { return QString::fromStdString(NCCrypt(key).msgEncrypt(words.toStdString())); };
        QVERIFY(everyoneAlso(owner, CreateMedia));
        EveryoneBack everyoneBack{ *this, owner };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        QString error;
        auto upload = [&](const QByteArray& bytes) { return uploadBlob(a, bytes, QString(), &error); };
        auto post = [&](const QString& kind, const QStringList& files) {
            a.send(Magic::ChatSend, { {"content", seal(QStringLiteral("{\"title\":\"t\",\"body\":\"\"}"))}, {"channelId", gallery},
                                      {"kind", "media"}, {"media", kind}, {"attachments", QJsonArray::fromStringList(files)} });
            Frame seen;
            if (!b.await(Magic::ChatMessage, &seen)) return QString();
            return seen.payload.value("message").toObject().value("id").toString();
        };
        auto edit = [&](ProtocolClient& c, const QJsonObject& request) {
            c.send(Magic::MediaAlbumEdit, request);
            return c.await(Magic::MediaAlbumEditResponse, &f) && f.status == 0 ? QString() : f.payload.value("error").toString(QStringLiteral("?"));
        };
        auto fetches = [&](ProtocolClient& c, const QString& id) {
            QString why;
            return !fetchBlob(c, id, &why).isEmpty();
        };
        auto summary = [&]() {
            b.send(Magic::MediaAlbums, { {"channelId", gallery} });
            return b.await(Magic::MediaAlbumsResponse, &f) ? f.payload.value("albums").toArray().at(0).toObject() : QJsonObject();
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
        a.send(Magic::MsgDelete, { {"messageId", picture}, {"channelId", gallery} });
        QVERIFY2(b.await(Magic::MediaAlbumUpdate, &f), "an album whose cover went was not told");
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
        b.send(Magic::MsgEdit, { {"messageId", sound}, {"channelId", gallery}, {"content", seal("{\"title\":\"t\",\"body\":\"\"}")},
                                 {"attachments", QJsonArray{ fresh }} });
        QVERIFY(b.await(Magic::MsgEdit, &f));
        QVERIFY(f.status != 0);
        a.send(Magic::MsgEdit, { {"messageId", sound}, {"channelId", gallery}, {"content", seal("{\"title\":\"t\",\"body\":\"\"}")},
                                 {"attachments", QJsonArray{ "nothex" }} });
        QVERIFY(a.await(Magic::MsgEdit, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        a.send(Magic::MsgEdit, { {"messageId", sound}, {"channelId", gallery}, {"content", seal("{\"title\":\"t\",\"body\":\"\"}")},
                                 {"attachments", QJsonArray{ fresh }}, {"dropAttachments", QJsonArray{ soundCover }} });
        QVERIFY2(b.await(Magic::MsgEditBroadcast, &f), "a sound's new cover was refused");
        QVERIFY2(fetches(b, fresh), "a sound's new cover could not be fetched");
        QVERIFY2(!fetches(b, soundCover), "a sound's old cover was kept");
        QVERIFY2(fetches(b, soundFile), "the sound itself went with its old cover");

        // Only a media item's own pictures: never with a plain message.
        a.send(Magic::ChatSend, { {"content", seal("hello")}, {"channelId", talk} });
        QVERIFY(b.await(Magic::ChatMessage, &f));
        const QString said = f.payload.value("message").toObject().value("id").toString();
        a.collect(300); a.forget();
        a.send(Magic::MsgEdit, { {"messageId", said}, {"channelId", talk}, {"content", seal("hello again")},
                                 {"attachments", QJsonArray{ upload(QByteArray(100, 'h')) }} });
        QVERIFY(a.await(Magic::MsgEdit, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
    }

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
        struct RoleGone { TestProtocolCalls& t; ProtocolClient& o; QString id; ~RoleGone() { t.dropRoles(o, { id }); } } roleGone{ *this, owner, keepers };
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
            a.send(Magic::ChatSend, { {"content", QStringLiteral("sealed")}, {"channelId", channel}, {"kind", "media"}, {"media", kind},
                                      {"attachments", QJsonArray::fromStringList(files)} });
            Frame seen;
            for (int i = 0; i < 6 && a.await(Magic::ChatMessage, &seen); ++i)
                if (seen.payload.value("message").toObject().value("channelId").toString() == channel)
                    return seen.payload.value("message").toObject().value("id").toString();
            return QString();
        };
        const QString video = post(clips, QStringLiteral("video"), { uploadBlob(a, QByteArray(700, 'v'), QString(), &error) });
        const QString picture = post(clips, QStringLiteral("picture"), { uploadBlob(a, QByteArray(300, 'p'), QString(), &error) });
        const QString hidden = post(vault, QStringLiteral("video"), { uploadBlob(a, QByteArray(700, 'h'), QString(), &error) });
        QVERIFY2(!video.isEmpty() && !picture.isEmpty() && !hidden.isEmpty(), qPrintable(error));

        const auto ask = [&](ProtocolClient& c, Magic magic, Magic answer, QJsonObject body) {
            body["channelId"] = place->streaming;
            return callAsk(c, magic, answer, body);
        };
        const auto start = [&](ProtocolClient& c, const QString& source, const QString& item, double ms = 60000) {
            return ask(c, Magic::WatchStart, Magic::WatchStartResponse, { {"sourceChannelId", source}, {"itemId", item}, {"durationMs", ms} });
        };
        const auto control = [&](ProtocolClient& c, const char* action, double at = -1) {
            QJsonObject body{ {"action", action} };
            if (at >= 0) body["positionMs"] = at;
            return ask(c, Magic::WatchControl, Magic::WatchControlResponse, body);
        };
        // The first state told to @p c that @p wanted holds for: states come in order, so earlier ones are passed over.
        const auto stateWhere = [&](ProtocolClient& c, const std::function<bool(const QJsonObject&)>& wanted) {
            Frame fr;
            for (int i = 0; i < 12 && c.await(Magic::WatchState, &fr, 3000); ++i)
                if (wanted(fr.payload)) return fr.payload;
            return QJsonObject{ {"none", true} };
        };

        // Only from inside the call.
        QCOMPARE(start(a, clips, video).value("error").toString(), QStringLiteral("NOT_IN_CALL"));
        QCOMPARE(joinCall(a, place->streaming, idA_).value("status").toString(), QStringLiteral("success"));
        QCOMPARE(joinCall(b, place->streaming, idB_).value("status").toString(), QStringLiteral("success"));
        struct Leave { ProtocolClient& a; ProtocolClient& b; ~Leave() { for (ProtocolClient* c : { &a, &b }) callAsk(*c, Magic::CallLeave, Magic::CallLeaveResponse, {}); } } leave{ a, b };
        QCOMPARE(ask(owner, Magic::WatchGet, Magic::WatchGetResponse, {}).value("error").toString(), QStringLiteral("NOT_IN_CALL"));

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
        QCOMPARE(ask(b, Magic::WatchSettings, Magic::WatchSettingsResponse, { {"everyonePause", true} }).value("error").toString(),
                 QStringLiteral("FORBIDDEN"));
        QCOMPARE(ask(a, Magic::WatchSettings, Magic::WatchSettingsResponse, { {"everyonePause", true} }).value("status").toString(),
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
        QCOMPARE(ask(b, Magic::WatchStatus, Magic::WatchStatusResponse, { {"load", "loading"}, {"percent", 40} }).value("status").toString(),
                 QStringLiteral("success"));
        state = stateWhere(a, [this](const QJsonObject& st) { return st.value("viewers").toObject().contains(idB_); });
        QCOMPARE(state.value("viewers").toObject().value(idB_).toObject().value("percent").toInt(), 40);
        QCOMPARE(ask(b, Magic::WatchStatus, Magic::WatchStatusResponse, { {"load", "done"} }).value("error").toString(),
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
        QCOMPARE(ask(b, Magic::WatchStop, Magic::WatchStopResponse, {}).value("error").toString(), QStringLiteral("FORBIDDEN"));
        b.collect(200); b.forget();
        QCOMPARE(callAsk(a, Magic::CallLeave, Magic::CallLeaveResponse, {}).value("status").toString(), QStringLiteral("success"));
        QCOMPARE(stateWhere(b, [](const QJsonObject& st) { return !st.value("active").toBool(true); }).value("active").toBool(), false);

        // Back, and a deleted item ends the session showing it.
        QCOMPARE(joinCall(a, place->streaming, idA_).value("status").toString(), QStringLiteral("success"));
        QCOMPARE(start(a, clips, video).value("status").toString(), QStringLiteral("success"));
        b.collect(300); b.forget();
        a.send(Magic::MsgDelete, { {"messageId", video}, {"channelId", clips} });
        QCOMPARE(stateWhere(b, [](const QJsonObject& st) { return !st.value("active").toBool(true); }).value("active").toBool(), false);
        QCOMPARE(ask(a, Magic::WatchGet, Magic::WatchGetResponse, {}).value("active").toBool(), false);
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
        struct RoleGone { TestProtocolCalls& t; ProtocolClient& o; QString id; ~RoleGone() { t.dropRoles(o, { id }); } } roleGone{ *this, owner, hosts };
        QVERIFY(setRole(owner, idA_, hosts, true));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        auto save = [&](const QJsonObject& extra) {
            QJsonObject body{ {"channelId", place->voice}, {"roomId", "0"}, {"name", "Town hall"}, {"limit", 40}, {"roles", QJsonArray{}},
                              {"pttOnly", false}, {"stage", true}, {"speakerRoles", QJsonArray{ hosts }}, {"maxSpeakers", 1}, {"hands", true} };
            for (auto it = extra.constBegin(); it != extra.constEnd(); ++it) body[it.key()] = it.value();
            return callAsk(owner, Magic::CallRoomSave, Magic::CallRoomSaveResponse, body);
        };

        // A stage's audience is bounded, up to two hundred, and so is its stage.
        QCOMPARE(save({ {"limit", 0} }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(save({ {"limit", 201} }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(save({ {"maxSpeakers", 9} }).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        const QJsonObject made = save({});
        const QString hall = made.value("roomId").toString();
        QVERIFY2(!hall.isEmpty(), qPrintable(made.value("error").toString()));
        const QJsonObject listed = callAsk(a, Magic::CallRooms, Magic::CallRoomsResponse, { {"channelId", place->voice} });
        QCOMPARE(listed.value("rooms").toArray().first().toObject().value("stage").toBool(), true);
        QCOMPARE(listed.value("rooms").toArray().first().toObject().value("maxSpeakers").toInt(), 1);

        // What LiveKit was told last about someone's microphone.
        const auto canSpeak = [&](const QString& userId) {
            const auto told = liveKit_.callsOf("UpdateParticipant", "u" + userId);
            return told.isEmpty() ? std::optional<bool>() : std::optional<bool>(told.last().body.value("permission").toObject().value("canPublish").toBool());
        };
        const auto move = [&](ProtocolClient& c) {
            return callAsk(c, Magic::CallMove, Magic::CallMoveResponse, { {"channelId", place->voice}, {"roomId", hall} });
        };
        const auto hand = [&](ProtocolClient& c, const char* action) {
            return callAsk(c, Magic::CallHand, Magic::CallHandResponse, { {"action", action} });
        };
        const auto stage = [&](const QString& userId, const char* action) {
            return callAsk(owner, Magic::CallModerate, Magic::CallModerateResponse,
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
        QCOMPARE(callAsk(b, Magic::CallTalk, Magic::CallTalkResponse, { {"mode", "broadcast"} }).value("error").toString(),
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
        QCOMPARE(callAsk(a, Magic::CallModerate, Magic::CallModerateResponse,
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
        QCOMPARE(callAsk(a, Magic::CallModerate, Magic::CallModerateResponse,
                         { {"channelId", place->voice}, {"userId", ownerId_}, {"action", "stage_down"} }).value("error").toString(),
                 QStringLiteral("FORBIDDEN"));
        callAsk(owner, Magic::CallLeave, Magic::CallLeaveResponse, {});

        // Every stage change by a moderator is in the log.
        QVERIFY(auditPage(owner, { {"action", "member.call_stage_up"} }, &f));
        QVERIFY(!f.payload.value("entries").toArray().isEmpty());

        for (ProtocolClient* c : { &a, &b }) callAsk(*c, Magic::CallLeave, Magic::CallLeaveResponse, {});
    }
};

QTEST_MAIN(TestProtocolCalls)
#include "tst_protocol_calls.moc"
