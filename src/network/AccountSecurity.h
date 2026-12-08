/**
 * @file AccountSecurity.h
 * @brief The signed-in account's backup codes, recovery phrase, deletion and Apoptosis Code, on the socket's session.
 * @author SashexSRB
 */
#pragma once

#include <functional>
#include <optional>

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QStringList>

#include "src/controllers/chat/MessageController.h"
#include "src/vault/CodeWraps.h"

namespace synapsys::network {

    class SocketManager;

    /** The account's security requests and what is held for them; one part of SocketManager, reached by its account(). */
    class AccountSecurity : public QObject {
        Q_OBJECT
    public:
        AccountSecurity(SocketManager& socket, controller::MessageController* messages);

        /** @return The verifiers the server is given for @p codes. */
        static QJsonArray verifiersOf(const QStringList& codes);

        /** @brief The signed-in account's Apoptosis Code, as the server last said. */
        QJsonObject apoptosisState() const { return apoptosisState_; }

        /** @brief Whether a credential is held for setting the account's first code. */
        bool holdsApoptosisCredential() const { return !apoptosisCredential_.isEmpty(); }

        /** @brief Whether the account was ever erased by its code; then this device's vault is under whichever was typed last. Never shown. */
        bool accountErased() const { return accountErased_; }

        /** @brief Holds @p credential for setting the account's first code, as a new password's. */
        void holdApoptosisCredential(const QString& credential);

        /** @brief Keeps a new account's Apoptosis Code for its first sign-in. */
        void holdFirstLoginCode(const QString& code, bool own);

        /** @brief Sets the signed-in account's Apoptosis Code. */
        void sendApoptosisSet(const QString& current, const QString& code, bool own);

        /** @brief Removes the extra sign-in a used code left; answered by apoptosisAnswered(). */
        void sendApoptosisRemove(const QString& current);

        /** @brief Issues a new seed phrase and backup codes, if the login said they were due. @return true if the request went out. */
        bool provisionRecoveryIfDue();

        /** @brief Gives the account a new seed phrase and a fresh set of backup codes. */
        void sendRecoveryProvision(const QString& currentHash);

        /** @brief Replaces the backup codes with a fresh set made here, wrapping @p material or the source's; backupCodesIssued() once taken. */
        void sendBackupCodeRegenerate(const QString& currentHash, std::optional<CodeWraps::Material> material = std::nullopt);

        /** @brief Where a fresh set of codes takes the code key and keyring it wraps. */
        void setCodeMaterialSource(std::function<std::optional<CodeWraps::Material>()> source) { codeMaterial_ = std::move(source); }

        /** @return Whether the last set of codes the server took carried wraps of the code key. */
        bool lastCodesCarriedWraps() const { return lastCodesWrapped_; }

        /** @return The server's id of the last set of codes it took (CodeWraps::setIdOf()); empty before one. */
        QByteArray lastCodeSetId() const { return lastCodeSetId_; }

        /** @brief Stores the wraps of a set made without them (registration, a recovery phrase's set): CODE_WRAPS_SET. */
        void sendCodeWrapsSet(const QJsonArray& wraps, const QJsonObject& keyring, const QByteArray& setId);

        /** @brief Spends a backup code to open its wrap of the code key; the code is never sent. @return false when nothing can go. */
        bool sendBackupCodeOpen(const QString& code);

        /** @brief The password credential of this connection's sign-in, once, for the codes a recovery remakes. @return It, or empty. */
        QString takeLoginCredential();

        /** @return Whether takeLoginCredential() would hand one out. */
        bool hasLoginCredential() const { return !loginCredential_.isEmpty(); }

        /** @brief Drops what takeLoginCredential() would hand out. */
        void forgetLoginCredential();

        /** @brief Asks for a copy of the account's own data; answered by MessageController::dataExportAnswered(). */
        void sendDataExport(const QString& currentHash);

        /** @brief Asks the server to delete this account. */
        void sendAccountDelete(const QString& currentHash, bool removeMessages, bool removeMetadata);

    signals:
        /** @brief A registration completed and the account exists. */
        void registrationComplete(const User& user, const QString& accountId, const QStringList& backupCodes, const QStringList& mnemonic);

        /** @brief A new seed phrase and backup codes are in force for this account. */
        void recoveryProvisioned(const QStringList& backupCodes, const QStringList& mnemonic);

        /** @brief The server has taken a fresh set of backup codes in place of the old. */
        void backupCodesIssued(const QStringList& backupCodes);

        /** @brief The signed-in account's Apoptosis Code changed, or was read at login; see apoptosisState(). */
        void apoptosisStateChanged(const QJsonObject& state);

        /** @brief This device is to erase what it keeps for an account, before anything of it opens. */
        void accountErasureDue(const QString& accountId, quint64 userId, const QString& serverTag, const QString& username);

        /** @brief A request about the Apoptosis Code was answered. @p error: What went wrong, translated; empty when ok. */
        void apoptosisAnswered(bool ok, const QString& error);

    private:
        friend class SocketManager;
        friend class SignIn;

        /** @brief A registration's codes, phrase and salt, handed on once the server has made the account. */
        void holdRegistration(const QStringList& codes, const QJsonArray& verifiers, const QStringList& mnemonic, const QString& salt);

        /** @brief Takes what a login's answer says of recovery and the code: due credentials, erasure, the code's state. */
        void onLoginAnswer(const QJsonObject& login, bool success);

        /** @brief Adds a new account's first code to its first LOGIN body. */
        void addFirstLoginCode(QJsonObject& login) const;

        /** @brief Keeps the credential the session signed in with by password, for takeLoginCredential(). */
        void keepLoginCredential(const QString& credential);

        /** @brief The session ended: what it held for the code goes. */
        void endSession();

        /** @brief Overwrites and empties the credentials and codes held for requests. */
        void wipe();

        /** @brief Overwrites and empties the backup codes made for a request in flight, and their phrase. */
        void wipePendingCodes();

        /** @brief Sends @p obj under @p magic with the password credential @p current, awaiting @p answer. @return false when it cannot go. */
        bool sendUnderPassword(Magic magic, Magic answer, const QString& current, QJsonObject obj = {});

        /** @return Why a request did not go, translated. */
        QString notSentReason() const;

        /** @brief Takes a made code set as the pending one and sends it with its verifiers, wraps and @p request's fields. */
        void sendCodeSet(Magic magic, Magic answer, const QStringList& codes, const QJsonArray& verifiers,
                         const CodeWraps::Made& wraps, const QString& currentHash, QString& legacy, QJsonObject request);

        /** @brief Runs @p work on a worker, then @p done here with its result, the old credential and whether the connection changed. */
        template<typename Made, typename Work, typename Done>
        void runCodeWork(const QString& currentHash, Work work, Done done);

        /** @brief Reads the code's state, and whether to erase this device's copy, from a login's answer. */
        void onLoginApoptosis(const QJsonObject& login);

        /** @brief Who sends: the session's frames, answers and credentials. */
        SocketManager& socket_;
        controller::MessageController* messages_;

        QString recoveryCredential_;  ///< What provisionRecoveryIfDue() sends; empty when nothing is due.
        QString loginCredential_;     ///< See takeLoginCredential().
        std::function<std::optional<CodeWraps::Material>()> codeMaterial_;

        bool lastCodesWrapped_ = false;  ///< See lastCodesCarriedWraps(); the set in flight's below, until it is answered.
        bool pendingCodesWrapped_ = false;
        QByteArray lastCodeSetId_;       ///< See lastCodeSetId(); the set in flight's below.
        QByteArray pendingSetId_;
        QStringList pendingBackupCodes_; ///< Made for a registration, regeneration or provisioning in flight.
        QStringList pendingMnemonic_;    ///< The seed phrase made with them, shown once taken.

        QJsonObject apoptosisState_;
        QString apoptosisCredential_;
        bool accountErased_ = false;

        QString registeredSalt_;      ///< The salt and name of the account just registered, for holdFirstLoginCode().
        QString registeredUsername_;
        QString pendingRegisterSalt_;

        /** @brief A new account's first code, for its first login by password; see holdFirstLoginCode(). */
        struct FirstLoginCode {
            QByteArray server;   ///< The server's identity key.
            QString username;    ///< Case-folded.
            QString credential;  ///< The code's login credential.
            bool own = false;
        } firstLoginCode_;
    };

}
