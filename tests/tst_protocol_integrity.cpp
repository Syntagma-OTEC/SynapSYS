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

    bool restart() {
        QString why;
        const bool ok = server_.restart(&why);
        if (!ok) qWarning().noquote() << why;
        return ok;
    }

    /** @brief Creates role @p name as the owner; its id, or 0. */
    quint64 createRole(ProtocolClient& owner, const QString& name) {
        Frame f;
        owner.collect(200); owner.forget();
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("create")}, {"name", name} });
        if (!owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f) || f.status != 0) return 0;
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
        b.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("ban")}, {"userId", idA_} });
        QVERIFY(b.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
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
        owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("create")}, {"name", QStringLiteral("Plain")} });
        QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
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
        owner.send(MAGIC_USER_MGMT_ACTION, { {"action", QStringLiteral("ban")}, {"userId", id} });
        QVERIFY(owner.await(MAGIC_USER_MGMT_ACTION_RESPONSE, &f));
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
        c.send(MAGIC_LOGIN, { {"username", name}, {"password", randomHexKey()}, {"legacy", known} });
        Frame f;
        QVERIFY(c.await(MAGIC_LOGIN_RESPONSE, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
    }

    // A resume chain moved to another account: the token opens neither.
    void aResumeChainMovedToAnotherAccountIsRefused() {
        REQUIRE_SERVER();
        QString name, pass, id;
        QVERIFY(registerThrowaway(QStringLiteral("chain"), &name, &pass, &id));

        ProtocolClient c;
        QVERIFY(c.open(server_.port(), nullptr));
        c.send(MAGIC_LOGIN, { {"username", name}, {"password", pass}, {"resume", true} });
        Frame f;
        QVERIFY(c.await(MAGIC_LOGIN_RESPONSE, &f));
        QCOMPARE(f.status, quint8(0));
        const QString token = f.payload.value("resumeToken").toString();
        QVERIFY(synapsys::auth::isResumeToken(token));
        c.close();

        // The chain is now said to be A's.
        QCOMPARE(write(QStringLiteral("UPDATE resume_chains SET user_id = %1 WHERE user_id = %2")
                           .arg(idA_.toULongLong()).arg(id.toULongLong())), QString());

        ProtocolClient r;
        QVERIFY(r.open(server_.port(), nullptr));
        r.send(MAGIC_LOGIN_RESUME, { {"token", token} });
        QVERIFY(r.await(MAGIC_LOGIN_RESPONSE, &f));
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
            owner.send(MAGIC_ROLE_MANAGE, { {"action", QStringLiteral("reorder")}, {"order", order} });
            QVERIFY(owner.await(MAGIC_ROLE_MANAGE_RESPONSE, &f));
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
};

QTEST_MAIN(TestProtocolIntegrity)
#include "tst_protocol_integrity.moc"
