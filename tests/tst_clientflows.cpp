/**
 * @file tst_clientflows.cpp
 * @brief The client's own connection code against a real server.
 *
 * tst_protocol talks to the server through a test client of its own. This
 * drives the SocketManager the application uses: the handshake that learns
 * who the server is inside the session, the salt fetched before a login and
 * the credential derived from it, the backup codes made on the device and
 * the recoveries that spend them. Skipped, like tst_protocol, without a
 * built server and a database it may create; see support/ServerFixture.h.
 */

#include <QtTest>
#include <QListView>
#include <QSettings>
#include <QTcpServer>

#include "src/controllers/chat/MessageController.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/store/KnownAccounts.h"
#include "src/vault/LocalVault.h"
#include "src/network/EndpointResolver.h"
#include "src/network/SocketManager.h"
#include "src/ui/chat/UiMessageModel.h"
#include "src/shared/LoginCredential.h"
#include "support/ServerFixture.h"

using synapsys::controller::MessageController;
using synapsys::network::SocketManager;
using synapsys::network::AccountSecurity;
using synapsys::network::PostHandshakeAction;
using synapsys::test::ServerFixture;

namespace {
    /** @brief Answers service lookups from a table instead of DNS. */
    class TableResolver : public synapsys::network::EndpointResolver {
    public:
        QHash<QString, QList<synapsys::network::ServiceRecord>> table;

    protected:
        void lookUpService(const QString& name, quint64 ticket) override {
            const auto records = table.value(name);
            QTimer::singleShot(0, this, [this, ticket, records] { serviceAnswered(ticket, records); });
        }
    };

    /** @brief A port nothing listens on, so connecting to it is refused at once. */
    quint16 closedPort() {
        QTcpServer probe;
        probe.listen(QHostAddress::LocalHost, 0);
        const quint16 port = probe.serverPort();
        probe.close();
        return port;
    }
}

class TestClientFlows : public QObject {
    Q_OBJECT

    /** @return @p password's credential on this session, from the worker AuthController uses. */
    QString credentialOf(const QString& password) {
        QString out;
        bool done = false;
        socket_->signIn().credentialsFor({ password }, socket_, [&](const QStringList& credentials) { out = credentials.value(0); done = true; });
        if (!QTest::qWaitFor([&] { return done; }, 15000)) qWarning() << "no credential came";
        return out;
    }

private:
    ServerFixture server_;
    bool usable_ = false;
    QString skipReason_;

    UiMessageModel* model_ = nullptr;
    QListView* view_ = nullptr;
    MessageController* messages_ = nullptr;
    SocketManager* socket_ = nullptr;

    QString name_, password_, accountId_, userId_;
    QStringList codes_, phrase_;

    static constexpr auto kServerId = "tst_clientflows";

#define REQUIRE_SERVER()                                                            \
    do {                                                                            \
        if (!usable_) QSKIP(qPrintable(skipReason_));                               \
        if (!server_.serverStillRunning())                                          \
            QFAIL(qPrintable(QStringLiteral("server died:\n%1").arg(server_.serverOutput()))); \
    } while (false)

    /** @brief A client of its own, whose trust question waits for the case to answer it. */
    struct LoneClient {
        UiMessageModel model;
        QListView view;
        MessageController messages{ &model, &view };
        SocketManager socket{ &messages, nullptr };
    };

    /** @brief Logs in through SocketManager as the application does, by password. */
    bool login(const QString& name, const QString& password, QString* why = nullptr) {
        QSignalSpy ok(messages_, &MessageController::loginSuccessful);
        QSignalSpy failed(messages_, &MessageController::loginFailed);
        socket_->connectAndAuthenticate(QString::fromLatin1(kServerId), QStringLiteral("127.0.0.1"), server_.port(),
                                        PostHandshakeAction::Login, name, password);

        QElapsedTimer clock;
        clock.start();
        while (ok.isEmpty() && failed.isEmpty() && clock.elapsed() < 15000) QTest::qWait(50);

        if (why && !failed.isEmpty()) *why = failed.first().at(0).toString();
        return !ok.isEmpty();
    }

    /** @brief The login salt the server holds for this run's account. */
    QString storedSalt() {
        const auto rows = server_.query(QStringLiteral("SELECT login_salt FROM users WHERE user_id = %1")
                                            .arg(userId_.toULongLong()));
        if (rows.size() != 1) return {};
        return rows.first().at(0).toString();
    }

    /** @brief Recovers by backup code, as RecoveryForm hands it over. */
    bool recoverWithCode(const QString& code, const QString& newPassword) {
        QSignalSpy ok(messages_, &MessageController::recoverySuccessful);
        QSignalSpy failed(messages_, &MessageController::recoveryFailed);
        socket_->signIn().sendBackupCodeRecovery(QString::fromLatin1(kServerId), QStringLiteral("127.0.0.1"), server_.port(),
                                                 accountId_, code, newPassword);

        QElapsedTimer clock;
        clock.start();
        while (ok.isEmpty() && failed.isEmpty() && clock.elapsed() < 15000) QTest::qWait(50);

        return !ok.isEmpty();
    }

private slots:
    // Linked devices (17d): the conversation lines for a contact's devices are persisted by name, and
    // a name this build does not know (a newer one, or a damaged record) falls back safely.
    void deviceEventsArePersistedByNameAndUnknownNamesFallBack() {
        using synapsys::controller::DmEventLog;
        using Event = DmEventLog::Event;
        for (const Event e : { Event::DeviceAdded, Event::DeviceRemoved, Event::HistoryOn, Event::HistoryOff,
                               Event::Exported, Event::Pinned, Event::Call }) {
            const QString name = DmEventLog::eventName(e);
            QVERIFY(!name.isEmpty());
            QCOMPARE(DmEventLog::eventFromName(name), e);
        }
        QCOMPARE(DmEventLog::eventName(Event::DeviceAdded), QStringLiteral("deviceAdded"));
        QCOMPARE(DmEventLog::eventName(Event::DeviceRemoved), QStringLiteral("deviceRemoved"));
        QCOMPARE(DmEventLog::eventFromName(QStringLiteral("deviceRenamed")), Event::SessionEphemeral);
        QCOMPARE(DmEventLog::eventFromName(QString()), Event::SessionEphemeral);

        // Never shown empty, and never naming the device.
        QVERIFY(!DmEventLog::eventText(Event::DeviceAdded, false, QStringLiteral("someone")).isEmpty());
        QVERIFY(!DmEventLog::eventText(Event::DeviceRemoved, false, QStringLiteral("someone")).isEmpty());
    }

    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("SynapSYS-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_clientflows"));
        QSettings().clear();

        server_.setExtraEnv({ {"RECOVERY_RATE_LIMIT", "100"}, {"MAX_SESSIONS_PER_ACCOUNT", "12"}, {"LOGIN_RATE_LIMIT", "100000"} });
        usable_ = server_.start(&skipReason_);
        if (!usable_) {
            qInfo().noquote() << "client flow test skipped:" << skipReason_;
            return;
        }

        model_ = new UiMessageModel(this);
        view_ = new QListView;
        messages_ = new MessageController(model_, view_, this);
        socket_ = new SocketManager(messages_, this);

        // The trust question, answered yes, after it was asked: as the prompt would.
        connect(socket_, &SocketManager::newServerIdentityDiscovered, this,
                [this](const QString& id, const QString&, const QString&) {
                    QMetaObject::invokeMethod(this, [this, id] { socket_->confirmNewServerIdentity(id, true); },
                                              Qt::QueuedConnection);
                });
    }

    void historyCacheFollowsWhatTheServerSays() {
        // No server: frames handed in as they would arrive, to a controller of its own.
        UiMessageModel model;
        QListView view;
        MessageController controller(&model, &view);
        MessageController* messages = &controller;

        auto frame = [messages](Magic magic, const QJsonObject& body) {
            messages->processMessage(QJsonDocument(body).toJson(QJsonDocument::Compact), magic);
        };
        auto message = [](const char* id, const char* channel) {
            return QJsonObject{ {"id", id}, {"channelId", channel}, {"userId", "7"}, {"username", "someone"},
                                {"content", "x"}, {"timestamp", "2026-10-08T10:00:00.000Z"} };
        };
        auto replayed = [messages](const QString& channel) -> QStringList {
            QSignalSpy page(messages, &MessageController::channelHistoryReceived);
            if (!messages->replayCachedHistory(channel)) return { QStringLiteral("none") };
            if (!page.wait(2000)) return { QStringLiteral("nothing came") };
            QStringList ids;
            for (const auto& m : page.first().at(1).value<QVector<synapsys::model::Message>>()) ids << m.id();
            return ids;
        };

        // A first page is kept, and what is said in its channel joins it.
        frame(Magic::ChannelHistory, { {"channelId", "5"}, {"messages", QJsonArray{ message("100", "5") }}, {"hasMore", false} });
        QCOMPARE(replayed("5"), QStringList{ "100" });
        frame(Magic::ChatMessage, { {"message", message("101", "5")} });
        frame(Magic::ChatMessage, { {"message", message("101", "5")} });
        QCOMPARE(replayed("5"), (QStringList{ "100", "101" }));

        // A page that is not the newest is not kept.
        frame(Magic::ChannelHistory, { {"channelId", "6"}, {"before", "500"}, {"messages", QJsonArray{ message("400", "6") }} });
        QCOMPARE(replayed("6"), QStringList{ "none" });

        // An edit in the channel drops it; one elsewhere, or news of a doc, does not.
        frame(Magic::ChannelHistory, { {"channelId", "6"}, {"messages", QJsonArray{ message("600", "6") }}, {"hasMore", true} });
        frame(Magic::MsgEditBroadcast, { {"channelId", "6"}, {"messageId", "600"}, {"content", "y"} });
        QCOMPARE(replayed("6"), QStringList{ "none" });
        QCOMPARE(replayed("5"), (QStringList{ "100", "101" }));
        frame(Magic::DocsUpdate, { {"channelId", "5"}, {"change", "page"} });
        QCOMPARE(replayed("5"), (QStringList{ "100", "101" }));

        // A thread's news drops the channel it is in.
        frame(Magic::ThreadUpdate, { {"op", "updated"}, {"thread", QJsonObject{ {"id", "900"}, {"channelId", "5"} }} });
        QCOMPARE(replayed("5"), QStringList{ "none" });

        // Something said to everyone that names no channel drops them all.
        frame(Magic::ChannelHistory, { {"channelId", "5"}, {"messages", QJsonArray{ message("100", "5") }}, {"hasMore", false} });
        frame(Magic::MsgBulkDeleteBroadcast, {});
        QCOMPARE(replayed("5"), QStringList{ "none" });

        // A tree without the channel drops it; one with it keeps it.
        frame(Magic::ChannelHistory, { {"channelId", "5"}, {"messages", QJsonArray{ message("100", "5") }}, {"hasMore", false} });
        const auto tree = [](const char* channel) {
            return QJsonObject{ {"channels", QJsonArray{ QJsonObject{ {"id", "1"}, {"channels", QJsonArray{ QJsonObject{ {"id", channel} } }} } }} };
        };
        frame(Magic::ChannelStructure, tree("5"));
        QCOMPARE(replayed("5"), QStringList{ "100" });
        frame(Magic::ChannelStructure, tree("8"));
        QCOMPARE(replayed("5"), QStringList{ "none" });
    }

    void cleanupTestCase() {
        if (socket_) socket_->disconnectFromServer();
        delete view_;
        server_.stop();
        QSettings().clear();

        // Test mode keeps this under ~/.qttest; only ever that folder goes.
        const QString data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        if (QStandardPaths::isTestModeEnabled() && data.contains(QLatin1String(".qttest"))
            && data.endsWith(QLatin1String("tst_clientflows")))
            QDir(data).removeRecursively();
    }

    void registeringMakesTheCodesHereAndSendsNoneOfThem() {
        REQUIRE_SERVER();

        name_ = QStringLiteral("flow%1").arg(QDateTime::currentMSecsSinceEpoch() % 100000000);
        password_ = QStringLiteral(" a password with spaces round it ");

        QSignalSpy done(&socket_->account(), &AccountSecurity::registrationComplete);
        QSignalSpy failed(messages_, &MessageController::registerFailed);
        socket_->connectAndAuthenticate(QString::fromLatin1(kServerId), QStringLiteral("127.0.0.1"), server_.port(),
                                        PostHandshakeAction::Register, name_, password_, server_.inviteCode(0));
        QTRY_VERIFY_WITH_TIMEOUT(!done.isEmpty() || !failed.isEmpty(), 20000);
        QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().at(0).toString()));

        accountId_ = done.first().at(1).toString();
        const auto ids = server_.query(QStringLiteral("SELECT user_id FROM users WHERE account_id = '%1'").arg(accountId_));
        QCOMPARE(ids.size(), 1);
        userId_ = ids.first().at(0).toString();

        codes_ = done.first().at(2).toStringList();
        phrase_ = done.first().at(3).toStringList();
        QCOMPARE(codes_.size(), synapsys::auth::kBackupCodeCount);
        for (const QString& code : codes_) QVERIFY(!synapsys::auth::normalizedBackupCode(code).isEmpty());
        QVERIFY(!phrase_.isEmpty());

        // What the server holds is a hash of each code's verifier: neither
        // the code nor the verifier.
        const auto rows = server_.query(QStringLiteral("SELECT backup_codes FROM users WHERE user_id = %1").arg(userId_.toULongLong()));
        QCOMPARE(rows.size(), 1);
        const QString stored = rows.first().at(0).toString();
        for (const QString& code : codes_) {
            QVERIFY(!stored.contains(synapsys::auth::normalizedBackupCode(code)));
            QVERIFY(!stored.contains(synapsys::auth::backupCodeVerifier(code)));
        }

        QVERIFY(synapsys::auth::isLoginSalt(storedSalt()));
    }

    void aLoginDerivesTheCredentialFromTheSaltAndTheServersKey() {
        REQUIRE_SERVER();
        QVERIFY2(!accountId_.isEmpty(), "registration must run first");

        QString why;
        QVERIFY2(login(name_, password_, &why), qPrintable(why));

        const QString expected = synapsys::auth::loginCredential(password_, storedSalt(), socket_->currentServerIdentityKey());
        // Not held for the session: it logs back in with the token it was handed.
        QVERIFY(socket_->signIn().sessionCredential().isEmpty());
        QVERIFY(synapsys::auth::isResumeToken(socket_->signIn().sessionResumeToken()));
        // The session can derive it again for the checks it makes on the password.
        QCOMPARE(credentialOf(password_), expected);
        // Not trimmed anywhere: the same password without its spaces is another.
        QVERIFY(credentialOf(password_.trimmed()) != expected);

        QVERIFY(!login(name_, QStringLiteral("not it"), &why));
    }

    void aRememberedCredentialLogsInWithoutThePassword() {
        REQUIRE_SERVER();

        // As remembered before resume tokens: the credential, which is
        // traded for a token at the first login.
        QString why;
        QVERIFY2(login(name_, password_, &why), qPrintable(why));
        const QString credential = credentialOf(password_);
        QVERIFY(!credential.isEmpty());

        QSignalSpy ok(messages_, &MessageController::loginSuccessful);
        socket_->connectWithCredential(QString::fromLatin1(kServerId), QStringLiteral("127.0.0.1"), server_.port(),
                                       name_, credential);
        QTRY_VERIFY_WITH_TIMEOUT(!ok.isEmpty(), 15000);
        QVERIFY(socket_->signIn().sessionCredential().isEmpty());
        QVERIFY(synapsys::auth::isResumeToken(socket_->signIn().sessionResumeToken()));
    }

    void aRememberedTokenLogsInWithoutThePasswordAndMovesOn() {
        REQUIRE_SERVER();

        QString why;
        QVERIFY2(login(name_, password_, &why), qPrintable(why));
        const QString token = socket_->signIn().sessionResumeToken();
        QVERIFY(synapsys::auth::isResumeToken(token));

        QSignalSpy ok(messages_, &MessageController::loginSuccessful);
        socket_->connectWithResumeToken(QString::fromLatin1(kServerId), QStringLiteral("127.0.0.1"), server_.port(),
                                        name_, token);
        QTRY_VERIFY_WITH_TIMEOUT(!ok.isEmpty(), 15000);

        // Handed the next one, which is what is kept from now on.
        const QString next = socket_->signIn().sessionResumeToken();
        QVERIFY(synapsys::auth::isResumeToken(next));
        QVERIFY(next != token);
        QVERIFY(socket_->signIn().sessionCredential().isEmpty());
    }

    void signingOutEndsTheTokens() {
        REQUIRE_SERVER();

        QString why;
        QVERIFY2(login(name_, password_, &why), qPrintable(why));
        const QString token = socket_->signIn().sessionResumeToken();
        QVERIFY(synapsys::auth::isResumeToken(token));

        // Told, the server ends the chain: the last token logs nobody back in.
        // Straight before the disconnect, as signing out does it.
        socket_->sendLogout();
        socket_->disconnectFromServer();

        QSignalSpy ok(messages_, &MessageController::loginSuccessful);
        QSignalSpy failed(messages_, &MessageController::loginFailed);
        socket_->connectWithResumeToken(QString::fromLatin1(kServerId), QStringLiteral("127.0.0.1"), server_.port(),
                                        name_, token);
        QTRY_VERIFY_WITH_TIMEOUT(!ok.isEmpty() || !failed.isEmpty(), 15000);
        QVERIFY(ok.isEmpty());
    }

    void disconnectingWipesTheLegacyCredentials() {
        REQUIRE_SERVER();

        synapsys::network::SignIn& signIn = socket_->signIn();
        signIn.pendingLegacyCredential_ = QStringLiteral("pending");
        signIn.sessionLegacyCredential_ = QStringLiteral("session");
        socket_->disconnectFromServer();
        QVERIFY(signIn.pendingLegacyCredential_.isEmpty());
        QVERIFY(signIn.sessionLegacyCredential_.isEmpty());
    }

    void freshCodesReplaceTheOldOnes() {
        REQUIRE_SERVER();

        QString why;
        QVERIFY2(login(name_, password_, &why), qPrintable(why));

        QSignalSpy issued(&socket_->account(), &AccountSecurity::backupCodesIssued);
        socket_->account().sendBackupCodeRegenerate(credentialOf(password_));
        QTRY_VERIFY_WITH_TIMEOUT(!issued.isEmpty(), 15000);

        const QStringList fresh = issued.first().at(0).toStringList();
        QCOMPARE(fresh.size(), synapsys::auth::kBackupCodeCount);
        for (const QString& code : fresh) QVERIFY(!codes_.contains(code));

        // The old set is gone; the new one works, however a code is typed.
        QVERIFY(!recoverWithCode(codes_.at(0), QStringLiteral("never set")));
        const QString recovered = QStringLiteral("recovered by a code");
        QVERIFY(recoverWithCode(fresh.at(3).toLower().remove(u'-'), recovered));
        // And only once.
        QVERIFY(!recoverWithCode(fresh.at(3), QStringLiteral("never set either")));

        password_ = recovered;
        QVERIFY2(login(name_, password_, &why), qPrintable(why));
        codes_ = fresh;
    }

    void aRecoverySpendsThePhraseAndThePasswordLoginIssuesANewOne() {
        REQUIRE_SERVER();
        QVERIFY(!phrase_.isEmpty());

        // The code recovery before this spent the phrase as well.
        QSignalSpy spentOk(messages_, &MessageController::recoverySuccessful);
        QSignalSpy spent(messages_, &MessageController::recoveryFailed);
        socket_->signIn().sendSeedPhraseRecoveryRequest(QString::fromLatin1(kServerId), QStringLiteral("127.0.0.1"), server_.port(),
                                                        accountId_, phrase_, QStringLiteral("never set by the old phrase"));
        QTRY_VERIFY_WITH_TIMEOUT(!spentOk.isEmpty() || !spent.isEmpty(), 20000);
        QVERIFY(spentOk.isEmpty());

        // A login with the password hears that the account has none, and
        // issues a new phrase and codes, once.
        QString why;
        QVERIFY2(login(name_, password_, &why), qPrintable(why));
        QSignalSpy issued(&socket_->account(), &AccountSecurity::recoveryProvisioned);
        QVERIFY(socket_->account().provisionRecoveryIfDue());
        QVERIFY(!socket_->account().provisionRecoveryIfDue());
        QTRY_VERIFY_WITH_TIMEOUT(!issued.isEmpty(), 20000);

        const QStringList fresh = issued.first().at(1).toStringList();
        QCOMPARE(fresh.size(), 10);
        QVERIFY(fresh != phrase_);
        phrase_ = fresh;
        codes_ = issued.first().at(0).toStringList();

        // Not again once it has them.
        QVERIFY2(login(name_, password_, &why), qPrintable(why));
        QVERIFY(!socket_->account().provisionRecoveryIfDue());
    }

    void theRecoveryPhraseSignsForThisServerAccountAndPassword() {
        REQUIRE_SERVER();
        QVERIFY(!phrase_.isEmpty());

        QSignalSpy ok(messages_, &MessageController::recoverySuccessful);
        QSignalSpy failed(messages_, &MessageController::recoveryFailed);
        const QString recovered = QStringLiteral("recovered by the phrase");
        socket_->signIn().sendSeedPhraseRecoveryRequest(QString::fromLatin1(kServerId), QStringLiteral("127.0.0.1"), server_.port(),
                                                        accountId_, phrase_, recovered);
        QTRY_VERIFY_WITH_TIMEOUT(!ok.isEmpty() || !failed.isEmpty(), 20000);
        QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().at(0).toString()));

        password_ = recovered;
        QString why;
        QVERIFY2(login(name_, password_, &why), qPrintable(why));
    }

    void aServerNamingAnotherAccountForTheUserIsRefused() {
        REQUIRE_SERVER();
        using synapsys::network::KnownAccounts;
        using synapsys::network::LocalVault;

        // Known here, by the logins before, as the account it is.
        const QString tag = LocalVault::serverTag(socket_->currentServerIdentityKey());
        QCOMPARE(KnownAccounts::check(tag, userId_.toULongLong(), name_, accountId_), KnownAccounts::Verdict::Same);

        // As if this device had known the user as another account.
        KnownAccounts::forgetServer(tag);
        KnownAccounts::remember(tag, userId_.toULongLong(), name_, QStringLiteral("0123456789ABCDEF0123456789ABCDEF"));

        QString why;
        QVERIFY(!login(name_, password_, &why));
        QCOMPARE(why, messages_->getErrorMessage(QStringLiteral("ACCOUNT_CHANGED")));
        QVERIFY(!socket_->isConnected());

        // Forgotten, as removing the server does, it is the account it is again.
        KnownAccounts::forgetServer(tag);
        QVERIFY2(login(name_, password_, &why), qPrintable(why));
        QCOMPARE(KnownAccounts::check(tag, userId_.toULongLong(), name_, accountId_), KnownAccounts::Verdict::Same);
    }

    void anAutomaticPortFollowsTheServiceRecordPastADeadEndpoint() {
        REQUIRE_SERVER();

        // The first record, preferred, leads nowhere; the second to the server.
        auto* resolver = new TableResolver;
        resolver->table.insert(QStringLiteral("_synapsys._tcp.chat.test"), {
            { QStringLiteral("127.0.0.1"), closedPort(), 10, 0 },
            { QStringLiteral("127.0.0.1"), server_.port(), 20, 0 },
        });
        socket_->setEndpointResolver(resolver);

        QSignalSpy reached(socket_, &SocketManager::endpointReached);
        QSignalSpy ok(messages_, &MessageController::loginSuccessful);
        QSignalSpy unreachable(socket_, &SocketManager::serverUnreachable);
        socket_->connectAndAuthenticate(QString::fromLatin1(kServerId), QStringLiteral("chat.test"), 0,
                                        PostHandshakeAction::Login, name_, password_);
        QTRY_VERIFY_WITH_TIMEOUT(!ok.isEmpty(), 15000);

        QVERIFY(unreachable.isEmpty());
        QCOMPARE(reached.size(), 1);
        QCOMPARE(reached.first().at(1).toString(), QStringLiteral("127.0.0.1"));
        QCOMPARE(reached.first().at(2).value<quint16>(), server_.port());
    }

    void aServerThatConnectsAndSaysNothingIsUnreachable() {
        // Needs no real server: one that takes the connection and never answers.
        QStandardPaths::setTestModeEnabled(true);
        UiMessageModel model;
        QListView view;
        MessageController messages(&model, &view);
        SocketManager socket(&messages, nullptr);
        socket.setSetupSilenceMs(400);

        QTcpServer mute;
        QVERIFY(mute.listen(QHostAddress::LocalHost, 0));

        QSignalSpy unreachable(&socket, &SocketManager::serverUnreachable);
        QSignalSpy reached(&socket, &SocketManager::endpointReached);
        socket.connectAndAuthenticate(QStringLiteral("tst_mute"), QStringLiteral("127.0.0.1"), mute.serverPort(),
                                      PostHandshakeAction::Login, QStringLiteral("someone"), QStringLiteral("a password"));

        // The sign-in is not left waiting for ever: it ends, as an unreachable server does.
        QTRY_VERIFY_WITH_TIMEOUT(!unreachable.isEmpty(), 5000);
        QCOMPARE(reached.size(), 1);
        QVERIFY(!socket.isConnected());
    }

    void aDomainSayingItHasNoServiceIsUnreachable() {
        REQUIRE_SERVER();

        auto* resolver = new TableResolver;
        resolver->table.insert(QStringLiteral("_synapsys._tcp.none.test"), { { QStringLiteral("."), 0, 0, 0 } });
        socket_->setEndpointResolver(resolver);

        QSignalSpy unreachable(socket_, &SocketManager::serverUnreachable);
        QSignalSpy reached(socket_, &SocketManager::endpointReached);
        socket_->connectAndAuthenticate(QString::fromLatin1(kServerId), QStringLiteral("none.test"), 0,
                                        PostHandshakeAction::Login, name_, password_);
        QTRY_VERIFY_WITH_TIMEOUT(!unreachable.isEmpty(), 5000);

        QVERIFY(reached.isEmpty());
        QVERIFY(!socket_->isConnected());
    }

    // The server hangs up while the trust question is up: Trust still pins, and the same sign-in runs again.
    void aTrustAnsweredAfterTheServerHungUpPinsAndSignsIn() {
        REQUIRE_SERVER();
        LoneClient c;
        QSignalSpy asked(&c.socket, &SocketManager::newServerIdentityDiscovered);
        QSignalSpy withdrawn(&c.socket, &SocketManager::serverIdentityQuestionWithdrawn);
        QSignalSpy ended(&c.socket, &SocketManager::connectionEnded);
        QSignalSpy ok(&c.messages, &MessageController::loginSuccessful);
        c.socket.connectAndAuthenticate(QStringLiteral("tst_late_trust"), QStringLiteral("127.0.0.1"), server_.port(),
                                        PostHandshakeAction::Login, name_, password_);
        QTRY_VERIFY_WITH_TIMEOUT(!asked.isEmpty(), 15000);

        // The server's deadline passes while the user reads; the question stays.
        QTRY_VERIFY_WITH_TIMEOUT(!ended.isEmpty(), 45000);
        QVERIFY(withdrawn.isEmpty());

        QVERIFY(c.socket.confirmNewServerIdentity(QStringLiteral("tst_late_trust"), true));
        QTRY_VERIFY_WITH_TIMEOUT(!ok.isEmpty(), 15000);
        QCOMPARE(asked.size(), 1);
    }

    // Another key on the connection after Trust: the pinned key holds, the change is raised, nobody signs in.
    void aKeySwappedWhileTheQuestionWasUpRaisesTheAlarm() {
        REQUIRE_SERVER();
        LoneClient c;
        auto* resolver = new TableResolver;
        const QString record = QStringLiteral("_synapsys._tcp.swap.test");
        resolver->table.insert(record, { { QStringLiteral("127.0.0.1"), server_.port(), 10, 0 } });
        c.socket.setEndpointResolver(resolver);
        QSignalSpy asked(&c.socket, &SocketManager::newServerIdentityDiscovered);
        QSignalSpy ended(&c.socket, &SocketManager::connectionEnded);
        QSignalSpy changed(&c.socket, &SocketManager::serverIdentityChanged);
        QSignalSpy ok(&c.messages, &MessageController::loginSuccessful);
        c.socket.connectAndAuthenticate(QStringLiteral("tst_key_swap"), QStringLiteral("swap.test"), 0,
                                        PostHandshakeAction::Login, name_, password_);
        QTRY_VERIFY_WITH_TIMEOUT(!asked.isEmpty(), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(!ended.isEmpty(), 45000);

        // Meanwhile another server, with an identity of its own, answers at that name.
        ServerFixture other;
        other.setExtraEnv({ {"SERVER_IDENTITY_SEED_B64", QString::fromLatin1(QByteArray(32, '\x5a').toBase64())} });
        QString why;
        QVERIFY2(other.start(&why), qPrintable(why));
        resolver->table.insert(record, { { QStringLiteral("127.0.0.1"), other.port(), 10, 0 } });

        QVERIFY(c.socket.confirmNewServerIdentity(QStringLiteral("tst_key_swap"), true));
        QTRY_VERIFY_WITH_TIMEOUT(!changed.isEmpty(), 15000);
        QCOMPARE(changed.first().at(1).toString(), asked.first().at(2).toString());
        QVERIFY(changed.first().at(2).toString() != asked.first().at(2).toString());
        QTest::qWait(1000);
        QVERIFY(ok.isEmpty());
    }
};

QTEST_MAIN(TestClientFlows)
#include "tst_clientflows.moc"
