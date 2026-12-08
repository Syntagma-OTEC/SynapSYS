/**
 * @file tst_protocol_logins.cpp
 * @brief Logins that cannot be crowded out: the keyed verifier, known devices, proof of work, a revoked password.
 *
 * One part of the protocol tests, against a real server of its own. See
 * support/ProtocolCase.h for what every part shares. This part's server asks
 * strangers for a proof of work almost at once (LOGIN_POW_THRESHOLD 2), so the
 * shared login helper answers one wherever it is asked.
 */

#include "support/ProtocolCase.h"

#include "src/shared/LoginCredential.h"

/**
 * @class TestProtocolLogins
 * @brief The keyed verifier, known devices, proof of work and a revoked password.
 */
class TestProtocolLogins : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolLogins() : ProtocolCase(Setup::Accounts) {
        envOverrides_.insert(QStringLiteral("LOGIN_POW_THRESHOLD"), QStringLiteral("2"));
    }

private:
    /** @brief A's device cookie, as its first login handed it out. */
    QString cookieA_;

    /** @brief A login sent as it is, no proof of work answered: what the server says to it. */
    QString rawLogin(const QString& user, const QString& pass, const QJsonObject& extra = {}) {
        ProtocolClient client;
        QString error;
        if (!client.open(server_.port(), &error)) return QStringLiteral("no connection: ") + error;
        QJsonObject body{ {"username", user}, {"password", pass} };
        for (auto it = extra.constBegin(); it != extra.constEnd(); ++it) body.insert(it.key(), it.value());
        client.send(Magic::Login, body);
        Frame f;
        if (!client.await(Magic::LoginResponse, &f)) return QStringLiteral("no answer");
        return f.status == 0 ? QStringLiteral("success") : f.payload.value("error").toString();
    }

    /** @brief What the account keeps of its password, read from the database. */
    QString storedPassword(const QString& userId) {
        const auto rows = server_.query(QStringLiteral("SELECT hashed_password FROM users WHERE user_id = %1").arg(userId.toULongLong()));
        return rows.isEmpty() ? QString() : rows.first().value(0).toString();
    }

    /**
     * @brief Writes what an account keeps of its password as an older server left it.
     *
     * Straight to the database, then sealed as the first start of a new version
     * seals what an older one left (RowSeal.h); otherwise the row is ignored.
     */
    bool setStoredPassword(const QString& userId, const QString& stored) {
        QString why;
        server_.query(QStringLiteral("UPDATE users SET hashed_password = '%1' WHERE user_id = %2")
                          .arg(stored, QString::number(userId.toULongLong())), &why);
        if (!why.isEmpty()) qWarning() << why;
        if (!why.isEmpty() || storedPassword(userId) != stored) return false;
        if (!server_.restartSealingRows(&why)) {
            qWarning().noquote() << why;
            return false;
        }
        return true;
    }

    /** @brief Crowds the logins: strangers' attempts, enough to stay over the threshold for a while. */
    void crowdLogins() {
        for (int i = 0; i < 4; ++i) rawLogin(QStringLiteral("nobody-%1").arg(i), randomHexKey());
    }

private slots:
    void aLoginHandsOutADeviceCookieAndSaysWhatTheAccountKeeps() {
        REQUIRE_SERVER();

        ProtocolClient a;
        Frame f;
        QVERIFY(login(a, userA_, passA_, &f));
        QCOMPARE(f.status, quint8(0));

        // A new account keeps a keyed verifier, nothing from before protocol 53.
        QCOMPARE(f.payload.value("legacyCredential").toBool(true), false);
        QVERIFY(storedPassword(idA_).startsWith(QLatin1String("k1:")));

        cookieA_ = f.payload.value("knownDevice").toString();
        QVERIFY2(cookieA_.startsWith(QLatin1String("kd1.")), qPrintable(cookieA_));
    }

    // An account from before protocol 53 keeps an Argon2 hash of the old
    // credential: logged in with both once, it keeps the new one's verifier.
    void aPasswordFromBeforeProtocol53IsConvertedOnce() {
        REQUIRE_SERVER();

        const QString oldCredential = randomHexKey();
        const QString newCredential = randomHexKey();
        char hash[crypto_pwhash_STRBYTES];
        const QByteArray old = oldCredential.toLatin1();
        QCOMPARE(crypto_pwhash_str(hash, old.constData(), old.size(), crypto_pwhash_OPSLIMIT_INTERACTIVE,
                                   crypto_pwhash_MEMLIMIT_INTERACTIVE), 0);
        QVERIFY(setStoredPassword(idB_, QString::fromLatin1(hash)));

        // The new credential alone does not open the old hash, nor the old one alone.
        {
            ProtocolClient c;
            Frame refused;
            QVERIFY(login(c, userB_, newCredential, &refused));
            QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
            ProtocolClient d;
            QVERIFY(login(d, userB_, oldCredential, &refused));
            QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
        }

        ProtocolClient b;
        Frame f;
        QVERIFY(b.open(server_.port(), nullptr));
        b.send(Magic::LoginSalt, { {"username", userB_} });
        Frame salt;
        QVERIFY(b.await(Magic::LoginSaltResponse, &salt));
        const QJsonObject pow = salt.payload.value("pow").toObject();
        QJsonObject body{ {"username", userB_}, {"password", newCredential}, {"legacy", oldCredential} };
        if (!pow.isEmpty()) {
            body["pow"] = QString::fromLatin1(synapsys::auth::solvePow(
                QByteArray::fromBase64(pow.value("challenge").toString().toLatin1()), pow.value("bits").toInt()).toBase64());
        }
        b.send(Magic::Login, body);
        QVERIFY(b.await(Magic::LoginResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("legacyCredential").toBool(true), false);
        QVERIFY(storedPassword(idB_).startsWith(QLatin1String("k1:")));

        // From now on the new credential alone, and the old one no more.
        passB_ = newCredential;
        ProtocolClient again;
        QVERIFY(login(again, userB_, passB_, &f));
        QCOMPARE(f.status, quint8(0));
        ProtocolClient stale;
        QVERIFY(login(stale, userB_, oldCredential, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
    }

    void strangersCarryAProofOfWorkWhileLoginsAreCrowded() {
        REQUIRE_SERVER();
        crowdLogins();

        // Without one, refused before the password is looked at.
        QCOMPARE(rawLogin(userA_, passA_), QStringLiteral("POW_REQUIRED"));

        // The salt says how much; solved, the login goes through.
        ProtocolClient a;
        QVERIFY(a.open(server_.port(), nullptr));
        a.send(Magic::LoginSalt, { {"username", userA_} });
        Frame salt;
        QVERIFY(a.await(Magic::LoginSaltResponse, &salt));
        const QJsonObject pow = salt.payload.value("pow").toObject();
        const int bits = pow.value("bits").toInt();
        QVERIFY2(bits >= 16 && bits <= synapsys::auth::kMaxPowBits, qPrintable(QString::number(bits)));
        const QByteArray challenge = QByteArray::fromBase64(pow.value("challenge").toString().toLatin1());

        // A wrong answer is refused, and spends the challenge.
        a.send(Magic::Login, { {"username", userA_}, {"password", passA_}, {"pow", QString::fromLatin1(QByteArray(8, '\0').toBase64())} });
        Frame f;
        QVERIFY(a.await(Magic::LoginResponse, &f));
        if (synapsys::auth::powZeroBits(challenge, QByteArray(8, '\0')) < bits)
            QCOMPARE(f.payload.value("error").toString(), QStringLiteral("POW_REQUIRED"));

        // A right answer to a challenge already spent is no answer either.
        const QByteArray solved = synapsys::auth::solvePow(challenge, bits);
        a.send(Magic::Login, { {"username", userA_}, {"password", passA_}, {"pow", QString::fromLatin1(solved.toBase64())} });
        QVERIFY(a.await(Magic::LoginResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("POW_REQUIRED"));

        ProtocolClient b;
        QVERIFY(login(b, userA_, passA_, &f));
        QCOMPARE(f.status, quint8(0));
    }

    void aKnownDeviceIsNeverAskedForAProofOfWork() {
        REQUIRE_SERVER();
        QVERIFY(!cookieA_.isEmpty());
        crowdLogins();
        QCOMPARE(rawLogin(userA_, passA_, { {"device", cookieA_} }), QStringLiteral("success"));
    }

    // Known to one account, a device is a stranger to every other.
    void aCookieForAnotherAccountOrAForgedOneMakesNoKnownDevice() {
        REQUIRE_SERVER();
        crowdLogins();
        QCOMPARE(rawLogin(userB_, passB_, { {"device", cookieA_} }), QStringLiteral("POW_REQUIRED"));

        QString forged = cookieA_;
        forged[forged.size() - 2] = forged[forged.size() - 2] == QLatin1Char('A') ? QLatin1Char('B') : QLatin1Char('A');
        QCOMPARE(rawLogin(userA_, passA_, { {"device", forged} }), QStringLiteral("POW_REQUIRED"));
    }

    // An operator who thinks a password was learned takes it away (/forcepw):
    // nothing opens it, and the account comes back with a backup code.
    void aRevokedPasswordOpensNothingUntilRecovery() {
        REQUIRE_SERVER();
        QVERIFY(setStoredPassword(idA_, QStringLiteral("revoked")));

        ProtocolClient refused;
        Frame f;
        QVERIFY(login(refused, userA_, passA_, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));

        QVERIFY(!verifiersA_.isEmpty());
        const QString newCredential = randomHexKey();
        ProtocolClient recovering;
        QVERIFY(recovering.open(server_.port(), nullptr));
        recovering.send(Magic::BackupRecovery, { {"accountId", accountA_}, {"verifier", verifiersA_.first()},
                                                 {"newPassword", newCredential}, {"newSalt", synapsys::auth::newLoginSalt()} });
        QVERIFY(recovering.await(Magic::BackupRecoveryResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QVERIFY(storedPassword(idA_).startsWith(QLatin1String("k1:")));

        passA_ = newCredential;
        ProtocolClient back;
        QVERIFY(login(back, userA_, passA_, &f));
        QCOMPARE(f.status, quint8(0));

        // A device known before the password was taken away is a stranger now.
        crowdLogins();
        QCOMPARE(rawLogin(userA_, passA_, { {"device", cookieA_} }), QStringLiteral("POW_REQUIRED"));
    }
};

QTEST_MAIN(TestProtocolLogins)
#include "tst_protocol_logins.moc"
