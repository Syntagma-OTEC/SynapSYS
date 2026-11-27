/**
 * @file LinkDeviceDialog.h
 * @brief "Link a device": the new device's six words typed in, the device confirmed and named, the account sent.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/dialogs/PopupDialog.h"

#include <QPointer>
#include <QVector>

class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;

namespace synapsys::controller { class LinkController; }

/** @brief Links a new device from this one. */
class LinkDeviceDialog : public synapsys::ui::PopupDialog {
    Q_OBJECT
public:
    /** @brief Builds the pop-up at the step the link is at: the words, or a transfer still going on. */
    LinkDeviceDialog(synapsys::controller::LinkController* link, const QString& ownName, QWidget* parent = nullptr);

    /** @brief Leaves the count of open pop-ups. */
    ~LinkDeviceDialog() override;

    /** @return Whether one is open anywhere: a link that ends while none is gets a notice of its own. */
    static bool anyOpen() { return open_ > 0; }

    /** @brief Closing before the account is on its way ends the link; after, it goes on. */
    void done(int result) override;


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

    /** @brief A word field was typed into: a pasted phrase spread out, a word completed, marks set again. */
    void onWordEdited(int index, const QString& text);

    /** @brief Marks every field holding what is not a word of the list, and lets Next go once all six are. */
    void refreshWords();

    /** @brief Joins the link with the words typed. */
    void next();

    /** @brief Says how far the account is on its way. */
    void refreshProgress();

    /** @brief Back to the words, saying why the link did not go through. */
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
