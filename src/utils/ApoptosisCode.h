/**
 * @file ApoptosisCode.h
 * @brief An Apoptosis Code: making one, and what one chosen by hand has to be.
 * @author SashexSRB
 *
 * Typed where the password goes, the code erases the account's data instead
 * of opening it, on a server that has the codes armed. So it has to be easy
 * to type from memory, and never be taken for the password: not the
 * password, not the password with its letters in another case, and at least
 * kMinCodeDistance changes away from it. Only this app ever sees both, so
 * these checks are made here; the server refuses a code whose credential is
 * the password's, and nothing more. A code also meets the password rules.
 */

#pragma once

#include "PasswordPolicy.h"

#include <QString>

namespace synapsys::utils {

    /** @brief Characters in a generated code. */
    inline constexpr int kGeneratedCodeLength = 16;

    /** @brief Fewest changes, ignoring case, between a code and the password. */
    inline constexpr int kMinCodeDistance = 3;

    /**
     * @brief A new random code that meets the password rules.
     *
     * Letters, digits and a few symbols, leaving out the ones that are
     * misread for each other (0 and O, 1, l and I).
     */
    QString newApoptosisCode();

    /**
     * @struct CodeCheck
     * @brief Which of the code rules a code meets, one by one, for a checklist.
     */
    struct CodeCheck {
        bool meetsRules   = false; ///< The password rules.
        bool notPassword  = false; ///< Not the password, in any case.
        bool farEnough    = false; ///< At least kMinCodeDistance changes away from the password, ignoring case.
        bool notOtherCode = true;  ///< Not the owner's other code; true when there is none to compare.
        bool matches      = false; ///< Typed the same twice.

        /** @return Whether every rule is met. */
        bool passes() const { return meetsRules && notPassword && farEnough && notOtherCode && matches; }
    };

    /**
     * @brief Checks a code chosen by hand.
     * @param code As typed.
     * @param confirm As typed the second time.
     * @param password The account's password, as typed.
     * @param username The account's username, or empty.
     * @param otherCode The owner's other code, or empty.
     */
    CodeCheck checkApoptosisCode(const QString& code, const QString& confirm, const QString& password,
                                 const QString& username, const QString& otherCode = QString());

    /**
     * @brief How many single-character changes turn one text into the other, ignoring case.
     *
     * Stops counting at @p cap, so a long paste costs no more than a short one.
     */
    int caselessDistance(const QString& a, const QString& b, int cap = kMinCodeDistance);

}
