/**
 * @file AuthUtils.h
 * @brief Utilities for hashing, processing, and validating user passwords using SHA-256.
 * @author SashexSRB
 */

#pragma once

#include <string>
#include <QCryptographicHash>
#include "src/utils/CoreUtils.h"

/**
 * @brief Hashes a password using SHA-256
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
 * @brief Processes a password by trimming whitespace and hashing it.
 * @param password The plain text password to process.
 * @return Hexadecimal string of the SHA-256 hash of the trimmed password.
 */
inline std::string processPassword(const std::string& password) {
    std::string trimmedPassword = trim_copy(password);
    return hashPassword(trimmedPassword);
}

/**
 * @brief Validates a password by comparing a provided hash with the stored hash.
 * @param providedHash The SHA-256 hash of the passsword entered by the user.
 * @param storedHash The stored SHA-256 hash from the database.
 * @retval true Hashes match.
 * @retval false Hashes don't match
 */
inline bool validateUser(const std::string& providedHash, const std::string& storedHash) {
    return providedHash == storedHash;
}

