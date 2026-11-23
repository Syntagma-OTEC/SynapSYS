/**
 * @file KeyLogAlarmDialog.h
 * @brief The key log banner's Details (17b-2): both signed heads, "Copy proof", "Mark as resolved"; or why the log
 *        cannot be verified.
 * @author SashexSRB
 *
 * An in-app pop-up (Overlay::open()) over the red banner of KeyLogAlarm. It
 * shows the two heads the server signed that cannot both be true, and copies
 * the evidence as JSON (KeyLogStore::Contradiction::toEvidence()) for the
 * server's owner, or anyone, to check. Nothing is sent anywhere by it. Once
 * the server's owner explained it, "Mark as resolved" (confirmed in a second
 * pop-up) clears that one contradiction on this device.
 *
 * Over the amber banner instead: the head held and the one that waited too
 * long for its proof, and what that means.
 */

#pragma once

#include "src/store/KeyLogStore.h"
#include "src/ui/base/dialogs/PopupDialog.h"

#include <QString>

class QPushButton;
class QVBoxLayout;

/**
 * @class KeyLogAlarmDialog
 * @brief Shows one contradiction of the server's key log.
 */
class KeyLogAlarmDialog : public synapsys::ui::PopupDialog {
    Q_OBJECT
public:
    /**
     * @param contradiction The newest one standing.
     * @param viaName The conversation's name whose head disagreed; empty when this device found it itself.
     * @param others How many more stand besides it: the notes then say how many in all.
     * @param serverName For a linked server's log (17g-2): its alias here; empty for this server's.
     * @param fingerprint That server's fingerprint as shown (groups of four); empty for this server's.
     * @param parent Parent widget.
     */
    KeyLogAlarmDialog(const synapsys::network::KeyLogStore::Contradiction& contradiction, const QString& viaName, int others,
                      const QString& serverName = QString(), const QString& fingerprint = QString(), QWidget* parent = nullptr);

    /**
     * @brief "Cannot verify": a head waited too long for its proof.
     * @param held The head this device holds.
     * @param waiting The head waiting longest.
     * @param sinceMs When it was first kept.
     * @param failures Its failed checks.
     * @param parent Parent widget.
     */
    KeyLogAlarmDialog(const synapsys::network::keylog::SignedHead& held, const synapsys::network::keylog::SignedHead& waiting,
                      qint64 sinceMs, int failures, QWidget* parent = nullptr);

    /** @return The JSON "Copy proof" puts on the clipboard; empty for "cannot verify". */
    QString proofText() const { return proof_; }

signals:
    /** @brief "Mark as resolved" was confirmed for the contradiction @p id. */
    void resolveConfirmed(const QString& id);

protected:
    void showEvent(QShowEvent* event) override;

private:
    QVBoxLayout* setUp(const QString& iconColor);
    QWidget* headBox(const QString& title, const synapsys::network::keylog::SignedHead& head);
    void copyProof();
    void askResolve();

    QString proof_;
    QString id_;                     ///< The contradiction shown; empty for "cannot verify".
    bool danger_ = true;             ///< The red card border (a contradiction).
    QPushButton* copy_ = nullptr;
    QPushButton* resolve_ = nullptr;
};
