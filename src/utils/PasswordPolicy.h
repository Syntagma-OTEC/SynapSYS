/**
 * @file PasswordPolicy.h
 * @brief What a new password has to be, checked where it is typed.
 * @author SashexSRB
 *
 * The server never sees a password: it receives only the Argon2id
 * credential derived from it (LoginCredential.h), so it cannot tell how
 * long or how varied the password was. These rules are therefore the
 * app's, applied everywhere a password is chosen: registration, a change in
 * the settings, a new owner's first password and both kinds of recovery.
 * A modified app could skip them, which weakens only that person's account.
 *
 * The rules: at least kPasswordMinLength characters, an upper-case and a
 * lower-case letter, a digit, a character that is neither letter nor digit,
 * not the username inside it, and not a commonly used password, however it
 * is dressed up with capitals, digits, symbols or letters written as digits.
 */

#pragma once

#include <QString>

namespace synapsys::utils {

    /** @brief Fewest characters a new password may have. */
    inline constexpr int kPasswordMinLength = 8;

    /** @brief Most characters a new password may have; past this, a paste went wrong. */
    inline constexpr int kPasswordMaxLength = 128;

    /**
     * @struct PasswordCheck
     * @brief Which of the rules a password meets, one by one, for a checklist.
     */
    struct PasswordCheck {
        bool longEnough   = false;  ///< At least kPasswordMinLength characters, at most kPasswordMaxLength.
        bool mixedCase    = false;  ///< An upper-case letter and a lower-case one.
        bool digit        = false;  ///< A digit.
        bool special      = false;  ///< A character that is neither a letter nor a digit, a space included.
        bool notUsername  = true;   ///< The username is not inside it; true when there is no username to compare.
        bool notCommon    = false;  ///< Not a commonly used password, nor one with too few different characters.

        /** @return Whether every rule is met. */
        bool passes() const { return longEnough && mixedCase && digit && special && notUsername && notCommon; }
    };

    /**
     * @brief Checks a password against every rule.
     * @param password As typed: never trimmed, as the login takes it.
     * @param username The account's username, or empty when it is not known here.
     * @return Which rules it meets.
     */
    PasswordCheck checkPassword(const QString& password, const QString& username);

    /**
     * @brief Whether a password is a commonly used one, however it is dressed up.
     *
     * Letters written as digits or symbols are read back as letters, and the
     * digits and symbols around a word are set aside, so "P@ssw0rd!2024" is
     * "password". Rows of keys and of the alphabet count too, and so does a
     * password with fewer than five different characters.
     *
     * @param password The password.
     * @return true if it would be among the first guesses.
     */
    bool isCommonPassword(const QString& password);

}
