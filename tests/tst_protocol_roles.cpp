/**
 * @file tst_protocol_roles.cpp
 * @brief Roles, permissions and overwrites, and Roles channels.
 *
 * One part of the protocol tests, against a real server of its own. See
 * support/ProtocolCase.h for what every part shares.
 */

#include "support/ProtocolCase.h"

/**
 * @class TestProtocolRoles
 * @brief Roles, permissions and overwrites, and Roles channels.
 */
class TestProtocolRoles : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolRoles() : ProtocolCase(Setup::Message) {}

private slots:
    // -----------------------------------------------------------------------
    // Roles and permissions: Magic::RoleManage, Magic::RoleList, overwrites,
    // Magic::UserMgmtAction rank rules, Magic::InviteCreate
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

        b.send(Magic::RoleManage, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Sneaky")},
                                    {"permissions", QString::number(synapsys::model::Administrator)} });
        Frame f;
        QVERIFY(b.await(Magic::RoleManageResponse, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        b.send(Magic::InviteCreate, { {"hours", 24} });
        QVERIFY(b.await(Magic::InviteCreateResponse, &f));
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
        owner.send(Magic::RoleManage, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Staff")},
                                        {"permissions", QString::number(ManageRoles | KickMembers)}, {"hoist", true} });
        Frame made;
        QVERIFY(owner.await(Magic::RoleManageResponse, &made));
        QCOMPARE(made.status, quint8(0));
        const QString staffId = made.payload.value("roleId").toString();
        QVERIFY(!staffId.isEmpty());

        Frame list;
        QVERIFY2(b.await(Magic::RoleList, &list), "a member never heard of the new role");
        QCOMPARE(roleIdNamed(list.payload, QStringLiteral("Staff")), staffId);
        b.collect(300); b.forget();

        owner.send(Magic::RoleManage, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Crew")},
                                        {"permissions", QString::number(0)} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &made));
        QCOMPARE(made.status, quint8(0));
        const QString crewId = made.payload.value("roleId").toString();
        owner.collect(300); owner.forget();
        b.collect(300); b.forget();

        // A role with the same name, in any case, is refused.
        owner.send(Magic::RoleManage, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("staff")}, {"permissions", "0"} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &made));
        QCOMPARE(made.payload.value("error").toString(), QStringLiteral("NAME_TAKEN"));

        // Nor one that only looks the same, in another script's letters.
        owner.send(Magic::RoleManage, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("St\u0430ff")}, {"permissions", "0"} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &made));
        QCOMPARE(made.payload.value("error").toString(), QStringLiteral("NAME_TAKEN"));

        // Bob becomes staff and is told so on his live connection.
        QString why;
        QVERIFY2(changeRole(idB_, QStringLiteral("Staff"), true, &why), qPrintable(why));
        QVERIFY(awaitRosterWhere(b, [&](const QJsonObject& r) { return activeEntry(r, idB_).value("roles").toArray().contains(staffId); },
                                 nullptr));
        b.collect(300); b.forget();

        // Staff may create roles, but only out of what staff holds.
        b.send(Magic::RoleManage, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Bouncers")},
                                    {"permissions", QString::number(BanMembers)} });
        Frame f;
        QVERIFY(b.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CANNOT_GRANT"));

        b.send(Magic::RoleManage, { {"action", QStringLiteral("update")}, {"roleId", crewId},
                                    {"permissions", QString::number(Administrator)} });
        QVERIFY(b.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CANNOT_GRANT"));
        b.collect(200); b.forget();

        // Nor may staff touch a role at or above their own, the owner role least of all.
        const QString adminId = roleIdNamed(login.payload, QStringLiteral("Administrator"));
        b.send(Magic::UserMgmtAction, { {"action", QStringLiteral("add_role")}, {"userId", idB_}, {"roleId", adminId} });
        QVERIFY(b.await(Magic::UserMgmtActionResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Giving a role is targeting someone: the owner outranks staff, so
        // the answer is about rank before it is about the role.
        b.send(Magic::UserMgmtAction, { {"action", QStringLiteral("add_role")}, {"userId", idA_}, {"roleId", staffId} });
        QVERIFY(b.await(Magic::UserMgmtActionResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INSUFFICIENT_RANK"));

        b.send(Magic::UserMgmtAction, { {"action", QStringLiteral("add_role")}, {"userId", idB_}, {"roleId", QString::number(kOwnerRoleId)} });
        QVERIFY(b.await(Magic::UserMgmtActionResponse, &f));
        QVERIFY(f.status != 0);

        b.send(Magic::RoleManage, { {"action", QStringLiteral("delete")}, {"roleId", QString::number(kOwnerRoleId)} });
        QVERIFY(b.await(Magic::RoleManageResponse, &f));
        QVERIFY(f.status != 0);

        b.send(Magic::RoleManage, { {"action", QStringLiteral("update")}, {"roleId", staffId},
                                    {"permissions", QString::number(ManageRoles | KickMembers | BanMembers)} });
        QVERIFY(b.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        b.collect(200); b.forget();

        // Reordering trades slots among the roles listed; listing only the
        // crew role cannot lift it past staff, let alone the administrators.
        b.send(Magic::RoleManage, { {"action", QStringLiteral("reorder")}, {"order", QJsonArray{ crewId }} });
        QVERIFY(b.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(b.await(Magic::RoleList, &list));

        {
            int crewPos = -1, staffPos = -1;
            for (const QJsonValue& v : list.payload.value("roles").toArray()) {
                const QJsonObject r = v.toObject();
                if (r.value("id").toString() == crewId)  crewPos  = r.value("position").toInt();
                if (r.value("id").toString() == staffId) staffPos = r.value("position").toInt();
            }
            QVERIFY2(crewPos >= 0 && staffPos >= 0 && crewPos < staffPos, "a reorder lifted a role above the one who moved it");
        }

        b.send(Magic::RoleManage, { {"action", QStringLiteral("reorder")}, {"order", QJsonArray{ crewId, adminId }} });
        QVERIFY(b.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        b.collect(300); b.forget();

        // The crew role is below staff, so staff may hand it out and take it back.
        b.send(Magic::UserMgmtAction, { {"action", QStringLiteral("add_role")}, {"userId", idB_}, {"roleId", crewId} });
        QVERIFY(b.await(Magic::UserMgmtActionResponse, &f));
        QCOMPARE(f.status, quint8(0));

        b.send(Magic::UserMgmtAction, { {"action", QStringLiteral("remove_role")}, {"userId", idB_}, {"roleId", crewId} });
        QVERIFY(b.await(Magic::UserMgmtActionResponse, &f));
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

            b.send(Magic::UserMgmtAction, { {"action", QStringLiteral("remove_role")}, {"userId", idB_}, {"roleId", crewId} });
            QVERIFY(b.await(Magic::UserMgmtActionResponse, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CANNOT_GRANT"));

            b.send(Magic::RoleManage, { {"action", QStringLiteral("delete")}, {"roleId", crewId} });
            QVERIFY(b.await(Magic::RoleManageResponse, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CANNOT_GRANT"));

            QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "clear_permissions"}, {"kind", "channel"}, {"id", channelId_},
                                      {"roleId", crewId} } }, &f));
            QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
            QVERIFY2(changeRole(idB_, QStringLiteral("Crew"), false, &why), qPrintable(why));
            b.collect(500); b.forget(); owner.collect(300); owner.forget();
        }

        // Kicking needs the permission and the rank: an administrator is above
        // staff, and nobody is above the owner.
        b.send(Magic::UserMgmtAction, { {"action", QStringLiteral("kick")}, {"userId", idA_} });
        QVERIFY(b.await(Magic::UserMgmtActionResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INSUFFICIENT_RANK"));

        b.send(Magic::UserMgmtAction, { {"action", QStringLiteral("kick")}, {"userId", ownerId_} });
        QVERIFY(b.await(Magic::UserMgmtActionResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INSUFFICIENT_RANK"));

        b.send(Magic::UserMgmtAction, { {"action", QStringLiteral("ban")}, {"userId", idA_} });
        QVERIFY(b.await(Magic::UserMgmtActionResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Even an administrator cannot act on the owner.
        ProtocolClient a;
        QVERIFY(this->login(a, userA_, passA_, &ignored));
        a.collect(400); a.forget();
        a.send(Magic::UserMgmtAction, { {"action", QStringLiteral("ban")}, {"userId", ownerId_} });
        QVERIFY(a.await(Magic::UserMgmtActionResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INSUFFICIENT_RANK"));

        // Back to a plain member; the roles go with their holders' rights.
        QVERIFY2(changeRole(idB_, QStringLiteral("Staff"), false, &why), qPrintable(why));
        owner.collect(300); owner.forget();

        // An id counts only as a server writes it: a leading zero names no role.
        owner.send(Magic::RoleManage, { {"action", QStringLiteral("delete")}, {"roleId", QLatin1Char('0') + crewId} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ROLE_NOT_FOUND"));

        for (const QString& id : { staffId, crewId }) {
            owner.send(Magic::RoleManage, { {"action", QStringLiteral("delete")}, {"roleId", id} });
            QVERIFY(owner.await(Magic::RoleManageResponse, &f));
            QCOMPARE(f.status, quint8(0));
        }

        b.collect(300); b.forget();
        b.send(Magic::RoleManage, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Again")}, {"permissions", "0"} });
        QVERIFY(b.await(Magic::RoleManageResponse, &f));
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
        const auto refused = [&](ProtocolClient& c, Magic answer, const char* code) {
            Frame r;
            return c.await(answer, &r) && r.status != 0 && r.payload.value("error").toString() == QLatin1String(code);
        };

        // Made with a name only: whatever else is asked for, a divider gives nothing.
        owner.send(Magic::RoleManage, { {"action", "create"}, {"name", "Ranks"}, {"divider", true},
                                        {"permissions", QString::number(Administrator)}, {"color", 0xff0000}, {"hoist", true} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.status, quint8(0));
        const QString dividerId = f.payload.value("roleId").toString();

        Frame list;
        QVERIFY(b.await(Magic::RoleList, &list));
        RoleDef divider = roleIn(list, dividerId);
        QVERIFY(divider.divider);
        QCOMPARE(divider.permissions, quint64(0));
        QCOMPARE(divider.color, quint32(0));
        QVERIFY(!divider.hoist);
        for (ProtocolClient* c : { &owner, &b }) { c->collect(300); c->forget(); }

        // Nobody can be given one, and no channel can say anything about it.
        owner.send(Magic::UserMgmtAction, { {"action", "add_role"}, {"userId", idB_}, {"roleId", dividerId} });
        QVERIFY(refused(owner, Magic::UserMgmtActionResponse, "DIVIDER"));

        const QString category = login.payload.value("channels").toArray().first().toObject().value("id").toString();
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "set_permissions"}, {"id", category}, {"kind", "category"},
                                                   {"roleId", dividerId}, {"allow", QString::number(ViewChannel)}, {"deny", "0"} } }, &f));
        QVERIFY(!f.payload.value("success").toBool());
        owner.collect(300); owner.forget();

        // Renamed, it takes the name and nothing else.
        owner.send(Magic::RoleManage, { {"action", "update"}, {"roleId", dividerId}, {"name", "Rank"},
                                        {"permissions", QString::number(Administrator)}, {"color", 0x00ff00} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(owner.await(Magic::RoleList, &list));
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

        owner.send(Magic::RoleManage, { {"action", "to_divider"}, {"roleId", drawn}, {"name", "About"} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(owner.await(Magic::RoleList, &list));
        QVERIFY(roleIn(list, drawn).divider);
        QCOMPARE(roleIn(list, drawn).name, QStringLiteral("About"));

        ProtocolClient again;
        QVERIFY(this->login(again, userB_, passB_, &f));
        QVERIFY(!f.payload.value("user").toObject().value("roles").toArray().contains(QJsonValue(drawn)));

        // But not a role that gives something, and never for someone without the right.
        const QString staff = makeRole(owner, QStringLiteral("== Staff =="), KickMembers);
        owner.send(Magic::RoleManage, { {"action", "to_divider"}, {"roleId", staff}, {"name", "Staff"} });
        QVERIFY(refused(owner, Magic::RoleManageResponse, "HAS_PERMISSIONS"));

        b.collect(300); b.forget();
        b.send(Magic::RoleManage, { {"action", "create"}, {"name", "Sneaky"}, {"divider", true} });
        QVERIFY(refused(b, Magic::RoleManageResponse, "FORBIDDEN"));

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
        a.send(Magic::ChannelUpdate, { {"ops", ops} });
        Frame f;
        QVERIFY(a.await(Magic::ChannelResponse, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));

        Frame bobTree, aliceTree;
        QVERIFY2(b.await(Magic::ChannelStructure, &bobTree), "Bob never got a new tree");
        QVERIFY2(!listed(bobTree), "the hidden channel is still in Bob's tree");
        QVERIFY(a.await(Magic::ChannelStructure, &aliceTree));
        QVERIFY2(listed(aliceTree), "an administrator lost sight of the channel");
        a.collect(300); a.forget();
        b.collect(300); b.forget();

        // What is said there stays there.
        a.send(Magic::ChatSend, { {"content", QStringLiteral("not for bob")}, {"channelId", channelId_} });
        for (const Frame& heard : b.collect(1200))
            QVERIFY2(!(heard.magic == Magic::ChatMessage
                       && heard.payload.value("message").toObject().value("channelId").toString() == channelId_),
                     "a message from a hidden channel reached someone who cannot see it");
        b.forget();

        b.send(Magic::ChannelHistory, { {"channelId", channelId_}, {"limit", 10} });
        QVERIFY(b.await(Magic::ChannelHistory, &f));
        QVERIFY(f.status != 0);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        b.send(Magic::ChatSend, { {"content", QStringLiteral("let me in")}, {"channelId", channelId_} });
        QVERIFY(b.await(Magic::Error, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        b.collect(200); b.forget();

        // A member cannot lift what was set, and the setting itself is bounded
        // by what the setter holds.
        QJsonArray lift;
        lift.append(QJsonObject{ {"type", "clear_permissions"}, {"id", channelId_}, {"kind", "channel"},
                                 {"roleId", QString::number(kEveryoneRoleId)} });
        b.send(Magic::ChannelUpdate, { {"ops", lift} });
        QVERIFY(b.await(Magic::ChannelResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        a.send(Magic::ChannelUpdate, { {"ops", lift} });
        QVERIFY(a.await(Magic::ChannelResponse, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QVERIFY(b.await(Magic::ChannelStructure, &bobTree));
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
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        QCOMPARE(only(treeLayout(tree), mine), (QStringList{ "Layout A:a1,a2", "Layout B:b1", "Layout Empty:" }));
        QVERIFY(b.await(Magic::ChannelStructure, &tree));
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
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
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
        owner.send(Magic::RoleManage, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Arranger")},
                                        {"permissions", QString::number(ManageChannels)} });
        Frame made;
        QVERIFY(owner.await(Magic::RoleManageResponse, &made));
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
        owner.send(Magic::RoleManage, { {"action", QStringLiteral("update")}, {"roleId", arrangerId},
                                        {"permissions", QString::number(ManageChannels | ManagePermissions)} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.status, quint8(0));
        b.collect(400); b.forget();

        // Following the loud category, a2 would let @everyone ping, which Bob cannot.
        QVERIFY(channelBatch(b, layout({ laid(ll, { a2 }) }, { a2 }), &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CANNOT_GRANT"));

        // Kept as it was, it goes, and nobody may ping there.
        QVERIFY(channelBatch(b, layout({ laid(ll, { a2 }) }), &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QVERIFY(b.await(Magic::ChannelStructure, &tree));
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
        QVERIFY(b.await(Magic::ChannelStructure, &tree));
        QVERIFY2(idOf(tree, "Layout B", "p1").isEmpty(), "a private channel moved out of its category was shown to everyone");
        b.forget();

        // Synced with where it is now, Bob sees it.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "sync_permissions"}, {"id", p1} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        QVERIFY(b.await(Magic::ChannelStructure, &tree));
        QVERIFY(!idOf(tree, "Layout B", "p1").isEmpty());

        // The log says which it was.
        QVERIFY(auditPage(owner, { {"action", "channel.move"} }, &f));
        QStringList kept;
        for (const QJsonObject& e : aboutTarget(f, p1)) kept << e.value("details").toObject().value("permissions").toString();
        QVERIFY(kept.contains(QStringLiteral("kept")));

        // Back as it was: Bob a plain member, and the categories gone.
        QVERIFY2(changeRole(idB_, QStringLiteral("Arranger"), false, &why), qPrintable(why));

        owner.collect(300); owner.forget();
        owner.send(Magic::RoleManage, { {"action", QStringLiteral("delete")}, {"roleId", arrangerId} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &f));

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
        owner.send(Magic::InviteCreate, { {"hours", 5} });
        QVERIFY(owner.await(Magic::InviteCreateResponse, &f));
        const QString code = f.payload.value("code").toString();
        QVERIFY(!code.isEmpty());

        QVERIFY(auditPage(owner, { {"group", "invites"}, {"limit", 100} }, &f));
        const QJsonObject newest = f.payload.value("entries").toArray().first().toObject();
        QCOMPARE(newest.value("action").toString(), QStringLiteral("invite.create"));
        QCOMPARE(newest.value("details").toObject().value("hours").toInt(), 5);
        QVERIFY2(!QJsonDocument(f.payload).toJson().contains(code.toUtf8()), "an invite code is in the audit log");

        // Bob may read the log now, and a private channel is made and renamed.
        owner.send(Magic::RoleManage, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Auditor")},
                                        {"permissions", QString::number(ViewAuditLog)} });
        Frame made;
        QVERIFY(owner.await(Magic::RoleManageResponse, &made));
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
        owner.send(Magic::RoleManage, { {"action", QStringLiteral("delete")}, {"roleId", auditorId} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &f));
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

        owner.send(Magic::RoleManage, { {"action", QStringLiteral("reorder")}, {"order", QJsonArray{ lead, insider, plainRole }} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &f));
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
            l.send(Magic::UserMgmtAction, { {"action", QStringLiteral("add_role")}, {"userId", target}, {"roleId", insider} });
            QVERIFY(l.await(Magic::UserMgmtActionResponse, &f));
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CANNOT_GRANT"));
        }

        // A role that carries nothing they lack goes through.
        l.send(Magic::UserMgmtAction, { {"action", QStringLiteral("add_role")}, {"userId", pId}, {"roleId", plainRole} });
        QVERIFY(l.await(Magic::UserMgmtActionResponse, &f));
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

        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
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
        mod.send(Magic::MsgBulkMove, { {"targetChannelId", dest}, {"items", QJsonArray{
            QJsonObject{ {"messageId", plebMsg}, {"content", forged} },
            QJsonObject{ {"messageId", ownerMsg}, {"content", forged} } }} });
        QVERIFY(mod.await(Magic::MsgBulkMoveBroadcast, &f));
        mod.collect(400); mod.forget();

        const QJsonObject moved = messageById(historyOf(mod, dest), plebMsg);
        QVERIFY2(!moved.isEmpty(), "the member's message did not move");
        QCOMPARE(QString::fromStdString(NCCrypt(destKey).msgDecrypt(moved.value("content").toString().toStdString())), plebText);
        QVERIFY(moved.value("content").toString() != forged);

        // The owner outranks the mover: theirs stays where it was.
        QVERIFY(messageById(historyOf(mod, dest), ownerMsg).isEmpty());
        QVERIFY(!messageById(historyOf(mod, channelId_), ownerMsg).isEmpty());

        // Nor may the mover delete it.
        mod.send(Magic::MsgDelete, { {"messageId", ownerMsg}, {"channelId", channelId_} });
        QVERIFY(mod.await(Magic::MsgDelete, &f));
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
        owner.send(Magic::Viewing, { {"channelId", quiet} });
        ProtocolClient b;
        QVERIFY(this->login(b, userB_, passB_, &f));
        b.collect(300); b.forget();
        b.send(Magic::TypingStart, { {"channelId", quiet} });
        for (const Frame& heard : owner.collect(800))
            QVERIFY2(heard.magic != Magic::TypingIndicator, "a member's typing reached a channel they cannot see");

        // Nor does saying it shows the channel make it hear what is typed there.
        b.send(Magic::Viewing, { {"channelId", quiet} });
        owner.send(Magic::TypingStart, { {"channelId", quiet} });
        for (const Frame& heard : b.collect(800))
            QVERIFY2(heard.magic != Magic::TypingIndicator, "typing reached a member who cannot see the channel");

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

            c.send(Magic::Login, { {"username", who}, {"password", passA_} });
            Frame f;
            QVERIFY(c.await(Magic::LoginResponse, &f));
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
        owner.send(Magic::InviteCreate, { {"hours", 1} });
        QVERIFY(owner.await(Magic::InviteCreateResponse, &f));
        const QString invite = f.payload.value("code").toString();

        ProtocolClient c;
        QString error;
        QVERIFY2(c.open(server_.port(), &error), qPrintable(error));

        c.send(Magic::Register, registration(twin, pass, invite));
        QVERIFY(c.await(Magic::RegisterResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("USER_EXISTS"));

        // Nor can an account rename itself into one.
        ProtocolClient b;
        QVERIFY(this->login(b, userB_, passB_, &f));
        b.collect(300); b.forget();
        b.send(Magic::Update, { {"username", twin} });
        QVERIFY(b.await(Magic::UpdateResponse, &f));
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
        b.send(Magic::ChatSend, { {"content", QStringLiteral("@everyone look")}, {"channelId", channelId_} });
        Frame fromBob;
        QVERIFY(a.await(Magic::ChatMessage, &fromBob));
        QVERIFY(!fromBob.payload.value("message").toObject().value("mentionEveryone").toBool());

        // Bob's own echo, out of the way before Alice's message is waited for.
        b.collect(400); b.forget();

        a.send(Magic::ChatSend, { {"content", QStringLiteral("@everyone look")}, {"channelId", channelId_} });
        Frame fromAlice;
        QVERIFY(b.await(Magic::ChatMessage, &fromAlice));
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
            owner.send(Magic::RoleManage, { {"action", QStringLiteral("create")}, {"name", name},
                                            {"permissions", "0"}, {"mentionable", mentionable} });
            Frame made;
            return owner.await(Magic::RoleManageResponse, &made) && made.status == 0 ? made.payload.value("roleId").toString() : QString();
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
        b.send(Magic::ChatSend, { {"content", QStringLiteral("roles")}, {"channelId", channelId_}, {"mentionRoles", named} });
        Frame fromBob;
        QVERIFY(a.await(Magic::ChatMessage, &fromBob));
        QCOMPARE(stampOf(fromBob), QStringList{ open });
        b.collect(400); b.forget();

        // An administrator may ping every role that exists; @everyone and
        // unknown ids never count. Alice already is one here; asking again is harmless.
        QString why;
        QVERIFY2(changeRole(idA_, QStringLiteral("Administrator"), true, &why), qPrintable(why));
        a.collect(400); a.forget();
        a.send(Magic::ChatSend, { {"content", QStringLiteral("roles")}, {"channelId", channelId_}, {"mentionRoles", named} });
        Frame fromAlice;
        QVERIFY(b.await(Magic::ChatMessage, &fromAlice));
        QCOMPARE(stampOf(fromAlice), (QStringList{ open, closed }));

        // Stored with the message: history carries the same stamp.
        b.send(Magic::ChannelHistory, { {"channelId", channelId_}, {"limit", 1} });
        Frame history;
        QVERIFY(b.await(Magic::ChannelHistory, &history));
        const QJsonArray page = history.payload.value("messages").toArray();
        QVERIFY(!page.isEmpty());
        QStringList stored;
        for (const QJsonValue& v : page.last().toObject().value("mentionRoles").toArray()) stored << v.toString();
        QCOMPARE(stored, (QStringList{ open, closed }));

        // Alice stays an administrator: the role cases after this one expect it.
        owner.collect(300); owner.forget();
        for (const QString& id : { open, closed }) {
            owner.send(Magic::RoleManage, { {"action", QStringLiteral("delete")}, {"roleId", id} });
            Frame gone;
            QVERIFY(owner.await(Magic::RoleManageResponse, &gone));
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
        a.send(Magic::RoleManage, { {"action", QStringLiteral("update")}, {"roleId", ownerRole}, {"name", QStringLiteral("Pwned")} });
        Frame f;
        QVERIFY(a.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // The owner may, but the name and colour are all that change.
        owner.send(Magic::RoleManage, { {"action", QStringLiteral("update")}, {"roleId", ownerRole},
                                        {"name", QStringLiteral("Captain")}, {"color", 0x123456},
                                        {"permissions", QString::number(0)}, {"hoist", false} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.status, quint8(0));

        Frame list;
        QVERIFY(a.await(Magic::RoleList, &list));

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
        owner.send(Magic::RoleManage, { {"action", QStringLiteral("update")}, {"roleId", ownerRole}, {"name", QStringLiteral("administrator")} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NAME_TAKEN"));

        owner.send(Magic::RoleManage, { {"action", QStringLiteral("update")}, {"roleId", ownerRole}, {"name", QStringLiteral("Owner")} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &f));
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

        owner.send(Magic::InviteCreate, { {"hours", 100000} });
        Frame f;
        QVERIFY(owner.await(Magic::InviteCreateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        owner.send(Magic::InviteCreate, { {"hours", 2} });
        QVERIFY(owner.await(Magic::InviteCreateResponse, &f));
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
        owner.send(Magic::InviteCreate, { {"hours", 3} });
        Frame f;
        QVERIFY(owner.await(Magic::InviteCreateResponse, &f));
        QCOMPARE(f.status, quint8(0));
        const QString code = f.payload.value("code").toString();
        QVERIFY2(owner.await(Magic::InvitesChanged, &f), "the maker's own list did not follow");

        QVERIFY2(other.await(Magic::InvitesChanged, &f), "another inviter was not told of the new code");
        const QJsonObject shown = lists(f.payload.value("invites").toArray(), code);
        QCOMPARE(shown.value("by").toString(), ownerId_);
        QVERIFY(QDateTime::fromString(shown.value("expiresAt").toString(), Qt::ISODate).isValid());

        other.send(Magic::InviteList, {});
        QVERIFY(other.await(Magic::InviteListResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(!lists(f.payload.value("invites").toArray(), code).isEmpty());

        // A member who may not make codes neither sees nor revokes them.
        for (const Frame& seen : b.collect(800))
            QVERIFY2(seen.magic != Magic::InvitesChanged, "a member without Create Invites was sent the codes");
        b.send(Magic::InviteList, {});
        QVERIFY(b.await(Magic::InviteListResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));
        b.send(Magic::InviteRevoke, { {"code", code} });
        QVERIFY(b.await(Magic::InviteRevokeResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FORBIDDEN"));

        // Revoked by another inviter: gone from the list, and only once.
        other.send(Magic::InviteRevoke, { {"code", QStringLiteral("not a code")} });
        QVERIFY(other.await(Magic::InviteRevokeResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        owner.forget();
        other.send(Magic::InviteRevoke, { {"code", code} });
        QVERIFY(other.await(Magic::InviteRevokeResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY2(owner.await(Magic::InvitesChanged, &f), "the maker was not told the code was revoked");
        QVERIFY(lists(f.payload.value("invites").toArray(), code).isEmpty());

        other.send(Magic::InviteRevoke, { {"code", code} });
        QVERIFY(other.await(Magic::InviteRevokeResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVITE_INVALID"));
    }

    // --- Magic::Rolemenu*: Roles channels, where members pick roles for themselves ---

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
            TestProtocolRoles& test; ProtocolClient& owner; QString category; QStringList& roles;
            ~Cleanup() {
                owner.send(Magic::ChannelUpdate, { {"ops", QJsonArray{ QJsonObject{ {"type", "delete_category"}, {"id", category} } }} });
                Frame done;
                owner.await(Magic::ChannelResponse, &done);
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
            owner.send(Magic::RoleManage, { {"action", "update"}, {"roleId", id}, {"selfAssignable", on} });
            Frame r;
            if (!owner.await(Magic::RoleManageResponse, &r)) return QStringLiteral("NO_ANSWER");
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
            c.send(Magic::RolemenuSave, { {"channelId", page}, {"title", "Choose your colours"}, {"description", "Pick roles"}, {"groups", groups} });
            Frame r;
            if (!c.await(Magic::RolemenuSaveResponse, &r)) return QStringLiteral("NO_ANSWER");
            return r.status == 0 ? QString() : r.payload.value("error").toString();
        };
        const auto pick = [&](ProtocolClient& c, const QString& id, bool on, const QString& where = QString()) {
            c.forget();
            c.send(Magic::RolemenuPick, { {"channelId", where.isEmpty() ? page : where}, {"roleId", id}, {"on", on} });
            Frame r;
            if (!c.await(Magic::RolemenuPickResponse, &r)) return QJsonObject{ {"error", "NO_ANSWER"} };
            return r.payload;
        };
        const auto get = [&](ProtocolClient& c) {
            c.forget();
            c.send(Magic::RolemenuGet, { {"channelId", page} });
            Frame r;
            c.await(Magic::RolemenuGetResponse, &r);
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
        owner.send(Magic::RolemenuSave, { {"channelId", chat}, {"description", ""}, {"groups", QJsonArray()} });
        QVERIFY(owner.await(Magic::RolemenuSaveResponse, &f));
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
        owner.send(Magic::RoleManage, { {"action", "update"}, {"roleId", gaming}, {"permissions", QString::number(MentionEveryone)} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &f));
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

        // A log reader who may not see the page is not told where a pick was made; the owner is.
        QString auditorName, auditorPass, auditorId;
        QVERIFY(registerThrowaway(QStringLiteral("auditor"), &auditorName, &auditorPass, &auditorId));
        const QString reader = role(QStringLiteral("Auditor"), ViewAuditLog);
        QVERIFY(!reader.isEmpty() && setRole(owner, auditorId, reader, true));
        QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "set_permissions"}, {"id", page}, {"kind", "channel"},
                                                             {"roleId", QString::number(kEveryoneRoleId)}, {"allow", "0"},
                                                             {"deny", QString::number(ViewChannel)} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        ProtocolClient auditor;
        QVERIFY(loginAs(auditor, auditorName, auditorPass));
        const auto pickChannels = [&](ProtocolClient& c) {
            c.forget();
            Frame log;
            QStringList out;
            if (!auditPage(c, { {"group", "picks"} }, &log)) return QStringList{ QStringLiteral("NO_ANSWER") };
            for (const QJsonValue& v : log.payload.value("entries").toArray())
                if (v.toObject().value("actor").toObject().value("id").toString() == aId) {
                    const QJsonObject details = v.toObject().value("details").toObject();
                    out << (details.contains("channel") ? details.value("channel").toString() : QStringLiteral("-"));
                }
            return out;
        };
        const QStringList hidden = pickChannels(auditor), shown = pickChannels(owner);
        QVERIFY(!hidden.isEmpty());
        QCOMPARE(hidden, QStringList(hidden.size(), QStringLiteral("-")));
        QCOMPARE(shown, QStringList(shown.size(), page));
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
            owner.send(Magic::SettingsUpdate, { {"name", name}, {"value", value} });
            Frame r;
            return owner.await(Magic::SettingsUpdateResponse, &r) && r.status == 0;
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
                    if (fr.magic == Magic::ChannelStructure) known[&c] = fr.payload.value("channels").toArray();
                    if (fr.magic == Magic::ReflexEphemeral) heard.notices << fr.payload;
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
            return reflexAsk(owner, Magic::ReflexSave, Magic::ReflexSaveResponse,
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
        b.send(Magic::SettingsUpdate, { {"name", "reflexChannels"}, {"value", 1} });
        QVERIFY(b.await(Magic::SettingsUpdateResponse, &f));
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
        const QJsonArray runs = reflexAsk(owner, Magic::ReflexHistory, Magic::ReflexHistoryResponse, { {"id", sweeperSaved.value("id").toString()} }).value("runs").toArray();
        QVERIFY(!runs.isEmpty());
        for (const QJsonValue& run : runs) QCOMPARE(run.toObject().value("reason").toString(), QStringLiteral("NOT_MINE"));
        QCOMPARE(tickets(listen(owner, 300).tree).size(), 1);

        // Its permissions are the reflex's, until taken over; never by someone without Manage Channels.
        QVERIFY(channelBatch(owner, { QJsonObject{ {"type", "set_permissions"}, {"kind", "channel"}, {"id", made}, {"roleId", staff},
                                                   {"allow", "0"}, {"deny", QString::number(SendMessages)} } }, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("REFLEX_CHANNEL"));
        QCOMPARE(reflexAsk(a, Magic::ReflexChannelTakeover, Magic::ReflexChannelTakeoverResponse, { {"channelId", made} }).value("error").toString(),
                 QStringLiteral("FORBIDDEN"));
        QCOMPARE(reflexAsk(owner, Magic::ReflexChannelTakeover, Magic::ReflexChannelTakeoverResponse, { {"channelId", "1"} }).value("error").toString(),
                 QStringLiteral("NOT_FOUND"));
        const QJsonObject taken = reflexAsk(owner, Magic::ReflexChannelTakeover, Magic::ReflexChannelTakeoverResponse, { {"channelId", made} });
        QVERIFY2(!taken.contains("error"), qPrintable(taken.value("error").toString()));
        QCOMPARE(reflexAsk(owner, Magic::ReflexChannelTakeover, Magic::ReflexChannelTakeoverResponse, { {"channelId", made} }).value("error").toString(),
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
        QVERIFY(!reflexAsk(owner, Magic::ReflexButton, Magic::ReflexButtonResponse, { {"messageId", post.value("id").toString()}, {"button", 0} }).contains("error"));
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
            owner.send(Magic::SettingsUpdate, { {"name", name}, {"value", value} });
            Frame r;
            return owner.await(Magic::SettingsUpdateResponse, &r) && r.status == 0;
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
        const QJsonObject saved = reflexAsk(owner, Magic::ReflexSave, Magic::ReflexSaveResponse,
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
                if (fr.magic == Magic::ChannelStructure) {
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
        QVERIFY(owner.await(Magic::ChannelStructure, &tree));
        const uint32_t calendarKey = keyIn(tree, calendar);
        QVERIFY(calendarKey != 0);
        auto seal = [calendarKey](const QString& text) { return QString::fromStdString(NCCrypt(calendarKey).msgEncrypt(text.toStdString())); };
        owner.collect(500); owner.forget();

        // Two events half an hour away; the reminder, an hour ahead, names only the first.
        const qint64 start = QDateTime::currentMSecsSinceEpoch() + 30 * 60 * 1000;
        auto make = [&](const char* title) {
            owner.send(Magic::EventCreate, QJsonObject{ {"channelId", calendar}, {"title", seal(QString::fromLatin1(title))},
                                                        {"content", seal(QStringLiteral("{}"))},
                                                        {"start", start}, {"end", start + 3600 * 1000}, {"allDay", false},
                                                        {"repeat", "none"}, {"zone", "Europe/Berlin"}, {"colour", 1} });
            Frame made;
            return owner.await(Magic::EventCreateResponse, &made) && made.status == 0 ? made.payload.value("eventId").toString() : QString();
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
                if (fr.magic == Magic::ChatMessage && msg.value("channelId").toString() == room && msg.contains("reflex")) ++posts;
            }
        }
        QCOMPARE(posts, 1);
    }
};

QTEST_MAIN(TestProtocolRoles)
#include "tst_protocol_roles.moc"
