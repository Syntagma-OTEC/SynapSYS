/**
 * @file SocketManager.h
 * @brief Declares the SocketManager class responsible for network communication.
 * @author SashexSRB
 */

#pragma once

#include <QTcpSocket>
#include <QObject>
#include "../controllers/ConfigController.h"
#include "../controllers/MessageController.h"
#include "SecureLayer.h"
#include "SecureProtocol.h"

using nerv::controller::MessageController;
using nerv::controller::ConfigController;
using nerv::network::SecureLayer;
using nerv::model::Message;

namespace nerv::network {

    enum class PostHandshakeAction {
        None,
        Login,
        Register,
        BackupCodeRecovery,
        SeedPhraseRecovery
    };

    class SocketManager : public QObject {
        Q_OBJECT
    public:
        explicit SocketManager(ConfigController& config, MessageController* messageController, QObject* parent)
            : QObject(parent), socket(nullptr), configController(config), messageController(messageController)
        {}

        ~SocketManager();

        void sendLogin(const QString& username, const QString& passwordHash);
        void sendRegister(const QString& username, const QString& passwordHash);
        void sendSecureRequest(quint32 magic, const QByteArray& plainBody, quint8 layerFlags = LAYER_AEAD);
        void connectAndAuthenticate(PostHandshakeAction action, const QString& username = {}, const QString& passwordHash = {});
        void disconnectFromServer();
        void sendMessage(const Message& msg);
        void sendUpdateProfile(
            const QString& userId,
            const QString& username,
            const QString& currentHash,
            const QString& newHash,
            const QString& email,
            const QString& base64Image
        );
        bool isConnected() const;
        bool ensureConnected() const;

        /**
         * @brief Initiates backup code recovery after handshake.
         */
        void sendBackupCodeRecovery(
            const QString& accountId,
            const QString& code,
            const QString& newPasswordHash
        );

        /**
         * @brief Initiates seed phrase recovery after handshake.
         */
        void sendSeedPhraseRecoveryRequest(
            const QString& accountId,
            const QString& username,
            const QStringList& phrase,
            const QString& newPasswordHash
        );

        void sendUserManagementAction(const QString& action, const QString& userId);

    signals:
        void registrationComplete(
            const User& user,
            const QString& accountId,
            const QStringList& backupCodes,
            const QStringList& mnemonic
        );

        void serverUnreachable(const QString &message);

    private:
        // Backup code recovery pending state
        QString pendingBackupAccountId;
        QString pendingBackupCode;
        QString pendingBackupNewPassword;

        // Seed phrase recovery pending state
        QString    pendingRecoveryAccountId;
        QString    pendingRecoveryNewPassword;
        QByteArray pendingRecoveryPrivKey;

        // Registration pending state
        QStringList pendingMnemonic;

        PostHandshakeAction pendingAction = PostHandshakeAction::None;
        bool handshakeCompleted = false;

        QString pendingUsername;
        QString pendingPasswordHash;
        QString pendingEmail;

        SecureLayer* secureLayer = nullptr;
        bool sessionReady = false;

        QByteArray buffer;
        QByteArray rxBuffer;

        QTcpSocket* socket;
        ConfigController& configController;
        MessageController* messageController;
    };
}