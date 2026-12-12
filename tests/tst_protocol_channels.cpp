/**
 * @file tst_protocol_channels.cpp
 * @brief Channels, forums, docs, lists and server templates.
 *
 * One part of the protocol tests, against a real server of its own. See
 * support/ProtocolCase.h for what every part shares.
 */

#include "support/ProtocolCase.h"

#include <QScopeGuard>

/**
 * @class TestProtocolChannels
 * @brief Channels, forums, docs, lists and server templates.
 */
class TestProtocolChannels : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolChannels() : ProtocolCase(Setup::Owner) {}

private slots:
    // --- Magic::ChannelUpdate / Magic::ChannelResponse ---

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
        client.send(Magic::ChannelUpdate, { {"ops", ops} });

        // The client hides channel management from members; the server is
        // where that has to hold.
        Frame f;
        QVERIFY(client.await(Magic::ChannelResponse, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
    }

    void channelBatchCreatesACategoryAndChannel() { ProtocolCase::channelBatchCreatesACategoryAndChannel(); }

    void channelBatchRejectsAnUnknownOperation() {
        REQUIRE_SERVER();

        ProtocolClient client;
        Frame ignored;
        QVERIFY(login(client, userA_, passA_, &ignored));
        client.collect(400); client.forget();

        client.send(Magic::ChannelUpdate, {
            {"ops", QJsonArray{ QJsonObject{ {"type", "detonate"}, {"name", "boom"} } }}
        });

        Frame f;
        QVERIFY(client.await(Magic::ChannelResponse, &f));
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

        owner.send(Magic::ChannelUpdate, { {"ops", ops} });
        QVERIFY(owner.await(Magic::ChannelResponse, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-cat-d").toString();
        const QString one = ids.value("temp-ch-d1").toString(), two = ids.value("temp-ch-d2").toString();
        owner.collect(400); owner.forget();

        // A file on a message in one channel, plain messages in both.
        QString error;
        const QString file = uploadBlob(owner, randomBlob(4096), QString(), &error);
        QVERIFY2(!file.isEmpty(), qPrintable(error));

        owner.send(Magic::ChatSend, { {"content", QStringLiteral("<img:...>kept?")}, {"channelId", one}, {"attachments", QJsonArray{ file }} });
        owner.send(Magic::ChatSend, { {"content", QStringLiteral("first")}, {"channelId", one} });
        owner.send(Magic::ChatSend, { {"content", QStringLiteral("second")}, {"channelId", two} });
        owner.collect(800);
        const QString inEither = QStringLiteral("{channelId: {$in: ['%1', '%2']}}").arg(one, two);
        QCOMPARE(server_.mongoCount(server_.messageCollection(), inEither), 3);
        QCOMPARE(server_.mongoCount("attachments", QStringLiteral("{_id: '%1'}").arg(file)), 1);

        // Deleting one channel takes its own messages and nothing else.
        owner.forget();
        owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_channel"}, {"id", one} } }} });
        QVERIFY(owner.await(Magic::ChannelResponse, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QCOMPARE(server_.mongoCount(server_.messageCollection(), QStringLiteral("{channelId: '%1'}").arg(one)), 0);
        QCOMPARE(server_.mongoCount("attachments", QStringLiteral("{_id: '%1'}").arg(file)), 0);
        QCOMPARE(server_.mongoCount("attachment_chunks", QStringLiteral("{attachmentId: '%1'}").arg(file)), 0);
        QCOMPARE(server_.mongoCount(server_.messageCollection(), QStringLiteral("{channelId: '%1'}").arg(two)), 1);

        // Deleting the category takes every channel left in it, and theirs.
        owner.collect(400); owner.forget();
        owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(Magic::ChannelResponse, &f));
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
        owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "set_default_channel"}, {"id", channel} } }} });
        QVERIFY(owner.await(Magic::ChannelResponse, &f));
        QVERIFY(!f.payload.value("success").toBool());
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // And it goes like any other, with the category that holds it.
        owner.collect(400); owner.forget();
        owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(Magic::ChannelResponse, &f));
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
        owner.send(Magic::ChatSend, { {"content", QStringLiteral("anyone there?")}, {"channelId", pages} });
        QVERIFY(owner.await(Magic::Error, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        owner.collect(300);
        QCOMPARE(server_.mongoCount(server_.messageCollection(), QStringLiteral("{channelId: '%1'}").arg(pages)), 0);

        // Nor are messages moved into one.
        owner.send(Magic::ChatSend, { {"content", QStringLiteral("said in text")}, {"channelId", plain} });
        QVERIFY(owner.await(Magic::ChatMessage, &f));
        const QString said = f.payload.value("message").toObject().value("id").toString();
        QVERIFY(!said.isEmpty());

        owner.collect(300); owner.forget();
        owner.send(Magic::MsgBulkMove, { {"targetChannelId", pages}, {"items", QJsonArray{
            QJsonObject{ {"messageId", said}, {"content", QStringLiteral("x")} } }} });
        QVERIFY(owner.await(Magic::MsgBulkMove, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        QCOMPARE(server_.mongoCount(server_.messageCollection(), QStringLiteral("{channelId: '%1'}").arg(pages)), 0);

        owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(Magic::ChannelResponse, &f));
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
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));

        // A thread's messages are sealed under its channel's key, as the client seals them.
        const uint32_t trunkKey = keyIn(tree, trunk);
        QVERIFY(trunkKey != 0);
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        // A message to start from, and one in another channel.
        a.send(Magic::ChatSend, { {"content", QStringLiteral("start here")}, {"channelId", trunk} });
        QVERIFY(a.await(Magic::ChatMessage, &f));
        const QString starter = f.payload.value("message").toObject().value("id").toString();
        a.send(Magic::ChatSend, { {"content", QStringLiteral("elsewhere")}, {"channelId", other} });
        QVERIFY(a.await(Magic::ChatMessage, &f));
        const QString elsewhere = f.payload.value("message").toObject().value("id").toString();
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(400); c->forget(); }

        // Malformed, from somebody else's channel's message, in a channel without messages: refused.
        auto create = [&](ProtocolClient& c, const QJsonObject& body) {
            c.send(Magic::ThreadCreate, body);
            Frame answer;
            return c.await(Magic::ThreadCreateResponse, &answer) ? answer.payload : QJsonObject{ {"error", "NO_ANSWER"} };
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
        QVERIFY(b.await(Magic::ThreadUpdate, &f));
        QCOMPARE(f.payload.value("op").toString(), QStringLiteral("created"));
        QCOMPARE(f.payload.value("thread").toObject().value("id").toString(), tid);

        // One message, one thread; and none inside a thread.
        QCOMPARE(create(b, { {"channelId", trunk}, {"name", "again"}, {"messageId", starter} }).value("error").toString(),
                 QStringLiteral("THREAD_EXISTS"));
        QCOMPARE(create(b, { {"channelId", tid}, {"name", "nested"} }).value("error").toString(), QStringLiteral("FORBIDDEN"));

        // The message says so in the channel's history.
        b.send(Magic::ChannelHistory, { {"channelId", trunk} });
        QVERIFY(b.await(Magic::ChannelHistory, &f));
        bool marked = false;
        for (const QJsonValue& v : f.payload.value("messages").toArray())
            if (v.toObject().value("id").toString() == starter) marked = v.toObject().value("threadId").toString() == tid;
        QVERIFY2(marked, "the starting message does not name its thread");

        // Written in like a channel: whoever writes follows it, and its channel is told.
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }
        const QString sealedReply = QString::fromStdString(NCCrypt(trunkKey).msgEncrypt("a reply in the thread"));
        b.send(Magic::ChatSend, { {"content", sealedReply}, {"channelId", tid} });

        // The thread first, the message after it: a client that had forgotten
        // the thread knows it, and its key, by the time the message comes.
        QVector<Frame> seen;
        int message = -1, update = -1;
        QElapsedTimer waited;
        waited.start();
        while ((message < 0 || update < 0) && waited.elapsed() < 8000) {
            for (const Frame& fr : a.collect(200)) {
                if (fr.magic == Magic::ChatMessage && message < 0) message = int(seen.size());
                if (fr.magic == Magic::ThreadUpdate && update < 0) update = int(seen.size());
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

        b.send(Magic::ChannelHistory, { {"channelId", tid} });
        QVERIFY(b.await(Magic::ChannelHistory, &f));
        QCOMPARE(f.payload.value("messages").toArray().size(), 1);

        // Listed with its channel, and in the tree of whoever follows it.
        b.send(Magic::ThreadList, { {"channelId", trunk} });
        QVERIFY(b.await(Magic::ThreadListResponse, &f));
        QCOMPARE(f.payload.value("threads").toArray().size(), 1);
        QVERIFY(!f.payload.value("more").toBool());
        QVERIFY(Thread::fromJson(f.payload.value("threads").toArray().at(0).toObject()).followers.contains(bId.toULongLong()));

        b.send(Magic::ThreadList, { {"channelId", tid} });
        QVERIFY(b.await(Magic::ThreadListResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Asked for by id, as the channel's messages name them: only that channel's, and only asked for properly.
        b.send(Magic::ThreadList, { {"channelId", trunk}, {"ids", QJsonArray{ tid, starter }} });
        QVERIFY(b.await(Magic::ThreadListResponse, &f));
        QVERIFY(f.payload.value("byId").toBool());
        QCOMPARE(f.payload.value("threads").toArray().size(), 1);
        QCOMPARE(f.payload.value("threads").toArray().at(0).toObject().value("id").toString(), tid);

        b.send(Magic::ThreadList, { {"channelId", other}, {"ids", QJsonArray{ tid }} });
        QVERIFY(b.await(Magic::ThreadListResponse, &f));
        QVERIFY2(f.payload.value("threads").toArray().isEmpty(), "a thread was given out under a channel it is not in");

        QJsonArray tooMany;
        for (int i = 0; i <= kThreadPageSize; ++i) tooMany.append(tid);
        for (const QJsonValue& ids : { QJsonValue(tid), QJsonValue(QJsonArray{}), QJsonValue(QJsonArray{ "0" }),
                                       QJsonValue(QJsonArray{ 12 }), QJsonValue(tooMany) }) {
            b.send(Magic::ThreadList, { {"channelId", trunk}, {"ids", ids} });
            QVERIFY(b.await(Magic::ThreadListResponse, &f));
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
        b.send(Magic::ThreadRename, { {"threadId", tid}, {"name", "mine now"} });
        QVERIFY(b.await(Magic::ThreadRenameResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(Magic::ThreadRename, { {"threadId", tid}, {"name", "renamed branch"} });
        QVERIFY(a.await(Magic::ThreadRenameResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        b.send(Magic::ThreadFollow, { {"threadId", tid}, {"on", false} });
        QVERIFY(b.await(Magic::ThreadFollowResponse, &f));
        QVERIFY(!Thread::fromJson(f.payload.value("thread").toObject()).followers.contains(bId.toULongLong()));

        b.send(Magic::ThreadFollow, { {"threadId", tid}, {"on", "yes"} });
        QVERIFY(b.await(Magic::ThreadFollowResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // Found by search, which says which thread it is in.
        {
            b.collect(300); b.forget();
            Frame found;
            QElapsedTimer clock;
            clock.start();
            for (;;) {
                b.send(Magic::Search, { {"requestId", 7701}, {"text", QStringLiteral("reply")} });
                QVERIFY(b.await(Magic::SearchResponse, &found));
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
        b.send(Magic::ChannelHistory, { {"channelId", tid} });
        QVERIFY(b.await(Magic::ChannelHistory, &f));
        QVERIFY(f.payload.value("messages").toArray().isEmpty());

        b.send(Magic::ChatSend, { {"content", QStringLiteral("sneaking in")}, {"channelId", tid} });
        QVERIFY(b.await(Magic::Error, &f));

        b.send(Magic::ThreadFollow, { {"threadId", tid}, {"on", true} });
        QVERIFY(b.await(Magic::ThreadFollowResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("THREAD_NOT_FOUND"));

        owner.send(Magic::ChatSend, { {"content", QStringLiteral("only for some")}, {"channelId", tid} });
        for (const Frame& fr : b.collect(1200)) {
            QVERIFY2(fr.magic != Magic::ChatMessage, "a message in a hidden thread reached someone who cannot see it");
            QVERIFY2(fr.magic != Magic::ThreadUpdate, "news of a hidden thread reached someone who cannot see it");
        }
        QCOMPARE(server_.mongoCount(server_.messageCollection(), QStringLiteral("{channelId: '%1', content: 'sneaking in'}").arg(tid)), 0);

        // Deleted only by someone who manages the channel's messages, with what was said in it.
        a.send(Magic::ThreadDelete, { {"threadId", tid} });
        QVERIFY(a.await(Magic::ThreadDeleteResponse, &f));
        QVERIFY(!f.payload.value("error").toString().isEmpty());

        owner.send(Magic::ThreadDelete, { {"threadId", tid} });
        QVERIFY(owner.await(Magic::ThreadDeleteResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QCOMPARE(server_.mongoCount("threads", QStringLiteral("{_id: NumberLong('%1')}").arg(tid)), 0);
        QCOMPARE(server_.mongoCount(server_.messageCollection(), QStringLiteral("{channelId: '%1'}").arg(tid)), 0);
        QCOMPARE(server_.mongoCount(server_.messageCollection(),
                                    QStringLiteral("{_id: NumberLong('%1'), threadId: {$exists: true}}").arg(starter)), 0);

        // A channel's threads go with it.
        QVERIFY(create(owner, { {"channelId", trunk}, {"name", "doomed"} }).value("status").toString() == QLatin1String("success"));

        owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(Magic::ChannelResponse, &f));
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
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t tallyKey = keyIn(tree, tally), asideKey = keyIn(tree, aside);
        QVERIFY(tallyKey != 0 && asideKey != 0);
        owner.collect(400); owner.forget();

        owner.send(Magic::ThreadCreate, { {"channelId", tally}, {"name", "counted"} });
        QVERIFY(owner.await(Magic::ThreadCreateResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        const QString tid = f.payload.value("thread").toObject().value("id").toString();

        // Said in a channel, as its id comes back to whoever said it.
        auto say = [&](const QString& channel, uint32_t key, const char* text) {
            owner.send(Magic::ChatSend, { {"content", QString::fromStdString(NCCrypt(key).msgEncrypt(text))}, {"channelId", channel} });
            QElapsedTimer clock;
            clock.start();
            Frame said;
            while (clock.elapsed() < 8000 && owner.await(Magic::ChatMessage, &said)) {
                const QJsonObject m = said.payload.value("message").toObject();
                if (m.value("channelId").toString() == channel) return m.value("id").toString();
            }
            return QString();
        };

        // The count the thread is listed with, once what was asked before has settled.
        auto count = [&] {
            owner.collect(400); owner.forget();
            owner.send(Magic::ThreadList, { {"channelId", tally}, {"ids", QJsonArray{ tid }} });
            Frame listed;
            if (!owner.await(Magic::ThreadListResponse, &listed)) return -1;
            const QJsonArray threads = listed.payload.value("threads").toArray();
            return threads.size() == 1 ? Thread::fromJson(threads.at(0).toObject()).messageCount : -1;
        };

        auto move = [&](const QString& messageId, const QString& target) {
            owner.collect(300); owner.forget();
            owner.send(Magic::MsgBulkMove, { {"targetChannelId", target}, {"items", QJsonArray{
                QJsonObject{ {"messageId", messageId}, {"content", QStringLiteral("x")} } }} });
            Frame moved;
            return owner.await(Magic::MsgBulkMoveBroadcast, &moved);
        };

        const QString one = say(tid, tallyKey, "one"), two = say(tid, tallyKey, "two"), three = say(tid, tallyKey, "three");
        QVERIFY(!one.isEmpty() && !two.isEmpty() && !three.isEmpty());
        QCOMPARE(count(), 3);

        // Deleted once, counted once, however often it is asked for.
        owner.send(Magic::MsgDelete, { {"messageId", one}, {"channelId", tid} });
        QCOMPARE(count(), 2);
        owner.send(Magic::MsgDelete, { {"messageId", one}, {"channelId", tid} });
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

        owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(Magic::ChannelResponse, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
    }

    void aMemberStartsAtMostFiveHundredThreadsInAChannel() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");

        ProtocolClient owner, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(login(a, userA_, passA_, &f));
        const QString aId = f.payload.value("user").toObject().value("userId").toString();
        for (ProtocolClient* c : { &owner, &a }) { c->collect(400); c->forget(); }

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Crowded"}, {"client_id", "temp-cw"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "busy"}, {"client_id", "temp-bz"}, {"category_id", "temp-cw"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-cw").toString(), busy = ids.value("temp-bz").toString();

        struct Cleanup {
            ProtocolClient& owner; QString category;
            ~Cleanup() {
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        // A thread started: its id, or the error it met.
        auto start = [&](ProtocolClient& c, const QString& name) {
            c.send(Magic::ThreadCreate, { {"channelId", busy}, {"name", name} });
            Frame r;
            if (!c.await(Magic::ThreadCreateResponse, &r)) return QStringLiteral("!NO_ANSWER");
            return r.status == 0 ? r.payload.value("thread").toObject().value("id").toString() : QStringLiteral("!") + r.payload.value("error").toString();
        };
        const QString first = start(a, QStringLiteral("first"));
        QVERIFY2(!first.startsWith('!'), qPrintable(first));

        // 499 more of a's in the store, every other one archived: 500 counted, gone again however the case ends.
        const QString mine = QStringLiteral("{channelId: NumberLong('%1'), createdBy: NumberLong('%2')}").arg(busy, aId);
        auto clonesGone = qScopeGuard([&] {
            server_.mongoEval(QStringLiteral("d.threads.deleteMany({channelId: NumberLong('%1'), _id: {$ne: NumberLong('%2')}})").arg(busy, first));
        });
        server_.mongoEval(QStringLiteral(
            "const t = d.threads.findOne({_id: NumberLong('%1')}); const many = [];"
            "for (let i = 1; i < 500; ++i) { const c = Object.assign({}, t); c._id = NumberLong(String(BigInt('%1') + BigInt(i)));"
            " if (i % 2) c.archived = 'starter'; many.push(c); }"
            "d.threads.insertMany(many);").arg(first));
        QCOMPARE(server_.mongoCount("threads", mine), 500);

        // The 501st is refused; another member still starts one.
        QCOMPARE(start(a, QStringLiteral("one too many")), QStringLiteral("!THREAD_LIMIT"));
        const QString owners = start(owner, QStringLiteral("the owner's"));
        QVERIFY2(!owners.startsWith('!'), qPrintable(owners));

        // One fewer, one more again.
        server_.mongoEval(QStringLiteral("d.threads.deleteOne({_id: NumberLong(String(BigInt('%1') + 1n))})").arg(first));
        const QString again = start(a, QStringLiteral("room again"));
        QVERIFY2(!again.startsWith('!'), qPrintable(again));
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
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t key = keyIn(tree, votes);
        QVERIFY(key != 0);

        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        auto create = [&](ProtocolClient& c, const QJsonObject& body) {
            c.send(Magic::CardCreate, body);
            Frame answer;
            return c.await(Magic::CardCreateResponse, &answer) ? answer.payload : QJsonObject{ {"error", "NO_ANSWER"} };
        };

        auto ask = [&](ProtocolClient& c, Magic magic, Magic response, const QJsonObject& body) {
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

        QVERIFY(b.await(Magic::ChatMessage, &f));
        QJsonObject sent = f.payload.value("message").toObject();
        QCOMPARE(sent.value("id").toString(), poll);
        QCOMPARE(sent.value("kind").toString(), QStringLiteral("poll"));
        QCOMPARE(sent.value("content").toString(), pollWords);
        QCOMPARE(sent.value("card").toObject().value("counts").toArray(), (QJsonArray{ 0, 0, 0 }));
        QVERIFY(!sent.value("card").toObject().value("closed").toBool());

        // A vote counts once, changes, and is taken back; everyone is told, nobody but the voter what they picked.
        QJsonObject voted = ask(b, Magic::CardVote, Magic::CardVoteResponse, { {"messageId", poll}, {"picks", QJsonArray{ 1 }} });
        QCOMPARE(voted.value("status").toString(), QStringLiteral("success"));
        QCOMPARE(voted.value("card").toObject().value("counts").toArray(), (QJsonArray{ 0, 1, 0 }));
        QCOMPARE(voted.value("card").toObject().value("mine").toArray(), (QJsonArray{ 1 }));
        QCOMPARE(voted.value("card").toObject().value("picks").toArray().at(1).toArray(), (QJsonArray{ bId }));

        QVERIFY(a.await(Magic::CardUpdate, &f));
        QCOMPARE(f.payload.value("messageId").toString(), poll);
        QCOMPARE(f.payload.value("card").toObject().value("voters").toInt(), 1);
        QVERIFY2(!f.payload.value("card").toObject().contains("mine"), "somebody's own vote went out to everyone");

        for (const QJsonArray& wrong : { QJsonArray{ 0, 1 }, QJsonArray{ 5 }, QJsonArray{ -1 }, QJsonArray{ "1" }, QJsonArray{ 1.5 } })
            QCOMPARE(ask(b, Magic::CardVote, Magic::CardVoteResponse, { {"messageId", poll}, {"picks", wrong} }).value("error").toString(),
                     QStringLiteral("INVALID_FORMAT"));

        voted = ask(b, Magic::CardVote, Magic::CardVoteResponse, { {"messageId", poll}, {"picks", QJsonArray{ 2 }} });
        QCOMPARE(voted.value("card").toObject().value("counts").toArray(), (QJsonArray{ 0, 0, 1 }));

        voted = ask(b, Magic::CardVote, Magic::CardVoteResponse, { {"messageId", poll}, {"picks", QJsonArray{}} });
        QCOMPARE(voted.value("card").toObject().value("counts").toArray(), (QJsonArray{ 0, 0, 0 }));
        QCOMPARE(voted.value("card").toObject().value("voters").toInt(), 0);

        QCOMPARE(ask(a, Magic::CardVote, Magic::CardVoteResponse, { {"messageId", poll}, {"picks", QJsonArray{ 0 }} })
                     .value("status").toString(), QStringLiteral("success"));

        // The history says what each reader picked, to them alone.
        auto cardIn = [&](ProtocolClient& c, const QString& channel, const QString& id) {
            c.collect(200); c.forget();
            c.send(Magic::ChannelHistory, { {"channelId", channel} });
            Frame page;
            if (!c.await(Magic::ChannelHistory, &page)) return QJsonObject();
            for (const QJsonValue& v : page.payload.value("messages").toArray())
                if (v.toObject().value("id").toString() == id) return v.toObject().value("card").toObject();
            return QJsonObject();
        };

        QCOMPARE(cardIn(b, votes, poll).value("mine").toArray(), QJsonArray{});
        QCOMPARE(cardIn(a, votes, poll).value("mine").toArray(), (QJsonArray{ 0 }));
        QCOMPARE(cardIn(b, votes, poll).value("counts").toArray(), (QJsonArray{ 1, 0, 0 }));

        // Its words are not edited; it is closed by its author, not by just anyone, and takes no votes after.
        QCOMPARE(ask(b, Magic::CardClose, Magic::CardCloseResponse, { {"messageId", poll} }).value("error").toString(),
                 QStringLiteral("FORBIDDEN"));
        QCOMPARE(ask(a, Magic::CardClose, Magic::CardCloseResponse, { {"messageId", poll} }).value("status").toString(),
                 QStringLiteral("success"));
        QCOMPARE(ask(b, Magic::CardVote, Magic::CardVoteResponse, { {"messageId", poll}, {"picks", QJsonArray{ 1 }} })
                     .value("error").toString(), QStringLiteral("CARD_CLOSED"));
        QVERIFY(cardIn(b, votes, poll).value("closed").toBool());

        a.send(Magic::MsgEdit, { {"messageId", poll}, {"channelId", votes}, {"content", seal("changed")} });
        bool edited = false;
        for (const Frame& fr : b.collect(600)) edited |= fr.magic == Magic::MsgEditBroadcast;
        QVERIFY2(!edited, "a card's words were edited");

        // Several at once, and nobody named.
        const QJsonObject anonymous{ {"options", 2}, {"multiple", true}, {"showVoters", false} };
        const QString quiet = create(a, { {"channelId", votes}, {"kind", "poll"}, {"content", pollWords}, {"spec", anonymous},
                                          {"closesIn", 3600} }).value("messageId").toString();
        QVERIFY(!quiet.isEmpty());

        voted = ask(b, Magic::CardVote, Magic::CardVoteResponse, { {"messageId", quiet}, {"picks", QJsonArray{ 1, 0 }} });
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
            return ask(c, Magic::CardSubmit, Magic::CardSubmitResponse, { {"messageId", form}, {"answers", answers} });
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
        QJsonObject mine = ask(b, Magic::CardMine, Magic::CardMineResponse, { {"messageId", form} });
        QCOMPARE(mine.value("answers").toArray().size(), 2);

        QVERIFY(ask(a, Magic::CardMine, Magic::CardMineResponse, { {"messageId", form} }).value("answers").isNull());
        QCOMPARE(ask(b, Magic::CardAnswers, Magic::CardAnswersResponse, { {"messageId", form} }).value("error").toString(),
                 QStringLiteral("FORBIDDEN"));

        for (ProtocolClient* reader : { &a, &owner }) {
            const QJsonObject read = ask(*reader, Magic::CardAnswers, Magic::CardAnswersResponse, { {"messageId", form} });
            QCOMPARE(read.value("total").toInt(), 1);
            QCOMPARE(read.value("responses").toArray().at(0).toObject().value("userId").toString(), bId);
            QCOMPARE(read.value("responses").toArray().at(0).toObject().value("answers").toArray().size(), 2);
        }

        // A poll's id is not a form.
        QCOMPARE(ask(a, Magic::CardAnswers, Magic::CardAnswersResponse, { {"messageId", poll} }).value("error").toString(),
                 QStringLiteral("MESSAGE_NOT_FOUND"));

        // Hidden: nothing about it reaches whoever may not see the channel.
        QJsonArray hide;
        hide.append(QJsonObject{ {"type", "set_permissions"}, {"id", votes}, {"kind", "channel"},
                                 {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} });

        QVERIFY(channelBatch(owner, hide, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        QCOMPARE(ask(b, Magic::CardVote, Magic::CardVoteResponse, { {"messageId", quiet}, {"picks", QJsonArray{ 0 }} })
                     .value("error").toString(), QStringLiteral("MESSAGE_NOT_FOUND"));
        QCOMPARE(submit(b, answers).value("error").toString(), QStringLiteral("MESSAGE_NOT_FOUND"));
        QCOMPARE(ask(b, Magic::CardMine, Magic::CardMineResponse, { {"messageId", form} }).value("error").toString(),
                 QStringLiteral("MESSAGE_NOT_FOUND"));

        // A card that goes takes its votes and answers with it; a channel that goes takes its cards.
        owner.send(Magic::MsgDelete, { {"messageId", form}, {"channelId", votes} });
        QVERIFY(QTest::qWaitFor([&] { return server_.mongoCount("cards", QStringLiteral("{_id: NumberLong('%1')}").arg(form)) == 0; }, 5000));
        QCOMPARE(server_.mongoCount("card_answers", QStringLiteral("{card: NumberLong('%1')}").arg(form)), 0);

        owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
        QVERIFY(owner.await(Magic::ChannelResponse, &f));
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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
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
        a.send(Magic::ChatSend, { {"content", post}, {"channelId", news}, {"kind", "post"} });
        QVERIFY(a.await(Magic::Error, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(Magic::ChatSend, { {"content", seal(newsKey, "just chatting")}, {"channelId", news} });
        QVERIFY(owner.await(Magic::Error, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(Magic::ChatSend, { {"content", post}, {"channelId", talk}, {"kind", "post"} });
        QVERIFY(owner.await(Magic::Error, &f));

        owner.send(Magic::CardCreate, { {"channelId", news}, {"kind", "poll"}, {"content", post},
                                        {"spec", QJsonObject{ {"options", 2}, {"multiple", false}, {"showVoters", false} }}, {"closesIn", 0} });
        QVERIFY(owner.await(Magic::CardCreateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(Magic::ChatSend, { {"content", post}, {"channelId", news}, {"kind", "post"} });
        QVERIFY(a.await(Magic::ChatMessage, &f));
        const QJsonObject posted = f.payload.value("message").toObject();
        QCOMPARE(posted.value("kind").toString(), QStringLiteral("post"));
        const QString postId = posted.value("id").toString();

        // Commented on in its thread, by anyone who may write; a thread of no post is no comments.
        a.send(Magic::ThreadCreate, { {"channelId", news}, {"name", "Loose"} });
        QVERIFY(a.await(Magic::ThreadCreateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(Magic::ThreadCreate, { {"channelId", news}, {"name", "Hello"}, {"messageId", postId} });
        QVERIFY(a.await(Magic::ThreadCreateResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        const QString comments = f.payload.value("thread").toObject().value("id").toString();
        owner.collect(300); owner.forget();
        a.send(Magic::ChatSend, { {"content", seal(newsKey, "Nice!")}, {"channelId", comments} });
        QVERIFY(owner.await(Magic::ChatMessage, &f));
        QCOMPARE(f.payload.value("message").toObject().value("channelId").toString(), comments);

        // Taken back, the post's count goes down with it, for everyone.
        const QString nice = f.payload.value("message").toObject().value("id").toString();
        owner.collect(300); owner.forget();
        a.send(Magic::MsgDelete, { {"messageId", nice}, {"channelId", comments} });
        QVERIFY2(owner.await(Magic::ThreadUpdate, &f), "no thread update after a comment was deleted");
        QCOMPARE(f.payload.value("thread").toObject().value("id").toString(), comments);
        QCOMPARE(f.payload.value("thread").toObject().value("messageCount").toInt(), 0);

        // Edited by its author; its archive counts it.
        owner.send(Magic::MsgEdit, { {"messageId", postId}, {"channelId", news},
                                     {"content", seal(newsKey, "{\"title\":\"Hello again\",\"body\":\"First post\"}")} });
        QVERIFY2(a.await(Magic::MsgEditBroadcast, &f), "a post could not be edited by its author");

        a.send(Magic::PostArchive, { {"channelId", news} });
        QVERIFY(a.await(Magic::PostArchiveResponse, &f));
        const QJsonArray months = f.payload.value("months").toArray();
        QCOMPARE(months.size(), 1);
        QCOMPARE(months.at(0).toObject().value("count").toInt(), 1);
        QCOMPARE(months.at(0).toObject().value("firstId").toString(), postId);

        // Who may post, told to a member who cannot see the overwrites deciding it: the owner, not everyone.
        const QJsonArray posters = f.payload.value("posters").toArray();
        QVERIFY(posters.contains(QString::number(kOwnerRoleId)));
        QVERIFY(!posters.contains(QString::number(kEveryoneRoleId)));

        a.send(Magic::PostArchive, { {"channelId", talk} });
        QVERIFY(a.await(Magic::PostArchiveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        // Rules: saved by whoever manages the channels, each save a version.
        const uint32_t rulesKey = keyIn(tree, rulesChannel);
        const QString words = seal(rulesKey, QStringLiteral("{\"title\":\"House rules\",\"intro\":\"\",\"rules\":[{\"title\":\"Be kind\",\"text\":\"\"}]}"));
        a.send(Magic::RulesSave, { {"channelId", rulesChannel}, {"content", words}, {"reagree", true} });
        QVERIFY(a.await(Magic::RulesSaveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(Magic::RulesSave, { {"channelId", talk}, {"content", words}, {"reagree", true} });
        QVERIFY(owner.await(Magic::RulesSaveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        owner.send(Magic::RulesSave, { {"channelId", rulesChannel}, {"content", words}, {"reagree", "yes"} });
        QVERIFY(owner.await(Magic::RulesSaveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        a.collect(300); a.forget();
        owner.send(Magic::RulesSave, { {"channelId", rulesChannel}, {"content", words}, {"reagree", true} });
        QVERIFY(owner.await(Magic::RulesSaveResponse, &f));
        QCOMPARE(f.payload.value("version").toInt(), 1);
        QVERIFY(a.await(Magic::RulesUpdate, &f));
        QCOMPARE(f.payload.value("requiredVersion").toInt(), 1);

        // Until agreed to, nothing is written: the tree says so, and the server holds to it.
        QVERIFY(a.await(Magic::ChannelStructure, &tree));
        QVERIFY2(!hasPermission(permsIn(tree, talk), SendMessages), "the tree let someone write who has not agreed");
        QVERIFY(hasPermission(permsIn(tree, talk), ViewChannel));
        const uint32_t talkKey = keyIn(tree, talk);
        a.send(Magic::ChatSend, { {"content", seal(talkKey, "hi")}, {"channelId", talk} });
        QVERIFY(a.await(Magic::Error, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RULES_NOT_AGREED"));

        a.send(Magic::ReactionSet, { {"messageId", postId}, {"key", QStringLiteral("\U0001F44D")}, {"on", true} });
        QVERIFY(a.await(Magic::ReactionSetResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RULES_NOT_AGREED"));

        a.send(Magic::ChatSend, { {"content", seal(newsKey, "again")}, {"channelId", comments} });
        QVERIFY(a.await(Magic::Error, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RULES_NOT_AGREED"));

        // The owner is not held back by their own rules.
        a.collect(300); a.forget();
        owner.send(Magic::ChatSend, { {"content", seal(talkKey, "owner writes")}, {"channelId", talk} });
        QVERIFY(a.await(Magic::ChatMessage, &f));

        a.send(Magic::RulesGet, {});
        QVERIFY(a.await(Magic::RulesGetResponse, &f));
        QVERIFY(f.payload.value("mustAgree").toBool());
        QCOMPARE(f.payload.value("content").toString(), words);
        QCOMPARE(f.payload.value("updatedBy").toString(), ownerId);
        QCOMPARE(f.payload.value("history").toArray().size(), 1);

        // Agreed to as they are, not as they were.
        a.send(Magic::RulesAgree, { {"version", 0} });
        QVERIFY(a.await(Magic::RulesAgreeResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RULES_CHANGED"));

        a.send(Magic::RulesAgree, { {"version", 1} });
        QVERIFY(a.await(Magic::RulesAgreeResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(a.await(Magic::ChannelStructure, &tree));
        QVERIFY(hasPermission(permsIn(tree, talk), SendMessages));
        owner.collect(300); owner.forget();
        a.send(Magic::ChatSend, { {"content", seal(talkKey, "agreed")}, {"channelId", talk} });
        QVERIFY(owner.await(Magic::ChatMessage, &f));

        // A change that does not ask again holds nobody back; one that does, does.
        owner.send(Magic::RulesSave, { {"channelId", rulesChannel}, {"content", words}, {"reagree", false} });
        QVERIFY(owner.await(Magic::RulesSaveResponse, &f));
        QCOMPARE(f.payload.value("version").toInt(), 2);
        a.collect(400); a.forget();
        owner.collect(300); owner.forget();
        a.send(Magic::ChatSend, { {"content", seal(talkKey, "still fine")}, {"channelId", talk} });
        QVERIFY(owner.await(Magic::ChatMessage, &f));

        owner.send(Magic::RulesSave, { {"channelId", rulesChannel}, {"content", words}, {"reagree", true} });
        QVERIFY(owner.await(Magic::RulesSaveResponse, &f));
        a.collect(400); a.forget();
        a.send(Magic::ChatSend, { {"content", seal(talkKey, "held again")}, {"channelId", talk} });
        QVERIFY(a.await(Magic::Error, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RULES_NOT_AGREED"));

        {
            ProtocolClient again;
            QVERIFY(login(again, userA_, passA_, &f));
            QVERIFY(f.payload.value("rules").toObject().value("mustAgree").toBool());
            QCOMPARE(f.payload.value("rules").toObject().value("requiredVersion").toInt(), 3);
        }

        // The rules go with their channel, and hold nobody back after.
        owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_channel"}, {"id", rulesChannel} } }} });
        QVERIFY(owner.await(Magic::ChannelResponse, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        a.collect(600); a.forget();
        owner.collect(300); owner.forget();
        a.send(Magic::ChatSend, { {"content", seal(talkKey, "free again")}, {"channelId", talk} });
        QVERIFY(owner.await(Magic::ChatMessage, &f));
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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t newsKey = keyIn(tree, news), teamKey = keyIn(tree, team);
        auto seal = [](uint32_t key, const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        auto copy = [&](const QString& channel, uint32_t key, const QString& title) {
            return QJsonObject{ {"channelId", channel}, {"content", seal(key, QStringLiteral("{\"title\":\"%1\",\"body\":\"Soon\"}").arg(title))} };
        };
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        auto schedule = [&](ProtocolClient& c, const QJsonArray& posts, qint64 inMs, const QString& group = QString()) {
            QJsonObject body{ {"publishAt", QDateTime::currentMSecsSinceEpoch() + inMs}, {"posts", posts} };
            if (!group.isEmpty()) body["groupId"] = group;
            c.send(Magic::PostSchedule, body);
            Frame r;
            if (!c.await(Magic::PostScheduleResponse, &r)) return QStringLiteral("!NO_ANSWER");
            return r.status == 0 ? r.payload.value("groupId").toString() : QStringLiteral("!") + r.payload.value("error").toString();
        };
        auto waiting = [&](ProtocolClient& c, const QString& channel) {
            c.send(Magic::PostScheduled, { {"channelId", channel} });
            Frame r;
            return c.await(Magic::PostScheduledResponse, &r) ? r.payload.value("posts").toArray() : QJsonArray();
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
        a.send(Magic::PostScheduleCancel, { {"groupId", later} });
        QVERIFY(a.await(Magic::PostScheduleCancelResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        owner.send(Magic::PostScheduleCancel, { {"groupId", later} });
        QVERIFY(owner.await(Magic::PostScheduleCancelResponse, &f));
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
                if (seen.magic == Magic::ChatMessage) {
                    const QJsonObject m = seen.payload.value("message").toObject();
                    if (m.value("kind").toString() == QLatin1String("post")) arrived.insert(m.value("channelId").toString());
                }
        QCOMPARE(arrived, (QSet<QString>{ news, team }));
        QCOMPARE(waiting(owner, news).size(), 0);
    }

    void aScheduledPostOfABannedAuthorIsNotPublished() {
        REQUIRE_SERVER();
        if (ownerPass_.isEmpty()) QSKIP("owner bootstrap case did not run");
        using namespace synapsys::model;

        QString name, pass, authorId;
        QVERIFY(registerThrowaway(QStringLiteral("herald"), &name, &pass, &authorId));
        ProtocolClient owner, author, a;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QVERIFY(loginAs(author, name, pass));
        QVERIFY(login(a, userA_, passA_, &f));
        for (ProtocolClient* c : { &owner, &a }) { c->collect(400); c->forget(); }
        QVERIFY(everyoneAlso(owner, CreateAnnouncements));
        EveryoneBack everyoneBack{ *this, owner };

        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Herald"}, {"client_id", "temp-hc"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "notices"}, {"client_id", "temp-hn"}, {"category_id", "temp-hc"},
                                {"channel_type", "announcements"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "bulletins"}, {"client_id", "temp-hb"}, {"category_id", "temp-hc"},
                                {"channel_type", "announcements"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-hc").toString(), notices = ids.value("temp-hn").toString(),
                      bulletins = ids.value("temp-hb").toString();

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
        const uint32_t noticesKey = keyIn(tree, notices), bulletinsKey = keyIn(tree, bulletins);
        QVERIFY(noticesKey != 0 && bulletinsKey != 0);
        for (ProtocolClient* c : { &owner, &author, &a }) { c->collect(500); c->forget(); }

        auto schedule = [&](ProtocolClient& c, const QString& channel, uint32_t key) {
            const QString words = QString::fromStdString(NCCrypt(key).msgEncrypt("{\"title\":\"Soon\",\"body\":\"Soon\"}"));
            c.send(Magic::PostSchedule, { {"publishAt", QDateTime::currentMSecsSinceEpoch() + 61 * 1000},
                                          {"posts", QJsonArray{ QJsonObject{ {"channelId", channel}, {"content", words} } }} });
            Frame r;
            return c.await(Magic::PostScheduleResponse, &r) && r.status == 0;
        };

        // The author's post and the owner's, due together; then the author is banned.
        QVERIFY(schedule(author, notices, noticesKey));
        QVERIFY(schedule(owner, bulletins, bulletinsKey));
        owner.send(Magic::UserMgmtAction, { {"action", "ban"}, {"userId", authorId} });
        QVERIFY(owner.await(Magic::UserMgmtActionResponse, &f));
        QCOMPARE(f.status, quint8(0));

        // The owner's goes out; the banned author's never does, and is no longer waiting.
        a.collect(300); a.forget();
        QSet<QString> arrived;
        const QDateTime until = QDateTime::currentDateTimeUtc().addSecs(80);
        while (!arrived.contains(bulletins) && QDateTime::currentDateTimeUtc() < until)
            for (const Frame& seen : a.collect(1000))
                if (seen.magic == Magic::ChatMessage && seen.payload.value("message").toObject().value("kind").toString() == QLatin1String("post"))
                    arrived.insert(seen.payload.value("message").toObject().value("channelId").toString());
        for (const Frame& seen : a.collect(2000))
            if (seen.magic == Magic::ChatMessage) arrived.insert(seen.payload.value("message").toObject().value("channelId").toString());
        QCOMPARE(arrived, QSet<QString>{ bulletins });
        owner.forget();
        owner.send(Magic::PostScheduled, { {"channelId", notices} });
        QVERIFY(owner.await(Magic::PostScheduledResponse, &f));
        QCOMPARE(f.payload.value("posts").toArray().size(), 0);
        QVERIFY(historyOf(owner, notices).isEmpty());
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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t key = keyIn(tree, notices);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        auto post = [&](const QString& title, bool confirm) {
            QJsonObject body{ {"content", seal(QStringLiteral("{\"title\":\"%1\",\"body\":\"Please read\",\"confirm\":true}").arg(title))},
                              {"channelId", notices}, {"kind", "post"} };
            if (confirm) body["confirm"] = true;
            owner.send(Magic::ChatSend, body);
            for (int i = 0; i < 20; ++i)
                for (const Frame& seen : owner.collect(250))
                    if (seen.magic == Magic::ChatMessage && seen.payload.value("message").toObject().value("channelId").toString() == notices)
                        return seen.payload.value("message").toObject().value("id").toString();
            return QString();
        };
        auto ask = [](ProtocolClient& c, Magic magic, Magic answer, const QJsonObject& body) {
            c.forget();
            c.send(magic, body);
            Frame r;
            return c.await(answer, &r) ? r.payload : QJsonObject{ {"error", "NO_ANSWER"} };
        };
        const QString asks = post("House rules changed", true);
        const QString plain = post("Just news", false);
        QVERIFY(!asks.isEmpty() && !plain.isEmpty());

        // Only a post that asks takes Got it.
        QCOMPARE(ask(a, Magic::PostAck, Magic::PostAckResponse, { {"messageId", plain} }).value("error").toString(), QStringLiteral("NOT_ASKED"));

        // The count for everyone; who has not, for its author alone.
        QJsonObject counts = ask(owner, Magic::PostAcks, Magic::PostAcksResponse, { {"messageId", asks} });
        QCOMPARE(counts.value("count").toInt(), 0);
        QVERIFY(counts.value("total").toInt() >= 2);
        QVERIFY(counts.value("missing").toArray().contains(aId) && counts.value("missing").toArray().contains(bId));
        counts = ask(a, Magic::PostAcks, Magic::PostAcksResponse, { {"messageId", asks} });
        QVERIFY(!counts.contains("missing"));
        QCOMPARE(counts.value("mine").toBool(), false);

        // Got it, once; everyone who sees the channel is told the count.
        owner.collect(200); owner.forget();
        QCOMPARE(ask(a, Magic::PostAck, Magic::PostAckResponse, { {"messageId", asks} }).value("count").toInt(), 1);
        QVERIFY(owner.await(Magic::PostAckUpdate, &f));
        QCOMPARE(f.payload.value("count").toInt(), 1);
        QCOMPARE(ask(a, Magic::PostAck, Magic::PostAckResponse, { {"messageId", asks} }).value("count").toInt(), 1);
        QCOMPARE(ask(a, Magic::PostAcks, Magic::PostAcksResponse, { {"messageId", asks} }).value("mine").toBool(), true);

        // Reminded by its author, not a reader, once in 12 hours: those who have not are told, and find it in their inbox.
        QCOMPARE(ask(a, Magic::PostRemind, Magic::PostRemindResponse, { {"messageId", asks} }).value("error").toString(), QStringLiteral("FORBIDDEN"));
        b.collect(200); b.forget();
        const QJsonObject reminded = ask(owner, Magic::PostRemind, Magic::PostRemindResponse, { {"messageId", asks} });
        QVERIFY2(reminded.value("reminded").toInt() >= 1, qPrintable(QJsonDocument(reminded).toJson()));
        QVERIFY(b.await(Magic::PostReminder, &f));
        QCOMPARE(f.payload.value("messageId").toString(), asks);
        const QJsonObject again = ask(owner, Magic::PostRemind, Magic::PostRemindResponse, { {"messageId", asks} });
        QCOMPARE(again.value("error").toString(), QStringLiteral("REMIND_TOO_SOON"));
        QVERIFY(again.value("retryAfterSeconds").toDouble() > 11 * 3600);

        auto inboxReminders = [&](ProtocolClient& c) {
            const QJsonObject inbox = ask(c, Magic::Inbox, Magic::InboxResponse, { {"requestId", 7}, {"pings", 7} });
            QStringList out;
            for (const QJsonValue& v : inbox.value("reminders").toArray()) out << v.toObject().value("message").toObject().value("id").toString();
            return out;
        };
        QCOMPARE(inboxReminders(b), QStringList{ asks });
        QVERIFY(inboxReminders(a).isEmpty());

        // Pressed: the reminder goes.
        QCOMPARE(ask(b, Magic::PostAck, Magic::PostAckResponse, { {"messageId", asks} }).value("count").toInt(), 2);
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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t key = keyIn(tree, help);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        // Its guidelines and tags, set by those who manage its channels.
        const QString settings = seal(QStringLiteral("{\"guidelines\":\"One question per post.\",\"tags\":[{\"id\":\"setup\",\"name\":\"Setup\"},{\"id\":\"bug\",\"name\":\"Bug\"}]}"));
        a.send(Magic::ForumSettingsSave, { {"channelId", help}, {"content", settings}, {"tagIds", QJsonArray{ "setup", "bug" }}, {"qa", false} });
        QVERIFY(a.await(Magic::ForumSettingsSaveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(Magic::ForumSettingsSave, { {"channelId", help}, {"content", settings}, {"tagIds", QJsonArray{ "setup", "Bad!" }}, {"qa", false} });
        QVERIFY(owner.await(Magic::ForumSettingsSaveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        owner.send(Magic::ForumSettingsSave, { {"channelId", help}, {"content", settings}, {"tagIds", QJsonArray{ "setup", "bug" }}, {"qa", false} });
        QVERIFY(a.await(Magic::ForumSettingsUpdate, &f));
        QCOMPARE(f.payload.value("channelId").toString(), help);

        a.send(Magic::ForumSettingsGet, { {"channelId", help} });
        QVERIFY(a.await(Magic::ForumSettingsGetResponse, &f));
        QCOMPARE(f.payload.value("tagIds").toArray(), (QJsonArray{ "setup", "bug" }));
        QCOMPARE(f.payload.value("content").toString(), settings);
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // A post: tags the forum has, at least one; never plain words or a thread of its own.
        auto post = [&](ProtocolClient& c, const QString& title, const QString& body, const QJsonArray& tags) {
            c.send(Magic::ChatSend, { {"content", seal(QStringLiteral("{\"title\":\"%1\",\"body\":\"%2\"}").arg(title, body))},
                                      {"channelId", help}, {"kind", "forum"}, {"tags", tags}, {"threadName", title} });
        };

        post(a, "Help", "Please", QJsonArray{});
        QVERIFY(a.await(Magic::Error, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TAGS_REQUIRED"));

        post(a, "Help", "Please", QJsonArray{ "server" });
        QVERIFY(a.await(Magic::Error, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TAG_UNKNOWN"));

        a.send(Magic::ChatSend, { {"content", seal("just chatting")}, {"channelId", help} });
        QVERIFY(a.await(Magic::Error, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(Magic::ChatSend, { {"content", seal("{\"title\":\"x\",\"body\":\"y\"}")}, {"channelId", chat}, {"kind", "forum"},
                                  {"tags", QJsonArray{}}, {"threadName", "x"} });
        QVERIFY(a.await(Magic::Error, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(Magic::ThreadCreate, { {"channelId", help}, {"name", "Loose"} });
        QVERIFY(a.await(Magic::ThreadCreateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        post(a, "Server will not start", "It stops at once, setup went fine", QJsonArray{ "setup" });
        QVERIFY(b.await(Magic::ChatMessage, &f));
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
        QVERIFY(a.await(Magic::ChatMessage, &f));
        const QString guide = f.payload.value("message").toObject().value("id").toString();
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // A reply counts, and makes it active; the unanswered order leaves it out then.
        owner.send(Magic::ChatSend, { {"content", seal("Set the shared env key.")}, {"channelId", firstThread} });
        QVERIFY(a.await(Magic::ForumUpdate, &f));
        QCOMPARE(f.payload.value("postId").toString(), first);
        QCOMPARE(f.payload.value("card").toObject().value("replies").toInt(), 1);

        a.collect(300);
        a.send(Magic::ForumList, { {"channelId", help}, {"sort", "activity"} });
        QVERIFY(a.await(Magic::ForumListResponse, &f));
        QJsonArray posts = f.payload.value("posts").toArray();
        QCOMPARE(posts.size(), 2);
        QCOMPARE(posts.at(0).toObject().value("id").toString(), first);
        QCOMPARE(f.payload.value("total").toInt(), 2);

        a.send(Magic::ForumList, { {"channelId", help}, {"sort", "unanswered"} });
        QVERIFY(a.await(Magic::ForumListResponse, &f));
        posts = f.payload.value("posts").toArray();
        QCOMPARE(posts.size(), 1);
        QCOMPARE(posts.at(0).toObject().value("id").toString(), guide);

        a.send(Magic::ForumList, { {"channelId", help}, {"tag", "bug"} });
        QVERIFY(a.await(Magic::ForumListResponse, &f));
        QCOMPARE(f.payload.value("posts").toArray().size(), 0);

        a.send(Magic::ForumList, { {"channelId", chat} });
        QVERIFY(a.await(Magic::ForumListResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        // Found by its words; pinned, at the head of every order.
        a.send(Magic::ForumList, { {"channelId", help}, {"query", "start"} });
        QVERIFY(a.await(Magic::ForumListResponse, &f));
        posts = f.payload.value("posts").toArray();
        QCOMPARE(posts.size(), 1);
        QCOMPARE(posts.at(0).toObject().value("id").toString(), first);

        owner.send(Magic::PinSet, { {"messageId", guide}, {"pinned", true} });
        QVERIFY(owner.await(Magic::PinSetResponse, &f));
        a.collect(300);
        a.send(Magic::ForumList, { {"channelId", help}, {"sort", "activity"} });
        QVERIFY(a.await(Magic::ForumListResponse, &f));
        QCOMPARE(f.payload.value("posts").toArray().at(0).toObject().value("id").toString(), guide);
        QVERIFY(f.payload.value("posts").toArray().at(0).toObject().value("card").toObject().value("pinned").toBool());
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // Solved by a reply to it, marked by its author; not by somebody else, nor with the post itself.
        Frame details;
        b.send(Magic::ForumPost, { {"postId", first} });
        QVERIFY(b.await(Magic::ForumPostResponse, &details));
        QCOMPARE(details.payload.value("post").toObject().value("id").toString(), first);
        QCOMPARE(details.payload.value("thread").toObject().value("id").toString(), firstThread);
        QCOMPARE(details.payload.value("participants").toArray().size(), 2);

        b.send(Magic::ChannelHistory, { {"channelId", firstThread} });
        QVERIFY(b.await(Magic::ChannelHistory, &f));
        const QString reply = f.payload.value("messages").toArray().last().toObject().value("id").toString();
        QVERIFY(!reply.isEmpty());

        b.send(Magic::ForumSolve, { {"postId", first}, {"solutionId", reply} });
        QVERIFY(b.await(Magic::ForumSolveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(Magic::ForumSolve, { {"postId", first}, {"solutionId", first} });
        QVERIFY(a.await(Magic::ForumSolveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MESSAGE_NOT_FOUND"));

        a.send(Magic::ForumSolve, { {"postId", first}, {"solutionId", reply} });
        QVERIFY(a.await(Magic::ForumSolveResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(b.await(Magic::ForumUpdate, &f));
        QCOMPARE(f.payload.value("card").toObject().value("solutionId").toString(), reply);
        QCOMPARE(f.payload.value("card").toObject().value("solvedBy").toString(), ownerId_);

        a.send(Magic::ForumList, { {"channelId", help} });
        QVERIFY(a.await(Magic::ForumListResponse, &f));
        QCOMPARE(f.payload.value("solved").toInt(), 1);

        // Its tags, changed by its author, to ones the forum has.
        a.send(Magic::ForumTags, { {"postId", first}, {"tags", QJsonArray{ "bug", "nope" }} });
        QVERIFY(a.await(Magic::ForumTagsResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TAG_UNKNOWN"));

        a.send(Magic::ForumTags, { {"postId", first}, {"tags", QJsonArray{ "bug" }} });
        QVERIFY(a.await(Magic::ForumTagsResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // The reply that solved it, deleted: open again, one reply fewer.
        owner.send(Magic::MsgDelete, { {"messageId", reply}, {"channelId", firstThread} });
        bool reopened = false;
        for (int i = 0; i < 4 && !reopened; ++i) {
            if (!a.await(Magic::ForumUpdate, &f)) break;
            const QJsonObject card = f.payload.value("card").toObject();
            reopened = !card.contains("solutionId") && card.value("replies").toInt() == 0;
        }
        QVERIFY2(reopened, "the post stayed solved after its solution was deleted");

        // A tag the forum drops comes off its posts.
        owner.send(Magic::ForumSettingsSave, { {"channelId", help}, {"content", settings}, {"tagIds", QJsonArray{ "setup" }}, {"qa", false} });
        QVERIFY(owner.await(Magic::ForumSettingsSaveResponse, &f));

        a.send(Magic::ForumPost, { {"postId", first} });
        QVERIFY(a.await(Magic::ForumPostResponse, &f));
        QCOMPARE(f.payload.value("post").toObject().value("card").toObject().value("tags").toArray().size(), 0);

        // Nothing moved in among the posts.
        owner.send(Magic::ChatSend, { {"content", seal("said in chat")}, {"channelId", chat} });
        QVERIFY(owner.await(Magic::ChatMessage, &f));
        const QString said = f.payload.value("message").toObject().value("id").toString();
        owner.collect(300); owner.forget();
        owner.send(Magic::MsgBulkMove, { {"targetChannelId", help}, {"items", QJsonArray{
            QJsonObject{ {"messageId", said}, {"content", seal("said in chat")} } }} });
        QVERIFY(owner.await(Magic::MsgBulkMove, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // The post deleted: its replies' thread goes with it, and the list forgets it.
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }
        a.send(Magic::MsgDelete, { {"messageId", first}, {"channelId", help} });

        bool threadGone = false;
        for (int i = 0; i < 4 && !threadGone; ++i) {
            if (!b.await(Magic::ThreadUpdate, &f)) break;
            threadGone = f.payload.value("op").toString() == QLatin1String("deleted")
                      && f.payload.value("threadId").toString() == firstThread;
        }
        QVERIFY2(threadGone, "a deleted post left its thread behind");

        a.send(Magic::ForumList, { {"channelId", help} });
        QVERIFY(a.await(Magic::ForumListResponse, &f));
        QCOMPARE(f.payload.value("posts").toArray().size(), 1);
        QCOMPARE(f.payload.value("total").toInt(), 1);
    }

    // --- Magic::ForumVote, _LOCK, _DUPLICATE, _MERGE, _SIMILAR: questions and answers, and moderating posts ---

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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t key = keyIn(tree, ask);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        // Question and answer mode, set by those who manage its channels, and said to whoever asks.
        const QString settings = seal(QStringLiteral("{\"guidelines\":\"\",\"tags\":[]}"));
        owner.send(Magic::ForumSettingsSave, { {"channelId", ask}, {"content", settings}, {"tagIds", QJsonArray{}} });
        QVERIFY(owner.await(Magic::ForumSettingsSaveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        owner.send(Magic::ForumSettingsSave, { {"channelId", ask}, {"content", settings}, {"tagIds", QJsonArray{}}, {"qa", true} });
        QVERIFY(owner.await(Magic::ForumSettingsSaveResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        a.send(Magic::ForumSettingsGet, { {"channelId", ask} });
        QVERIFY(a.await(Magic::ForumSettingsGetResponse, &f));
        QVERIFY(f.payload.value("qa").toBool());
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // Three questions, and where their answers go.
        // Each found by what it says: another's post may arrive first.
        auto post = [&](ProtocolClient& c, const QString& title, QString* thread) {
            const QString content = seal(QStringLiteral("{\"title\":\"%1\",\"body\":\"Thanks\"}").arg(title));
            c.send(Magic::ChatSend, { {"content", content}, {"channelId", ask}, {"kind", "forum"}, {"tags", QJsonArray{}}, {"threadName", title} });
            Frame m;
            for (int i = 0; i < 6; ++i) {
                if (!c.await(Magic::ChatMessage, &m)) return QString();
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
            c.send(Magic::ChatSend, { {"content", content}, {"channelId", thread} });
            Frame m;
            for (int i = 0; i < 6; ++i) {
                if (!c.await(Magic::ChatMessage, &m)) return QString();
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
        b.send(Magic::ForumVote, { {"replyId", answer}, {"on", true} });
        QVERIFY(b.await(Magic::ForumVoteResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("OWN_ANSWER"));

        a.send(Magic::ForumVote, { {"replyId", q1}, {"on", true} });
        QVERIFY(a.await(Magic::ForumVoteResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MESSAGE_NOT_FOUND"));

        a.send(Magic::ForumVote, { {"replyId", answer}, {"on", true} });
        QVERIFY(a.await(Magic::ForumVoteResponse, &f));
        QCOMPARE(f.payload.value("votes").toInt(), 1);
        QVERIFY(f.payload.value("voted").toBool());
        QVERIFY(owner.await(Magic::ForumVotes, &f));
        QCOMPARE(f.payload.value("replyId").toString(), answer);
        QCOMPARE(f.payload.value("votes").toInt(), 1);
        QVERIFY(!f.payload.contains("voterId") && !f.payload.contains("userId"));

        a.send(Magic::ForumVote, { {"replyId", answer}, {"on", true} });
        QVERIFY(a.await(Magic::ForumVoteResponse, &f));
        QCOMPARE(f.payload.value("votes").toInt(), 1);
        owner.send(Magic::ForumVote, { {"replyId", answer}, {"on", true} });
        QVERIFY(owner.await(Magic::ForumVoteResponse, &f));
        QCOMPARE(f.payload.value("votes").toInt(), 2);
        owner.send(Magic::ForumVote, { {"replyId", answer}, {"on", false} });
        QVERIFY(owner.await(Magic::ForumVoteResponse, &f));
        QCOMPARE(f.payload.value("votes").toInt(), 1);
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // The answers carry their votes, each reader told whether theirs is among them.
        auto votesIn = [&](ProtocolClient& c, const QString& thread, const QString& reply, bool* voted) {
            c.send(Magic::ChannelHistory, { {"channelId", thread} });
            Frame h;
            if (!c.await(Magic::ChannelHistory, &h)) return -2;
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
        a.send(Magic::ForumSimilar, { {"channelId", ask}, {"title", "recover"} });
        QVERIFY(a.await(Magic::ForumSimilarResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        a.send(Magic::ForumSimilar, { {"channelId", ask}, {"title", "recover account phone"} });
        QVERIFY(a.await(Magic::ForumSimilarResponse, &f));
        QJsonArray found = f.payload.value("posts").toArray();
        QVERIFY2(found.size() == 2, qPrintable(QString::number(found.size())));
        QCOMPARE(found.at(0).toObject().value("id").toString(), q1);
        QCOMPARE(found.at(1).toObject().value("id").toString(), q2);
        QCOMPARE(f.payload.value("title").toString(), QStringLiteral("recover account phone"));

        // Locked: no new replies, but from whoever manages its posts; only they lock it.
        a.send(Magic::ForumLock, { {"postId", q1}, {"locked", true} });
        QVERIFY(a.await(Magic::ForumLockResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        owner.send(Magic::ForumLock, { {"postId", q1}, {"locked", true} });
        QVERIFY(owner.await(Magic::ForumLockResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(b.await(Magic::ForumUpdate, &f));
        QVERIFY(f.payload.value("card").toObject().value("locked").toBool());
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        b.send(Magic::ChatSend, { {"content", seal("Me too")}, {"channelId", t1} });
        QVERIFY(b.await(Magic::Error, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("POST_LOCKED"));
        QVERIFY(!replyIn(owner, t1, "Locked while we sort it out.").isEmpty());

        // Reactions and votes stay.
        owner.send(Magic::ForumVote, { {"replyId", answer}, {"on", true} });
        QVERIFY(owner.await(Magic::ForumVoteResponse, &f));
        QCOMPARE(f.payload.value("votes").toInt(), 2);
        owner.send(Magic::ForumLock, { {"postId", q1}, {"locked", false} });
        QVERIFY(owner.await(Magic::ForumLockResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // A duplicate: of another post of the forum that is no duplicate itself; locked until reopened.
        owner.send(Magic::ForumDuplicate, { {"postId", q2}, {"originalId", q2} });
        QVERIFY(owner.await(Magic::ForumDuplicateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ORIGINAL_NOT_FOUND"));
        a.send(Magic::ForumDuplicate, { {"postId", q2}, {"originalId", q1} });
        QVERIFY(a.await(Magic::ForumDuplicateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        owner.send(Magic::ForumDuplicate, { {"postId", q2}, {"originalId", q1} });
        QVERIFY(owner.await(Magic::ForumDuplicateResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(a.await(Magic::ForumUpdate, &f));
        QCOMPARE(f.payload.value("card").toObject().value("duplicateOf").toString(), q1);
        QVERIFY(f.payload.value("card").toObject().value("locked").toBool());

        owner.send(Magic::ForumLock, { {"postId", q2}, {"locked", false} });
        QVERIFY(owner.await(Magic::ForumLockResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("DUPLICATE"));
        owner.send(Magic::ForumDuplicate, { {"postId", q3}, {"originalId", q2} });
        QVERIFY(owner.await(Magic::ForumDuplicateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ORIGINAL_DUPLICATE"));

        // Similar questions leave duplicates out: they point to their originals.
        a.send(Magic::ForumSimilar, { {"channelId", ask}, {"title", "recover account phone"} });
        QVERIFY(a.await(Magic::ForumSimilarResponse, &f));
        QCOMPARE(f.payload.value("posts").toArray().size(), 1);

        owner.send(Magic::ForumDuplicate, { {"postId", q2}, {"originalId", "0"} });
        QVERIFY(owner.await(Magic::ForumDuplicateResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QVERIFY(a.await(Magic::ForumUpdate, &f));
        QVERIFY(!f.payload.value("card").toObject().contains("duplicateOf"));
        QVERIFY(!f.payload.value("card").toObject().value("locked").toBool());
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // Merged into another post of the forum: its answers move, authors, times and votes kept; it is gone.
        a.send(Magic::ForumMerge, { {"postId", q1}, {"intoId", q2} });
        QVERIFY(a.await(Magic::ForumMergeResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        owner.send(Magic::ForumMerge, { {"postId", q1}, {"intoId", answer} });
        QVERIFY(owner.await(Magic::ForumMergeResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TARGET_NOT_FOUND"));
        owner.send(Magic::ForumMerge, { {"postId", q1}, {"intoId", q2} });
        QVERIFY(owner.await(Magic::ForumMergeResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));
        QCOMPARE(f.payload.value("moved").toInt(), 3);
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        QCOMPARE(votesIn(a, t2, answer, &voted), 2);
        QVERIFY(voted);
        b.send(Magic::ChannelHistory, { {"channelId", t2} });
        QVERIFY(b.await(Magic::ChannelHistory, &f));
        bool byB = false;
        for (const QJsonValue& v : f.payload.value("messages").toArray())
            if (v.toObject().value("id").toString() == answer) byB = v.toObject().value("userId").toString() == idB_;
        QVERIFY2(byB, "a merged answer lost its author");

        a.send(Magic::ForumPost, { {"postId", q1} });
        QVERIFY(a.await(Magic::ForumPostResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("POST_NOT_FOUND"));
        a.send(Magic::ForumPost, { {"postId", q2} });
        QVERIFY(a.await(Magic::ForumPostResponse, &f));
        QCOMPARE(f.payload.value("post").toObject().value("card").toObject().value("replies").toInt(), 3);

        // Out of question and answer mode, nothing is voted on.
        owner.send(Magic::ForumSettingsSave, { {"channelId", ask}, {"content", settings}, {"tagIds", QJsonArray{}}, {"qa", false} });
        QVERIFY(owner.await(Magic::ForumSettingsSaveResponse, &f));
        a.send(Magic::ForumVote, { {"replyId", answer}, {"on", false} });
        QVERIFY(a.await(Magic::ForumVoteResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_QA"));
        QCOMPARE(votesIn(a, t2, answer, &voted), -1);
    }

    // --- Magic::Docs*: pages in a tree, one writer at a time, every version kept ---

    void lockedThreadsAndForumPostsTakeNoEditsVotesOrAnswers() {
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
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Shut"}, {"client_id", "temp-sh"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "talk"}, {"client_id", "temp-sk"}, {"category_id", "temp-sh"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "board"}, {"client_id", "temp-sb"}, {"category_id", "temp-sh"},
                                {"channel_type", "forum"} });
        QVERIFY(channelBatch(owner, ops, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QJsonObject ids = f.payload.value("mappings").toObject();
        const QString category = ids.value("temp-sh").toString(), talk = ids.value("temp-sk").toString(), board = ids.value("temp-sb").toString();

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
        const uint32_t talkKey = keyIn(tree, talk), boardKey = keyIn(tree, board);
        QVERIFY(talkKey != 0 && boardKey != 0);
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        auto seal = [](uint32_t key, const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        auto ask = [&](ProtocolClient& c, Magic magic, Magic response, const QJsonObject& body) {
            c.send(magic, body);
            Frame answer;
            return c.await(response, &answer) ? answer.payload : QJsonObject{ {"error", "NO_ANSWER"} };
        };

        // Sent, and the message as it comes back to whoever sent it.
        auto say = [&](ProtocolClient& c, const QJsonObject& body) {
            c.forget();
            c.send(Magic::ChatSend, body);
            Frame m;
            for (int i = 0; i < 6 && c.await(Magic::ChatMessage, &m); ++i)
                if (m.payload.value("message").toObject().value("content") == body.value("content")) return m.payload.value("message").toObject();
            return QJsonObject();
        };

        // An edit: empty once everyone is told, else the error it met.
        auto edit = [&](ProtocolClient& c, const QString& id, const QString& channel, const QString& content) {
            c.forget();
            c.send(Magic::MsgEdit, { {"messageId", id}, {"channelId", channel}, {"content", content} });
            for (const Frame& fr : c.collect(1500)) {
                if (fr.magic == Magic::MsgEdit) return fr.payload.value("error").toString();
                if (fr.magic == Magic::MsgEditBroadcast && fr.payload.value("messageId").toString() == id) return QString();
            }
            return QStringLiteral("NO_ANSWER");
        };

        // a's thread: b's words, the owner's, a poll and a form.
        const QString tid = ask(a, Magic::ThreadCreate, Magic::ThreadCreateResponse, { {"channelId", talk}, {"name", "Closing soon"} })
                                .value("thread").toObject().value("id").toString();
        QVERIFY(!tid.isEmpty());
        const QString bSaid = say(b, { {"content", seal(talkKey, "before the lock")}, {"channelId", tid} }).value("id").toString();
        const QString ownerSaid = say(owner, { {"content", seal(talkKey, "noted")}, {"channelId", tid} }).value("id").toString();
        QVERIFY(!bSaid.isEmpty() && !ownerSaid.isEmpty());
        const QString poll = ask(a, Magic::CardCreate, Magic::CardCreateResponse,
                                 { {"channelId", tid}, {"kind", "poll"}, {"content", seal(talkKey, "{\"question\":\"Keep it?\",\"options\":[\"Yes\",\"No\"]}")},
                                   {"spec", QJsonObject{ {"options", 2}, {"multiple", false}, {"showVoters", true} }}, {"closesIn", 0} })
                                 .value("messageId").toString();
        const QString form = ask(a, Magic::CardCreate, Magic::CardCreateResponse,
                                 { {"channelId", tid}, {"kind", "form"}, {"content", seal(talkKey, "{\"title\":\"Why\",\"description\":\"\",\"questions\":[]}")},
                                   {"spec", QJsonObject{ {"questions", QJsonArray{ QJsonObject{ {"type", "short"}, {"required", true} } }} }}, {"closesIn", 0} })
                                 .value("messageId").toString();
        QVERIFY(!poll.isEmpty() && !form.isEmpty());

        auto lock = [&](const QString& thread, bool on) {
            return ask(owner, Magic::ThreadLock, Magic::ThreadLockResponse, { {"threadId", thread}, {"on", on} }).value("error").toString();
        };
        auto vote = [&](ProtocolClient& c) {
            const QJsonObject r = ask(c, Magic::CardVote, Magic::CardVoteResponse, { {"messageId", poll}, {"picks", QJsonArray{ 0 }} });
            return r.value("error").toString(r.value("status").toString());
        };
        auto submit = [&](ProtocolClient& c) {
            const QJsonObject r = ask(c, Magic::CardSubmit, Magic::CardSubmitResponse,
                                      { {"messageId", form}, {"answers", QJsonArray{ QJsonObject{ {"q", 0}, {"text", seal(talkKey, "because")} } }} });
            return r.value("error").toString(r.value("status").toString());
        };

        // Locked: a writer's edit, vote and answer are refused; the manager's edit and vote go through.
        QCOMPARE(lock(tid, true), QString());
        QCOMPARE(edit(b, bSaid, tid, seal(talkKey, "after the lock")), QStringLiteral("THREAD_LOCKED"));
        QCOMPARE(vote(b), QStringLiteral("THREAD_LOCKED"));
        QCOMPARE(submit(b), QStringLiteral("THREAD_LOCKED"));
        QCOMPARE(edit(owner, ownerSaid, tid, seal(talkKey, "noted, locked")), QString());
        QCOMPARE(vote(owner), QStringLiteral("success"));

        // Unlocked, all of it goes again.
        QCOMPARE(lock(tid, false), QString());
        QCOMPARE(edit(b, bSaid, tid, seal(talkKey, "after the lock")), QString());
        QCOMPARE(vote(b), QStringLiteral("success"));
        QCOMPARE(submit(b), QStringLiteral("success"));

        // a's forum post with b's reply, and the owner's post: both locked.
        auto forumPost = [&](ProtocolClient& c, const QString& title) {
            return say(c, { {"content", seal(boardKey, QStringLiteral("{\"title\":\"%1\",\"body\":\"Hi\"}").arg(title))}, {"channelId", board},
                            {"kind", "forum"}, {"tags", QJsonArray{}}, {"threadName", title} });
        };
        const QJsonObject aPost = forumPost(a, QStringLiteral("Printer setup"));
        const QJsonObject ownerPost = forumPost(owner, QStringLiteral("House rules"));
        const QString postThread = aPost.value("card").toObject().value("threadId").toString();
        QVERIFY(!aPost.isEmpty() && !ownerPost.isEmpty() && !postThread.isEmpty());
        const QString reply = say(b, { {"content", seal(boardKey, "Try the driver")}, {"channelId", postThread} }).value("id").toString();
        QVERIFY(!reply.isEmpty());
        for (const QJsonObject& p : { aPost, ownerPost })
            QCOMPARE(ask(owner, Magic::ForumLock, Magic::ForumLockResponse, { {"postId", p.value("id").toString()}, {"locked", true} })
                         .value("status").toString(), QStringLiteral("success"));

        // Its author's edits refused, to the post and in it; one who manages forum posts edits theirs.
        QCOMPARE(edit(a, aPost.value("id").toString(), board, seal(boardKey, "{\"title\":\"Printer setup\",\"body\":\"Edited\"}")),
                 QStringLiteral("POST_LOCKED"));
        QCOMPARE(edit(b, reply, postThread, seal(boardKey, "Try the other driver")), QStringLiteral("POST_LOCKED"));
        QCOMPARE(edit(owner, ownerPost.value("id").toString(), board, seal(boardKey, "{\"title\":\"House rules\",\"body\":\"Edited\"}")),
                 QString());
    }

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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t key = keyIn(tree, wiki);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        auto words = [&seal](const QString& body) { return seal(QStringLiteral("{\"body\":\"%1\",\"media\":[]}").arg(body)); };
        for (ProtocolClient* c : { &owner, &other, &a }) { c->collect(500); c->forget(); }

        // Written by those let to, which in a new docs channel is nobody but its managers; read by everyone.
        auto create = [&](ProtocolClient& c, const QString& parent, const QString& title, Frame* answer) {
            c.send(Magic::DocsCreate, { {"channelId", wiki}, {"parentId", parent}, {"title", seal(title)}, {"content", words(title)} });
            return c.await(Magic::DocsCreateResponse, answer);
        };

        QVERIFY(create(a, "0", "Mine", &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(Magic::DocsCreate, { {"channelId", chat}, {"parentId", "0"}, {"title", seal("x")}, {"content", words("x")} });
        QVERIFY(owner.await(Magic::DocsCreateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        owner.send(Magic::DocsCreate, { {"channelId", wiki}, {"parentId", "0"}, {"title", ""}, {"content", words("x")} });
        QVERIFY(owner.await(Magic::DocsCreateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        QVERIFY(create(owner, "0", "Getting started", &f));
        const QString start = f.payload.value("pageId").toString();
        QVERIFY(!start.isEmpty());

        QVERIFY(a.await(Magic::DocsUpdate, &f));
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

        a.send(Magic::DocsList, { {"channelId", wiki} });
        QVERIFY(a.await(Magic::DocsListResponse, &f));
        const QJsonArray pages = f.payload.value("pages").toArray();
        QCOMPARE(pages.size(), 5);

        for (const QJsonValue& v : pages) {
            const QJsonObject p = v.toObject();
            if (p.value("id").toString() == setup) QCOMPARE(p.value("position").toInt(), 1);
            if (p.value("id").toString() == docker) QCOMPARE(p.value("parentId").toString(), setup);
        }
        QVERIFY(!f.payload.value("editors").toArray().contains(QString::number(kEveryoneRoleId)));

        a.send(Magic::DocsList, { {"channelId", chat} });
        QVERIFY(a.await(Magic::DocsListResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        // One connection holds a page; another, the same account's too, waits.
        owner.send(Magic::DocsLock, { {"pageId", docker}, {"on", true} });
        QVERIFY(owner.await(Magic::DocsLockResponse, &f));
        QCOMPARE(f.status, quint32(0));
        QVERIFY(a.await(Magic::DocsUpdate, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("locked"));
        QCOMPARE(f.payload.value("lockedBy").toString(), ownerId_);

        other.send(Magic::DocsLock, { {"pageId", docker}, {"on", true} });
        QVERIFY(other.await(Magic::DocsLockResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("LOCKED"));
        QCOMPARE(f.payload.value("lockedBy").toString(), ownerId_);

        a.send(Magic::DocsLock, { {"pageId", docker}, {"on", true} });
        QVERIFY(a.await(Magic::DocsLockResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        auto save = [&](ProtocolClient& c, int base, const QString& body, Frame* answer) {
            c.send(Magic::DocsSave, { {"pageId", docker}, {"baseVersion", base}, {"title", seal("Docker")}, {"content", words(body)} });
            return c.await(Magic::DocsSaveResponse, answer);
        };

        QVERIFY(save(other, 1, "Not mine to save", &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_LOCKED"));

        QVERIFY(save(owner, 1, "Run it with compose.", &f));
        QCOMPARE(f.payload.value("version").toInt(), 2);

        QVERIFY(save(owner, 1, "From an old copy", &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("VERSION_CHANGED"));

        QVERIFY(a.await(Magic::DocsUpdate, &f));
        while (f.payload.value("change").toString() != QLatin1String("saved")) QVERIFY(a.await(Magic::DocsUpdate, &f));
        QCOMPARE(f.payload.value("page").toObject().value("version").toInt(), 2);

        // Read as it is now, and each version as it was.
        a.send(Magic::DocsPage, { {"pageId", docker} });
        QVERIFY(a.await(Magic::DocsPageResponse, &f));
        QCOMPARE(f.payload.value("content").toString().isEmpty(), false);
        QCOMPARE(QString::fromStdString(NCCrypt(key).msgDecrypt(f.payload.value("content").toString().toStdString())),
                 QStringLiteral("{\"body\":\"Run it with compose.\",\"media\":[]}"));
        QCOMPARE(f.payload.value("versionCount").toInt(), 2);
        QCOMPARE(f.payload.value("page").toObject().value("lockedBy").toString(), ownerId_);

        a.send(Magic::DocsVersion, { {"pageId", docker}, {"version", 1} });
        QVERIFY(a.await(Magic::DocsVersionResponse, &f));
        QCOMPARE(QString::fromStdString(NCCrypt(key).msgDecrypt(f.payload.value("content").toString().toStdString())),
                 QStringLiteral("{\"body\":\"Docker\",\"media\":[]}"));

        a.send(Magic::DocsVersion, { {"pageId", docker}, {"version", 9} });
        QVERIFY(a.await(Magic::DocsVersionResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("VERSION_NOT_FOUND"));

        // Brought back only while nobody else holds it; as a new version, the ones after it kept.
        other.send(Magic::DocsRestore, { {"pageId", docker}, {"version", 1}, {"baseVersion", 2} });
        QVERIFY(other.await(Magic::DocsRestoreResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("LOCKED"));

        owner.send(Magic::DocsLock, { {"pageId", docker}, {"on", false} });
        QVERIFY(owner.await(Magic::DocsLockResponse, &f));
        a.collect(300); a.forget();
        other.send(Magic::DocsRestore, { {"pageId", docker}, {"version", 1}, {"baseVersion", 2} });
        QVERIFY(other.await(Magic::DocsRestoreResponse, &f));
        QCOMPARE(f.payload.value("version").toInt(), 3);

        a.send(Magic::DocsHistory, { {"pageId", docker} });
        QVERIFY(a.await(Magic::DocsHistoryResponse, &f));
        const QJsonArray versions = f.payload.value("versions").toArray();
        QCOMPARE(versions.size(), 3);
        QCOMPARE(versions.at(0).toObject().value("version").toInt(), 3);
        QCOMPARE(versions.at(0).toObject().value("restoredFrom").toInt(), 1);
        QCOMPARE(f.payload.value("total").toInt(), 3);

        // A few pages at a time, not a whole channel.
        for (const QString& page : { setup, compose, secrets }) {
            owner.send(Magic::DocsLock, { {"pageId", page}, {"on", true} });
            QVERIFY(owner.await(Magic::DocsLockResponse, &f));
            QCOMPARE(f.status, quint32(0));
        }

        owner.send(Magic::DocsLock, { {"pageId", start}, {"on", true} });
        QVERIFY(owner.await(Magic::DocsLockResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("HOLD_LIMIT"));
        for (const QString& page : { setup, compose, secrets }) {
            owner.send(Magic::DocsLock, { {"pageId", page}, {"on", false} });
            QVERIFY(owner.await(Magic::DocsLockResponse, &f));
        }

        // A connection that goes lets go of what it held.
        other.send(Magic::DocsLock, { {"pageId", start}, {"on", true} });
        QVERIFY(other.await(Magic::DocsLockResponse, &f));
        QCOMPARE(f.status, quint32(0));

        a.collect(300); a.forget();
        other.close();

        bool released = false;
        for (int i = 0; i < 6 && !released && a.await(Magic::DocsUpdate, &f); ++i)
            released = f.payload.value("change").toString() == QLatin1String("unlocked") && f.payload.value("pageId").toString() == start;
        QVERIFY2(released, "a page stayed held after its connection went");

        // Moved anywhere but inside itself, the rows numbered again.
        owner.send(Magic::DocsMove, { {"pageId", docker}, {"parentId", compose}, {"index", 0} });
        QVERIFY(owner.await(Magic::DocsMoveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("PARENT_NOT_FOUND"));

        owner.send(Magic::DocsMove, { {"pageId", start}, {"parentId", secrets}, {"index", 0} });
        QVERIFY(owner.await(Magic::DocsMoveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TOO_DEEP"));

        a.collect(300); a.forget();
        owner.send(Magic::DocsMove, { {"pageId", docker}, {"parentId", "0"}, {"index", 0} });
        QVERIFY(owner.await(Magic::DocsMoveResponse, &f));
        QCOMPARE(f.status, quint32(0));

        QVERIFY(a.await(Magic::DocsUpdate, &f));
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

        a.send(Magic::DocsMove, { {"pageId", setup}, {"parentId", mine}, {"index", 0} });
        QVERIFY(a.await(Magic::DocsMoveResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        a.send(Magic::DocsDelete, { {"pageId", mine} });
        QVERIFY(a.await(Magic::DocsDeleteResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        a.send(Magic::DocsHistory, { {"pageId", setup} });
        QVERIFY(a.await(Magic::DocsHistoryResponse, &f));
        QVERIFY2(!f.payload.contains("error"), "someone else's page went with a page it was moved into");

        owner.send(Magic::DocsMove, { {"pageId", setup}, {"parentId", "0"}, {"index", 2} });
        QVERIFY(owner.await(Magic::DocsMoveResponse, &f));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("success"));

        a.send(Magic::DocsDelete, { {"pageId", mine} });
        QVERIFY(a.await(Magic::DocsDeleteResponse, &f));
        QCOMPARE(f.payload.value("removed").toInt(), 1);

        QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "clear_permissions"}, {"kind", "channel"}, {"id", wiki},
                                  {"roleId", QString::number(kEveryoneRoleId)} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        for (ProtocolClient* c : { &owner, &other, &a }) { c->collect(500); c->forget(); }

        // A page's files go where the page goes, and with it.
        QString error;
        const QString file = uploadBlob(owner, randomBlob(2048), QString(), &error);
        QVERIFY2(!file.isEmpty(), qPrintable(error));

        owner.send(Magic::DocsCreate, { {"channelId", wiki}, {"parentId", "0"}, {"title", seal("Pictures")},
                                         {"content", words("A picture")}, {"attachments", QJsonArray{ file }} });
        QVERIFY(owner.await(Magic::DocsCreateResponse, &f));
        const QString pictures = f.payload.value("pageId").toString();
        QVERIFY(!pictures.isEmpty());
        QVERIFY(!fetchBlob(a, file, &error).isEmpty());

        // Deleted by its creator or a moderator, with what is inside it.
        a.send(Magic::DocsDelete, { {"pageId", setup} });
        QVERIFY(a.await(Magic::DocsDeleteResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.collect(300); a.forget();
        owner.send(Magic::DocsDelete, { {"pageId", docker} });
        QVERIFY(owner.await(Magic::DocsDeleteResponse, &f));
        QCOMPARE(f.payload.value("removed").toInt(), 3);

        QVERIFY(a.await(Magic::DocsUpdate, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("deleted"));
        QCOMPARE(f.payload.value("pageIds").toArray().size(), 3);

        a.send(Magic::DocsHistory, { {"pageId", compose} });
        QVERIFY(a.await(Magic::DocsHistoryResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("PAGE_NOT_FOUND"));

        owner.send(Magic::DocsDelete, { {"pageId", pictures} });
        QVERIFY(owner.await(Magic::DocsDeleteResponse, &f));
        QVERIFY(fetchBlob(a, file, &error).isEmpty());
        QCOMPARE(error, QStringLiteral("NOT_FOUND"));

        // The channel gone, its pages and versions go too.
        QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "delete_channel"}, {"id", wiki} } }, &f));
        QVERIFY(f.payload.value("success").toBool());
        QCOMPARE(server_.mongoCount("doc_pages", QStringLiteral("{channelId: NumberLong('%1')}").arg(wiki)), 0);
        QCOMPARE(server_.mongoCount("doc_versions", QStringLiteral("{channelId: NumberLong('%1')}").arg(wiki)), 0);
    }

    // --- Magic::List*: items in columns, changed by their makers, assignees and moderators ---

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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t key = keyIn(tree, wiki);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        auto create = [&](const QString& title) {
            owner.send(Magic::DocsCreate, { {"channelId", wiki}, {"parentId", "0"}, {"title", seal(title)},
                                            {"content", seal(QStringLiteral("{\"body\":\"%1\",\"media\":[]}").arg(title))} });
            Frame made;
            return owner.await(Magic::DocsCreateResponse, &made) ? made.payload.value("pageId").toString() : QString();
        };
        const QString page = create("Open"), hidden = create("Hidden");
        QVERIFY(!page.isEmpty() && !hidden.isEmpty());
        owner.send(Magic::DocsAccess, { {"pageId", hidden}, {"rows", QJsonArray{ QJsonObject{
            {"roleId", QString::number(kEveryoneRoleId)}, {"read", 2}, {"edit", 0} } }} });
        QVERIFY(owner.await(Magic::DocsAccessResponse, &f));
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        auto add = [&](ProtocolClient& c, const QString& pageId, const QString& thread, int kind, const QString& content) {
            c.send(Magic::DocsCommentAdd, { {"pageId", pageId}, {"threadId", thread}, {"kind", kind}, {"content", content} });
            Frame r;
            if (!c.await(Magic::DocsCommentAddResponse, &r)) return QStringLiteral("NO_ANSWER");
            return r.status == 0 ? r.payload.value("commentId").toString() : QStringLiteral("!") + r.payload.value("error").toString();
        };
        auto request = [&](ProtocolClient& c, Magic magic, Magic answer, const QJsonObject& body) {
            c.send(magic, body);
            Frame r;
            if (!c.await(answer, &r)) return QStringLiteral("NO_ANSWER");
            return r.status == 0 ? QStringLiteral("ok") : r.payload.value("error").toString();
        };

        // A reader with Send Messages comments and suggests; readers are told.
        const QString note = add(a, page, "0", 0, seal("{\"text\":\"Why?\",\"quote\":\"Open\",\"block\":0,\"from\":0}"));
        QVERIFY2(!note.startsWith('!'), qPrintable(note));
        QVERIFY(owner.await(Magic::DocsUpdate, &f));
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
        QCOMPARE(request(a, Magic::DocsComments, Magic::DocsCommentsResponse, { {"pageId", hidden} }), QStringLiteral("PAGE_NOT_FOUND"));
        QCOMPARE(add(a, hidden, "0", 0, seal("x")), QStringLiteral("!PAGE_NOT_FOUND"));
        const QString secret = add(owner, hidden, "0", 0, seal("{\"text\":\"secret\"}"));
        QVERIFY2(!secret.startsWith('!'), qPrintable(secret));
        for (const Frame& seen : a.collect(800))
            if (seen.magic == Magic::DocsUpdate) QVERIFY2(seen.payload.value("pageId").toString() != hidden, "a member heard of a hidden page's comments");

        a.send(Magic::DocsComments, { {"pageId", page} });
        QVERIFY(a.await(Magic::DocsCommentsResponse, &f));
        QCOMPARE(f.payload.value("comments").toArray().size(), 3);

        // Settling is the page's editors'; once. A suggestion is settled, not resolved.
        QCOMPARE(request(a, Magic::DocsSuggestionSettle, Magic::DocsSuggestionSettleResponse, { {"commentId", suggestion}, {"accepted", true} }),
                 QStringLiteral("FORBIDDEN"));
        QCOMPARE(request(owner, Magic::DocsSuggestionSettle, Magic::DocsSuggestionSettleResponse, { {"commentId", note}, {"accepted", true} }),
                 QStringLiteral("COMMENT_NOT_FOUND"));
        QCOMPARE(request(owner, Magic::DocsSuggestionSettle, Magic::DocsSuggestionSettleResponse, { {"commentId", suggestion}, {"accepted", true} }),
                 QStringLiteral("ok"));
        QCOMPARE(request(owner, Magic::DocsSuggestionSettle, Magic::DocsSuggestionSettleResponse, { {"commentId", suggestion}, {"accepted", false} }),
                 QStringLiteral("SUGGESTION_SETTLED"));
        QCOMPARE(request(a, Magic::DocsCommentResolve, Magic::DocsCommentResolveResponse, { {"commentId", suggestion}, {"resolved", true} }),
                 QStringLiteral("INVALID_FORMAT"));

        // Resolving: its author, or an editor; a resolved thread takes no replies.
        QCOMPARE(request(a, Magic::DocsCommentResolve, Magic::DocsCommentResolveResponse, { {"commentId", secret}, {"resolved", true} }),
                 QStringLiteral("COMMENT_NOT_FOUND"));
        QCOMPARE(request(a, Magic::DocsCommentResolve, Magic::DocsCommentResolveResponse, { {"commentId", note}, {"resolved", true} }),
                 QStringLiteral("ok"));
        QCOMPARE(add(owner, page, note, 0, seal("x")), QStringLiteral("!COMMENT_NOT_FOUND"));
        QCOMPARE(request(owner, Magic::DocsCommentResolve, Magic::DocsCommentResolveResponse, { {"commentId", note}, {"resolved", false} }),
                 QStringLiteral("ok"));

        // Deleting: its author, or whoever manages pages over them; a thread takes its replies with it, so its author
        // may not once someone they do not outrank replied, and a manager over everyone in it may.
        QCOMPARE(request(a, Magic::DocsCommentDelete, Magic::DocsCommentDeleteResponse, { {"commentId", reply} }), QStringLiteral("FORBIDDEN"));
        QCOMPARE(request(a, Magic::DocsCommentDelete, Magic::DocsCommentDeleteResponse, { {"commentId", note} }), QStringLiteral("FORBIDDEN"));
        QCOMPARE(request(owner, Magic::DocsCommentDelete, Magic::DocsCommentDeleteResponse, { {"commentId", note} }), QStringLiteral("ok"));
        owner.collect(400); owner.forget();
        owner.send(Magic::DocsComments, { {"pageId", page} });
        QVERIFY(owner.await(Magic::DocsCommentsResponse, &f));
        QCOMPARE(f.payload.value("comments").toArray().size(), 1);

        // A page deleted: what was said about it with it.
        QCOMPARE(request(owner, Magic::DocsDelete, Magic::DocsDeleteResponse, { {"pageId", page} }), QStringLiteral("ok"));
        QCOMPARE(request(owner, Magic::DocsComments, Magic::DocsCommentsResponse, { {"pageId", page} }), QStringLiteral("PAGE_NOT_FOUND"));
        QCOMPARE(request(owner, Magic::DocsCommentDelete, Magic::DocsCommentDeleteResponse, { {"commentId", suggestion} }),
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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t key = keyIn(tree, wiki);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        auto words = [&seal](const QString& body) { return seal(QStringLiteral("{\"body\":\"%1\",\"media\":[]}").arg(body)); };
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        auto create = [&](const QString& parent, const QString& title, const QJsonArray& links) {
            QJsonObject req{ {"channelId", wiki}, {"parentId", parent}, {"title", seal(title)}, {"content", words(title)} };
            if (!links.isEmpty()) req["links"] = links;
            owner.send(Magic::DocsCreate, req);
            Frame made;
            return owner.await(Magic::DocsCreateResponse, &made) ? made.payload.value("pageId").toString() : QString();
        };
        const QString staff = create("0", "Staff", {});
        const QString inside = create(staff, "Pay", {});
        const QString open = create("0", "Welcome", QJsonArray{ staff, "999999", staff });
        QVERIFY(!staff.isEmpty() && !inside.isEmpty() && !open.isEmpty());
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        auto listed = [&](ProtocolClient& c) {
            c.send(Magic::DocsList, { {"channelId", wiki} });
            Frame list;
            QSet<QString> out;
            if (c.await(Magic::DocsListResponse, &list))
                for (const QJsonValue& v : list.payload.value("pages").toArray()) out.insert(v.toObject().value("id").toString());
            return out;
        };
        QCOMPARE(listed(a), (QSet<QString>{ staff, inside, open }));

        // Backlinks, of real pages, once each; the rows only for whoever may change them.
        owner.send(Magic::DocsPage, { {"pageId", staff} });
        QVERIFY(owner.await(Magic::DocsPageResponse, &f));
        QCOMPARE(f.payload.value("backlinks").toArray(), (QJsonArray{ open }));
        QVERIFY(f.payload.contains("access"));
        a.send(Magic::DocsPage, { {"pageId", staff} });
        QVERIFY(a.await(Magic::DocsPageResponse, &f));
        QVERIFY(!f.payload.contains("access"));

        // Rows: only from a manager, well formed, naming roles there are and never the owner's.
        a.send(Magic::DocsAccess, { {"pageId", staff}, {"rows", QJsonArray{}} });
        QVERIFY(a.await(Magic::DocsAccessResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        const QJsonObject hide{ {"roleId", QString::number(kEveryoneRoleId)}, {"read", 2}, {"edit", 0} };
        owner.send(Magic::DocsAccess, { {"pageId", staff}, {"rows", QJsonArray{ hide, hide }} });
        QVERIFY(owner.await(Magic::DocsAccessResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        owner.send(Magic::DocsAccess, { {"pageId", staff}, {"rows", QJsonArray{ QJsonObject{ {"roleId", QString::number(kOwnerRoleId)}, {"read", 1} } }} });
        QVERIFY(owner.await(Magic::DocsAccessResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ROLE_NOT_FOUND"));

        // Hidden from everyone: gone for a member, with what is below it, everywhere it could be read.
        owner.send(Magic::DocsAccess, { {"pageId", staff}, {"rows", QJsonArray{ hide }} });
        QVERIFY(owner.await(Magic::DocsAccessResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(a.await(Magic::DocsUpdate, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("access"));
        a.collect(300); a.forget();

        QCOMPARE(listed(a), (QSet<QString>{ open }));
        QCOMPARE(listed(owner), (QSet<QString>{ staff, inside, open }));
        for (const QString& hidden : { staff, inside }) {
            a.send(Magic::DocsPage, { {"pageId", hidden} });
            QVERIFY(a.await(Magic::DocsPageResponse, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("PAGE_NOT_FOUND"));
            a.send(Magic::DocsHistory, { {"pageId", hidden} });
            QVERIFY(a.await(Magic::DocsHistoryResponse, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("PAGE_NOT_FOUND"));
        }

        // A save of a hidden page reaches the manager, not the member.
        owner.send(Magic::DocsLock, { {"pageId", inside}, {"on", true} });
        QVERIFY(owner.await(Magic::DocsLockResponse, &f));
        owner.send(Magic::DocsSave, { {"pageId", inside}, {"baseVersion", 1}, {"title", seal("Pay")}, {"content", words("Pay, again")} });
        QVERIFY(owner.await(Magic::DocsSaveResponse, &f));
        QCOMPARE(f.status, quint8(0));
        for (const Frame& seen : a.collect(800))
            if (seen.magic == Magic::DocsUpdate)
                QVERIFY2(seen.payload.value("page").toObject().value("id").toString() != inside
                         && seen.payload.value("pageId").toString() != inside, "a member was told of a page hidden from them");
        owner.send(Magic::DocsLock, { {"pageId", inside}, {"on", false} });
        owner.collect(400); owner.forget();

        // Templates: for those who write pages; kept and removed by managers.
        a.send(Magic::DocsTemplates, { {"channelId", wiki} });
        QVERIFY(a.await(Magic::DocsTemplatesResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        a.send(Magic::DocsTemplateSave, { {"channelId", wiki}, {"title", seal("Mine")}, {"content", words("x")} });
        QVERIFY(a.await(Magic::DocsTemplateSaveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(Magic::DocsTemplateSave, { {"channelId", wiki}, {"title", seal("Release notes")}, {"content", words("## New")} });
        QVERIFY(owner.await(Magic::DocsTemplateSaveResponse, &f));
        QCOMPARE(f.status, quint8(0));
        const QString templateId = f.payload.value("templateId").toString();
        owner.send(Magic::DocsTemplates, { {"channelId", wiki} });
        QVERIFY(owner.await(Magic::DocsTemplatesResponse, &f));
        QCOMPARE(f.payload.value("templates").toArray().size(), 1);
        QCOMPARE(f.payload.value("templates").toArray().first().toObject().value("id").toString(), templateId);

        owner.send(Magic::DocsTemplateDelete, { {"templateId", templateId} });
        QVERIFY(owner.await(Magic::DocsTemplateDeleteResponse, &f));
        QCOMPARE(f.status, quint8(0));
        owner.send(Magic::DocsTemplateDelete, { {"templateId", templateId} });
        QVERIFY(owner.await(Magic::DocsTemplateDeleteResponse, &f));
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
                    owner.send(Magic::ListTemplateDelete, { {"channelId", list}, {"templateId", t} });
                    owner.collect(200);
                }
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category, list, {} };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t key = keyIn(tree, list);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        const QString words = seal("{\"body\":\"\",\"checklist\":[\"bins\",\"floor\"]}");
        for (ProtocolClient* c : { &owner, &a }) { c->collect(500); c->forget(); }

        auto create = [&](const QJsonObject& extra) {
            QJsonObject request{ {"channelId", list}, {"column", "planned"}, {"title", seal("Clean")}, {"content", words},
                                 {"checks", QJsonArray{ true, false }} };
            for (auto it = extra.begin(); it != extra.end(); ++it) request[it.key()] = it.value();
            a.send(Magic::ListCreate, request);
            Frame r;
            if (!a.await(Magic::ListCreateResponse, &r)) return QStringLiteral("NO_ANSWER");
            return r.status == 0 ? r.payload.value("itemId").toString() : QStringLiteral("!") + r.payload.value("error").toString();
        };
        auto items = [&] {
            a.send(Magic::ListGet, { {"channelId", list} });
            Frame r;
            QHash<QString, lists::ItemInfo> out;
            if (a.await(Magic::ListGetResponse, &r))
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
        a.send(Magic::ListMove, { {"itemId", weekly}, {"column", "done"}, {"index", 0} });
        QVERIFY(a.await(Magic::ListMoveResponse, &f));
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
            a.send(Magic::ListMove, { {"itemId", weekly}, {"column", column}, {"index", 0} });
            QVERIFY(a.await(Magic::ListMoveResponse, &f));
        }
        a.collect(400);
        QCOMPARE(items().size(), 2);

        // A due date taken away takes the repeat with it.
        a.send(Magic::ListEdit, { {"itemId", QString::number(next.id)}, {"due", ""} });
        QVERIFY(a.await(Magic::ListEditResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(items().value(QString::number(next.id)).repeat, 0);
        a.send(Magic::ListEdit, { {"itemId", QString::number(next.id)}, {"repeat", lists::Daily} });
        QVERIFY(a.await(Magic::ListEditResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("DUE_REQUIRED"));

        // Templates: for list managers only, well formed, kept for the server.
        const QJsonObject chores{ {"name", "Chores"}, {"columns", QJsonArray{ QJsonObject{ {"name", "To do"}, {"colour", 0} },
                                                                              QJsonObject{ {"name", "Done"}, {"colour", 3} } }},
                                  {"labels", QJsonArray{}},
                                  {"items", QJsonArray{ QJsonObject{ {"title", "Bins"}, {"column", 0}, {"label", -1}, {"checklist", QJsonArray()} } }} };
        a.send(Magic::ListTemplates, { {"channelId", list} });
        QVERIFY(a.await(Magic::ListTemplatesResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        a.send(Magic::ListTemplateSave, { {"channelId", list}, {"template", chores} });
        QVERIFY(a.await(Magic::ListTemplateSaveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        QJsonObject broken = chores;
        broken["columns"] = QJsonArray();
        owner.send(Magic::ListTemplateSave, { {"channelId", list}, {"template", broken} });
        QVERIFY(owner.await(Magic::ListTemplateSaveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        owner.send(Magic::ListTemplateSave, { {"channelId", list}, {"template", chores} });
        QVERIFY(owner.await(Magic::ListTemplateSaveResponse, &f));
        QCOMPARE(f.status, quint8(0));
        const QString kept = f.payload.value("templateId").toString();
        cleanup.templates << kept;
        owner.send(Magic::ListTemplates, { {"channelId", list} });
        QVERIFY(owner.await(Magic::ListTemplatesResponse, &f));
        bool found = false;
        for (const QJsonValue& v : f.payload.value("templates").toArray())
            found = found || (v.toObject().value("id").toString() == kept && v.toObject().value("template").toObject() == *lists::templateFrom(chores));
        QVERIFY(found);

        // Applied: the columns and samples, all or nothing, and only by a manager who adds items.
        const QString settings = seal("{\"columns\":[{\"id\":\"ideas\",\"name\":\"To do\",\"colour\":0},{\"id\":\"fin\",\"name\":\"Done\",\"colour\":3}],\"labels\":[]}");
        const QJsonObject sample{ {"column", "ideas"}, {"title", seal("Bins")}, {"content", seal("{\"body\":\"\",\"checklist\":[]}")}, {"checks", QJsonArray()} };
        auto apply = [&](ProtocolClient& c, const QJsonArray& samples) {
            c.send(Magic::ListTemplateApply, { {"channelId", list}, {"content", settings}, {"columnIds", QJsonArray{ "ideas", "fin" }},
                                                {"labelIds", QJsonArray()}, {"items", samples} });
            Frame r;
            if (!c.await(Magic::ListTemplateApplyResponse, &r)) return QStringLiteral("NO_ANSWER");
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
        owner.send(Magic::ListTemplateDelete, { {"channelId", list}, {"templateId", kept} });
        QVERIFY(owner.await(Magic::ListTemplateDeleteResponse, &f));
        QCOMPARE(f.status, quint8(0));
        cleanup.templates.clear();
        owner.send(Magic::ListTemplateDelete, { {"channelId", list}, {"templateId", kept} });
        QVERIFY(owner.await(Magic::ListTemplateDeleteResponse, &f));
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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t key = keyIn(tree, roadmap);
        auto seal = [key](const QString& text) { return QString::fromStdString(NCCrypt(key).msgEncrypt(text.toStdString())); };
        auto words = [&seal](const QString& body) { return seal(QStringLiteral("{\"body\":\"%1\",\"checklist\":[\"one\",\"two\"]}").arg(body)); };
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(500); c->forget(); }

        // A new list: the columns every list starts with, nothing in them.
        a.send(Magic::ListGet, { {"channelId", roadmap} });
        QVERIFY(a.await(Magic::ListGetResponse, &f));
        QCOMPARE(f.payload.value("columnIds").toArray(), (QJsonArray{ "ideas", "planned", "progress", "done" }));
        QCOMPARE(f.payload.value("items").toArray().size(), 0);
        QCOMPARE(f.payload.value("settings").toString(), QString());

        a.send(Magic::ListGet, { {"channelId", chat} });
        QVERIFY(a.await(Magic::ListGetResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        // Added by anyone who may post: in a column it has, with a label it has, for someone who can see it.
        auto create = [&](ProtocolClient& c, const QJsonObject& extra, Frame* answer) {
            QJsonObject request{ {"channelId", roadmap}, {"column", "ideas"}, {"title", seal("Threads")}, {"content", words("Branching")},
                                 {"checks", QJsonArray{ false, false }} };
            for (auto it = extra.begin(); it != extra.end(); ++it) request[it.key()] = it.value();
            c.send(Magic::ListCreate, request);
            return c.await(Magic::ListCreateResponse, answer);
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

        QVERIFY(b.await(Magic::ListUpdate, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("item"));
        QCOMPARE(f.payload.value("item").toObject().value("id").toString(), first);
        QVERIFY(!f.payload.value("item").toObject().contains("voted"));

        QVERIFY(create(a, { {"assignee", idB_}, {"due", "2026-10-24"} }, &f));
        const QString second = f.payload.value("itemId").toString();
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        // Moved by the one it is assigned to; not changed by somebody it is nothing to.
        b.send(Magic::ListMove, { {"itemId", second}, {"column", "progress"}, {"index", 0} });
        QVERIFY(b.await(Magic::ListMoveResponse, &f));
        QCOMPARE(f.status, quint32(0));
        QVERIFY(a.await(Magic::ListUpdate, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("moved"));
        QCOMPARE(f.payload.value("places").toArray().at(0).toObject().value("column").toString(), QStringLiteral("progress"));

        b.send(Magic::ListEdit, { {"itemId", first}, {"due", "2026-11-01"} });
        QVERIFY(b.await(Magic::ListEditResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        b.send(Magic::ListMove, { {"itemId", first}, {"column", "done"}, {"index", 0} });
        QVERIFY(b.await(Magic::ListMoveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Checked off by its maker, an entry it has; voted for once by anyone.
        a.send(Magic::ListCheck, { {"itemId", first}, {"index", 1}, {"done", true} });
        QVERIFY(a.await(Magic::ListCheckResponse, &f));
        QCOMPARE(f.status, quint32(0));

        a.send(Magic::ListCheck, { {"itemId", first}, {"index", 5}, {"done", true} });
        QVERIFY(a.await(Magic::ListCheckResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }

        for (bool on : { true, true }) {
            b.send(Magic::ListVote, { {"itemId", first}, {"on", on} });
            QVERIFY(b.await(Magic::ListVoteResponse, &f));
        }

        QVERIFY(a.await(Magic::ListUpdate, &f));
        while (f.payload.value("change").toString() != QLatin1String("vote")) QVERIFY(a.await(Magic::ListUpdate, &f));

        a.collect(300);
        b.send(Magic::ListGet, { {"channelId", roadmap} });
        QVERIFY(b.await(Magic::ListGetResponse, &f));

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
        a.send(Magic::ListSettingsSave, { {"channelId", roadmap}, {"content", settings}, {"columnIds", QJsonArray{ "ideas", "shipped" }},
                                           {"labelIds", QJsonArray{ "bug" }} });
        QVERIFY(a.await(Magic::ListSettingsSaveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(Magic::ListSettingsSave, { {"channelId", roadmap}, {"content", settings}, {"columnIds", QJsonArray{}},
                                               {"labelIds", QJsonArray{}} });
        QVERIFY(owner.await(Magic::ListSettingsSaveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        owner.send(Magic::ListSettingsSave, { {"channelId", roadmap}, {"content", settings}, {"columnIds", QJsonArray{ "ideas", "shipped" }},
                                               {"labelIds", QJsonArray{ "bug" }} });
        QVERIFY(owner.await(Magic::ListSettingsSaveResponse, &f));
        QCOMPARE(f.status, quint32(0));

        a.collect(400);
        a.send(Magic::ListGet, { {"channelId", roadmap} });
        QVERIFY(a.await(Magic::ListGetResponse, &f));
        QCOMPARE(f.payload.value("columnIds").toArray(), (QJsonArray{ "ideas", "shipped" }));
        QCOMPARE(f.payload.value("settings").toString(), settings);
        for (const QJsonValue& v : f.payload.value("items").toArray())
            QCOMPARE(v.toObject().value("column").toString(), QStringLiteral("ideas"));

        // Its label, and everything that happened to it, newest first.
        a.send(Magic::ListEdit, { {"itemId", first}, {"label", "bug"} });
        QVERIFY(a.await(Magic::ListEditResponse, &f));
        QCOMPARE(f.status, quint32(0));

        a.send(Magic::ListItem, { {"itemId", first} });
        QVERIFY(a.await(Magic::ListItemResponse, &f));
        QCOMPARE(f.payload.value("item").toObject().value("label").toString(), QStringLiteral("bug"));
        const QJsonArray activity = f.payload.value("activity").toArray();
        QStringList kinds;
        for (const QJsonValue& v : activity) kinds << v.toObject().value("kind").toString();
        QCOMPARE(kinds, QStringList({ "label", "checked", "created" }));
        QCOMPARE(QString::fromStdString(NCCrypt(key).msgDecrypt(f.payload.value("content").toString().toStdString())),
                 QStringLiteral("{\"body\":\"Branching\",\"checklist\":[\"one\",\"two\"]}"));

        // Comments: a thread of the list's, made with the first, kept out of the channel tree, gone with its item.
        b.send(Magic::ListThread, { {"itemId", first}, {"name", "Threads"} });
        QVERIFY(b.await(Magic::ListThreadResponse, &f));
        QString thread = f.payload.value("threadId").toString();
        QVERIFY(!thread.isEmpty());

        b.send(Magic::ListThread, { {"itemId", first}, {"name", "Again"} });
        QVERIFY(b.await(Magic::ListThreadResponse, &f));
        QCOMPARE(f.payload.value("threadId").toString(), thread);

        b.send(Magic::ChatSend, { {"content", seal("Looks good")}, {"channelId", thread} });
        QVERIFY(a.await(Magic::ChatMessage, &f));
        QCOMPARE(f.payload.value("message").toObject().value("channelId").toString(), thread);
        a.collect(400);
        a.send(Magic::ListItem, { {"itemId", first} });
        QVERIFY(a.await(Magic::ListItemResponse, &f));
        QCOMPARE(f.payload.value("item").toObject().value("comments").toInt(), 1);

        a.send(Magic::ChatSend, { {"content", seal("Not here")}, {"channelId", roadmap} });
        QVERIFY(a.await(Magic::Error, &f));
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
        owner.send(Magic::ThreadDelete, { {"threadId", thread} });
        QVERIFY(owner.await(Magic::ThreadDeleteResponse, &f));
        QCOMPARE(f.status, quint32(0));
        a.collect(400);
        a.send(Magic::ListItem, { {"itemId", first} });
        QVERIFY(a.await(Magic::ListItemResponse, &f));
        QCOMPARE(f.payload.value("item").toObject().value("comments").toInt(), 0);
        QVERIFY(!f.payload.value("item").toObject().contains("threadId"));

        b.send(Magic::ListThread, { {"itemId", first}, {"name", "Threads"} });
        QVERIFY(b.await(Magic::ListThreadResponse, &f));
        const QString fresh = f.payload.value("threadId").toString();
        QVERIFY(!fresh.isEmpty() && fresh != thread);
        thread = fresh;

        // Deleted by its maker, comments and all; not by somebody it is nothing to.
        for (ProtocolClient* c : { &owner, &a, &b }) { c->collect(300); c->forget(); }
        b.send(Magic::ListDelete, { {"itemId", first} });
        QVERIFY(b.await(Magic::ListDeleteResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(Magic::ListDelete, { {"itemId", first} });
        QVERIFY(a.await(Magic::ListDeleteResponse, &f));
        QCOMPARE(f.status, quint32(0));
        bool threadGone = false;
        for (int i = 0; i < 6 && !threadGone && b.await(Magic::ThreadUpdate, &f); ++i)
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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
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
            c.send(Magic::EventCreate, request);
            return c.await(Magic::EventCreateResponse, answer);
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
        QVERIFY(b.await(Magic::EventUpdate, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("event"));
        QCOMPARE(f.payload.value("event").toObject().value("id").toString(), id);

        // October as a month view asks for it: four of its weeks there, the last after the clocks change and still at 19:00.
        const qint64 from = QDateTime(QDate(2026, 9, 28), QTime(0, 0), berlin).toMSecsSinceEpoch();
        const qint64 to = QDateTime(QDate(2026, 11, 2), QTime(0, 0), berlin).toMSecsSinceEpoch();
        b.send(Magic::EventList, { {"channelId", calendar}, {"from", from}, {"to", to} });
        QVERIFY(b.await(Magic::EventListResponse, &f));
        QCOMPARE(f.payload.value("events").toArray().size(), 1);

        const ev::EventInfo info = ev::EventInfo::fromJson(f.payload.value("events").toArray().first().toObject());
        const QVector<qint64> nights = ev::occurrences(info, from, to);
        QCOMPARE(nights.size(), 4);

        const qint64 afterChange = QDateTime(QDate(2026, 10, 27), QTime(19, 0), berlin).toMSecsSinceEpoch();
        QCOMPARE(nights.last(), afterChange);
        QCOMPARE(afterChange - nights[2], 7ll * 24 * 3600 * 1000 + 3600 * 1000);

        b.send(Magic::EventList, { {"channelId", calendar}, {"from", from}, {"to", from + ev::kMaxRangeMs + 1} });
        QVERIFY(b.await(Magic::EventListResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        b.send(Magic::EventList, { {"channelId", lounge}, {"from", from}, {"to", to} });
        QVERIFY(b.await(Magic::EventListResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CHANNEL_NOT_FOUND"));

        // Answered per night: that one is a night of it, and what it asks is answered.
        auto rsvp = [&](ProtocolClient& c, qint64 at, const QString& status, const QJsonArray& answers, Frame* answer) {
            QJsonObject request{ {"eventId", id}, {"occurrence", at}, {"status", status} };
            if (!answers.isEmpty()) request["answers"] = answers;
            c.send(Magic::EventRsvp, request);
            return c.await(Magic::EventRsvpResponse, answer);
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

        QVERIFY(a.await(Magic::EventUpdate, &f));
        QCOMPARE(f.payload.value("change").toString(), QStringLiteral("rsvp"));
        QCOMPARE(f.payload.value("going").toInt(), 1);
        QCOMPARE(f.payload.value("occurrence").toInteger(), afterChange);

        // Who said what, and their own answer back; the answers themselves are the organiser's.
        b.send(Magic::EventGet, { {"eventId", id}, {"occurrence", afterChange} });
        QVERIFY(b.await(Magic::EventGetResponse, &f));
        QCOMPARE(f.payload.value("going").toArray(), (QJsonArray{ idB_ }));
        QCOMPARE(f.payload.value("mine").toObject().value("status").toString(), QStringLiteral("going"));
        QCOMPARE(f.payload.value("mayReadAnswers").toBool(), false);

        b.send(Magic::EventGet, { {"eventId", id}, {"occurrence", nights[2]} });
        QVERIFY(b.await(Magic::EventGetResponse, &f));
        QCOMPARE(f.payload.value("counts").toObject().value("going").toInt(), 0);

        b.send(Magic::EventAnswers, { {"eventId", id}, {"occurrence", afterChange} });
        QVERIFY(b.await(Magic::EventAnswersResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(Magic::EventAnswers, { {"eventId", id}, {"occurrence", afterChange} });
        QVERIFY(a.await(Magic::EventAnswersResponse, &f));
        QCOMPARE(f.payload.value("total").toInt(), 1);
        QCOMPARE(f.payload.value("responses").toArray().first().toObject().value("answers").toArray(), said);

        // Changed by its organiser or whoever manages events; not by somebody it is nothing to.
        QJsonObject moved = event({ {"start", start + 3600 * 1000}, {"end", start + 3600 * 1000 + hours3} });
        moved.remove("channelId");
        moved["eventId"] = id;
        b.send(Magic::EventEdit, moved);
        QVERIFY(b.await(Magic::EventEditResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(Magic::EventEdit, moved);
        QVERIFY(owner.await(Magic::EventEditResponse, &f));
        QCOMPARE(f.status, quint32(0));
        QVERIFY(auditPage(owner, { {"action", "event.edit"} }, &f));
        QVERIFY(!aboutTarget(f, calendar).isEmpty());

        // Cancelled by its organiser, and what was said about it with it.
        b.send(Magic::EventDelete, { {"eventId", id} });
        QVERIFY(b.await(Magic::EventDeleteResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        b.collect(300); b.forget();
        a.send(Magic::EventDelete, { {"eventId", id} });
        QVERIFY(a.await(Magic::EventDeleteResponse, &f));
        QCOMPARE(f.status, quint32(0));

        QVERIFY(b.await(Magic::EventUpdate, &f));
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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                owner.collect(500);
            }
        } cleanup{ owner, category };

        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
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
            c.send(Magic::SchedCreate, request);
            return c.await(Magic::SchedCreateResponse, answer);
        };

        auto get = [&](ProtocolClient& c, Frame* answer) {
            c.send(Magic::SchedGet, { {"channelId", channel} });
            return c.await(Magic::SchedGetResponse, answer);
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
        QVERIFY(b.await(Magic::SchedUpdate, &f));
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
            c.send(Magic::SchedAnswer, { {"pollId", pollId}, {"free", free} });
            return c.await(Magic::SchedAnswerResponse, reply);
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
        QVERIFY(a.await(Magic::SchedUpdate, &f));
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
        b.send(Magic::SchedRemind, { {"pollId", pollId} });
        QVERIFY(b.await(Magic::SchedRemindResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        for (ProtocolClient* c : { &owner, &b }) { c->collect(300); c->forget(); }
        a.send(Magic::SchedRemind, { {"pollId", pollId} });
        QVERIFY(a.await(Magic::SchedRemindResponse, &f));
        QCOMPARE(f.status, quint32(0));

        QVERIFY(owner.await(Magic::SchedReminded, &f));
        QCOMPARE(f.payload.value("pollId").toString(), pollId);
        QCOMPARE(f.payload.value("askedBy").toString(), idA_);

        b.collect(500);
        QVERIFY(!b.sawAny(Magic::SchedReminded));

        a.send(Magic::SchedRemind, { {"pollId", pollId} });
        QVERIFY(a.await(Magic::SchedRemindResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("TOO_SOON"));
        QVERIFY(f.payload.value("retryAt").toInteger() > now + sc::kRemindEveryMs - 60000);

        // Open and somebody else's: not b's to replace; closed by whoever manages events, then anyone's.
        QVERIFY(create(b, pollRequest({}), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        b.send(Magic::SchedClose, { {"pollId", pollId} });
        QVERIFY(b.await(Magic::SchedCloseResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(Magic::SchedClose, { {"pollId", pollId} });
        QVERIFY(owner.await(Magic::SchedCloseResponse, &f));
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
        a.send(Magic::TemplateState, QJsonObject());
        QVERIFY(a.await(Magic::TemplateStateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        QVERIFY(importPlan(a, smallPlan("T"), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        owner.send(Magic::TemplateState, QJsonObject());
        QVERIFY(owner.await(Magic::TemplateStateResponse, &f));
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
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
                for (const QString& role : roles) {
                    owner.send(Magic::RoleManage, { {"action", "delete"}, {"roleId", role} });
                    owner.await(Magic::RoleManageResponse, &done);
                }
                owner.collect(500);
            }
        } cleanup{ owner, category, { member, mod } };

        // The new roles stand above every other but the owner's, in the plan's order.
        Frame list;
        QVERIFY(owner.await(Magic::RoleList, &list));
        QStringList order;
        for (const QJsonValue& v : list.payload.value("roles").toArray()) order << v.toObject().value("id").toString();
        order.removeAll(QString::number(kOwnerRoleId));
        QCOMPARE(order.value(0), mod);
        QCOMPARE(order.value(1), member);

        // The tree carries the overwrites; someone holding neither role does not see the category.
        Frame tree;
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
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
        QVERIFY(a.await(Magic::ChannelStructure, &theirs));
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
        owner.send(Magic::ChatSend, { {"content", QStringLiteral("first words")}, {"channelId", talk} });
        owner.collect(500);
        owner.forget();
        owner.send(Magic::TemplateState, QJsonObject());
        QVERIFY(owner.await(Magic::TemplateStateResponse, &f));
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
        owner.send(Magic::Login, { {"username", QStringLiteral("admin")}, {"password", credential} });
        Frame login;
        QVERIFY(owner.await(Magic::LoginResponse, &login));
        QCOMPARE(login.status, quint8(0));
        owner.send(Magic::Update, { {"current", credential}, {"new", sha256Hex("fresh-owner")} });
        Frame f;
        QVERIFY(owner.await(Magic::UpdateResponse, &f));
        QCOMPARE(f.status, quint8(0));

        QStringList firstRun;
        for (const QJsonValue& v : login.payload.value("channels").toArray()) firstRun << v.toObject().value("id").toString();
        QVERIFY(!firstRun.isEmpty());
        owner.collect(400);
        owner.forget();

        owner.send(Magic::TemplateState, QJsonObject());
        QVERIFY(owner.await(Magic::TemplateStateResponse, &f));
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
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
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
        QVERIFY(owner.await(Magic::RoleList, &list) || owner.sawAny(Magic::RoleList));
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
        owner.send(Magic::ChatSend, { {"content", QStringLiteral("hello")}, {"channelId", general} });
        owner.collect(500);
        owner.forget();
        owner.send(Magic::TemplateState, QJsonObject());
        QVERIFY(owner.await(Magic::TemplateStateResponse, &f));
        QVERIFY(!f.payload.value("replaceAllowed").toBool());
    }
};

QTEST_MAIN(TestProtocolChannels)
#include "tst_protocol_channels.moc"
