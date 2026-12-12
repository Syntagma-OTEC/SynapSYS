/**
 * @file tst_protocol_apoptosis.cpp
 * @brief The server key and its passphrase, Apoptosis Codes, and registering the two accounts.
 *
 * One part of the protocol tests, against a real server of its own. See
 * support/ProtocolCase.h for what every part shares.
 */

#include "support/ProtocolCase.h"

#if defined(Q_OS_LINUX)
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#endif

#if defined(Q_OS_LINUX)
/**
 * @class PtyServer
 * @brief The server on a terminal of its own, its console typed into as an operator would.
 *
 * For what only the console's own screen can do: /lock and /erase-server.
 */
class PtyServer {
public:
    ~PtyServer() {
        if (pid_ > 0 && ::waitpid(pid_, nullptr, WNOHANG) == 0) {
            ::kill(pid_, SIGKILL);
            ::waitpid(pid_, nullptr, 0);
        }
        if (fd_ >= 0) ::close(fd_);
    }

    /** @brief Starts @p binary in @p dir on a 120x40 terminal. */
    bool start(const QString& binary, const QString& dir) {
        struct winsize size{};
        size.ws_row = 40;
        size.ws_col = 120;
        const QByteArray program = binary.toLocal8Bit();
        const QByteArray where = dir.toLocal8Bit();
        pid_ = ::forkpty(&fd_, nullptr, nullptr, &size);
        if (pid_ < 0) return false;
        if (pid_ == 0) {
            ::setenv("TERM", "xterm", 1);
            if (::chdir(where.constData()) != 0) ::_exit(127);
            ::execl(program.constData(), program.constData(), static_cast<char*>(nullptr));
            ::_exit(127);
        }
        return true;
    }

    /** @brief Waits until what the terminal shows has @p text in it. */
    bool waitFor(const QByteArray& text, int ms) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < ms) {
            if (seen_.contains(text)) return true;
            if (!read(100)) break;
        }
        return seen_.contains(text);
    }

    /** @brief Types @p keys, a few at a time, as a person would. */
    void type(const QByteArray& keys) {
        for (char c : keys) {
            if (::write(fd_, &c, 1) != 1) return;
            read(5);
        }
    }

    /** @brief Waits for the server to end; true if it did. */
    bool waitExit(int ms) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < ms) {
            read(100);
            if (::waitpid(pid_, nullptr, WNOHANG) == pid_) {
                pid_ = -1;
                return true;
            }
        }
        return false;
    }

    const QByteArray& seen() const { return seen_; }

    /** @brief Sends @p sig, as a service manager or a container stop does. */
    void signal(int sig) const { if (pid_ > 0) ::kill(pid_, sig); }

    /** @brief What the terminal showed, to @p path, for a failure that needs looking at. */
    void dump(const QString& path) const {
        QFile f(path);
        if (f.open(QIODevice::WriteOnly)) f.write(seen_);
    }

private:
    /** @return false once the terminal is gone. */
    bool read(int ms) {
        struct pollfd p{ fd_, POLLIN, 0 };
        if (::poll(&p, 1, ms) <= 0) return true;
        char buffer[4096];
        const ssize_t n = ::read(fd_, buffer, sizeof(buffer));
        if (n <= 0) return false;
        seen_.append(buffer, static_cast<int>(n));
        return true;
    }

    pid_t pid_ = -1;
    int fd_ = -1;
    QByteArray seen_;
};
#endif

/**
 * @class TestProtocolApoptosis
 * @brief The server key and its passphrase, Apoptosis Codes, and registering the two accounts.
 */
class TestProtocolApoptosis : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolApoptosis() : ProtocolCase(Setup::None) {}

private:
    void consoleFiresAndDrops(bool erase, bool stopSignal = false) {
#if !defined(Q_OS_LINUX)
        Q_UNUSED(erase);
        Q_UNUSED(stopSignal);
        QSKIP("the console is driven through a Linux pseudo-terminal");
#else
        if (!usable_) QSKIP(qPrintable(skipReason_));

        // HEADLESS off: without a terminal (the fixture's own start) the server
        // runs headless anyway; on the pseudo-terminal below the console runs.
        ServerFixture fx;
        fx.setExtraEnv({{QStringLiteral("SYNAPSYS_APOPTOSIS"), QStringLiteral("on")},
                        {QStringLiteral("SECOND_APOPTOSIS_DROP"), QStringLiteral("on")},
                        {QStringLiteral("HEADLESS"), QStringLiteral("0")}});
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        if (fx.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");

        // Both databases are there, and the server's name, which /erase-server asks for.
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(fx.workingDirectory() + "/sealed-text-v2"), 20000);
        const int tablesBefore = int(fx.query(QStringLiteral("SHOW TABLES")).size());
        QVERIFY(tablesBefore > 0);
        const QString mongoThere = QStringLiteral(
            "print(db.adminCommand({listDatabases: 1, nameOnly: true}).databases.some(x => x.name === d.getName()))");
        QCOMPARE(fx.mongoEval(mongoThere), QStringLiteral("true"));
        const QString mongoCollections = fx.mongoEval(QStringLiteral("print(d.getCollectionNames().length)"));
        qInfo("before, SECOND_APOPTOSIS_DROP=on: %d MariaDB tables, MongoDB database listed with %s collections",
              tablesBefore, qPrintable(mongoCollections));
        QString serverName;
        {
            ProtocolClient c;
            QVERIFY(c.open(fx.port(), &why));
            serverName = c.serverName();
        }
        QVERIFY(!serverName.isEmpty());

        const QByteArray code = QByteArrayLiteral("a console code for this test");
        QVERIFY(setSecondApoptosis(fx, code));

        // The same server, on a terminal of its own, so the console runs.
        fx.stopKeepingDatabases();
        PtyServer pty;
        QVERIFY(pty.start(fx.binary(), fx.workingDirectory()));
        // The prompt itself, not the line above it that also says "passphrase":
        // the terminal is set up between the two, and what was typed before is dropped.
        QVERIFY2(pty.waitFor("Passphrase:", 30000), pty.seen().right(2000).constData());
        pty.type(fx.passphrase() + '\r');
        const bool listening = pty.waitFor("listening on port", 90000);
        if (!listening && qEnvironmentVariableIsSet("PTY_DUMP")) pty.dump(qEnvironmentVariable("PTY_DUMP") + (erase ? "-erase-start" : "-lock-start"));
        QVERIFY(listening);

        if (erase) {
            // The passphrase, the code, a message for the members, and the server's name.
            pty.type("/erase-server\r");
            const bool asked = pty.waitFor("Erasing the server", 10000);
            if (!asked && qEnvironmentVariableIsSet("PTY_DUMP")) pty.dump(qEnvironmentVariable("PTY_DUMP") + "-erase-start");
            QVERIFY(asked);
            pty.type(fx.passphrase() + '\r');
            pty.type(code + '\r');
            pty.type("closing for good\r");
            pty.type(serverName.toUtf8() + '\r');
        } else {
            pty.type("/lock\r");
            QTest::qWait(500);
            pty.type(code + '\r');
        }

        // A stop signal while the drop is pending runs it at once, before the deadline.
        QElapsedTimer sinceSignal;
        if (stopSignal) {
            QTest::qWait(500);
            sinceSignal.start();
            pty.signal(SIGTERM);
        }

        // Gone within its deadline, the drop included.
        const bool exited = pty.waitExit(40000);
        if (stopSignal) QVERIFY2(sinceSignal.elapsed() < 8000, qPrintable(QString::number(sinceSignal.elapsed())));
        if (qEnvironmentVariableIsSet("PTY_DUMP")) pty.dump(qEnvironmentVariable("PTY_DUMP") + (erase ? "-erase" : "-lock"));
        QVERIFY(exited);
        QVERIFY(!QFile::exists(fx.workingDirectory() + "/server.key"));

        QString queryError;
        const auto tables = fx.query(QStringLiteral("SHOW TABLES"), &queryError);
        const QString mongoAfter = fx.mongoEval(mongoThere);
        qInfo("after %s: %d MariaDB tables, MongoDB database listed: %s, key file there: %s",
              erase ? "/erase-server" : "the code at /lock", int(tables.size()), qPrintable(mongoAfter),
              QFile::exists(fx.workingDirectory() + "/server.key") ? "yes" : "no");
        QVERIFY2(queryError.isEmpty(), qPrintable(queryError));
        QVERIFY2(tables.isEmpty(), qPrintable(QStringLiteral("%1 tables left").arg(tables.size())));
        QCOMPARE(mongoAfter, QStringLiteral("false"));
#endif
    }

private slots:
    // ---- The server key and its passphrase (13a) -------------------------

    void theServerSaysItsCodesAreOffByDefault() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));
        QVERIFY(!client.codesArmed());

        // The data key is in the key file, never in the .env, and only the server can read it.
        const QString key = server_.workingDirectory() + "/server.key";
        QVERIFY(QFileInfo::exists(key));
        QCOMPARE(QFileInfo(key).size(), 112);
        QCOMPARE(QFile::permissions(key) & ~(QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser),
                 QFile::Permissions());
    }

    void theServerSaysWhenItsCodesAreArmed() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture armed;
        armed.setExtraEnv({ {"SYNAPSYS_APOPTOSIS", "on"} });
        QString why;
        QVERIFY2(armed.start(&why), qPrintable(why));

        ProtocolClient client;
        QVERIFY2(client.open(armed.port(), &why), qPrintable(why));
        QVERIFY(client.codesArmed());
        QVERIFY(armed.serverOutput().contains("Apoptosis Codes: armed"));
    }

    void anUnknownSwitchValueStopsTheServer() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture odd;
        odd.setExtraEnv({ {"SYNAPSYS_APOPTOSIS", "maybe"} });
        QString why;
        QVERIFY(!odd.start(&why));
        QVERIFY2(odd.serverOutput().contains("SYNAPSYS_APOPTOSIS must be on or off"), qPrintable(odd.serverOutput()));
    }

    // ---- Apoptosis Codes (13c) --------------------------------------------

    /** @brief The owner of a fixture of its own, signed in with a password it chose; empty on failure. */
    QString bootOwnerOf(ServerFixture& fixture, ProtocolClient& owner) {
        static const QRegularExpression pattern(QStringLiteral("one-time password: ([A-Z2-7-]+)"));
        // The console writes it once it is up, a moment after the port opens.
        QRegularExpressionMatch m = pattern.match(fixture.operatorSecrets());
        for (int i = 0; i < 100 && !m.hasMatch(); ++i) {
            QTest::qWait(100);
            m = pattern.match(fixture.operatorSecrets());
        }
        QString why;
        if (!m.hasMatch() || !owner.open(fixture.port(), &why)) {
            qWarning() << "owner boot: no one-time password or no connection" << why;
            return {};
        }

        const QString salt = loginSaltOf(owner, QStringLiteral("admin"));
        const QString credential = synapsys::auth::loginCredential(m.captured(1), salt, owner.serverIdentityKey());
        owner.send(Magic::Login, { {"username", QStringLiteral("admin")}, {"password", credential} });
        Frame f;
        if (!owner.await(Magic::LoginResponse, &f) || f.status != 0) {
            qWarning() << "owner boot: login refused" << f.payload;
            return {};
        }
        owner.collect(300); owner.forget();

        const QString chosen = sha256Hex(QStringLiteral("owner-of-an-armed-server"));
        owner.send(Magic::Update, { {"current", credential}, {"new", chosen} });
        if (!owner.await(Magic::UpdateResponse, &f) || f.status != 0) {
            qWarning() << "owner boot: password not set" << f.payload;
            return {};
        }
        owner.collect(300); owner.forget();
        return chosen;
    }

    /** @brief Logs in on a new connection to @p port and answers with the login's reply. */
    static bool loginOn(quint16 port, ProtocolClient& c, const QString& name, const QString& credential, Frame* out,
                        const QJsonObject& extra = {}) {
        QString why;
        if (!c.open(port, &why)) return false;
        QJsonObject request{ {"username", name}, {"password", credential} };
        for (auto it = extra.begin(); it != extra.end(); ++it) request.insert(it.key(), it.value());
        c.send(Magic::Login, request);
        return c.await(Magic::LoginResponse, out);
    }

    /** @brief The top-level keys of a login reply. */
    static QStringList keysOf(const Frame& f) {
        QStringList keys = f.payload.keys();
        keys.sort();
        return keys;
    }

    void everyLoginSaysWhereTheCodeStands() {
        REQUIRE_SERVER();

        // A new account whose first sign-in brings the code chosen while it was being made.
        ProtocolClient c;
        QString why;
        QVERIFY2(c.open(server_.port(), &why), qPrintable(why));
        const QString name = QStringLiteral("coded%1").arg(QDateTime::currentMSecsSinceEpoch() % 100000);
        const QString pass = sha256Hex(name + "-password");
        const QString code = sha256Hex(name + "-code");
        c.send(Magic::Register, registration(name, pass, server_.inviteCode(30)));
        Frame f;
        QVERIFY(c.await(Magic::RegisterResponse, &f));
        QCOMPARE(f.status, quint8(0));
        c.close();

        // Without the code: none yet, and still none for a code equal to the password.
        ProtocolClient first;
        QVERIFY(loginOn(server_.port(), first, name, pass, &f, { {"apoptosis", pass} }));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("apoptosis").toObject().value("state").toString(), QStringLiteral("none"));
        QCOMPARE(f.payload.value("localPurge").toInt(-1), 0);
        QCOMPARE(f.payload.value("wipeMark").toString().size(), 32);
        const QString mark = f.payload.value("wipeMark").toString();
        first.close();

        ProtocolClient second;
        QVERIFY(loginOn(server_.port(), second, name, pass, &f, { {"apoptosis", code}, {"apoptosisOwn", true} }));
        QCOMPARE(f.status, quint8(0));
        QJsonObject state = f.payload.value("apoptosis").toObject();
        QCOMPARE(state.value("state").toString(), QStringLiteral("code"));
        QVERIFY(state.value("own").toBool());
        QCOMPARE(f.payload.value("wipeMark").toString(), mark);
        second.collect(300); second.forget();

        // A first code only goes into an empty slot.
        ProtocolClient third;
        QVERIFY(loginOn(server_.port(), third, name, pass, &f, { {"apoptosis", sha256Hex("another")}, {"apoptosisOwn", false} }));
        QVERIFY(f.payload.value("apoptosis").toObject().value("own").toBool());
        third.close();

        // Off on this server: the code is a wrong password, and erases nothing.
        ProtocolClient typed;
        QVERIFY(loginOn(server_.port(), typed, name, code, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
        typed.close();

        // Setting one: the password, never the password as the code, and a sane request.
        second.send(Magic::ApoptosisSet, { {"current", pass}, {"code", pass}, {"own", true} });
        QVERIFY(second.await(Magic::ApoptosisSetResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CODE_IS_PASSWORD"));
        second.send(Magic::ApoptosisSet, { {"current", sha256Hex("not it")}, {"code", sha256Hex("x")}, {"own", true} });
        QVERIFY(second.await(Magic::ApoptosisSetResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("WRONG_PASSWORD"));
        second.send(Magic::ApoptosisSet, { {"current", pass}, {"code", QStringLiteral("short")}, {"own", true} });
        QVERIFY(second.await(Magic::ApoptosisSetResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("MISSING_FIELDS"));

        const QString newer = sha256Hex(name + "-newer");
        second.send(Magic::ApoptosisSet, { {"current", pass}, {"code", newer}, {"own", false} });
        QVERIFY(second.await(Magic::ApoptosisSetResponse, &f));
        QCOMPARE(f.status, quint8(0));
        state = f.payload.value("apoptosis").toObject();
        QCOMPARE(state.value("state").toString(), QStringLiteral("code"));
        QVERIFY(!state.value("own").toBool());

        // Nothing to remove while the slot holds a code; and the password may not become the code.
        second.send(Magic::ApoptosisRemove, { {"current", pass} });
        QVERIFY(second.await(Magic::ApoptosisRemoveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOTHING_TO_REMOVE"));
        second.send(Magic::Update, { {"current", pass}, {"new", newer} });
        QVERIFY(second.await(Magic::UpdateResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("PASSWORD_IS_CODE"));

        // Stored sealed, never as a hash anyone could read.
        const QList<QVariantList> slot = server_.query(QStringLiteral("SELECT apoptosis FROM users WHERE apoptosis IS NOT NULL"));
        QVERIFY(!slot.isEmpty());
        for (const QVariantList& row : slot) QVERIFY2(!row.value(0).toString().contains("argon2"), "a code's hash is stored in the clear");
    }

    void anApoptosisCodeErasesTheAccountOnceAndThenOnlySignsIn() {
        if (!usable_) QSKIP(qPrintable(skipReason_));
        if (server_.mongoCount(server_.messageCollection(), "{}") < 0) QSKIP("mongosh is not available to look");

        // A few database connections are plenty, and leave room for parallel runs of the suite.
        ServerFixture armed;
        armed.setExtraEnv({ {"SYNAPSYS_APOPTOSIS", "on"}, {"DB_POOL_SIZE", "4"} });
        QString why;
        QVERIFY2(armed.start(&why), qPrintable(why));

        // An owner, a channel, and a member with things to erase.
        ProtocolClient owner;
        const QString ownerPass = bootOwnerOf(armed, owner);
        QVERIFY2(!ownerPass.isEmpty(), qPrintable(armed.serverOutput()));
        QJsonArray ops;
        ops.append(QJsonObject{ {"type", "create_category"}, {"name", "Here"}, {"client_id", "temp-cat-1"} });
        ops.append(QJsonObject{ {"type", "create_channel"}, {"name", "talk"}, {"client_id", "temp-ch-1"},
                                {"category_id", "temp-cat-1"} });
        owner.send(Magic::ChannelUpdate, { {"ops", ops} });
        Frame f;
        QVERIFY(owner.await(Magic::ChannelResponse, &f));
        const QString channel = f.payload.value("mappings").toObject().value("temp-ch-1").toString();
        QVERIFY2(!channel.isEmpty(), QJsonDocument(f.payload).toJson(QJsonDocument::Compact).constData());

        ProtocolClient reg;
        QVERIFY2(reg.open(armed.port(), &why), qPrintable(why));
        const QString name = QStringLiteral("member");
        const QString pass = sha256Hex("member-password");
        const QString code = sha256Hex("member-code");
        reg.send(Magic::Register, registration(name, pass, armed.inviteCode(0)));
        QVERIFY(reg.await(Magic::RegisterResponse, &f));
        QCOMPARE(f.status, quint8(0));
        const QString memberId = f.payload.value("user").toObject().value("userId").toString();
        reg.close();

        ProtocolClient member;
        QVERIFY(loginOn(armed.port(), member, name, pass, &f, { {"apoptosis", code}, {"apoptosisOwn", true} }));
        QCOMPARE(f.payload.value("apoptosis").toObject().value("state").toString(), QStringLiteral("code"));
        QCOMPARE(f.payload.value("erased").toInt(-1), 0);
        const QString markBefore = f.payload.value("wipeMark").toString();
        const QStringList passwordKeys = keysOf(f);
        member.collect(400); member.forget();

        for (int i = 0; i < 2; ++i)
            member.send(Magic::ChatSend, { {"content", QStringLiteral("mine %1").arg(i)}, {"channelId", channel} });
        owner.send(Magic::ChatSend, { {"content", QStringLiteral("the owner's")}, {"channelId", channel} });
        // Keys go up from a named device (protocol 54): the account's first one here.
        member.send(Magic::DeviceHello, helloBody(member, member.loggedInUserId, newTestDeviceId()));
        member.send(Magic::DmKeyUpload, { {"publicKey", randomHexKey()}, {"signPublicKey", randomB64Key(crypto_sign_PUBLICKEYBYTES)} });
        member.send(Magic::Update, { {"displayName", QStringLiteral("Someone Here")} });
        QVERIFY(member.await(Magic::UpdateResponse, &f));
        const QString byMember = QStringLiteral("{user_id: NumberLong('%1')}").arg(memberId);
        QTRY_COMPARE_WITH_TIMEOUT(armed.mongoCount(armed.messageCollection(), byMember), qint64(2), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(armed.mongoCount(armed.messageCollection(), "{}") >= 3, 5000);
        const qint64 everything = armed.mongoCount(armed.messageCollection(), "{}");

        const QString row = QStringLiteral("SELECT dm_public_key IS NULL, display_name IS NULL FROM users WHERE user_id = %1").arg(memberId);
        QList<QVariantList> before = armed.query(row);
        QCOMPARE(before.size(), 1);
        QCOMPARE(before[0][0].toInt(), 0);
        QCOMPARE(before[0][1].toInt(), 0);

        // The code, typed where the password goes: an ordinary login, the account empty behind it.
        ProtocolClient forced;
        QVERIFY(loginOn(armed.port(), forced, name, code, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("localPurge").toInt(-1), 1);
        QCOMPARE(f.payload.value("erased").toInt(-1), 1);
        QVERIFY(f.payload.value("wipeMark").toString() != markBefore);
        const QString markAfter = f.payload.value("wipeMark").toString();
        // Told what it would have been told before: whoever made someone type it learns nothing here.
        QCOMPARE(f.payload.value("apoptosis").toObject().value("state").toString(), QStringLiteral("code"));
        QCOMPARE(keysOf(f), passwordKeys);
        QVERIFY(f.payload.value("user").toObject().value("displayName").toString().isEmpty());

        // Its other session went, as a revoked one does.
        bool ended = !member.connected();
        for (const Frame& frame : member.collect(1500))
            if (frame.payload.value("error").toString() == QLatin1String("SESSION_REVOKED")
                || frame.payload.value("reason").toString() == QLatin1String("SESSION_REVOKED")) ended = true;
        ended = ended || !member.connected();
        QVERIFY2(ended, "the account's other session outlived the code");

        // What it wrote is gone outright; what others wrote stays. The answer
        // comes before the erase, which then runs: so waited for.
        QTRY_COMPARE_WITH_TIMEOUT(armed.mongoCount(armed.messageCollection(), byMember), qint64(0), 15000);
        QCOMPARE(armed.mongoCount(armed.messageCollection(), "{}"), everything - 2);
        QList<QVariantList> after;
        for (int i = 0; i < 150; ++i) {
            after = armed.query(row);
            if (after.size() == 1 && after[0][0].toInt() == 1 && after[0][1].toInt() == 1) break;
            QTest::qWait(100);
        }
        QCOMPARE(after.size(), 1);
        QCOMPARE(after[0][0].toInt(), 1);
        QCOMPARE(after[0][1].toInt(), 1);
        forced.close();

        // Now it only signs in.
        ProtocolClient again;
        QVERIFY(loginOn(armed.port(), again, name, code, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("localPurge").toInt(-1), 0);
        QCOMPARE(f.payload.value("erased").toInt(-1), 1);
        QCOMPARE(f.payload.value("wipeMark").toString(), markAfter);
        again.close();

        // The password sees the extra sign-in, and may remove it.
        ProtocolClient holder;
        QVERIFY(loginOn(armed.port(), holder, name, pass, &f));
        QCOMPARE(f.payload.value("localPurge").toInt(-1), 0);
        QJsonObject state = f.payload.value("apoptosis").toObject();
        QCOMPARE(state.value("state").toString(), QStringLiteral("extra"));
        QVERIFY(state.value("usedMs").toString().toLongLong() > 0);
        QCOMPARE(f.payload.value("erased").toInt(-1), 1);
        holder.collect(300); holder.forget();
        holder.send(Magic::ApoptosisRemove, { {"current", code} });
        QVERIFY(holder.await(Magic::ApoptosisRemoveResponse, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("WRONG_PASSWORD"));
        holder.send(Magic::ApoptosisRemove, { {"current", pass} });
        QVERIFY(holder.await(Magic::ApoptosisRemoveResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("apoptosis").toObject().value("state").toString(), QStringLiteral("none"));
        holder.close();

        ProtocolClient gone;
        QVERIFY(loginOn(armed.port(), gone, name, code, &f));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("CREDENTIALS"));
        gone.close();

        // The owner's own code erases only the owner's own data: the server stays the owner's.
        const QString ownerCode = sha256Hex("owner-code");
        owner.collect(300); owner.forget();
        owner.send(Magic::ApoptosisSet, { {"current", ownerPass}, {"code", ownerCode}, {"own", true} });
        QVERIFY(owner.await(Magic::ApoptosisSetResponse, &f));
        QCOMPARE(f.status, quint8(0));
        ProtocolClient ownerForced;
        QVERIFY(loginOn(armed.port(), ownerForced, QStringLiteral("admin"), ownerCode, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("localPurge").toInt(-1), 1);
        QCOMPARE(f.payload.value("user").toObject().value("role").toString(), QStringLiteral("Owner"));
        QCOMPARE(f.payload.value("permissions").toString(), QString::number(synapsys::model::kAllPermissions));
        QTRY_COMPARE_WITH_TIMEOUT(armed.mongoCount(armed.messageCollection(), "{}"), everything - 3, 15000);
        QVERIFY(armed.serverStillRunning());
    }

    void anArmedLoginTakesAsLongWithACodeAsWithout() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture armed;
        armed.setExtraEnv({ {"SYNAPSYS_APOPTOSIS", "on"}, {"DB_POOL_SIZE", "4"} });
        QString why;
        QVERIFY2(armed.start(&why), qPrintable(why));

        // Two accounts, one with a code and one without.
        auto make = [&](const QString& name, int invite, const QString& code) {
            ProtocolClient c;
            if (!c.open(armed.port(), &why)) return false;
            c.send(Magic::Register, registration(name, sha256Hex(name), armed.inviteCode(invite)));
            Frame f;
            if (!c.await(Magic::RegisterResponse, &f) || f.status != 0) return false;
            c.close();
            ProtocolClient first;
            const QJsonObject extra = code.isEmpty() ? QJsonObject() : QJsonObject{ {"apoptosis", code} };
            return loginOn(armed.port(), first, name, sha256Hex(name), &f, extra) && f.status == 0;
        };
        QVERIFY(make(QStringLiteral("withcode"), 1, sha256Hex("withcode-code")));
        QVERIFY(make(QStringLiteral("without"), 2, QString()));

        // A wrong password, timed: the same work either way, so nothing tells the two apart.
        // With an old credential beside it, as a device sends while an account may still
        // keep one from before protocol 53: that is the expensive request, one Argon2 for
        // the password and one for the code, whatever the account keeps.
        auto timed = [&](const QString& name) {
            qint64 best = std::numeric_limits<qint64>::max();
            for (int i = 0; i < 2; ++i) {
                ProtocolClient c;
                Frame f;
                QElapsedTimer t;
                if (!c.open(armed.port(), &why)) return qint64(-1);
                t.start();
                c.send(Magic::Login, { {"username", name}, {"password", sha256Hex("wrong")}, {"legacy", sha256Hex("wrong-old")} });
                if (!c.await(Magic::LoginResponse, &f) || f.payload.value("error").toString() != QLatin1String("CREDENTIALS"))
                    return qint64(-1);
                best = std::min(best, t.elapsed());
            }
            return best;
        };
        const qint64 with = timed(QStringLiteral("withcode"));
        const qint64 without = timed(QStringLiteral("without"));
        qInfo("an armed wrong login: %lld ms with a code, %lld ms without", static_cast<long long>(with),
              static_cast<long long>(without));
        QVERIFY(with > 0 && without > 0);
        const double ratio = double(with) / double(without);
        QVERIFY2(ratio > 0.6 && ratio < 1.6, qPrintable(QStringLiteral("ratio %1").arg(ratio)));
    }

    void aWrongPassphraseKeepsTheServerShut() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        const QByteArray right = fx.passphrase();

        fx.setPassphrase(right + "x");
        QVERIFY(!fx.restart(&why));
        QVERIFY2(fx.serverOutput().contains("Wrong passphrase"), qPrintable(fx.serverOutput()));
        // Nothing listened: the passphrase is checked before the port is opened.
        QVERIFY(!fx.serverOutput().contains("Server listening"));

        fx.setPassphrase(QByteArray());
        QVERIFY(!fx.restart(&why));

        fx.setPassphrase(right);
        QVERIFY2(fx.restart(&why), qPrintable(why));
    }

    /** @brief Sets Second Apoptosis as the console's /second-apoptosis does: its Argon2id hash beside the key file. */
    static bool setSecondApoptosis(const ServerFixture& fx, const QByteArray& code) {
        char hash[crypto_pwhash_STRBYTES] = {};
        if (crypto_pwhash_str(hash, code.constData(), static_cast<unsigned long long>(code.size()),
                              crypto_pwhash_OPSLIMIT_INTERACTIVE, crypto_pwhash_MEMLIMIT_INTERACTIVE) != 0)
            return false;
        QFile f(fx.workingDirectory() + "/second-apoptosis");
        if (!f.open(QIODevice::WriteOnly)) return false;
        f.write(hash);
        f.close();
        return f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    }

    void secondApoptosisAtTheStartPromptDestroysTheKey() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        fx.setExtraEnv({{QStringLiteral("SYNAPSYS_APOPTOSIS"), QStringLiteral("on")}});
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));

        const QByteArray code = QByteArrayLiteral("a console code for this test");
        QVERIFY(setSecondApoptosis(fx, code));
        const QString keyFile = fx.workingDirectory() + "/server.key";
        QVERIFY(QFile::exists(keyFile));

        // Typed at the start prompt: the start ends as a last wrong passphrase
        // ends it, and the key file and the code are gone.
        fx.setPassphrase(code);
        QVERIFY(!fx.restart(&why));
        QVERIFY2(fx.serverOutput().contains("Wrong passphrase"), qPrintable(fx.serverOutput()));
        QVERIFY(!fx.serverOutput().contains("Server listening"));
        QVERIFY(!QFile::exists(keyFile));
        QVERIFY(!QFile::exists(fx.workingDirectory() + "/second-apoptosis"));

        // The next start makes a new key, under which the accounts do not
        // open: it refuses, and leaves no key file to hide that next time.
        fx.setPassphrase(QByteArrayLiteral("a brand new passphrase"));
        QVERIFY(!fx.restart(&why));
        QVERIFY2(fx.serverOutput().contains("sealed under a server key this server does not have"),
                 qPrintable(fx.serverOutput()));
        QVERIFY(!fx.serverOutput().contains("Server listening"));
        QVERIFY(!QFile::exists(keyFile));
    }

    void secondApoptosisDoesNothingWhileOff() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        const QByteArray right = fx.passphrase();

        const QByteArray code = QByteArrayLiteral("a console code for this test");
        QVERIFY(setSecondApoptosis(fx, code));

        // Off, the code is only a wrong passphrase.
        fx.setPassphrase(code);
        QVERIFY(!fx.restart(&why));
        QVERIFY2(fx.serverOutput().contains("Wrong passphrase"), qPrintable(fx.serverOutput()));
        QVERIFY(QFile::exists(fx.workingDirectory() + "/server.key"));

        fx.setPassphrase(right);
        QVERIFY2(fx.restart(&why), qPrintable(why));
    }

    void aPassphraseThatIsAlsoTheCodeStillOpensTheKey() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        fx.setExtraEnv({{QStringLiteral("SYNAPSYS_APOPTOSIS"), QStringLiteral("on")}});
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));

        // The console refuses this pairing; a hash file written by hand must not destroy the key either.
        QVERIFY(setSecondApoptosis(fx, fx.passphrase()));
        QVERIFY2(fx.restart(&why), qPrintable(why));
        QVERIFY(QFile::exists(fx.workingDirectory() + "/server.key"));
        QVERIFY(QFile::exists(fx.workingDirectory() + "/second-apoptosis"));
    }

    void secondApoptosisAtTheStartPromptAlsoDropsBothDatabases() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        fx.setExtraEnv({{QStringLiteral("SYNAPSYS_APOPTOSIS"), QStringLiteral("on")},
                        {QStringLiteral("SECOND_APOPTOSIS_DROP"), QStringLiteral("on")}});
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        if (fx.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");

        // The first start has finished setting up both databases before anything fires.
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(fx.workingDirectory() + "/sealed-text-v2"), 20000);
        QVERIFY(!fx.query(QStringLiteral("SHOW TABLES")).isEmpty());
        const QString mongoThere = QStringLiteral(
            "print(db.adminCommand({listDatabases: 1, nameOnly: true}).databases.some(x => x.name === d.getName()))");
        QCOMPARE(fx.mongoEval(mongoThere), QStringLiteral("true"));

        // Typed at the start prompt: the key, then both databases, and nothing on
        // screen but what a last wrong passphrase says.
        const QByteArray code = QByteArrayLiteral("a console code for this test");
        QVERIFY(setSecondApoptosis(fx, code));
        fx.setPassphrase(code);
        QVERIFY(!fx.restart(&why));
        QVERIFY2(fx.serverOutput().contains("Wrong passphrase"), qPrintable(fx.serverOutput()));
        QVERIFY2(!fx.serverOutput().contains("dropped", Qt::CaseInsensitive), qPrintable(fx.serverOutput()));
        QVERIFY(!QFile::exists(fx.workingDirectory() + "/server.key"));

        QString queryError;
        QVERIFY(fx.query(QStringLiteral("SHOW TABLES"), &queryError).isEmpty());
        QVERIFY2(queryError.isEmpty(), qPrintable(queryError));
        QCOMPARE(fx.mongoEval(mongoThere), QStringLiteral("false"));

        // The schema is kept, so the next start comes up as a new server.
        fx.setPassphrase(QByteArrayLiteral("a brand new passphrase"));
        QVERIFY2(fx.restart(&why), qPrintable(why));
        QVERIFY(!fx.query(QStringLiteral("SHOW TABLES")).isEmpty());
    }

    // What the console itself does, typed on its own screen: the lock screen,
    // where the code is duress and nothing is said, and /erase-server, where
    // the operator means it. Both destroy the key, and with the drop on, both
    // databases go before the server is gone.
    void secondApoptosisAtTheConsoleLockDropsBothDatabases() { consoleFiresAndDrops(false); }
    void eraseServerAtTheConsoleDropsBothDatabases() { consoleFiresAndDrops(true); }
    void aStopSignalDuringAPendingDropRunsItAtOnce() { consoleFiresAndDrops(false, true); }

    void aStopSignalTellsEveryoneAndStopsInOrder() {
        if (!usable_) QSKIP(qPrintable(skipReason_));
        ServerFixture fx;
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        ProtocolClient c;
        QVERIFY(c.open(fx.port(), &why));

        // SIGTERM through the fixture's stop: the members told, then the ordinary shutdown, not a kill.
        fx.stopKeepingDatabases();
        Frame f;
        QVERIFY(c.await(Magic::SystemMessage, &f, 3000));
        QVERIFY(f.payload.value("message").toString().startsWith(QStringLiteral("Server is shutting down")));
        QVERIFY2(fx.serverOutput().contains(QStringLiteral("Server stopped.")), qPrintable(fx.serverOutput().right(2000)));
    }

    void anUnknownDropValueStopsTheServer() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture odd;
        odd.setExtraEnv({ {"SECOND_APOPTOSIS_DROP", "maybe"} });
        QString why;
        QVERIFY(!odd.start(&why));
        QVERIFY2(odd.serverOutput().contains("SECOND_APOPTOSIS_DROP must be on or off"), qPrintable(odd.serverOutput()));
    }

    void secondApoptosisNeedsAPrivateFile() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));

        QVERIFY(setSecondApoptosis(fx, QByteArrayLiteral("a console code for this test")));
        QVERIFY(QFile::setPermissions(fx.workingDirectory() + "/second-apoptosis",
                                      QFile::ReadOwner | QFile::WriteOwner | QFile::ReadOther));
        QVERIFY(!fx.restart(&why));
        QVERIFY2(fx.serverOutput().contains("readable by other users"), qPrintable(fx.serverOutput()));
    }

    void aDataKeyInTheEnvMovesIntoTheKeyFile() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        fx.useLegacyDataKey();
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));

        // The key went into the key file and its line out of the .env.
        QFile env(fx.workingDirectory() + "/.env");
        QVERIFY(env.open(QIODevice::ReadOnly));
        const QByteArray envText = env.readAll();
        QVERIFY(!envText.contains("DATA_KEY_B64"));
        QVERIFY(envText.contains("USR_DB_NAME"));
        QVERIFY(QFileInfo::exists(fx.workingDirectory() + "/server.key"));
        QVERIFY(fx.serverOutput().contains("taken out of the .env"));

        // A name sealed under the moved key still opens after a restart under the key file.
        const QString name = QStringLiteral("moved%1").arg(QRandomGenerator::global()->bounded(100000));
        const QString pass = sha256Hex(QStringLiteral("moved key passphrase"));
        {
            ProtocolClient client;
            QVERIFY2(client.open(fx.port(), &why), qPrintable(why));
            QJsonObject request = registration(name, pass, fx.inviteCode(0));
            request["recoveryKey"] = QString::fromLatin1(QByteArray(32, '\x07').toHex());
            client.send(Magic::Register, request);
            Frame f;
            QVERIFY(client.await(Magic::RegisterResponse, &f));
            QCOMPARE(f.status, quint8(0));
        }

        QVERIFY2(fx.restart(&why), qPrintable(why));

        ProtocolClient client;
        QVERIFY2(client.open(fx.port(), &why), qPrintable(why));
        client.send(Magic::Login, { {"username", name}, {"password", pass} });
        Frame f;
        QVERIFY(client.await(Magic::LoginResponse, &f));
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("user").toObject().value("username").toString(), name);
    }

    void storedTextFromBeforeIsSealedAtStart() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        if (fx.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");
        // The first start has finished its own sealing before anything is changed under it.
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(fx.workingDirectory() + "/sealed-text-v2"), 20000);

        // As a server before 13a-2 left them: plain strings, a nested one, a list item's history.
        const QString coll = fx.messageCollection();
        QCOMPARE(fx.mongoEval(QStringLiteral(
            "d.getCollection('%1').insertOne({_id: NumberLong('900001'), content: 'old plain words', "
            "invocation: {user: NumberLong('7'), kind: 'command', name: 'roll', args: 'd20 twice'}, deleted: false});"
            "d.getCollection('%1').insertOne({_id: NumberLong('900002'), content: '', deleted: true});"
            "d.list_items.insertOne({_id: NumberLong('900003'), title: 'Buy milk', column: 'todo', "
            "activity: [{kind: 'move', from: 'Todo', to: 'Done', by: NumberLong('7')}, {kind: 'check', by: NumberLong('7')}]});"
            "d.meta.deleteMany({_id: /^sealed-text-v2/}); print('ok')").arg(coll)), QStringLiteral("ok"));
        // And without the server's own note that it is done, as before the update. A server
        // from then had no document seals either: without their note, its documents are sealed as they stand.
        QVERIFY(QFile::remove(fx.workingDirectory() + "/sealed-text-v2"));
        QVERIFY(QFile::remove(fx.workingDirectory() + "/integrity-docs-v1"));

        QVERIFY2(fx.restart(&why), qPrintable(why));
        // The port opens before the sealing runs, so wait for it to say it is done.
        QTRY_VERIFY_WITH_TIMEOUT(fx.mongoCount("meta", "{_id: 'sealed-text-v2'}") == 1, 20000);
        QVERIFY2(fx.serverOutput().contains("Stored text sealed to its documents"), qPrintable(fx.serverOutput()));

        const auto count = [&](const QString& c, const QString& filter) { return fx.mongoCount(c, filter); };
        QCOMPARE(count(coll, "{_id: NumberLong('900001'), content: {$type: 'binData'}, "
                             "'invocation.name': {$type: 'binData'}, 'invocation.args': {$type: 'binData'}, "
                             "'invocation.kind': 'command'}"), qint64(1));
        QCOMPARE(count(coll, "{_id: NumberLong('900002'), content: ''}"), qint64(1));
        QCOMPARE(count("list_items", "{_id: NumberLong('900003'), title: {$type: 'binData'}, column: 'todo', "
                                     "'activity.0.from': {$type: 'binData'}, 'activity.0.to': {$type: 'binData'}, "
                                     "'activity.0.kind': 'move', 'activity.1.kind': 'check'}"), qint64(1));

        // Nothing of the words is left in what is stored.
        QCOMPARE(fx.mongoEval(QStringLiteral(
            "print(JSON.stringify(d.getCollection('%1').find({}).toArray()).includes('old plain') "
            "|| JSON.stringify(d.list_items.find({}).toArray()).includes('Buy milk'))").arg(coll)), QStringLiteral("false"));

        // Sealed straight into the format bound to each document.
        QCOMPARE(fx.mongoEval(QStringLiteral(
            "const m = d.getCollection('%1').findOne({_id: NumberLong('900001')}); "
            "const l = d.list_items.findOne({_id: NumberLong('900003')}); "
            "print([m.content.buffer[0], m.invocation.args.buffer[0], l.title.buffer[0], l.activity[0].from.buffer[0]].join(','))")
            .arg(coll)), QStringLiteral("2,2,2,2"));
    }

    void aFieldLeftUnsealedIsDoneAgainAtTheNextStart() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        if (fx.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");
        // The first start has finished its own sealing before anything is changed under it.
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(fx.workingDirectory() + "/sealed-text-v2"), 20000);

        // As a start killed between sealing a field and noticing a value it missed: the field
        // is marked done, a plain value is still in it, and the whole is not marked done.
        const QString coll = fx.messageCollection();
        QCOMPARE(fx.mongoEval(QStringLiteral(
            "d.getCollection('%1').insertOne({_id: NumberLong('900011'), content: 'missed words', deleted: false});"
            "d.meta.deleteMany({_id: /^sealed-text-v2/});"
            "d.meta.insertOne({_id: 'sealed-text-v2:%1.content'}); print('ok')").arg(coll)), QStringLiteral("ok"));
        QVERIFY(QFile::remove(fx.workingDirectory() + "/sealed-text-v2"));
        // From before document seals too, so what was planted counts as the server's own.
        QVERIFY(QFile::remove(fx.workingDirectory() + "/integrity-docs-v1"));

        QVERIFY2(fx.restart(&why), qPrintable(why));
        QTRY_VERIFY_WITH_TIMEOUT(fx.serverOutput().contains("not sealed to their documents yet"), 20000);
        QCOMPARE(fx.mongoCount("meta", "{_id: 'sealed-text-v2'}"), qint64(0));
        QCOMPARE(fx.mongoCount("meta", QStringLiteral("{_id: 'sealed-text-v2:%1.content'}").arg(coll)), qint64(0));

        // The next start does that field again, and only then is the whole done.
        QVERIFY2(fx.restart(&why), qPrintable(why));
        QTRY_VERIFY_WITH_TIMEOUT(fx.mongoCount("meta", "{_id: 'sealed-text-v2'}") == 1, 20000);
        QCOMPARE(fx.mongoEval(QStringLiteral(
            "print(d.getCollection('%1').findOne({_id: NumberLong('900011')}).content.buffer[0])").arg(coll)),
                 QStringLiteral("2"));
        QVERIFY(QFile::exists(fx.workingDirectory() + "/sealed-text-v2"));
    }

    void aDeletedMarkerDoesNotGetPlainTextSealed() {
        if (!usable_) QSKIP(qPrintable(skipReason_));

        ServerFixture fx;
        QString why;
        QVERIFY2(fx.start(&why), qPrintable(why));
        if (fx.mongoEval("print(1)") != "1") QSKIP("mongosh is not available to look");
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(fx.workingDirectory() + "/sealed-text-v2"), 20000);

        // Someone with the database but not the server's files: the marker deleted, and
        // plain words written where sealed ones belong, hoping the next start seals them.
        const QString coll = fx.messageCollection();
        QCOMPARE(fx.mongoEval(QStringLiteral(
            "d.meta.deleteMany({_id: /^sealed-text-v2/});"
            "d.getCollection('%1').insertOne({_id: NumberLong('900021'), content: 'forged words', deleted: false});"
            "print('ok')").arg(coll)), QStringLiteral("ok"));

        QVERIFY2(fx.restart(&why), qPrintable(why));
        QTRY_VERIFY_WITH_TIMEOUT(fx.serverOutput().contains("changed from outside the server"), 20000);
        QVERIFY(!fx.serverOutput().contains("Stored text sealed to its documents"));
        QCOMPARE(fx.mongoCount(coll, "{_id: NumberLong('900021'), content: 'forged words'}"), qint64(1));
        QCOMPARE(fx.mongoCount("meta", "{_id: 'sealed-text-v2'}"), qint64(1));
    }

    void registerCreatesAnAccount() { ProtocolCase::registerCreatesAnAccount(); }

    void registerRefusesADuplicateUsername() {
        REQUIRE_SERVER();
        QVERIFY2(!userA_.isEmpty() && !accountA_.isEmpty(), "registration case must run first");

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        client.send(Magic::Register, registration(userA_, passA_, server_.inviteCode(1)));

        Frame f;
        QVERIFY(client.await(Magic::RegisterResponse, &f));
        QVERIFY(f.status != 0);
    }

    void registerRefusesAReusedInviteCode() {
        REQUIRE_SERVER();

        ProtocolClient client;
        QString error;
        QVERIFY2(client.open(server_.port(), &error), qPrintable(error));

        // Code 0 was consumed by the successful registration above.
        client.send(Magic::Register, registration(QStringLiteral("reuse%1").arg(QDateTime::currentMSecsSinceEpoch()),
                                                 sha256Hex("whatever"), server_.inviteCode(0)));

        Frame f;
        QVERIFY(client.await(Magic::RegisterResponse, &f));
        QVERIFY(f.status != 0);
    }

    void registerCreatesTheSecondAccount() { ProtocolCase::registerCreatesTheSecondAccount(); }
};

QTEST_MAIN(TestProtocolApoptosis)
#include "tst_protocol_apoptosis.moc"
