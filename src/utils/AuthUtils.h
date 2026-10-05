/**
 * @file AuthUtils.h
 * @brief Client-side password handling that is not the login credential.
 * @author SashexSRB
 *
 * The plaintext password never leaves the device. What the server receives
 * is the login credential of LoginCredential.h. What is here is the secret
 * the local vault is sealed under.
 */

#pragma once

#include <string>
#include <QCryptographicHash>
#include <QString>

/**
 * @brief Derives the secret the local DM vault is sealed under.
 *
 * Under its own domain, so it is not the value the server receives as the
 * login credential: the operator never holds the key to anyone's local DM
 * history.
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
