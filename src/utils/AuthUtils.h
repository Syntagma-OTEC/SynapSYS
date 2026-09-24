/**
 * @file AuthUtils.h
 * @brief Client-side password hashing and validation.
 * @author SashexSRB
 *
 * The plaintext password never leaves the device. What the server receives,
 * stores under Argon2, and compares against is the SHA-256 computed here.
 */

#pragma once

#include <string>
#include <QCryptographicHash>
#include "src/utils/CoreUtils.h"

/**
 * @brief Hashes a password using SHA-256.
 * @param password The plain text password to hash.
 * @return Hexadecimal string of the SHA-256 hash of the password.
 */
inline std::string hashPassword(const std::string& password) {
    return  QCryptographicHash::hash(
            QByteArray::fromStdString(password),
            QCryptographicHash::Sha256)
            .toHex()
            .toStdString();
}

/**
 * @brief Trims whitespace from a password and hashes it.
 * @param password The plain text password to process.
 * @return Hexadecimal string of the SHA-256 hash of the trimmed password.
 */
inline std::string processPassword(const std::string& password) {
    std::string trimmedPassword = trim_copy(password);
    return hashPassword(trimmedPassword);
}

/**
 * @brief Compares a provided password hash with a stored one.
 * @param providedHash The SHA-256 hash of the password entered by the user.
 * @param storedHash The stored SHA-256 hash from the database.
 * @return true if the hashes match.
 */
inline bool validateUser(const std::string& providedHash, const std::string& storedHash) {
    return providedHash == storedHash;
}
