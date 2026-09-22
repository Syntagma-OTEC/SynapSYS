/**
* @file SafetyNumberDialog.h
 * @brief Shows a conversation's safety number so it can be compared out of band.
 * @author SashexSRB
 *
 * Pinning (DmPeerIdentityStore) catches a key that changes after you have
 * talked to someone. It cannot catch one that was already substituted the very
 * first time, because there is nothing to compare against. Reading this number
 * to the other person over a channel the server does not control is what closes
 * that, and it is the only thing that can.
 */

#pragma once

#include <QDialog>
#include <QString>

class SafetyNumberDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @brief Constructs the dialog.
     * @param peerName     Who this conversation is with, for the explanation.
     * @param safetyNumber The value both sides should see, from
     *        DmPeerIdentityStore::safetyNumber().
     * @param alreadyVerified Whether the user has confirmed this before.
     */
    explicit SafetyNumberDialog(const QString& peerName,
                                const QString& safetyNumber,
                                bool alreadyVerified,
                                QWidget* parent = nullptr);

    /**
     * @brief The verified state the user chose, read after exec().
     *
     * Only meaningful when exec() returned Accepted; a dismissed dialog changes
     * nothing.
     */
    bool verified() const { return verified_; }

private:
    bool verified_ = false;
};
