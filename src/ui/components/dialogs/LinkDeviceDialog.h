/**
 * @file LinkDeviceDialog.h
 * @brief "Link a device": the new device's six words typed in, the device confirmed and named, the account sent (17d).
 * @author SashexSRB
 *
 * The already linked side of a link (LinkController, OldDevice), in four
 * steps in one pop-up:
 *
 *   1. the six words, each field completing a word of the list as it is
 *      typed and marking one that is not on it at once; Next joins the link;
 *   2. the words matched: the new device's platform, a name for it, Deny or Link;
 *   3. the account on its way, with how far it is; closing the pop-up now
 *      lets it go on in the background;
 *   4. "<name> is linked."
 *
 * A link that fails comes back to step 1 with why on a line above the
 * buttons; words that did not match are cleared, since the new device shows
 * new ones at once. Closing the pop-up before step 3 ends the link.
 */

#pragma once

#include <QDialog>
#include <QPointer>
#include <QVector>

class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;

namespace synapsys::controller { class LinkController; }

/**
 * @class LinkDeviceDialog
 * @brief Links a new device from this one.
 */
class LinkDeviceDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @brief Builds the pop-up at the step the link is at: the words, or a transfer still going on.
     * @param link Linking a device.
     * @param ownName The account's name, as the confirmation says it.
     * @param parent Parent widget.
     */
    LinkDeviceDialog(synapsys::controller::LinkController* link, const QString& ownName, QWidget* parent = nullptr);

    /** @brief Leaves the count of open pop-ups. */
    ~LinkDeviceDialog() override;

    /** @return Whether one is open anywhere: a link that ends while none is gets a notice of its own. */
    static bool anyOpen() { return open_ > 0; }

    /** @brief Closing before the account is on its way ends the link; after, it goes on. */
    void done(int result) override;

    /** @return The board's width: the wrapped lines' own wish for more is not taken. */
    QSize sizeHint() const override { return QSize(minimumWidth(), QDialog::sizeHint().height()); }

protected:
    /** @brief Space and Enter in a word field go to the next one. */
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /** @brief Which step is shown. */
    enum class Step { Words, Confirm, Sending, Linked };

    /** @brief Shows a step. */
    void showStep(Step step);

    /** @brief Follows the link's state. */
    void onStateChanged();

    /**
     * @brief A word field was typed into: a pasted phrase spread out, a word completed, marks set again.
     * @param index Which field.
     * @param text What it holds now.
     */
    void onWordEdited(int index, const QString& text);

    /** @brief Marks every field holding what is not a word of the list, and lets Next go once all six are. */
    void refreshWords();

    /** @brief Joins the link with the words typed. */
    void next();

    /** @brief Says how far the account is on its way. */
    void refreshProgress();

    /**
     * @brief Back to the words, saying why the link did not go through.
     * @param error LinkController::error().
     * @param retryAfterSeconds For RATE_LIMITED, how long to wait.
     */
    void onFailed(const QString& error, int retryAfterSeconds);

    QPointer<synapsys::controller::LinkController> link_;
    QString ownName_;

    /** @brief The name the new device was given, for the steps after the confirmation. */
    QString newName_;

    /** @brief The steps, one shown at a time: hidden ones take no room, so the pop-up is as tall as the one shown. */
    QWidget* steps_ = nullptr;
    QVector<QWidget*> pages_;
    Step step_ = Step::Words;

    // Step 1.
    QVector<QLineEdit*> words_;
    QVector<int> typedLength_;
    QLabel* wordsError_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QPushButton* next_ = nullptr;

    // Step 2.
    QLabel* confirmText_ = nullptr;
    QLineEdit* name_ = nullptr;
    QPushButton* deny_ = nullptr;
    QPushButton* accept_ = nullptr;

    // Step 3.
    QLabel* progressText_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* closeSending_ = nullptr;

    // Step 4.
    QLabel* linkedText_ = nullptr;
    QPushButton* doneButton_ = nullptr;

    /** @brief A field's text is being set from here, not typed. */
    bool settingWords_ = false;

    /** @brief How many are open; counted, never looked for among a window's children, which may be going. */
    static inline int open_ = 0;
};
