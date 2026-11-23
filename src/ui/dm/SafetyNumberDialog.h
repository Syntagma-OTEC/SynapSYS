/**
 * @file SafetyNumberDialog.h
 * @brief "Verify robin": a conversation's safety words, to compare out of band (board SafetyWords, Phase 17b-1).
 * @author SashexSRB
 *
 * Pinning catches a key that changes after you have talked to someone. It
 * cannot catch one substituted at first contact, because there is nothing to
 * compare against. Reading these words to the other person over a channel the
 * server does not control is the only thing that closes that.
 *
 * The words are the safety number, said as eight words; the number itself is
 * one click away. An in-app pop-up, opened with Overlay::open().
 */

#pragma once

#include "src/ui/base/dialogs/PopupDialog.h"

#include <QString>

class QLabel;
class QPushButton;
class QStackedWidget;

namespace synapsys::ui { class SafetyWordsGrid; }

/**
 * @class SafetyNumberDialog
 * @brief Displays the safety words and records whether the user confirmed them.
 */
class SafetyNumberDialog : public synapsys::ui::PopupDialog {
    Q_OBJECT
public:
    /** @brief What the words are compared for. */
    enum class Purpose {
        Conversation,  ///< A conversation's: They match marks it verified, Remove verification takes that back.
        HeldRequest    ///< A request held until verified: They match accepts it.
    };

    /**
     * @brief Builds the pop-up for one person.
     * @param peerName Who it is with: shown as text, never as markup.
     * @param safetyNumber From DmPeerIdentityStore::safetyNumber(); the words come from it.
     * @param alreadyVerified Whether the user has confirmed it before.
     * @param verifiedAtMs When, for the status line; 0 when not known.
     * @param purpose What They match does.
     * @param parent Parent widget.
     */
    SafetyNumberDialog(const QString& peerName, const QString& safetyNumber, bool alreadyVerified,
                       qint64 verifiedAtMs = 0, Purpose purpose = Purpose::Conversation, QWidget* parent = nullptr);

    /**
     * @brief The verified state the user chose.
     *
     * Only meaningful when the pop-up was accepted; one closed changes nothing.
     */
    bool verified() const { return verified_; }

    /** @return The eight words shown. */
    QStringList words() const;

private:
    void showNumber(bool number);

    bool verified_ = false;
    synapsys::ui::SafetyWordsGrid* grid_ = nullptr;
    QStackedWidget* views_ = nullptr;
    QPushButton* toggle_ = nullptr;
    QPushButton* confirm_ = nullptr;
};
