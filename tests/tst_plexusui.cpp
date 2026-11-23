/**
 * @file tst_plexusui.cpp
 * @brief The decisions behind the cross-server DM screens (17g-2b): the New message dialog's To field, the same outcome
 *        for a name found and a name not found, the send state lines, the rows' lines, the Requests view's cards, and
 *        the peer-head gossip; who is who in a call across servers and where it lives (17g-4).
 * @author SashexSRB
 */

#include <QtTest>

#include "src/network/wire/DmWire.h"
#include "src/controllers/plexus/PlexusUi.h"
#include "src/crypto/KeyLog.h"
#include "src/model/PeerRef.h"
#include "src/network/wire/DmControl.h"
#include "src/voice/call/CallPeers.h"

#include <sodium.h>

using namespace synapsys::controller;
using namespace synapsys::network;
using plexusui::To;
namespace DmControl = synapsys::utils::DmControl;

namespace {
    const QString kTag = QStringLiteral("0123456789abcdef0123456789abcdef");
    const QString kOtherTag = QStringLiteral("fedcba9876543210fedcba9876543210");

    keylog::SignedHead head(quint64 size, char rootByte, char sigByte = 's') {
        keylog::SignedHead h;
        h.size = size;
        h.root = QByteArray(32, rootByte);
        h.timestampMs = 1700000000000;
        h.signature = QByteArray(64, sigByte);
        return h;
    }

    FirstContactStore::HeldRequest held(const QString& from, qint64 at, const QString& preview = QString(), bool tooLarge = false) {
        FirstContactStore::HeldRequest r;
        r.fromUserId = from;
        r.receivedMs = at;
        r.preview = preview;
        r.firstTooLarge = tooLarge;
        return r;
    }
}

class TestPlexusUi : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QVERIFY(sodium_init() >= 0); }

    // --- New message ------------------------------------------------------------------------

    void toFieldDecisions() {
        const QStringList linked{ QStringLiteral("kestrel"), QStringLiteral("basalt") };
        auto kind = [&](const QString& typed, bool known = true) { return plexusui::readTo(typed, linked, known).kind; };

        QCOMPARE(kind(QString()), To::Kind::Empty);
        QCOMPARE(kind(QStringLiteral("   ")), To::Kind::Empty);

        // Here: a name, or a name mentioned with one '@'.
        To local = plexusui::readTo(QStringLiteral(" robin "), linked, true);
        QCOMPARE(local.kind, To::Kind::Local);
        QCOMPARE(local.name, QStringLiteral("robin"));
        QCOMPARE(plexusui::readTo(QStringLiteral("@robin"), linked, true).name, QStringLiteral("robin"));
        QCOMPARE(kind(QStringLiteral("@robin")), To::Kind::Local);

        // A linked server: name@alias, the alias in any case.
        To remote = plexusui::readTo(QStringLiteral("juno@Kestrel"), linked, true);
        QCOMPARE(remote.kind, To::Kind::Remote);
        QCOMPARE(remote.name, QStringLiteral("juno"));
        QCOMPARE(remote.alias, QStringLiteral("kestrel"));

        // Not linked: said, nothing asked; before the linked servers are known, taken (the lookup waits for them).
        To aurora = plexusui::readTo(QStringLiteral("sky@aurora"), linked, true);
        QCOMPARE(aurora.kind, To::Kind::NotLinked);
        QCOMPARE(aurora.alias, QStringLiteral("aurora"));
        QCOMPARE(kind(QStringLiteral("sky@aurora"), false), To::Kind::Remote);

        // A contact link goes the 17b way.
        QCOMPARE(kind(QStringLiteral("synapsys://chat.example/u/juno#00.11")), To::Kind::ContactLink);
        QCOMPARE(kind(QStringLiteral("SYNAPSYS://x")), To::Kind::ContactLink);

        // Anything else.
        for (const char* bad : { "two words", "juno@@kestrel", "@juno@kestrel", "juno@", "juno@1kestrel", "a", "juno@kes trel",
                                 "-juno", "juno@kestrel.example" })
            QVERIFY2(kind(QString::fromLatin1(bad)) == To::Kind::Invalid, bad);
    }

    void foundAndNotFoundOpenTheSame() {
        using S = dmwire::Lookup::Status;
        QCOMPARE(plexusui::afterLookup(S::Found), plexusui::Opens::PendingConversation);
        QCOMPARE(plexusui::afterLookup(S::NotFound), plexusui::afterLookup(S::Found));
        QCOMPARE(plexusui::afterLookup(S::NotLinked), plexusui::Opens::NotLinkedNotice);
        for (S s : { S::Unreachable, S::NotSupported, S::RateLimited, S::LogForked, S::Other })
            QCOMPARE(plexusui::afterLookup(s), plexusui::Opens::FailedNotice);

        // Not found: a store key like a found one's (same tag, a userId), the same each time, never a server's id.
        const QString key = peer::unansweredKey(kTag, QStringLiteral("Nobody"));
        QVERIFY(peer::isRemote(key));
        QVERIFY(peer::isKey(key));
        QCOMPARE(peer::tagOf(key), kTag);
        QVERIFY(synapsys::model::ids::isUserId(peer::userIdOf(key)));
        QVERIFY(peer::userIdOf(key).toULongLong() >= (quint64(1) << 63));
        QCOMPARE(key, peer::unansweredKey(kTag, QStringLiteral("nobody")));
        QVERIFY(key != peer::unansweredKey(kOtherTag, QStringLiteral("nobody")));
        QVERIFY(key != peer::unansweredKey(kTag, QStringLiteral("nobody2")));
        QVERIFY(peer::isUnanswered(key));
        QVERIFY(peer::numericId(key) != 0);
        QVERIFY(peer::unansweredKey(QStringLiteral("nottag"), QStringLiteral("x")).isEmpty());
        QVERIFY(peer::unansweredKey(kTag, QString()).isEmpty());

        // A found person's key, and anyone here, are never taken for one.
        QVERIFY(!peer::isUnanswered(peer::remoteKey(kTag, QStringLiteral("4021"))));
        QVERIFY(!peer::isUnanswered(peer::remoteKey(kTag, QStringLiteral("9223372036854775807"))));
        QVERIFY(!peer::isUnanswered(QStringLiteral("17")));
        QVERIFY(!peer::isUnanswered(QStringLiteral("9223372036854775808")));

        // Shown alike: name@alias once the name is noted.
        QCOMPARE(peer::shown(QStringLiteral("nobody"), peer::userIdOf(key), QStringLiteral("kestrel")), QStringLiteral("nobody@kestrel"));
        QCOMPARE(peer::shown(QStringLiteral("juno"), QStringLiteral("4021"), QStringLiteral("kestrel")), QStringLiteral("juno@kestrel"));

        // And their first messages stand alike: queued, so the same line and row line while the link is up or down.
        for (bool up : { true, false }) {
            QCOMPARE(plexusui::sendLine(dmwire::SendState::Queued, up), plexusui::sendLine(dmwire::SendState::Queued, up));
            QCOMPARE(plexusui::rowLine(1, up, true).kind, up ? plexusui::RowLine::Kind::RequestSent : plexusui::RowLine::Kind::Waiting);
        }

        // A found one's request is delivered once held: drawn as the queued one with the link up (no line).
        QCOMPARE(plexusui::sendLine(dmwire::SendState::Delivered, true), plexusui::sendLine(dmwire::SendState::Queued, true));
        QCOMPARE(plexusui::rowLine(0, true, true).kind, plexusui::rowLine(1, true, true).kind);
    }

    // --- State lines ----------------------------------------------------------------------------

    void sendLines() {
        using L = plexusui::SendLine;
        using St = dmwire::SendState;
        QCOMPARE(plexusui::sendLine(St::None, true), L::None);
        QCOMPARE(plexusui::sendLine(St::None, false), L::None);
        QCOMPARE(plexusui::sendLine(St::Queued, true), L::None);
        QCOMPARE(plexusui::sendLine(St::Queued, false), L::Waiting);
        QCOMPARE(plexusui::sendLine(St::Delivered, true), L::None);
        QCOMPARE(plexusui::sendLine(St::Delivered, false), L::None);
        for (bool up : { true, false }) {
            QCOMPARE(plexusui::sendLine(St::Expired, up), L::NotSent);
            QCOMPARE(plexusui::sendLine(St::Refused, up), L::NotSent);
        }
    }

    void rowLines() {
        using K = plexusui::RowLine::Kind;
        QCOMPARE(plexusui::rowLine(0, true, false).kind, K::Usual);
        QCOMPARE(plexusui::rowLine(0, false, false).kind, K::Usual);
        QCOMPARE(plexusui::rowLine(3, true, false).kind, K::Usual);
        const plexusui::RowLine waiting = plexusui::rowLine(3, false, false);
        QCOMPARE(waiting.kind, K::Waiting);
        QCOMPARE(waiting.count, 3);
        QCOMPARE(plexusui::rowLine(0, false, true).kind, K::RequestSent);
        QCOMPARE(plexusui::rowLine(2, false, true).kind, K::Waiting);
    }

    void sendStatesByMessage() {
        const QString juno = peer::remoteKey(kTag, QStringLiteral("4021"));
        const QString mika = peer::remoteKey(kOtherTag, QStringLiteral("77"));
        dmwire::SendStates states;
        const QString a = dmwire::newSendId(), b = dmwire::newSendId(), c = dmwire::newSendId(), d = dmwire::newSendId(),
                      e = dmwire::newSendId();
        states.sent(a, juno, QStringLiteral("m1"));
        states.sent(b, juno, QStringLiteral("m2"));
        states.sent(c, juno, QString());           // a control: never counted
        states.sent(d, mika, QStringLiteral("m3"));
        for (const QString& id : { a, b, c, d }) states.apply(id, dmwire::SendState::Queued);
        QCOMPARE(states.queuedFor(juno), 2);
        QCOMPARE(states.queuedFor(mika), 1);

        // Refused, then tried again under a new send id (the same message): the newest send counts.
        states.apply(b, dmwire::SendState::Refused, QStringLiteral("DEVICES_CHANGED"));
        QCOMPARE(states.queuedFor(juno), 1);
        QCOMPARE(states.entryOfMessage(juno, QStringLiteral("m2"))->error, QStringLiteral("DEVICES_CHANGED"));
        states.sent(e, juno, QStringLiteral("m2"));
        states.apply(e, dmwire::SendState::Queued);
        QCOMPARE(states.entryOfMessage(juno, QStringLiteral("m2"))->state, dmwire::SendState::Queued);
        QCOMPARE(states.queuedFor(juno), 2);
        const QList<dmwire::SendStates::Entry> to = states.messagesTo(juno);
        QCOMPARE(to.size(), 2);
        QCOMPARE(to.at(0).messageId, QStringLiteral("m1"));
        QCOMPARE(to.at(1).messageId, QStringLiteral("m2"));
        QVERIFY(!states.entryOfMessage(juno, QStringLiteral("m3")));
        QVERIFY(!states.entryOfMessage(juno, QString()));
    }

    void unansweredLivesLikeAFoundRequest() {
        using St = dmwire::SendState;
        const qint64 day = 24LL * 3600 * 1000;
        const qint64 t0 = 1700000000000;

        // What a found request's home server says over time (statuses), against what the client derives for an
        // address nobody was found at from the link and the clock alone: the same states, so the same lines.
        struct Case { const char* name; QList<QPair<qint64, bool>> link; St found; };
        const QList<Case> cases{
            { "link up when written", { { 0, true } }, St::Delivered },
            { "down, then up after two days", { { 0, false }, { 2 * day, true } }, St::Delivered },
            { "down for six days", { { 0, false }, { 6 * day, false } }, St::Queued },
            { "down for eight days", { { 0, false }, { 8 * day, false } }, St::Expired },
            { "down eight days, then up", { { 0, false }, { 8 * day, false }, { 9 * day, true } }, St::Expired },
        };
        for (const Case& c : cases) {
            St unanswered = St::Queued;
            for (const auto& [at, up] : c.link) unanswered = plexusui::unansweredState(unanswered, up, t0, t0 + at);
            QVERIFY2(unanswered == c.found, c.name);
            const bool upNow = c.link.last().second;
            QVERIFY2(plexusui::sendLine(unanswered, upNow) == plexusui::sendLine(c.found, upNow), c.name);
        }

        // Final states stay; a clock set back keeps it queued.
        QCOMPARE(plexusui::unansweredState(St::Delivered, false, t0, t0 + 30 * day), St::Delivered);
        QCOMPARE(plexusui::unansweredState(St::Refused, true, t0, t0), St::Refused);
        QCOMPARE(plexusui::unansweredState(St::Queued, false, t0, t0 - day), St::Queued);
        QCOMPARE(plexusui::unansweredState(St::Queued, false, t0, t0 + plexusui::kQueueLifeMs), St::Expired);
    }

    void sendStatesSurviveARestart() {
        const QString juno = peer::remoteKey(kTag, QStringLiteral("4021"));
        const QString robin = peer::remoteKey(kOtherTag, QStringLiteral("5"));
        dmwire::SendStates states;
        const QString a = dmwire::newSendId(), b = dmwire::newSendId(), c = dmwire::newSendId(), d = dmwire::newSendId();
        states.sent(a, juno, QStringLiteral("m1"), false, 1000);
        states.markFirst(a);
        states.apply(a, dmwire::SendState::Queued);
        states.sent(b, juno, QStringLiteral("m2"), true, 2000);
        states.apply(b, dmwire::SendState::Queued);
        states.apply(b, dmwire::SendState::Refused, QStringLiteral("DEVICES_CHANGED"));
        states.sent(c, juno, QString(), false, 3000);       // a control: not kept
        states.apply(c, dmwire::SendState::Queued);
        states.sent(d, robin, QStringLiteral("m3"), false, 4000);   // a conversation that keeps nothing: not kept
        states.apply(d, dmwire::SendState::Queued);
        const QJsonArray kept = states.toJson([&](const QString& p) { return p == juno; });
        QCOMPARE(kept.size(), 2);

        dmwire::SendStates back;
        back.fromJson(kept);
        QCOMPARE(back.size(), 2);
        const auto first = back.entry(a);
        QVERIFY(first && first->first && !first->edit && first->sentMs == 1000);
        QCOMPARE(first->state, dmwire::SendState::Queued);
        const auto edit = back.entry(b);
        QVERIFY(edit && edit->edit);
        QCOMPARE(edit->state, dmwire::SendState::Refused);
        QCOMPARE(edit->error, QStringLiteral("DEVICES_CHANGED"));

        // A later status still moves it on.
        QVERIFY(back.apply(a, dmwire::SendState::Delivered));
        QCOMPARE(back.stateOfMessage(juno, QStringLiteral("m1")), dmwire::SendState::Delivered);

        // Malformed rows are left out; what is held already stays.
        QJsonArray bad = kept;
        bad.append(QJsonObject{ { "id", "x" }, { "peer", juno }, { "message", "m9" }, { "state", 1 }, { "at", 1.0 } });
        bad.append(QJsonObject{ { "id", dmwire::newSendId() }, { "peer", "17" }, { "message", "m9" }, { "state", 1 }, { "at", 1.0 } });
        bad.append(QJsonObject{ { "id", dmwire::newSendId() }, { "peer", juno }, { "message", "m9" }, { "state", 9 }, { "at", 1.0 } });
        bad.append(QJsonObject{ { "id", dmwire::newSendId() }, { "peer", juno }, { "message", "m9" }, { "state", 1 }, { "at", 0.0 } });
        bad.append(QJsonObject{ { "id", dmwire::newSendId() }, { "peer", juno }, { "message", "m9" }, { "state", 4 }, { "at", 5.0 },
                                { "error", "not a word" } });
        dmwire::SendStates again;
        again.fromJson(bad);
        QCOMPARE(again.size(), 3);
        QVERIFY(again.entryOfMessage(juno, QStringLiteral("m9"))->error.isEmpty());

        // Error words as the servers write them, nothing else.
        QCOMPARE(dmwire::errorWord(QStringLiteral("NO_DM_SESSION")), QStringLiteral("NO_DM_SESSION"));
        QVERIFY(dmwire::errorWord(QStringLiteral("no")).isEmpty());
        QVERIFY(dmwire::errorWord(QString(65, QLatin1Char('A'))).isEmpty());
        QVERIFY(dmwire::errorWord(QStringLiteral("A\nB")).isEmpty());
    }

    void unansweredRangeIsLocalOnly() {
        // No frame may name an id in the range kept for addresses nobody was found at.
        QJsonObject frame{ { "fromUserId", QStringLiteral("9223372036854775808") } };
        QVERIFY(!dmwire::normalize(frame, kTag, QStringLiteral("fromUserId")));
        QJsonObject local{ { "fromUserId", QStringLiteral("9223372036854775809") } };
        QVERIFY(!dmwire::normalize(local, QString()));
        QJsonObject fine{ { "fromUserId", QStringLiteral("9223372036854775807") } };
        QVERIFY(dmwire::normalize(fine, kTag, QStringLiteral("fromUserId")));
        QCOMPARE(fine.value("fromUserId").toString(), peer::remoteKey(kTag, QStringLiteral("9223372036854775807")));

        // The own-device name marker: a remote key and a username, nothing else.
        const QString key = peer::remoteKey(kTag, QStringLiteral("4021"));
        QString k, n;
        QVERIFY(DmControl::parsePeerName(DmControl::encodePeerName(key, QStringLiteral("juno")), k, n));
        QCOMPARE(k, key);
        QCOMPARE(n, QStringLiteral("juno"));
        QCOMPARE(DmControl::parse(DmControl::encodePeerName(key, QStringLiteral("juno"))), DmControl::Kind::PeerName);
        QVERIFY(!DmControl::parsePeerName(DmControl::encodePeerName(QStringLiteral("17"), QStringLiteral("juno")), k, n));
        QVERIFY(!DmControl::parsePeerName(DmControl::encodePeerName(key, QStringLiteral("no way")), k, n));
    }

    void anotherDeviceHoldsTheSameRequest() {
        using E = plexusui::Elsewhere;
        // A request went on A: A2 holds it, found or not; one held or under way already stays as it is.
        QCOMPARE(plexusui::pendingElsewhere(true, false, false, false), E::Hold);
        QCOMPARE(plexusui::pendingElsewhere(true, true, false, false), E::Hold);
        QCOMPARE(plexusui::pendingElsewhere(true, false, true, false), E::Ignore);
        QCOMPARE(plexusui::pendingElsewhere(true, false, false, true), E::Ignore);
        // Over on A: cleared for a found person; an address nobody was found at never stops being a request.
        QCOMPARE(plexusui::pendingElsewhere(false, false, true, false), E::Clear);
        QCOMPARE(plexusui::pendingElsewhere(false, true, true, false), E::Ignore);

        // Held, A2 shows what A shows: "Request sent", no waiting count of its own.
        for (bool up : { true, false }) QCOMPARE(plexusui::rowLine(0, up, true).kind, plexusui::RowLine::Kind::RequestSent);
    }

    void headsAroundAVerification() {
        // Told at once only on a fresh verification, never for rows read back at the start or an unverify.
        QVERIFY(keylog::tellOnVerified(false, true));
        QVERIFY(!keylog::tellOnVerified(std::nullopt, true));
        QVERIFY(!keylog::tellOnVerified(true, true));
        QVERIFY(!keylog::tellOnVerified(true, false));
        QVERIFY(!keylog::tellOnVerified(false, false));

        // A head taken from a verified conversation is answered once per verification.
        QVERIFY(keylog::replyWithHeads(true, true, false));
        QVERIFY(!keylog::replyWithHeads(true, true, true));
        QVERIFY(!keylog::replyWithHeads(false, true, false));
        QVERIFY(!keylog::replyWithHeads(true, false, false));

        // A verifies first and tells; B verifies later and tells; A answers once; B answers A's answer once; then quiet.
        bool aReplied = false, bReplied = false;
        int messages = 2;   // A's at its verification (ignored by B, not verified yet), B's at its own
        if (keylog::replyWithHeads(true, true, aReplied)) { aReplied = true; ++messages; }   // A hears B
        if (keylog::replyWithHeads(true, true, bReplied)) { bReplied = true; ++messages; }   // B hears A's answer: takes it
        if (keylog::replyWithHeads(true, true, aReplied)) ++messages;                         // A hears B's answer
        QCOMPARE(messages, 4);
        QVERIFY(aReplied && bReplied);

        // The own-device marker of an outstanding request.
        const QString key = peer::remoteKey(kTag, QStringLiteral("4021"));
        QString k;
        bool on = false;
        QVERIFY(DmControl::parsePeerPending(DmControl::encodePeerPending(key, true), k, on));
        QVERIFY(on);
        QCOMPARE(k, key);
        QVERIFY(DmControl::parsePeerPending(DmControl::encodePeerPending(key, false), k, on));
        QVERIFY(!on);
        QCOMPARE(DmControl::parse(DmControl::encodePeerPending(key, true)), DmControl::Kind::PeerPending);
        QVERIFY(!DmControl::parsePeerPending(DmControl::encodePeerPending(QStringLiteral("17"), true), k, on));
    }

    // --- Requests view ----------------------------------------------------------------------------

    void requestRowsLocalAndRemote() {
        const QString quill = peer::remoteKey(kTag, QStringLiteral("12"));
        const QString opening = peer::remoteKey(kTag, QStringLiteral("13"));
        const QString large = peer::remoteKey(kOtherTag, QStringLiteral("14"));
        const QString failed = peer::remoteKey(kOtherTag, QStringLiteral("15"));
        const QString robin = QStringLiteral("42");
        QHash<QString, FirstContactStore::HeldRequest> store{
            { quill, held(quill, 5000, QStringLiteral("  Hi!\nCould I join?  ")) },
            { opening, held(opening, 4000) },
            { large, held(large, 3000, QString(), true) },
            { failed, held(failed, 6000, QStringLiteral("hello")) },
            { robin, held(robin, 1000) },
        };
        const QHash<QString, QString> names{ { quill, QStringLiteral("quill") }, { robin, QStringLiteral("robin") } };
        const QHash<QString, QString> aliases{ { kTag, QStringLiteral("fernhill") }, { kOtherTag, QStringLiteral("basalt") } };

        const QList<plexusui::RequestRow> rows = plexusui::requestRows(
            { robin, quill, opening, large, failed, QStringLiteral("99") },
            [&](const QString& p) { return store.contains(p) ? std::optional(store.value(p)) : std::nullopt; },
            [&](const QString& p) { return names.value(p); },
            [&](const QString& p) { return aliases.value(peer::tagOf(p)); },
            [&](const QString& p) { return p == failed; });

        // One card per request held (none for someone without one), newest first.
        QCOMPARE(rows.size(), 5);
        QCOMPARE(rows.at(0).peer, failed);
        QCOMPARE(rows.at(1).peer, quill);
        QCOMPARE(rows.at(4).peer, robin);

        using Body = plexusui::RequestRow::Body;
        QCOMPARE(rows.at(0).body, Body::AcceptFailed);
        QCOMPARE(rows.at(1).body, Body::Text);
        QCOMPARE(rows.at(1).preview, QStringLiteral("Hi! Could I join?"));
        QCOMPARE(rows.at(1).address, QStringLiteral("quill@fernhill"));
        QCOMPARE(rows.at(1).alias, QStringLiteral("fernhill"));
        QVERIFY(rows.at(1).remote);
        QCOMPARE(rows.at(2).body, Body::Opening);
        QCOMPARE(rows.at(2).name, QStringLiteral("#13"));
        QCOMPARE(rows.at(2).address, QStringLiteral("#13@fernhill"));
        QCOMPARE(rows.at(3).body, Body::TooLarge);

        // One from here: no message rides in it, verified first; no server.
        QCOMPARE(rows.at(4).body, Body::VerifyFirst);
        QVERIFY(!rows.at(4).remote);
        QCOMPARE(rows.at(4).address, QStringLiteral("robin"));
        QVERIFY(rows.at(4).alias.isEmpty());
    }

    void ages() {
        using U = plexusui::Age::Unit;
        const qint64 now = 1700000000000;
        QCOMPARE(plexusui::ageOf(now, now).unit, U::JustNow);
        QCOMPARE(plexusui::ageOf(now + 5000, now).unit, U::JustNow);   // a clock set back
        QCOMPARE(plexusui::ageOf(now - 10 * 60000, now).unit, U::Minutes);
        QCOMPARE(plexusui::ageOf(now - 10 * 60000, now).count, 10);
        QCOMPARE(plexusui::ageOf(now - 3 * 3600000, now).unit, U::Hours);
        QCOMPARE(plexusui::ageOf(now - 3 * 3600000, now).count, 3);
        QCOMPARE(plexusui::ageOf(now - 2 * 86400000LL, now).unit, U::Days);
        QCOMPARE(plexusui::ageOf(now - 2 * 86400000LL, now).count, 2);
    }

    // --- Peer heads -------------------------------------------------------------------------------

    void peerHeadPayloads() {
        const QString fp = QString(64, QLatin1Char('a'));
        const keylog::SignedHead h = head(7, 'r');
        const QString payload = keylog::peerHeadPayload(fp, h);
        QVERIFY(!payload.isEmpty());
        QVERIFY(payload.size() <= keylog::kMaxPeerHeadChars);
        const auto back = keylog::parsePeerHeadPayload(payload);
        QVERIFY(back);
        QCOMPARE(back->fingerprint, fp);
        QVERIFY(back->head == h);

        // The marker around it, within its cap, read back as a peer head (never as a log head or a message).
        const QString marker = DmControl::encodePeerHead(payload);
        QString read;
        QVERIFY(DmControl::parsePeerHead(marker, read));
        QCOMPARE(read, payload);
        QCOMPARE(DmControl::parse(marker), DmControl::Kind::PeerHead);
        QVERIFY(!DmControl::parseLogHead(marker, read));
        QVERIFY(!DmControl::parsePeerHead(DmControl::encodePeerHead(QString(DmControl::kMaxPeerHead + 1, QLatin1Char('A'))), read));
        QVERIFY(!DmControl::parsePeerHead(DmControl::encodePeerHead(QStringLiteral("a b")), read));

        // Shapes: a fingerprint of 64 lower-case hex digits, a valid head, nothing else.
        QVERIFY(keylog::peerHeadPayload(QStringLiteral("abc"), h).isEmpty());
        QVERIFY(keylog::peerHeadPayload(fp, keylog::SignedHead{}).isEmpty());
        auto encode = [](const QJsonObject& o) { return QString::fromLatin1(QJsonDocument(o).toJson(QJsonDocument::Compact).toBase64()); };
        QVERIFY(!keylog::parsePeerHeadPayload(encode({ { "server", QString(64, QLatin1Char('A')) }, { "sth", h.toJson() } })));
        QVERIFY(!keylog::parsePeerHeadPayload(encode({ { "server", QString(63, QLatin1Char('a')) }, { "sth", h.toJson() } })));
        QVERIFY(!keylog::parsePeerHeadPayload(encode({ { "server", fp }, { "sth", h.toJson() }, { "x", 1 } })));
        QVERIFY(!keylog::parsePeerHeadPayload(encode({ { "server", fp } })));
        QVERIFY(!keylog::parsePeerHeadPayload(encode({ { "server", fp }, { "sth", QJsonObject{ { "size", 1 } } } })));
        QVERIFY(!keylog::parsePeerHeadPayload(QStringLiteral("not*base64")));
        QVERIFY(!keylog::parsePeerHeadPayload(QString()));
        QVERIFY(!keylog::parsePeerHeadPayload(QString(keylog::kMaxPeerHeadChars + 1, QLatin1Char('A'))));
    }

    void peerHeadDecisions() {
        using H = keylog::PeerHeard;
        const QString fp = QString(64, QLatin1Char('b'));
        const keylog::PeerHead heard{ fp, head(10, 'x') };
        const std::optional<keylog::SignedHead> same = head(10, 'x', 't');      // same tree, another signature
        const std::optional<keylog::SignedHead> fork = head(10, 'y');
        const std::optional<keylog::SignedHead> smaller = head(8, 'z');
        const std::optional<keylog::SignedHead> larger = head(12, 'z');

        // Ignored: not verified, not a linked server's person, malformed, a server neither here nor linked, unsigned.
        QCOMPARE(keylog::onPeerHeard(false, true, heard, false, true, true, same), H::Ignore);
        QCOMPARE(keylog::onPeerHeard(true, false, heard, false, true, true, same), H::Ignore);
        QCOMPARE(keylog::onPeerHeard(true, true, std::nullopt, false, true, true, same), H::Ignore);
        QCOMPARE(keylog::onPeerHeard(true, true, heard, false, false, true, same), H::Ignore);
        QCOMPARE(keylog::onPeerHeard(true, true, heard, false, true, false, same), H::Ignore);
        QCOMPARE(keylog::onPeerHeard(true, true, heard, true, false, false, same), H::Ignore);

        // This server's own head: the log-head table takes it (held or not).
        QCOMPARE(keylog::onPeerHeard(true, true, heard, true, false, true, same), H::Home);
        QCOMPARE(keylog::onPeerHeard(true, true, heard, true, false, true, std::nullopt), H::Home);

        // A linked server's: nothing held, nothing to compare; else agree, fork, or ask for the proof.
        QCOMPARE(keylog::onPeerHeard(true, true, heard, false, true, true, std::nullopt), H::Ignore);
        QCOMPARE(keylog::onPeerHeard(true, true, heard, false, true, true, same), H::Agree);
        QCOMPARE(keylog::onPeerHeard(true, true, heard, false, true, true, fork), H::Fork);
        QCOMPARE(keylog::onPeerHeard(true, true, heard, false, true, true, smaller), H::AskProof);
        QCOMPARE(keylog::onPeerHeard(true, true, heard, false, true, true, larger), H::AskProof);
    }

    // --- 17g-3b: Copy contact link, blocks, the operator's block pop-up ---

    void copyContactLinkOnlyWhenVerified() {
        QVERIFY(plexusui::copyLinkOffered(true, false, true));
        QVERIFY(!plexusui::copyLinkOffered(true, false, false));   // keys taken on first use never become a link
        QVERIFY(!plexusui::copyLinkOffered(true, true, true));     // an address nobody was found at
        QVERIFY(!plexusui::copyLinkOffered(false, false, true));   // someone here: Share my contact is theirs
    }

    void blockDecisions() {
        using B = plexusui::BlockButton;
        QCOMPARE(plexusui::blockButton(false, false), B::None);
        QCOMPARE(plexusui::blockButton(false, true), B::None);
        QCOMPARE(plexusui::blockButton(true, false), B::Block);
        QCOMPARE(plexusui::blockButton(true, true), B::Unblock);

        // BLOCKED ADDRESSES: linked servers' people only, newest first, "#id@alias" before a name is known.
        const QString tag(32, QLatin1Char('a'));
        const QString juno = peer::remoteKey(tag, QStringLiteral("4021"));
        const QString mika = peer::remoteKey(tag, QStringLiteral("77"));
        const QString anon = peer::remoteKey(tag, QStringLiteral("9"));
        const QHash<QString, QString> shown{ { juno, QStringLiteral("juno@kestrel") }, { mika, QStringLiteral("mika@kestrel") } };
        const QHash<QString, qint64> at{ { juno, 100 }, { mika, 300 }, { anon, 100 }, { QStringLiteral("42"), 500 } };
        const auto rows = plexusui::blockedAddresses({ juno, QStringLiteral("42"), mika, anon, QStringLiteral("junk") },
                                                     [&](const QString& k) { return shown.value(k); },
                                                     [&](const QString& k) { return at.value(k); });
        QCOMPARE(rows.size(), 3);
        QCOMPARE(rows.at(0).key, mika);
        QCOMPARE(rows.at(1).shown, QStringLiteral("#9"));
        QCOMPARE(rows.at(2).shown, QStringLiteral("juno@kestrel"));
        QCOMPARE(rows.at(2).atMs, qint64(100));
    }

    void operatorBlockBodies() {
        const auto byName = plexusui::userBlockBody(QStringLiteral("kestrel"), QStringLiteral(" juno "), true);
        QVERIFY(byName);
        QCOMPARE(byName->value("alias").toString(), QStringLiteral("kestrel"));
        QCOMPARE(byName->value("name").toString(), QStringLiteral("juno"));
        QVERIFY(byName->value("blocked").toBool());
        QVERIFY(!byName->contains("userId"));

        const auto byId = plexusui::userBlockBody(QStringLiteral("kestrel"), QStringLiteral("#4021"), false);
        QVERIFY(byId);
        QCOMPARE(byId->value("userId").toString(), QStringLiteral("4021"));
        QVERIFY(!byId->value("blocked").toBool());
        QVERIFY(!byId->contains("name"));

        // Anything else never leaves.
        for (const QString& bad : { QString(), QStringLiteral("#"), QStringLiteral("#0"), QStringLiteral("#12a"), QStringLiteral("#-5"),
                                    QStringLiteral("#9223372036854775808"), QStringLiteral("ju"), QStringLiteral("juno@kestrel"),
                                    QStringLiteral("ju no"), QString(40, QLatin1Char('j')) })
            QVERIFY2(!plexusui::userBlockBody(QStringLiteral("kestrel"), bad, true), qPrintable(bad));
        QVERIFY(!plexusui::userBlockBody(QStringLiteral("Kestrel"), QStringLiteral("juno"), true));
        QVERIFY(!plexusui::userBlockBody(QString(), QStringLiteral("juno"), true));
    }

    void typedAndLinkLookupsNeverMix() {
        using O = plexusui::LookupOwner;
        QCOMPARE(plexusui::lookupOwner(std::nullopt, std::nullopt), O::None);
        QCOMPARE(plexusui::lookupOwner(5, std::nullopt), O::Typed);
        QCOMPARE(plexusui::lookupOwner(std::nullopt, 5), O::Link);
        // Typed first, then a link for the same name on the same server: the first answer is the typed one's, the next the link's.
        QCOMPARE(plexusui::lookupOwner(1, 2), O::Typed);
        QCOMPARE(plexusui::lookupOwner(std::nullopt, 2), O::Link);
        // The link first, then a typed one: the other way round.
        QCOMPARE(plexusui::lookupOwner(4, 3), O::Link);
        QCOMPARE(plexusui::lookupOwner(4, std::nullopt), O::Typed);
    }

    void heldRequestsGoWithABlock() {
        QVERIFY(plexusui::dropHeldOnBlock(true, true, true));
        QVERIFY(!plexusui::dropHeldOnBlock(true, false, true));    // unblocked: kept
        QVERIFY(!plexusui::dropHeldOnBlock(false, true, true));    // someone here: their own 17b path
        QVERIFY(!plexusui::dropHeldOnBlock(true, true, false));    // nothing held
    }

    // 17h review H1: a friend request's sessions are made before the answer; they are no conversation, Cancel withdraws
    // it, its row comes only with the accept, and a restart brings back no row for it.
    void aFriendRequestOutIsNoConversation() {
        QVERIFY(plexusui::conversationAgreed(true, false));
        QVERIFY(!plexusui::conversationAgreed(true, true));    // sessions for a request still out
        QVERIFY(!plexusui::conversationAgreed(false, false));

        // Cancel: withdrawn on the wire only for a quiet request (a friend request that carried nothing else).
        QVERIFY(plexusui::friendCancelWithdraws(true, true));
        QVERIFY(!plexusui::friendCancelWithdraws(true, false));  // riding a request the user wrote
        QVERIFY(!plexusui::friendCancelWithdraws(false, true));  // nothing out (inside a conversation)
        QVERIFY(plexusui::cancelSendsEnd(false, false, false));  // someone here: an END goes

        // An accept that crossed the cancel is not taken; one for a request out (a new one) is.
        const qint64 t = 1'800'000'000'000;
        QVERIFY(plexusui::acceptAfterCancel(t, t + 1000, false));
        QVERIFY(!plexusui::acceptAfterCancel(t, t + 1000, true));
        QVERIFY(!plexusui::acceptAfterCancel(t, t + plexusui::kCanceledAcceptMs + 1, false));
        QVERIFY(!plexusui::acceptAfterCancel(0, t, false));

        // The row: made on the accept for a quiet request (whose sessions existed) or one with no agreement yet.
        QVERIFY(plexusui::rowOnAccept(true, false));
        QVERIFY(plexusui::rowOnAccept(true, true));
        QVERIFY(plexusui::rowOnAccept(false, false));
        QVERIFY(!plexusui::rowOnAccept(false, true));

        // After a restart: no row for a friend request still out; "Request sent" for another; a conversation otherwise.
        using R = plexusui::RestoredRow;
        QCOMPARE(plexusui::restoredRow(true, true), R::None);
        QCOMPARE(plexusui::restoredRow(true, false), R::Pending);
        QCOMPARE(plexusui::restoredRow(false, false), R::Active);
        QCOMPARE(plexusui::restoredRow(false, true), R::Active);
    }

    void cancelingARequestOneSent() {
        // The server is told only when anything reached it.
        QVERIFY(plexusui::cancelSendsEnd(false, false, false));    // someone here: the request may be out
        QVERIFY(plexusui::cancelSendsEnd(true, false, true));      // a linked server's person, first message gone
        QVERIFY(!plexusui::cancelSendsEnd(true, false, false));    // still waiting for its first message
        QVERIFY(!plexusui::cancelSendsEnd(true, true, true));      // an address nobody was found at
        // What an END does here: a request of theirs with no conversation goes, silently.
        using E = plexusui::EndHere;
        QCOMPARE(plexusui::endFromPeer(false, true), E::DropRequest);
        QCOMPARE(plexusui::endFromPeer(true, true), E::Conversation);
        QCOMPARE(plexusui::endFromPeer(true, false), E::Conversation);
        QCOMPARE(plexusui::endFromPeer(false, false), E::Nothing);

        // One's other devices: the sealed marker reads back for a local and a remote key, and nothing else.
        const QString remote = peer::remoteKey(QString(32, QLatin1Char('a')), QStringLiteral("4021"));
        for (const QString& key : { QStringLiteral("42"), remote }) {
            QString back;
            QVERIFY(synapsys::utils::DmControl::parseRequestCanceled(synapsys::utils::DmControl::encodeRequestCanceled(key), back));
            QCOMPARE(back, key);
            QCOMPARE(synapsys::utils::DmControl::parse(synapsys::utils::DmControl::encodeRequestCanceled(key)), synapsys::utils::DmControl::Kind::RequestCanceled);
        }
        QString none;
        QVERIFY(!synapsys::utils::DmControl::parseRequestCanceled(synapsys::utils::DmControl::requestCanceledPrefix() + QStringLiteral("0"), none));
        QVERIFY(!synapsys::utils::DmControl::parseRequestCanceled(synapsys::utils::DmControl::requestCanceledPrefix() + QStringLiteral("x:1"), none));
        QVERIFY(!synapsys::utils::DmControl::parseRequestCanceled(synapsys::utils::DmControl::requestCanceledPrefix(), none));

        // Its sends are no longer followed.
        dmwire::SendStates states;
        const QString a = dmwire::newSendId(), b = dmwire::newSendId();
        states.sent(a, remote, QStringLiteral("m1"));
        states.sent(b, QStringLiteral("42"), QStringLiteral("m2"));
        states.apply(a, dmwire::SendState::Queued);
        states.apply(b, dmwire::SendState::Queued);
        QCOMPARE(states.messagesTo(remote).size(), 1);
        states.forgetPeer(remote);
        QCOMPARE(states.messagesTo(remote).size(), 0);
        QCOMPARE(states.messagesTo(QStringLiteral("42")).size(), 1);
    }

    void noRequestDropsOnlyAnAcceptInFlight() {
        const qint64 now = 1'000'000'000;
        QVERIFY(plexusui::dropOnNoRequest(now - 500, now));                              // just accepted here
        QVERIFY(plexusui::dropOnNoRequest(now - plexusui::kAcceptInFlightMs, now));
        QVERIFY(!plexusui::dropOnNoRequest(now - plexusui::kAcceptInFlightMs - 1, now));  // long accepted: never dropped
        QVERIFY(!plexusui::dropOnNoRequest(0, now));                                     // nothing accepted from here
        QVERIFY(!plexusui::dropOnNoRequest(now + 10, now));                              // a clock set back
    }

    // --- Calls across servers (17g-4) -------------------------------------------------------

    void callIdentitiesMapToStoreKeys() {
        namespace cp = synapsys::voice::callpeers;
        const QString slot(32, QLatin1Char('5'));
        const QString remote = peer::remoteKey(kTag, QStringLiteral("42"));

        // Hosted here: our people are their userIds, a linked server's person their store key (the slot dropped).
        QCOMPARE(cp::keyOfIdentity(QStringLiteral("u7")), QStringLiteral("7"));
        QCOMPARE(cp::keyOfIdentity(QStringLiteral("u7.") + slot), QStringLiteral("7"));
        QCOMPARE(cp::keyOfIdentity(remote + QLatin1Char('.') + slot), remote);
        QCOMPARE(cp::numberOfIdentity(QStringLiteral("u7.") + slot), quint64(7));
        QCOMPARE(cp::numberOfIdentity(remote + QLatin1Char('.') + slot), peer::numericId(remote));
        QVERIFY(peer::isRemoteNumber(cp::numberOfIdentity(remote + QLatin1Char('.') + slot)));

        // Hosted by the peer's server: its "u" people are remote keys under its tag, the same as the conversation's.
        QCOMPARE(cp::keyOfIdentity(QStringLiteral("u42.") + slot, kTag), remote);
        QCOMPARE(cp::numberOfIdentity(QStringLiteral("u42"), kTag), peer::numericId(remote));
        QCOMPARE(cp::keyOfIdentity(peer::remoteKey(kOtherTag, QStringLiteral("9")) + QLatin1Char('.') + slot, kTag),
                 peer::remoteKey(kOtherTag, QStringLiteral("9")));

        // Strictly: anything off is nobody.
        for (const QString& bad : { QString(), QStringLiteral("u"), QStringLiteral("u0"), QStringLiteral("u07"), QStringLiteral("U7"),
                                    QStringLiteral("u7x"), QStringLiteral("u-7"), QStringLiteral("u7.") + slot.left(31),
                                    QStringLiteral("u7.") + slot.toUpper().replace(QLatin1Char('5'), QLatin1Char('A')),
                                    QStringLiteral("u7.") + slot + QLatin1Char('.') + slot, QStringLiteral("u123456789012345678901"),
                                    remote, remote + QLatin1Char('.'), remote + QLatin1Char('.') + slot.left(30),
                                    peer::remoteKey(kTag, QStringLiteral("0")) + QLatin1Char('.') + slot,
                                    QLatin1Char('r') + kTag + QStringLiteral("-07.") + slot,
                                    QLatin1Char('r') + kTag.toUpper() + QStringLiteral("-7.") + slot,
                                    QStringLiteral("x7.") + slot, QStringLiteral("c12"), QString(200, QLatin1Char('u')) })
            QVERIFY2(cp::numberOfIdentity(bad) == 0 && cp::numberOfIdentity(bad, kTag) == 0, qPrintable(bad));
    }

    void callHostChoice() {
        namespace cp = synapsys::voice::callpeers;
        using H = cp::Host;
        const cp::Flags none, host{ true, false }, relay{ false, true }, both{ true, true };

        // Own voice and their relay: here; else their voice and our relay: there; else no call.
        QCOMPARE(cp::chooseHost(both, both), H::Mine);
        QCOMPARE(cp::chooseHost(host, relay), H::Mine);
        QCOMPARE(cp::chooseHost(host, both), H::Mine);
        QCOMPARE(cp::chooseHost(relay, host), H::Theirs);
        QCOMPARE(cp::chooseHost(both, host), H::Theirs);
        QCOMPARE(cp::chooseHost(relay, both), H::Theirs);
        QCOMPARE(cp::chooseHost(host, host), H::None);
        QCOMPARE(cp::chooseHost(relay, relay), H::None);
        QCOMPARE(cp::chooseHost(none, both), H::None);
        QCOMPARE(cp::chooseHost(both, none), H::None);

        // The ring's word, read from either side.
        QCOMPARE(cp::ringWord(H::Mine), QStringLiteral("caller"));
        QCOMPARE(cp::ringWord(H::Theirs), QStringLiteral("callee"));
        QVERIFY(cp::ringWord(H::None).isEmpty());
        QCOMPARE(cp::hostOfRing(QStringLiteral("caller"), true), H::Mine);
        QCOMPARE(cp::hostOfRing(QStringLiteral("caller"), false), H::Theirs);
        QCOMPARE(cp::hostOfRing(QStringLiteral("callee"), false), H::Mine);
        QCOMPARE(cp::hostOfRing(QStringLiteral("callee"), true), H::Theirs);
        for (const char* bad : { "", "Caller", "here", "there", "callee " })
            QVERIFY2(cp::hostOfRing(QString::fromLatin1(bad), false) == H::None, bad);
    }

    void callRingAndRefusals() {
        namespace cp = synapsys::voice::callpeers;
        using H = cp::Host;
        using R = cp::Refusal;
        const cp::Flags none, host{ true, false }, relay{ false, true }, both{ true, true };

        // A ring rings only when this server can play its part: voice when hosted here, a relay when hosted there.
        QVERIFY(cp::canAnswer(H::Mine, host));
        QVERIFY(cp::canAnswer(H::Mine, both));
        QVERIFY(!cp::canAnswer(H::Mine, relay));
        QVERIFY(!cp::canAnswer(H::Mine, none));
        QVERIFY(cp::canAnswer(H::Theirs, relay));
        QVERIFY(cp::canAnswer(H::Theirs, both));
        QVERIFY(!cp::canAnswer(H::Theirs, host));
        QVERIFY(!cp::canAnswer(H::Theirs, none));
        QVERIFY(!cp::canAnswer(H::None, both));

        // The words a callee reads: "callee" is hosted at the callee, "caller" at the caller.
        QVERIFY(cp::canAnswer(cp::hostOfRing(QStringLiteral("callee"), false), host));
        QVERIFY(!cp::canAnswer(cp::hostOfRing(QStringLiteral("callee"), false), relay));
        QVERIFY(cp::canAnswer(cp::hostOfRing(QStringLiteral("caller"), false), relay));
        QVERIFY(!cp::canAnswer(cp::hostOfRing(QStringLiteral("caller"), false), host));

        // A refused ticket shows as a local call's would.
        QCOMPARE(cp::refusalOf(QStringLiteral("PEER_UNREACHABLE")), R::NoAnswer);
        QCOMPARE(cp::refusalOf(QStringLiteral("CALL_UNAVAILABLE")), R::NoAnswer);
        QCOMPARE(cp::refusalOf(QStringLiteral("NOT_SUPPORTED")), R::Unavailable);
        QCOMPARE(cp::refusalOf(QStringLiteral("NOT_LINKED")), R::Unavailable);
        QCOMPARE(cp::refusalOf(QStringLiteral("RELAY_UNAVAILABLE")), R::RelayDown);
        for (const char* other : { "CALLS_FULL", "RATE_LIMITED", "INVALID_FORMAT", "", "not_linked" })
            QVERIFY2(cp::refusalOf(QString::fromLatin1(other)) == R::General, other);
    }

    void callRelayTicket() {
        namespace cp = synapsys::voice::callpeers;
        const QJsonObject good{ {"urls", QJsonArray{ "turn:203.0.113.5:3479?transport=udp", "turn:203.0.113.5:3479?transport=tcp" }},
                                {"username", "2524608000:0123456789abcdef0123456789abcdef"},
                                {"credential", "pO89MyA1AN1H4FTILHyMfBsi8Yc="} };
        const auto relay = cp::parseRelay(good);
        QVERIFY(relay);
        QCOMPARE(relay->size(), 2);
        QCOMPARE(relay->at(1).url, QStringLiteral("turn:203.0.113.5:3479?transport=tcp"));
        QCOMPARE(relay->at(0).username, QStringLiteral("2524608000:0123456789abcdef0123456789abcdef"));
        QCOMPARE(relay->at(0).credential, QStringLiteral("pO89MyA1AN1H4FTILHyMfBsi8Yc="));
        QVERIFY(cp::parseRelay(QJsonObject{ {"urls", QJsonArray{ "turns:relay.example:443" }}, {"username", "u"}, {"credential", "c"} }));

        // Only TURN addresses, a sane count, credentials present and printable.
        auto with = [&](const char* field, const QJsonValue& v) { QJsonObject o = good; o[QLatin1String(field)] = v; return o; };
        QVERIFY(!cp::parseRelay(with("urls", QJsonArray{ "stun:203.0.113.5:3479" })));
        QVERIFY(!cp::parseRelay(with("urls", QJsonArray{ "turn:a b" })));
        QVERIFY(!cp::parseRelay(with("urls", QJsonArray{ "http://x" })));
        QVERIFY(!cp::parseRelay(with("urls", QJsonArray{})));
        QJsonArray many;
        for (int i = 0; i < cp::kMaxRelayUrls + 1; ++i) many.append(QStringLiteral("turn:h%1:3479").arg(i));
        QVERIFY(!cp::parseRelay(with("urls", many)));
        QVERIFY(!cp::parseRelay(with("username", "")));
        QVERIFY(!cp::parseRelay(with("credential", QString(129, QLatin1Char('a')))));
        QVERIFY(!cp::parseRelay(with("credential", "a\nb")));
        QVERIFY(!cp::parseRelay(QJsonObject{}));
    }
};

QTEST_GUILESS_MAIN(TestPlexusUi)
#include "tst_plexusui.moc"
