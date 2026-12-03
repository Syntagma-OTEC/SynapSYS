/**
 * @file tst_protocol_reflex_forms.cpp
 * @brief Reflexes: saved values, waits, schedules and versions; buttons, forms, protection and moderation.
 *
 * One part of the protocol tests, against a real server of its own. See
 * support/ProtocolCase.h for what every part shares.
 */

#include "support/ProtocolCase.h"

/**
 * @class TestProtocolReflexForms
 * @brief Reflexes: saved values, waits, schedules and versions; buttons, forms, protection and moderation.
 */
class TestProtocolReflexForms : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolReflexForms() : ProtocolCase(Setup::Message) {}

private slots:
    // --- Phase 11d: saved values, waits, messages and reactions, schedules, tests, versions ---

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
            TestProtocolReflexForms& test; ProtocolClient& owner; QString category;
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
            TestProtocolReflexForms& test; ProtocolClient& owner; QString category, role;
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
            TestProtocolReflexForms& test; QString idA, idB, role;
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

    void aFormIsCancelledOnlyByWhomItAsked() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("cancel-room"), &category, &key);
        QVERIFY(!room.isEmpty());

        // /ask asks with a form, then answers in the channel: a cancelled form never gets that far.
        const QJsonObject ask{
            {"name", "Ask"}, {"persona", "Asker"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "ask"}, {"description", "Ask"}, {"roles", QJsonArray{ "1" }} }},
            {"steps", QJsonArray{
                QJsonObject{ {"kind", "ask_form"}, {"title", "One question"},
                             {"questions", QJsonArray{ QJsonObject{ {"label", "Why?"}, {"type", "short"}, {"required", true} } }} },
                QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"pings", "none"}, {"text", "Answered"} } }} };
        const QString askId = saveReflex(owner, ask).value("id").toString();
        QVERIFY(!askId.isEmpty());

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("asked"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        m.collect(300); m.forget();

        quint8 status = 1;
        useCommand(m, room, QStringLiteral("ask"), {}, &status);
        QCOMPARE(status, quint8(0));
        Frame asked;
        QVERIFY2(m.await(MAGIC_REFLEX_FORM, &asked), "the form never came");
        const QString runId = asked.payload.value("runId").toString();

        // Only the member it asked may cancel it, and only by a run id.
        const auto cancel = [&](ProtocolClient& c, const QString& run) {
            return reflexAsk(c, MAGIC_REFLEX_FORM_CANCEL, MAGIC_REFLEX_FORM_CANCEL_RESPONSE, { {"runId", run} }, &status);
        };
        QCOMPARE(cancel(owner, runId).value("error").toString(), QStringLiteral("NOT_FOUND"));
        QCOMPARE(cancel(m, QStringLiteral("0")).value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        owner.forget();
        QCOMPARE(cancel(m, runId).value("runId").toString(), runId);
        QCOMPARE(status, quint8(0));

        // Ended unanswered: recorded so, and the step after the form never runs.
        QVERIFY2(reflexPostIn(owner, room, 2500).isEmpty(), "a cancelled form carried on");
        const QJsonArray runs = reflexAsk(owner, MAGIC_REFLEX_HISTORY, MAGIC_REFLEX_HISTORY_RESPONSE, { {"id", askId} }).value("runs").toArray();
        QCOMPARE(runs.size(), 1);
        QCOMPARE(runs.first().toObject().value("state").toString(), QStringLiteral("skipped"));
        QCOMPARE(server_.mongoCount(QStringLiteral("reflex_runs_waiting"), QStringLiteral("{}")), 0);

        // Gone from the waiting: neither cancelled again nor answered late.
        QCOMPARE(cancel(m, runId).value("error").toString(), QStringLiteral("NOT_FOUND"));
        QCOMPARE(reflexAsk(m, MAGIC_REFLEX_FORM_ANSWER, MAGIC_REFLEX_FORM_ANSWER_RESPONSE,
                           { {"runId", runId}, {"answers", QJsonArray{ QJsonObject{ {"q", 0}, {"text", "Late"} } }} }).value("error").toString(),
                 QStringLiteral("NOT_FOUND"));
    }

    void aRunRunsAgainOnItsTerms() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner case did not run");

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        ReflexesGone gone{ *this, owner };

        QString category;
        uint32_t key = 0;
        const QString room = makeKeyedRoom(owner, QStringLiteral("again-room"), &category, &key);
        QVERIFY(!room.isEmpty());

        const QJsonObject hello{
            {"name", "Hello"}, {"persona", "Greeter"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "hello"}, {"description", "Hello"}, {"roles", QJsonArray{ "1" }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"pings", "none"}, {"text", "Hello, {user.name}."} } }} };
        const QString helloId = saveReflex(owner, hello).value("id").toString();
        const QString otherId = saveReflex(owner, QJsonObject{
            {"name", "Other"}, {"persona", "Other"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "other"}, {"description", "Other"}, {"roles", QJsonArray{ "1" }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"text", "Other"} } }} }).value("id").toString();
        QVERIFY(!helloId.isEmpty() && !otherId.isEmpty());

        QString mName, mPass, mId;
        QVERIFY(registerThrowaway(QStringLiteral("greeted"), &mName, &mPass, &mId));
        ProtocolClient m;
        QVERIFY(loginAs(m, mName, mPass));
        m.collect(300); m.forget();

        quint8 status = 1;
        useCommand(m, room, QStringLiteral("hello"), {}, &status);
        QCOMPARE(status, quint8(0));
        QCOMPARE(reflexWordsIn(owner, room, key, 5000), QStringLiteral("Hello, %1.").arg(mName));
        QJsonArray runs = reflexAsk(owner, MAGIC_REFLEX_HISTORY, MAGIC_REFLEX_HISTORY_RESPONSE, { {"id", helloId} }).value("runs").toArray();
        QCOMPARE(runs.size(), 1);
        const QString runId = runs.first().toObject().value("id").toString();

        // Managing reflexes is what it takes; a run is named by its own reflex.
        const auto again = [&](ProtocolClient& c, const QString& id, const QString& run) {
            return reflexAsk(c, MAGIC_REFLEX_RUN_AGAIN, MAGIC_REFLEX_RUN_AGAIN_RESPONSE, { {"id", id}, {"runId", run} }, &status);
        };
        QCOMPARE(again(m, helloId, runId).value("error").toString(), QStringLiteral("FORBIDDEN"));
        QCOMPARE(again(owner, otherId, runId).value("error").toString(), QStringLiteral("NOT_FOUND"));
        QCOMPARE(again(owner, helloId, QStringLiteral("0")).value("error").toString(), QStringLiteral("NOT_FOUND"));

        // Run again: the same event, so the same member greeted once more, and a second run in its history.
        owner.forget();
        QCOMPARE(again(owner, helloId, runId).value("id").toString(), helloId);
        QCOMPARE(status, quint8(0));
        QCOMPARE(reflexWordsIn(owner, room, key, 5000), QStringLiteral("Hello, %1.").arg(mName));
        runs = reflexAsk(owner, MAGIC_REFLEX_HISTORY, MAGIC_REFLEX_HISTORY_RESPONSE, { {"id", helloId} }).value("runs").toArray();
        QCOMPARE(runs.size(), 2);
    }
};

QTEST_MAIN(TestProtocolReflexForms)
#include "tst_protocol_reflex_forms.moc"
