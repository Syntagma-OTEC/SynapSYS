/**
 * @file SafetyNumberDialog.h
 * @brief Shows a conversation's safety number so it can be compared out of band.
 * @author SashexSRB
 *
 * Pinning catches a key that changes after you have talked to someone. It
 * cannot catch one substituted at first contact, because there is nothing to
 * compare against. Reading this number to the other person over a channel the
 * server does not control is the only thing that closes that.
 */

#pragma once

#include <QDialog>
#include <QString>

/**
 * @class SafetyNumberDialog
 * @brief Displays the safety number and records whether the user confirmed it.
 */
class SafetyNumberDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @brief Builds the dialog for one conversation.
     * @param peerName Who this conversation is with, for the explanation.
     * @param safetyNumber The value both sides should see, from
     *        DmPeerIdentityStore::safetyNumber().
     * @param alreadyVerified Whether the user has confirmed this before.
     * @param parent Parent widget.
     */
    explicit SafetyNumberDialog(const QString& peerName,
                                const QString& safetyNumber,
                                bool alreadyVerified,
                                QWidget* parent = nullptr);

    /**
     * @brief The verified state the user chose.
     *
     * Only meaningful when exec() returned Accepted; a dismissed dialog changes
     * nothing.
     *
     * @return true if they confirmed the number matches.
     */
    bool verified() const { return verified_; }

private:
    /** @brief What the user chose, read back by verified(). */
    bool verified_ = false;
};
