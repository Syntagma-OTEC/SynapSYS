/**
 * @file tst_protocol_search.cpp
 * @brief Reactions, emoji and stickers, search and history around a message.
 *
 * One part of the protocol tests, against a real server of its own. See
 * support/ProtocolCase.h for what every part shares.
 */

#include "support/ProtocolCase.h"

/**
 * @class TestProtocolSearch
 * @brief Reactions, emoji and stickers, search and history around a message.
 */
class TestProtocolSearch : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolSearch() : ProtocolCase(Setup::Message) {}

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
};

QTEST_MAIN(TestProtocolSearch)
#include "tst_protocol_search.moc"
