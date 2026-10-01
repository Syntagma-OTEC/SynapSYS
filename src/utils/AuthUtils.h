/**
 * @file AuthUtils.h
 * @brief Client-side password handling that is not the login credential.
 * @author SashexSRB
 *
 * The plaintext password never leaves the device. What the server receives
 * is the login credential of LoginCredential.h. What is here is the secret
 * the local vault is sealed under, and the hash accounts from before the
 * credential were stored under, sent once to move such an account over.
 */

#pragma once

#include <string>
#include <QCryptographicHash>
#include <QString>

/**
 * @brief The SHA-256 an account from before LoginCredential.h was stored under.
 *
 * Sent only when the server says the account is still on it, and then once,
 * alongside the credential that replaces it. Also the vault secret of the
 * oldest vaults, which is why the vault still offers it as a fallback.
 *
 * @param password The plain text password, exactly as typed.
 * @return Hexadecimal SHA-256 of the password.
 */
inline QString legacyPasswordHash(const QString& password) {
    return QString::fromLatin1(QCryptographicHash::hash(password.toUtf8(), QCryptographicHash::Sha256).toHex());
}

/**
 * @brief Derives the secret the local DM vault is sealed under.
 *
 * Under its own domain, so it is not the value the server receives as the
 * login credential. Before this the two were the same string, which meant an
 * operator held the key to every user's local DM history.
 *
 * @param password The plain text password.
 * @return Hexadecimal SHA-256 of the domain tag and the password.
 */
inline std::string storageSecretFor(const std::string& password) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QByteArrayLiteral("synapsys-storage-secret-v1\0"));
    hash.addData(QByteArray::fromStdString(password));
    return hash.result().toHex().toStdString();
}
