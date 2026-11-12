/**
 * @file RecoveryDetailsPage.h
 * @brief What recovers an account, shown the one time it can be: account id, backup codes, seed phrase.
 * @author SashexSRB
 *
 * The server keeps only hashes of the backup codes and never sees the seed
 * phrase, so this page is the one chance to keep them. It takes the whole
 * window, cannot be closed with Esc or a click, and outlasts the login, so
 * a dropped connection cannot take the codes away before they are saved.
 * It closes when the user says everything is saved.
 */

#pragma once

#include "src/ui/pages/Page.h"

#include <QStringList>

class QBoxLayout;
class QLabel;
class QPushButton;

/**
 * @class RecoveryDetailsPage
 * @brief Shows an account's recovery details once, and offers to save them to a file.
 */
class RecoveryDetailsPage : public synapsys::ui::Page {
    Q_OBJECT
public:
    /** @brief Why the details are being shown, which decides the heading and what is in them. */
    enum class Occasion {
        NewAccount,      ///< Just registered: account id, backup codes and seed phrase.
        NewRecovery,     ///< A new seed phrase and codes for an account that had none, or replaced them.
        ReplacedAfterRecovery, ///< Issued at the first login after a recovery, which spent the old ones.
        NewBackupCodes   ///< A new set of backup codes only.
    };

    /** @return The key the page is opened under; a newer set replaces an older one still open. */
    static QString pageKey() { return QStringLiteral("recoveryDetails"); }

    /**
     * @brief Builds the page.
     * @param occasion Why the details are shown.
     * @param accountId The account id; empty to leave it out.
     * @param backupCodes The plaintext backup codes.
     * @param mnemonic The seed phrase; empty to leave it out.
     * @param parent Parent widget.
     */
    RecoveryDetailsPage(Occasion occasion, const QString& accountId, const QStringList& backupCodes,
                        const QStringList& mnemonic, QWidget* parent = nullptr);

    /**
     * @brief Asks for a path and writes recovery details to it, owner-only and whole or not at all.
     * @param parent What the file dialog and notices open over.
     * @param codesOnly Only a new set of backup codes, without the ID and the phrase.
     * @param accountId The account ID; empty to leave it out.
     * @param backupCodes The backup codes.
     * @param mnemonic The phrase's words; empty to leave it out.
     */
    static void saveDetails(QWidget* parent, bool codesOnly, const QString& accountId,
                            const QStringList& backupCodes, const QStringList& mnemonic);

    /**
     * @brief A line said first, above the warning: why the old codes stopped working.
     * @param line The line, already translated; plain text (it can hold a device's name).
     */
    void setLeadLine(const QString& line);

protected:
    /** @brief Re-reads every string after a language switch. */
    void retranslate() override;

    /** @brief The cards one under the other, and the copy button under the id, when there is too little width. */
    void resizeEvent(QResizeEvent* event) override;

private:
    /** @brief Asks for a path and writes the details to it. */
    void saveToFile();

    /** @brief The account id and its copy button: side by side, or one under the other. */
    QBoxLayout* idRow_ = nullptr;

    /** @brief The backup codes and the seed phrase: side by side, or one under the other. */
    QBoxLayout* cardsRow_ = nullptr;

    Occasion occasion_;
    QString accountId_;
    QStringList backupCodes_;
    QStringList mnemonic_;
    QString leadLine_;

    QLabel* warning_ = nullptr;
    QLabel* accountIdLabel_ = nullptr;
    QPushButton* copyAccountId_ = nullptr;
    QLabel* codesHeading_ = nullptr;
    QLabel* codesInfo_ = nullptr;
    QLabel* phraseHeading_ = nullptr;
    QLabel* phraseInfo_ = nullptr;
    QPushButton* save_ = nullptr;
    QPushButton* done_ = nullptr;
};
