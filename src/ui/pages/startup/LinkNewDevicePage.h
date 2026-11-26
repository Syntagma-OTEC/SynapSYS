/**
 * @file LinkNewDevicePage.h
 * @brief "Link this device": what a device new to an account with devices shows after signing in (17d).
 * @author SashexSRB
 *
 * The new side of a link (LinkController, NewDevice): six words for one of
 * the account's devices to type in, how long they last, and New words. When
 * they are typed, the words give way to "Confirm on your other device.";
 * then the account comes in, with how far it is. A link that fails brings new
 * words at once, with why on one line above them; after too many tries in an
 * hour, linking pauses.
 *
 * With no other device at hand: Use a backup code (17d-3) brings the account
 * here with its history, a pop-up taking the code (BackupCodeDialog), then
 * "Restoring your account from the sealed history" with how far it is, in
 * the place of the words (CodeRecoveryController). A recovery begun on the
 * login page with a code goes the same way from there. Start over, asked
 * twice, makes a new identity and this the account's only device; Sign out
 * leaves. The page takes the
 * whole window and cannot be closed otherwise; it closes once the device is
 * linked, and with the session.
 */

#pragma once

#include "src/ui/base/panels/GlowStagePage.h"

#include <QDateTime>
#include <QPointer>
#include <QVector>

class QFrame;
class QLabel;
class QProgressBar;
class QPushButton;
class QTimer;

namespace synapsys::controller { class CodeRecoveryController; class LinkController; }

/**
 * @class LinkNewDevicePage
 * @brief Shows the words a linked device types, and follows the link from this side.
 */
class LinkNewDevicePage : public synapsys::ui::GlowStagePage {
    Q_OBJECT
public:
    /** @return The key the page is opened under, so it is never opened twice. */
    static QString pageKey() { return QStringLiteral("linkNewDevice"); }

    /** @brief How long a set of words lasts on the server. */
    static constexpr int kWordsSeconds = 10 * 60;

    /** @brief How long linking pauses after too many tries, when the server does not say. */
    static constexpr int kPauseSeconds = 15 * 60;

    /**
     * @brief Builds the page.
     * @param link Linking this device.
     * @param recovery Recovering with a backup code; may be null (no button then).
     * @param serverName The server's name, for the line at the top.
     * @param username The account's name, likewise.
     * @param parent Parent widget.
     */
    LinkNewDevicePage(synapsys::controller::LinkController* link, synapsys::controller::CodeRecoveryController* recovery,
                      const QString& serverName, const QString& username, QWidget* parent = nullptr);

    /** @brief Opens the "Use a backup code" pop-up (also for the UI harness). @return It, or null. */
    QWidget* openBackupCode();

signals:
    /** @brief Start over was asked for, and confirmed twice. */
    void startOverRequested();

    /** @brief Sign out was clicked. */
    void signOutRequested();

protected:
    /** @brief Says everything again in the current language. */
    void retranslate() override;

    QWidget* glowCard() const override;

private:
    /** @brief Which part of the page stands where the words are. */
    enum class Shown { Words, ConfirmOnOther, Receiving };

    /** @brief Follows the link's state. */
    void refresh();

    /** @brief The waiting line's countdown, once a second. */
    void tick();

    /**
     * @brief The link failed: new words are on their way; says why above them.
     * @param error LinkController::error().
     * @param retryAfterSeconds For RATE_LIMITED, how long linking pauses.
     */
    void onFailed(const QString& error, int retryAfterSeconds);

    /** @brief Asks twice, then asks for Start over. */
    void askStartOver();

    /**
     * @brief A recovery with a backup code failed after its pop-up closed: says why above the words.
     * @param error CodeRecoveryController::error().
     */
    void onRecoveryFailed(const QString& error);

    /** @return Whether linking is paused after too many tries. */
    bool paused() const;

    QPointer<synapsys::controller::LinkController> link_;
    QPointer<synapsys::controller::CodeRecoveryController> recovery_;
    QString serverName_;
    QString username_;

    QFrame* card_ = nullptr;
    QLabel* context_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* lead_ = nullptr;
    QLabel* reason_ = nullptr;
    /** @brief Where the words are, and what stands there in turn: one shown, the others taking no room. */
    QWidget* middle_ = nullptr;
    QVector<QWidget*> middlePages_;
    QVector<QLabel*> words_;
    QLabel* confirmOther_ = nullptr;
    QLabel* receivingText_ = nullptr;
    QProgressBar* receivingBar_ = nullptr;
    QLabel* receivingNote_ = nullptr;
    QFrame* waiting_ = nullptr;
    QLabel* waitingText_ = nullptr;

    /**
     * @brief Holds the waiting line's size steady while its countdown runs.
     * @param pattern The line with %1 for the countdown; empty for a line without one.
     * @param seconds The countdown now, for how many minute places it has.
     */
    void reserveCountdownWidth(const QString& pattern, qint64 seconds);
    QPushButton* newWords_ = nullptr;
    QLabel* fine_ = nullptr;
    QLabel* noDevice_ = nullptr;
    QPushButton* startOver_ = nullptr;
    QPushButton* useCode_ = nullptr;
    QPushButton* signOut_ = nullptr;

    QTimer* clock_ = nullptr;

    /** @brief When the words shown stop working; when linking may go on after a pause. */
    QDateTime wordsUntil_;
    QDateTime pausedUntil_;

    /** @brief How long the last pause was, in minutes, as the reason says it. */
    int pauseMinutes_ = kPauseSeconds / 60;

    /** @brief Why the last link failed, as the line above the words says; empty for none. */
    QString reasonKey_;
};
