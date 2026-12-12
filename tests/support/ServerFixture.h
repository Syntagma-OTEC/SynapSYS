/**
 * @file ServerFixture.h
 * @brief Starts a real server, on its own databases, for one test run.
 *
 * The protocol test is about what the server actually replies, so there has to
 * be a server. It is a real build of it, started here, against databases
 * created for this run and dropped afterwards - which is what makes the
 * destructive cases testable at all. A test that bans an account or deletes it
 * cannot share a database with anything anyone cares about, and cannot be run
 * twice against the same one.
 *
 * Everything is discovered rather than configured: point SYNAPSYS_SERVER_BIN at
 * a built server, or leave it and the sibling repository is tried. Database
 * credentials come from the .env next to that binary, so nothing secret is
 * written down here.
 *
 * When any of that is missing the fixture reports why and the test skips. A
 * checkout without a built server still passes its suite.
 */

#pragma once

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QRegularExpression>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>

namespace synapsys::test {

    class ServerFixture {
    public:
        /** @brief How many invite codes are minted before the server starts. */
        static constexpr int kInviteCodes = 32;

        ~ServerFixture() { stop(); }

        /**
         * @brief Settings added to the server's .env, over its own. Call before start().
         * @param env Names and values.
         */
        void setExtraEnv(const QHash<QString, QString>& env) { extraEnv_ = env; }

        /**
         * @brief Starts it as a server from before the key file: a DATA_KEY_B64 in its .env. Call before start().
         *
         * The server moves that key into its key file under the passphrase,
         * and takes the line out of the .env, on its first start.
         */
        void useLegacyDataKey() { legacyDataKey_ = true; }

        /**
         * @brief The passphrase given on the next start or restart, as the first line of standard input.
         *
         * A fresh random one is chosen for every fixture; a test sets another
         * to see a wrong one turned away.
         */
        void setPassphrase(const QByteArray& passphrase) { passphrase_ = passphrase; }

        /** @return The passphrase the server's key file opens with, as chosen at the first start. */
        QByteArray passphrase() const { return passphrase_; }

        /** @return The server's working directory: its .env, key file and log. */
        QString workingDirectory() const { return workDir_.path(); }

        /**
         * @brief Brings up databases and a server.
         * @param skipReason Set to a human-readable reason when this returns false.
         * @return false if the test cannot run here, which is not a failure.
         */
        bool start(QString* skipReason) {
            if (!locateBinary(skipReason))      return false;
            if (!readServerEnv(skipReason))     return false;
            if (!createDatabase(skipReason))    return false;
            if (!writeWorkingDir(skipReason))   return false;
            if (!launch(skipReason))            return false;
            return true;
        }

        void stop() {
            stopKeepingDatabases();
            dropDatabase();
        }

        /** @brief Stops the server and keeps both databases, for a case that starts it again its own way. */
        void stopKeepingDatabases() {
            if (process_.state() == QProcess::NotRunning) return;
            process_.terminate();
            if (!process_.waitForFinished(5000)) process_.kill();
            process_.waitForFinished(2000);
        }

        /**
         * @brief Restarts the server as the first start after an update would: every row is sealed again.
         *
         * For a case that sets up data as an older server left it, written
         * straight to the database: without this the rows it wrote carry no
         * seal and the server ignores them (RowSeal.h).
         */
        bool restartSealingRows(QString* why) { return restartWithout(QStringLiteral("integrity-rows-v1"), why); }

        /** @brief Stops the server, removes @p file from its working directory, and starts it again. */
        bool restartWithout(const QString& file, QString* why) {
            stopKeepingDatabases();
            QFile::remove(workDir_.path() + QLatin1Char('/') + file);
            return launch(why);
        }

        /** @return The server binary these cases run. */
        QString binary() const { return binary_; }

        /** @brief Stops the server and starts it again on the same databases; false with @p why if it fails. */
        bool restart(QString* why) {
            stopKeepingDatabases();
            return launch(why);
        }

        quint16 port() const { return port_; }

        /** @brief One of the codes minted before startup. Each is single use. */
        QString inviteCode(int index) const {
            return index >= 0 && index < invites_.size() ? invites_.at(index) : QString();
        }

        /**
         * @brief What the server, running without a terminal, wrote for its operator only.
         * @return The contents of console-secrets.txt in its working directory, or empty.
         */
        QString operatorSecrets() const {
            QFile f(workDir_.path() + "/console-secrets.txt");
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        }

        /**
         * @brief operatorSecrets() once it holds @p pattern, waited for up to @p timeoutMs: the server says it listens
         *        before it writes the owner's one-time password there, so a start can see the line and not the file yet
         *        (17g-7, limits 10.2).
         * @return The contents as last read (without the pattern when it never came, or the server stopped).
         */
        QString awaitOperatorSecrets(const QRegularExpression& pattern, int timeoutMs = 20000) const {
            QElapsedTimer clock;
            clock.start();
            QString secrets = operatorSecrets();
            while (!pattern.match(secrets).hasMatch() && clock.elapsed() < timeoutMs && process_.state() == QProcess::Running) {
                QThread::msleep(50);
                secrets = operatorSecrets();
            }
            return secrets;
        }

        /** @return The file mode of console-secrets.txt, or 0 when there is none. */
        QFile::Permissions operatorSecretsPermissions() const {
            return QFile::permissions(workDir_.path() + "/console-secrets.txt");
        }

        /** @brief Whether a server process ran: when start() failed all the same, the server is broken, not missing. */
        bool launched() const { return launched_; }

        /** @brief Everything the server printed, for diagnosing a failure. */
        QString serverOutput() {
            QFile f(logPath());
            if (!f.open(QIODevice::ReadOnly)) return QStringLiteral("(no server log)");
            return QString::fromUtf8(f.readAll());
        }

        bool serverStillRunning() { return process_.state() == QProcess::Running; }

        /**
         * @brief Counts documents in one of this run's MongoDB collections.
         * @param collection The collection, e.g. messageCollection() or "attachments".
         * @param filter A mongosh filter expression, e.g. {channelId: "123"}.
         * @return The count, or -1 if mongosh could not be run.
         */
        qint64 mongoCount(const QString& collection, const QString& filter) {
            QProcess mongo;
            mongo.start("mongosh", { env_.value("MSG_DB_HOST", "mongodb://localhost:27017"), "--quiet", "--eval",
                                      QStringLiteral("print(db.getSiblingDB('%1').getCollection('%2').countDocuments(%3))")
                                          .arg(mongoName_, collection, filter) });
            if (!mongo.waitForFinished(30000) || mongo.exitCode() != 0) return -1;
            bool ok = false;
            const qint64 n = QString::fromUtf8(mongo.readAllStandardOutput()).trimmed().toLongLong(&ok);
            return ok ? n : -1;
        }

        /**
         * @brief Runs a mongosh script against this run's MongoDB database, as `d`.
         * @param script What to run; what it prints is returned.
         * @return Its output, trimmed, or a null string if mongosh could not be run.
         */
        QString mongoEval(const QString& script) {
            QProcess mongo;
            mongo.start("mongosh", { env_.value("MSG_DB_HOST", "mongodb://localhost:27017"), "--quiet", "--eval",
                                      QStringLiteral("const d = db.getSiblingDB('%1'); %2").arg(mongoName_, script) });
            // mongosh is slow to start while several runs share the machine.
            if (!mongo.waitForFinished(30000) || mongo.exitCode() != 0) return QString();
            return QString::fromUtf8(mongo.readAllStandardOutput()).trimmed();
        }

        /** @return The collection channel messages are stored in. */
        QString messageCollection() const { return env_.value("MSG_DB_COLL", "messages"); }

        /**
         * @brief Runs one query against this run's users database.
         *
         * For the cases that have to see what is actually stored, such as
         * whether a column is sealed, which the protocol never shows.
         *
         * @param sql The statement.
         * @param why Set to the error when it fails.
         * @return Every row, each as its columns; empty on failure.
         */
        QList<QVariantList> query(const QString& sql, QString* why = nullptr) {
            QList<QVariantList> rows;
            {
                QSqlDatabase db = QSqlDatabase::addDatabase("QMYSQL", "synapsys_fixture_query");
                db.setHostName(env_.value("USR_DB_HOST", "127.0.0.1"));
                db.setPort(env_.value("USR_DB_PORT", "3306").toInt());
                db.setUserName(env_.value("USR_DB_USER"));
                db.setPassword(env_.value("USR_DB_PASS"));
                db.setDatabaseName(dbName_);
                if (!db.open()) {
                    if (why) *why = db.lastError().text();
                } else {
                    QSqlQuery q(db);
                    if (!q.exec(sql)) {
                        if (why) *why = q.lastError().text();
                    } else {
                        while (q.next()) {
                            QVariantList row;
                            for (int i = 0; i < q.record().count(); ++i) row << q.value(i);
                            rows << row;
                        }
                    }
                    db.close();
                }
            }
            QSqlDatabase::removeDatabase("synapsys_fixture_query");
            return rows;
        }

    private:
        bool locateBinary(QString* why) {
            binary_ = qEnvironmentVariable("SYNAPSYS_SERVER_BIN");

            if (binary_.isEmpty()) {
                // The two repositories normally sit side by side.
                const QString root = QFileInfo(QStringLiteral(SYNAPSYS_CLIENT_SOURCE_DIR)).absolutePath();
                for (const QString& build : { QStringLiteral("linux-release"), QStringLiteral("linux-debug") }) {
                    const QString guess = root + "/server/build/" + build + "/SynapSYS-Server";
                    if (QFileInfo::exists(guess)) { binary_ = guess; break; }
                }
            }

            if (binary_.isEmpty() || !QFileInfo(binary_).isExecutable()) {
                *why = QStringLiteral("no server binary; set SYNAPSYS_SERVER_BIN to a built SynapSYS-Server");
                return false;
            }
            return true;
        }

        bool readServerEnv(QString* why) {
            const QString envPath = QFileInfo(binary_).absolutePath() + "/.env";
            QFile f(envPath);
            if (!f.open(QIODevice::ReadOnly)) {
                *why = QStringLiteral("cannot read %1, which is where the database credentials come from").arg(envPath);
                return false;
            }

            const QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
            for (const QString& raw : lines) {
                const QString line = raw.trimmed();
                if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
                const int eq = line.indexOf(QLatin1Char('='));
                if (eq <= 0) continue;
                env_.insert(line.left(eq).trimmed(), line.mid(eq + 1));
            }

            if (env_.value("USR_DB_USER").isEmpty()) {
                *why = QStringLiteral("%1 has no database user; the server could not start from it either")
                           .arg(envPath);
                return false;
            }
            return true;
        }

        bool createDatabase(QString* why) {
            // Named for this run, so two runs never collide and a leftover from
            // a crashed run is obvious rather than silently reused.
            dbName_ = QStringLiteral("synapsys_test_%1_%2")
                          .arg(QCoreApplication::applicationPid())
                          .arg(QDateTime::currentMSecsSinceEpoch());
            mongoName_ = dbName_;

            {
                QSqlDatabase db = QSqlDatabase::addDatabase("QMYSQL", "synapsys_fixture");
                db.setHostName(env_.value("USR_DB_HOST", "127.0.0.1"));
                db.setPort(env_.value("USR_DB_PORT", "3306").toInt());
                db.setUserName(env_.value("USR_DB_USER"));
                db.setPassword(env_.value("USR_DB_PASS"));

                if (!db.open()) {
                    *why = QStringLiteral("cannot reach MariaDB as %1: %2")
                               .arg(env_.value("USR_DB_USER"), db.lastError().text());
                    QSqlDatabase::removeDatabase("synapsys_fixture");
                    return false;
                }

                QSqlQuery q(db);
                if (!q.exec(QStringLiteral("CREATE DATABASE `%1`").arg(dbName_))) {
                    *why = QStringLiteral(
                               "%1 cannot create a test database: %2. "
                               "Grant it with: GRANT ALL PRIVILEGES ON `synapsys\\_test\\_%`.* TO '%1'@'%3';")
                               .arg(env_.value("USR_DB_USER"), q.lastError().text(),
                                    env_.value("USR_DB_HOST", "127.0.0.1"));
                    db.close();
                    QSqlDatabase::removeDatabase("synapsys_fixture");
                    return false;
                }
                db.close();
            }
            QSqlDatabase::removeDatabase("synapsys_fixture");
            created_ = true;
            return true;
        }

        void dropDatabase() {
            if (created_) {
                QSqlDatabase db = QSqlDatabase::addDatabase("QMYSQL", "synapsys_fixture_drop");
                db.setHostName(env_.value("USR_DB_HOST", "127.0.0.1"));
                db.setPort(env_.value("USR_DB_PORT", "3306").toInt());
                db.setUserName(env_.value("USR_DB_USER"));
                db.setPassword(env_.value("USR_DB_PASS"));
                if (db.open()) {
                    QSqlQuery q(db);
                    q.exec(QStringLiteral("DROP DATABASE IF EXISTS `%1`").arg(dbName_));
                    db.close();
                }
                QSqlDatabase::removeDatabase("synapsys_fixture_drop");
                created_ = false;
            }

            if (!mongoName_.isEmpty()) {
                // Best effort. A stray empty Mongo database costs nothing, and
                // failing the test over cleanup would hide the real result.
                QProcess mongo;
                mongo.start("mongosh", { env_.value("MSG_DB_HOST", "mongodb://localhost:27017"),
                                          "--quiet", "--eval",
                                          QStringLiteral("db.getSiblingDB('%1').dropDatabase()").arg(mongoName_) });
                mongo.waitForFinished(5000);
                mongoName_.clear();
            }
        }

        bool writeWorkingDir(QString* why) {
            if (!workDir_.isValid()) {
                *why = QStringLiteral("cannot create a temporary directory for the server");
                return false;
            }
            // Kept for reading afterwards when asked, since the server's log
            // is the only account of what it did.
            if (qEnvironmentVariableIsSet("SYNAPSYS_KEEP_SERVER_LOG")) {
                workDir_.setAutoRemove(false);
                qInfo().noquote() << "server working directory kept at" << workDir_.path();
            }

            port_ = freePort();
            if (port_ == 0) { *why = QStringLiteral("cannot find a free TCP port"); return false; }

            // The server's own settings, pointed at this run's databases and
            // port. HEADLESS because there is no terminal under QProcess, and
            // ncurses exits rather than degrading.
            QHash<QString, QString> out = env_;
            out.insert("USR_DB_NAME", dbName_);
            out.insert("MSG_DB_NAME", mongoName_);
            out.insert("PORT", QString::number(port_));
            out.insert("HEADLESS", "1");
            out.insert("LOG_FILE", "");
            out.insert("MOTD", "Welcome to the test server!");
            out.insert("SERVER_NAME", "TestServer");
            // The data key is the server's own, made on its first start and kept
            // in its key file under the passphrase; never one from the .env the
            // credentials come from. Only a test of the move from the old
            // DATA_KEY_B64 gives it one.
            out.remove("DATA_KEY_B64");
            if (legacyDataKey_) {
                QByteArray key(32, Qt::Uninitialized);
                QRandomGenerator::system()->fillRange(reinterpret_cast<quint32*>(key.data()), key.size() / 4);
                out.insert("DATA_KEY_B64", QString::fromLatin1(key.toBase64()));
            }
            // Small pools: test servers run side by side, and MySQL takes only
            // so many connections in all.
            out.insert("DB_POOL_SIZE", "4");
            out.insert("MONGO_POOL_SIZE", "4");
            // Never the real GIF provider: only what the test sets up, if anything.
            out.remove("KLIPY_API_KEY");
            out.remove("KLIPY_API_BASE");
            for (auto it = extraEnv_.constBegin(); it != extraEnv_.constEnd(); ++it)
                out.insert(it.key(), it.value());

            QString text = QStringLiteral("# generated by ServerFixture\n");
            for (auto it = out.constBegin(); it != out.constEnd(); ++it)
                text += it.key() + QLatin1Char('=') + it.value() + QLatin1Char('\n');

            // Owner-only before anything is written to it: it holds the
            // identity seed and the database password, and the server refuses
            // to start from a .env that anyone else can read.
            QFile envFile(workDir_.path() + "/.env");
            if (!envFile.open(QIODevice::WriteOnly)
                || !envFile.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
                *why = QStringLiteral("cannot write the server's .env");
                return false;
            }
            envFile.write(text.toUtf8());
            envFile.close();

            // Assets, so registration has a default avatar to hand out and the
            // handshake has an icon to sign. Both are exercised by the tests.
            const QString assets = QFileInfo(binary_).absolutePath() + "/assets";
            if (QFileInfo(assets).isDir()) {
                QDir().mkpath(workDir_.path() + "/assets");
                for (const QFileInfo& f : QDir(assets).entryInfoList(QDir::Files))
                    QFile::copy(f.absoluteFilePath(), workDir_.path() + "/assets/" + f.fileName());
            }

            // InviteCodeService loads this once at construction, so codes have
            // to exist before the server starts. There is no way to mint one
            // from outside a running server.
            QJsonArray codes;
            const QDateTime now = QDateTime::currentDateTimeUtc();
            for (int i = 0; i < kInviteCodes; ++i) {
                const QString code = QStringLiteral("TEST%1CODE%2")
                                         .arg(i, 2, 10, QLatin1Char('0'))
                                         .arg(QRandomGenerator::global()->bounded(100000), 5, 10, QLatin1Char('0'));
                invites_ << code;

                QJsonObject o;
                o["code"]      = code;
                o["createdAt"] = now.toString(Qt::ISODate);
                o["expiresAt"] = now.addSecs(3600).toString(Qt::ISODate);
                o["used"]      = false;
                o["usedBy"]    = QString();
                codes.append(o);
            }

            QFile inviteFile(workDir_.path() + "/invite_codes.json");
            if (!inviteFile.open(QIODevice::WriteOnly)) {
                *why = QStringLiteral("cannot write invite_codes.json");
                return false;
            }
            inviteFile.write(QJsonDocument(codes).toJson(QJsonDocument::Compact));
            return true;
        }

        QString logPath() const { return workDir_.path() + "/server.log"; }

        bool launch(QString* why) {
            // A port taken by another run in the moment between asking the
            // kernel for it and the server binding it: another, a few times.
            for (int attempt = 0; ; ++attempt) {
                if (launchOnce(why)) return true;
                if (attempt == 2 || !bindFailed()) return false;

                // A server whose bind failed may still be on its way out; the next attempt needs a fresh process.
                stopKeepingDatabases();
                if (!movePort(why)) return false;
            }
        }

        bool bindFailed() { return serverOutput().contains(QStringLiteral("Error binding socket")); }

        /** @brief Gives the server another free port, in its .env too. */
        bool movePort(QString* why) {
            const quint16 port = freePort();
            QFile envFile(workDir_.path() + "/.env");
            if (port == 0 || !envFile.open(QIODevice::ReadWrite)) {
                *why = QStringLiteral("cannot move the server to another port");
                return false;
            }
            QString text = QString::fromUtf8(envFile.readAll());
            static const QRegularExpression portLine(QStringLiteral("^PORT=.*$"), QRegularExpression::MultilineOption);
            text.replace(portLine, QStringLiteral("PORT=%1").arg(port));
            envFile.resize(0);
            envFile.write(text.toUtf8());
            port_ = port;
            return true;
        }

        bool launchOnce(QString* why) {
            // To a file, not a pipe. A pipe holds 64 KiB and QProcess only
            // drains it from the event loop, which a QtTest barely enters - so
            // the server would block in write() partway through the run and
            // stop answering, which is a very confusing way to discover this.
            // Both appending: a descriptor that writes at its own offset would
            // write over what the other appended, whenever its buffer is
            // flushed (sooner on musl, whose stdio buffer is smaller).
            QFile(logPath()).resize(0);
            process_.setStandardOutputFile(logPath(), QIODevice::Append);
            process_.setStandardErrorFile(logPath(), QIODevice::Append);
            process_.setWorkingDirectory(workDir_.path());
            process_.setProgram(binary_);
            process_.start();

            if (!process_.waitForStarted(5000)) {
                *why = QStringLiteral("server did not start: %1").arg(process_.errorString());
                return false;
            }
            launched_ = true;

            // Without a terminal the server reads its passphrase as the first
            // line of standard input, and nothing listens until it has.
            process_.write(passphrase_ + '\n');
            process_.waitForBytesWritten(2000);
            process_.closeWriteChannel();

            // Migrations run at startup, so first contact can take a moment;
            // longer when the protocol parts start their servers side by side.
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < 90000) {
                if (process_.state() != QProcess::Running) {
                    *why = QStringLiteral("server exited during startup:\n%1").arg(serverOutput());
                    return false;
                }
                // A start it gave up on, as on a wrong passphrase: no need to wait it
                // out, only for what it does on the way out, as dropping the databases.
                if (serverOutput().contains(QStringLiteral("FATAL:"))) {
                    process_.waitForFinished(15000);
                    *why = QStringLiteral("server refused to start:\n%1").arg(serverOutput());
                    return false;
                }
                if (bindFailed()) {
                    *why = QStringLiteral("server could not bind port %1").arg(port_);
                    return false;
                }
                // Its own line too: with runs side by side, another run's server
                // can take the port this one was meant to have between our
                // asking the kernel for it and this server binding it.
                QTcpSocket probe;
                probe.connectToHost(QHostAddress::LocalHost, port_);
                if (probe.waitForConnected(250)) {
                    probe.disconnectFromHost();
                    if (serverOutput().contains(QStringLiteral("listening on port %1").arg(port_))) return true;
                }
                QThread::msleep(100);
            }

            *why = QStringLiteral("server never accepted a connection on port %1:\n%2")
                       .arg(port_).arg(serverOutput());
            return false;
        }

        /** @brief Binds port 0 and gives back what the kernel picked. */
        static quint16 freePort() {
            QTcpServer probe;
            if (!probe.listen(QHostAddress::LocalHost, 0)) return 0;
            const quint16 p = probe.serverPort();
            probe.close();
            return p;
        }

        QString binary_;
        QHash<QString, QString> env_;
        QHash<QString, QString> extraEnv_;
        bool legacyDataKey_ = false;
        QByteArray passphrase_ = QByteArrayLiteral("test passphrase ")
                                 + QByteArray::number(QRandomGenerator::system()->generate64(), 16);
        QString dbName_;
        QString mongoName_;
        bool    created_ = false;
        bool    launched_ = false;
        quint16 port_ = 0;
        QTemporaryDir workDir_;
        QProcess process_;
        QStringList invites_;
    };

}
