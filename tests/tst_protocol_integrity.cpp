/**
 * @file tst_protocol_integrity.cpp
 * @brief Rows changed in MariaDB behind the server's back are not trusted (Phase 17a-1).
 *
 * One part of the protocol tests, against a real server of its own. See
 * support/ProtocolCase.h for what every part shares. Each case writes to the
 * database directly, as someone with database access and not the server's key
 * would, and checks the server ignores what it did not write: a role given, a
 * ban lifted, a password planted, a resume chain moved to another account.
 * Then what keeps the seals in step with the database: a write that does not
 * seal a row changed under it, a migration's new column, a dropped sealed
 * column and a database that is not the one sealed, which stop the server.
 * Then MongoDB's documents (17a-2): sealed at start, a channel changed there
 * not served, and a MongoDB database that is not the one sealed. Last, the
 * anchor (17a-3): a row deleted, or a document put back to a version the
 * server wrote before, makes its part read-only at the next scrub; the
 * operator removing the anchor file pins the databases as they stand.
 */

#include "support/ProtocolCase.h"

/**
 * @class TestProtocolIntegrity
 * @brief Tampered rows are not trusted.
 */
class TestProtocolIntegrity : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolIntegrity() : ProtocolCase(Setup::Owner) {}

private:
    /** @brief Runs @p sql against this server's database; empty on success, else the error. */
    QString write(const QString& sql) {
        QString why;
        server_.query(sql, &why);
        return why;
    }

    bool restart() { return restartWithout({}); }

    /** @brief A restart with @p file removed while the server is stopped (a clean stop writes the anchor again). */
    bool restartWithout(const QString& file) {
        QString why;
        const bool ok = file.isEmpty() ? server_.restart(&why) : server_.restartWithout(file, &why);
        if (!ok) qWarning().noquote() << why;
        return ok;
    }

    /** @brief Creates role @p name as the owner; its id, or 0. */
    quint64 createRole(ProtocolClient& owner, const QString& name) {
        Frame f;
        owner.collect(200); owner.forget();
        owner.send(Magic::RoleManage, { {"action", QStringLiteral("create")}, {"name", name} });
        if (!owner.await(Magic::RoleManageResponse, &f) || f.status != 0) return 0;
        return f.payload.value("roleId").toString().toULongLong();
    }

    /** @brief Whether the owner's login lists role @p roleId. */
    bool ownerSeesRole(quint64 roleId) {
        ProtocolClient owner;
        Frame f;
        if (!loginOwner(owner, &f)) return false;
        for (const QJsonValue& v : f.payload.value("roles").toArray())
            if (v.toObject().value("id").toString().toULongLong() == roleId) return true;
        return false;
    }

private slots:
    // Every row there before seals were kept is sealed at the first start, and holds.
    void everyRowIsSealedAtStart() {
        REQUIRE_SERVER();
        QVERIFY(restart());
        QVERIFY2(!server_.serverOutput().contains(QLatin1String("[INTEGRITY]")), qPrintable(server_.serverOutput().right(2000)));
        for (const QString& table : { QStringLiteral("users"), QStringLiteral("roles"), QStringLiteral("user_roles"),
                                      QStringLiteral("server_settings") }) {
            const auto rows = server_.query(QStringLiteral("SELECT COUNT(*) FROM %1 WHERE row_mac IS NULL").arg(table));
            QVERIFY2(!rows.isEmpty(), qPrintable(table));
            QCOMPARE(rows.first().value(0).toInt(), 0);
        }
    }

    // The server's own writes keep their seals: after a restart everything still works.
    void theServersOwnWritesSurviveARestart() {
        REQUIRE_SERVER();
        QString why;
        QVERIFY2(changeRole(idB_, QStringLiteral("Administrator"), true, &why), qPrintable(why));
        QVERIFY(restart());

        ProtocolClient owner, a, b;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(login(a, userA_, passA_, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(login(b, userB_, passB_, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY2(changeRole(idB_, QStringLiteral("Administrator"), false, &why), qPrintable(why));
        QVERIFY2(!server_.serverOutput().contains(QLatin1String("[INTEGRITY]")), qPrintable(server_.serverOutput().right(2000)));
    }

    // The owner role written straight into the database: not loaded at the next start.
    void anOwnerRoleGivenBehindTheServersBackIsNotLoaded() {
        REQUIRE_SERVER();
        QCOMPARE(write(QStringLiteral("INSERT INTO user_roles (user_id, role_id) VALUES (%1, 2)").arg(idB_.toULongLong())), QString());
        QVERIFY(restart());

        // B cannot act as the owner: the owner is still the one the server made.
        ProtocolClient b;
        Frame f;
        QVERIFY(login(b, userB_, passB_, &f));
        QCOMPARE(f.status, quint8(0));
        b.collect(300); b.forget();
        b.send(Magic::UserMgmtAction, { {"action", QStringLiteral("ban")}, {"userId", idA_} });
        QVERIFY(b.await(Magic::UserMgmtActionResponse, &f));
        QVERIFY2(f.status != 0, "a member made owner in the database could ban");
        QVERIFY2(server_.serverOutput().contains(QStringLiteral("user_roles[%1,2]").arg(idB_)), qPrintable(server_.serverOutput().right(1500)));

        QCOMPARE(write(QStringLiteral("DELETE FROM user_roles WHERE user_id = %1 AND role_id = 2").arg(idB_.toULongLong())), QString());
    }

    // A role's permissions raised in the database: the role is not loaded, its holders lose it.
    void aRoleWithBitsChangedBehindTheServersBackIsNotLoaded() {
        REQUIRE_SERVER();
        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        owner.send(Magic::RoleManage, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Plain")} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.status, quint8(0));
        const quint64 roleId = f.payload.value("roleId").toString().toULongLong();
        QVERIFY(roleId != 0);

        // Every bit set: administrator and everything else, by hand.
        QCOMPARE(write(QStringLiteral("UPDATE roles SET permissions = 9223372036854775807 WHERE role_id = %1").arg(roleId)), QString());
        QVERIFY(restart());
        QVERIFY2(server_.serverOutput().contains(QStringLiteral("[INTEGRITY]")) && server_.serverOutput().contains(QStringLiteral("roles[%1]").arg(roleId)),
                 qPrintable(server_.serverOutput().right(3000)));

        ProtocolClient again;
        QVERIFY(loginOwner(again, &f));
        bool listed = false;
        for (const QJsonValue& v : f.payload.value("roles").toArray())
            if (v.toObject().value("id").toString().toULongLong() == roleId) listed = true;
        QVERIFY2(!listed, "a role changed in the database was loaded");
    }

    // A ban lifted in the database: the account stays shut out.
    void aBanLiftedBehindTheServersBackKeepsTheAccountOut() {
        REQUIRE_SERVER();
        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("banned"), &name, &pass, &id));

        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        owner.send(Magic::UserMgmtAction, { {"action", QStringLiteral("ban")}, {"userId", id} });
        QVERIFY(owner.await(Magic::UserMgmtActionResponse, &f));
        QCOMPARE(f.status, quint8(0));

        QCOMPARE(write(QStringLiteral("UPDATE users SET is_active = 1 WHERE user_id = %1").arg(id.toULongLong())), QString());
        ProtocolClient c;
        QVERIFY(login(c, name, pass, &f));
        QVERIFY2(f.status != 0, "an account unbanned in the database logged in");
    }

    // A password planted as an Argon2 hash from before protocol 53: it opens nothing.
    void aPasswordPlantedBehindTheServersBackOpensNothing() {
        REQUIRE_SERVER();
        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("planted"), &name, &pass, &id));

        const QString known = randomHexKey();
        char hash[crypto_pwhash_STRBYTES];
        const QByteArray k = known.toLatin1();
        QCOMPARE(crypto_pwhash_str(hash, k.constData(), k.size(), crypto_pwhash_OPSLIMIT_INTERACTIVE,
                                   crypto_pwhash_MEMLIMIT_INTERACTIVE), 0);
        QCOMPARE(write(QStringLiteral("UPDATE users SET hashed_password = '%1' WHERE user_id = %2")
                           .arg(QString::fromLatin1(hash)).arg(id.toULongLong())), QString());

        ProtocolClient c;
        QVERIFY(c.open(server_.port(), nullptr));
        c.send(Magic::Login, { {"username", name}, {"password", randomHexKey()}, {"legacy", known} });
        Frame f;
        QVERIFY(c.await(Magic::LoginResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
    }

    // A resume chain moved to another account: the token opens neither.
    void aResumeChainMovedToAnotherAccountIsRefused() {
        REQUIRE_SERVER();
        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("chain"), &name, &pass, &id));

        ProtocolClient c;
        QVERIFY(c.open(server_.port(), nullptr));
        c.send(Magic::Login, { {"username", name}, {"password", pass}, {"resume", true} });
        Frame f;
        QVERIFY(c.await(Magic::LoginResponse, &f));
        QCOMPARE(f.status, quint8(0));
        const QString token = f.payload.value("resumeToken").toString();
        QVERIFY(synapsys::auth::isResumeToken(token));
        c.close();

        // The chain is now said to be A's.
        QCOMPARE(write(QStringLiteral("UPDATE resume_chains SET user_id = %1 WHERE user_id = %2")
                           .arg(idA_.toULongLong()).arg(id.toULongLong())), QString());

        ProtocolClient r;
        QVERIFY(r.open(server_.port(), nullptr));
        r.send(Magic::LoginResume, { {"token", token} });
        QVERIFY(r.await(Magic::LoginResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("RESUME_REFUSED"));
    }

    // A role changed in the database, then moved by the owner: the move does
    // not seal the change in, and the role stays out at the next start.
    void aWriteDoesNotSealARowChangedUnderIt() {
        REQUIRE_SERVER();
        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        const quint64 shelf = createRole(owner, QStringLiteral("Shelf"));
        const quint64 ledge = createRole(owner, QStringLiteral("Ledge"));
        QVERIFY(shelf != 0 && ledge != 0);

        QCOMPARE(write(QStringLiteral("UPDATE roles SET permissions = 9223372036854775807 WHERE role_id = %1").arg(shelf)), QString());

        // Both orders, so the changed role moves in one of them.
        for (const QJsonArray& order : { QJsonArray{ QString::number(shelf), QString::number(ledge) },
                                         QJsonArray{ QString::number(ledge), QString::number(shelf) } }) {
            owner.collect(200); owner.forget();
            owner.send(Magic::RoleManage, { {"action", QStringLiteral("reorder")}, {"order", order} });
            QVERIFY(owner.await(Magic::RoleManageResponse, &f));
        }
        owner.close();

        QVERIFY(restart());
        QVERIFY2(!ownerSeesRole(shelf), "a role changed in the database was sealed by the server's next write to it");
        QVERIFY(ownerSeesRole(ledge));
    }

    // A column a migration adds to a sealed table breaks no seal.
    void aColumnAddedByAMigrationKeepsEverySeal() {
        REQUIRE_SERVER();
        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        const quint64 kept = createRole(owner, QStringLiteral("Kept"));
        QVERIFY(kept != 0);
        owner.close();

        QCOMPARE(write(QStringLiteral("ALTER TABLE roles ADD COLUMN later_flag INT NOT NULL DEFAULT 0")), QString());
        QVERIFY(restart());
        QVERIFY(ownerSeesRole(kept));
        QVERIFY2(!server_.serverOutput().contains(QStringLiteral("roles[%1]").arg(kept)), qPrintable(server_.serverOutput().right(2000)));

        // Sealed over the new column from now on: a change to it is caught.
        QCOMPARE(write(QStringLiteral("UPDATE roles SET later_flag = 1 WHERE role_id = %1").arg(kept)), QString());
        QVERIFY(restart());
        QVERIFY(!ownerSeesRole(kept));
    }

    // A sealed column dropped without sealing the rows again: none of them can
    // be checked, so the server does not start, and says why.
    void aDroppedSealedColumnStopsTheServer() {
        REQUIRE_SERVER();
        QCOMPARE(write(QStringLiteral("ALTER TABLE roles DROP COLUMN later_flag")), QString());
        QString why;
        QVERIFY(!server_.restart(&why));
        QVERIFY2(why.contains(QLatin1String("later_flag")), qPrintable(why.right(1500)));

        // The operator seals every row as it stands.
        QVERIFY2(server_.restartSealingRows(&why), qPrintable(why));
    }

    // The seals' own record of the database gone: not the database sealed,
    // so the server does not start until the operator says to seal it afresh.
    void aDatabaseTheSealsDoNotBelongToStopsTheServer() {
        REQUIRE_SERVER();
        QCOMPARE(write(QStringLiteral("DELETE FROM server_settings WHERE name = 'row_seal_instance'")), QString());
        QString why;
        QVERIFY(!server_.restart(&why));
        QVERIFY2(why.contains(QLatin1String("is not the one this server sealed")), qPrintable(why.right(1500)));

        QVERIFY2(server_.restartSealingRows(&why), qPrintable(why));
        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QCOMPARE(f.status, quint8(0));
    }

    // Every MongoDB document there at the first start carries its seal.
    void everyDocumentIsSealedAtStart() {
        REQUIRE_SERVER();
        if (server_.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");
        for (const QString& coll : { QStringLiteral("channels"), QStringLiteral("categories"), QStringLiteral("meta") }) {
            QVERIFY2(server_.mongoCount(coll, "{}") > 0, qPrintable(coll));
            QCOMPARE(server_.mongoCount(coll, "{_m: {$exists: false}}"), qint64(0));
        }
        QCOMPARE(server_.mongoCount("meta", "{_id: 'integrity-docs'}"), qint64(1));
    }

    // A channel renamed in MongoDB: it is no longer served, and the server says which.
    void aChannelChangedBehindTheServersBackIsNotServed() {
        REQUIRE_SERVER();
        if (server_.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");
        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        QVERIFY(channelBatch(owner, QJsonArray{
            QJsonObject{ {"type", "create_category"}, {"name", "Sealed"}, {"client_id", "temp-sc"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "kept"}, {"client_id", "temp-kept"}, {"category_id", "temp-sc"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "touched"}, {"client_id", "temp-touched"}, {"category_id", "temp-sc"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString kept = f.payload.value("mappings").toObject().value("temp-kept").toString();
        const QString touched = f.payload.value("mappings").toObject().value("temp-touched").toString();
        const QString category = f.payload.value("mappings").toObject().value("temp-sc").toString();
        owner.close();

        QCOMPARE(server_.mongoEval(QStringLiteral("d.channels.updateOne({_id: NumberLong('%1')}, {$set: {name: 'renamed-outside'}}); print('ok')")
                                       .arg(touched)), QStringLiteral("ok"));
        QVERIFY(restart());
        QVERIFY2(server_.serverOutput().contains(QStringLiteral("channels[%1]").arg(touched)), qPrintable(server_.serverOutput().right(2000)));

        // A change to the tree sends it out again: the touched channel is not in it.
        ProtocolClient again;
        QVERIFY(loginOwner(again, &f));
        again.collect(300); again.forget();
        QVERIFY(channelBatch(again, QJsonArray{
            QJsonObject{ {"type", "create_channel"}, {"name", "later"}, {"client_id", "temp-later"}, {"category_id", category} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        Frame tree;
        QVERIFY(again.await(Magic::ChannelStructure, &tree));
        bool sawKept = false, sawTouched = false;
        for (const QJsonValue& cat : tree.payload.value("channels").toArray())
            for (const QJsonValue& ch : cat.toObject().value("channels").toArray()) {
                const QString id = ch.toObject().value("id").toString();
                sawKept = sawKept || id == kept;
                sawTouched = sawTouched || id == touched;
            }
        QVERIFY2(sawKept, "a channel the server wrote was lost");
        QVERIFY2(!sawTouched, "a channel renamed in MongoDB was served");
    }

    // The seals' own record of the MongoDB database gone: the server does not start until told to seal afresh.
    void aMongoDatabaseTheSealsDoNotBelongToStopsTheServer() {
        REQUIRE_SERVER();
        if (server_.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");
        QCOMPARE(server_.mongoEval("d.meta.deleteOne({_id: 'integrity-docs'}); print('ok')"), QStringLiteral("ok"));
        QString why;
        QVERIFY(!server_.restart(&why));
        QVERIFY2(why.contains(QLatin1String("MongoDB database is not the one this server sealed")), qPrintable(why.right(1500)));

        QVERIFY(QFile::remove(server_.workingDirectory() + QStringLiteral("/integrity-docs-v1")));
        QVERIFY2(server_.restart(&why), qPrintable(why));
        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        QCOMPARE(f.status, quint8(0));
    }

    // A clean restart: the scrub at start finds every part as the anchor has it.
    void aCleanRestartAgreesWithTheAnchor() {
        REQUIRE_SERVER();
        QVERIFY(restart());
        QTRY_VERIFY_WITH_TIMEOUT(server_.serverOutput().contains(QLatin1String("every part agrees with the anchor")), 30000);
        QVERIFY2(!server_.serverOutput().contains(QLatin1String("read-only")), qPrintable(server_.serverOutput().right(2000)));
    }

    // A role deleted in MariaDB, cascade and all: its table is read-only at the next scrub, until the
    // operator pins the databases again by removing the anchor file.
    void aRowDeletedBehindTheServersBackMakesItsTableReadOnly() {
        REQUIRE_SERVER();
        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        owner.send(Magic::RoleManage, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Doomed")} });
        QVERIFY(owner.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.status, quint8(0));
        const quint64 doomed = f.payload.value("roleId").toString().toULongLong();
        owner.close();
        QVERIFY(restart());  // A clean stop: its checkpoint pins the new role.

        QCOMPARE(write(QStringLiteral("DELETE FROM roles WHERE role_id = %1").arg(doomed)), QString());
        QVERIFY(restart());
        QTRY_VERIFY_WITH_TIMEOUT(server_.serverOutput().contains(QLatin1String("table roles differs")), 30000);

        ProtocolClient again;
        QVERIFY(loginOwner(again, &f));
        again.collect(300); again.forget();
        again.send(Magic::RoleManage, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Refused")} });
        QVERIFY(again.await(Magic::RoleManageResponse, &f));
        QVERIFY2(f.status != 0, "a role was made in a table found changed outside the server");
        again.close();

        // The operator takes what is there as what should be.
        QVERIFY(restartWithout(QStringLiteral("integrity.anchor")));
        QTRY_VERIFY_WITH_TIMEOUT(server_.serverOutput().contains(QLatin1String("anchor made from the databases")), 30000);
        ProtocolClient fixed;
        QVERIFY(loginOwner(fixed, &f));
        fixed.collect(300); fixed.forget();
        fixed.send(Magic::RoleManage, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Allowed")} });
        QVERIFY(fixed.await(Magic::RoleManageResponse, &f));
        QCOMPARE(f.status, quint8(0));
    }

    // A channel put back in MongoDB to how the server wrote it before: its seal is genuine, but not the
    // one the anchor holds, so the collection is read-only at the next scrub.
    void aDocumentPutBackToAnOlderVersionMakesItsPartReadOnly() {
        REQUIRE_SERVER();
        if (server_.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");
        ProtocolClient owner;
        Frame f;
        QVERIFY(loginOwner(owner, &f));
        owner.collect(300); owner.forget();
        QVERIFY(channelBatch(owner, QJsonArray{
            QJsonObject{ {"type", "create_category"}, {"name", "Rollback"}, {"client_id", "temp-rb"} },
            QJsonObject{ {"type", "create_channel"}, {"name", "before"}, {"client_id", "temp-rbc"}, {"category_id", "temp-rb"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        const QString channel = f.payload.value("mappings").toObject().value("temp-rbc").toString();
        const QString category = f.payload.value("mappings").toObject().value("temp-rb").toString();

        // A copy as the server wrote it, then a rename the server makes.
        QCOMPARE(server_.mongoEval(QStringLiteral("d.rb_copy.insertOne(d.channels.findOne({_id: NumberLong('%1')})); print('ok')").arg(channel)),
                 QStringLiteral("ok"));
        owner.collect(300); owner.forget();
        QVERIFY(channelBatch(owner, QJsonArray{ QJsonObject{ {"type", "update_channel"}, {"id", channel}, {"name", "after"} } }, &f));
        QVERIFY2(f.payload.value("success").toBool(), qPrintable(f.payload.value("error").toString()));
        owner.close();
        QVERIFY(restart());

        QCOMPARE(server_.mongoEval(QStringLiteral("d.channels.replaceOne({_id: NumberLong('%1')}, d.rb_copy.findOne({_id: NumberLong('%1')}));"
                                                  "d.rb_copy.drop(); print('ok')").arg(channel)), QStringLiteral("ok"));
        QVERIFY(restart());
        QTRY_VERIFY_WITH_TIMEOUT(server_.serverOutput().contains(QLatin1String("collection channels differs")), 30000);

        ProtocolClient again;
        QVERIFY(loginOwner(again, &f));
        again.collect(300); again.forget();
        QVERIFY(channelBatch(again, QJsonArray{
            QJsonObject{ {"type", "create_channel"}, {"name", "refused"}, {"client_id", "temp-rf"}, {"category_id", category} } }, &f));
        QVERIFY2(!f.payload.value("success").toBool(), "a channel was made in a collection found changed outside the server");
        again.close();

        QVERIFY(restartWithout(QStringLiteral("integrity.anchor")));
        QTRY_VERIFY_WITH_TIMEOUT(server_.serverOutput().contains(QLatin1String("anchor made from the databases")), 30000);
    }
};

QTEST_MAIN(TestProtocolIntegrity)
#include "tst_protocol_integrity.moc"
