#include "DmPeerTrust.h"
#include "DmSessionController.h"
#include "DmNames.h"

#include <QCoreApplication>
#include <QDebug>

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/store/dm/DmPeerIdentityStore.h"
#include "src/vault/LocalVault.h"
#include "src/ui/dm/SafetyNumberDialog.h"
#include "src/ui/dm/DmConversationsView.h"
#include "src/ui/shell/Overlay.h"
#include "src/controllers/core/UiController.h"
#include "ui_chatPage.h"

namespace synapsys::controller {

void DmPeerTrust::showWords(const QString& peerKey) {
    const QString accountId = owner_.session_->dmAccountId();
    const QByteArray masterKey = owner_.session_->dmMasterKey();
    if (accountId.isEmpty() || masterKey.isEmpty()) return;

    const auto peer = network::DmPeerIdentityStore::load(accountId, peerKey, masterKey);
    reportDamaged();
    if (!peer.isValid()) {
        // Nothing pinned yet: no keys have been exchanged with this person, so
        // there is no number for the two of you to compare.
        owner_.prompts_->warn(
            QCoreApplication::translate("DmSessionController", "messageBox.noSafetyNumber.title"),
            QCoreApplication::translate("DmSessionController", "messageBox.noSafetyNumber.body"));
        return;
    }

    const QString number = safetyNumberWith(peerKey, peer.dhPublicKey, peer.signPublicKey);
    const QString peerName = dmnames::onServer(peerKey, owner_.uiController_->getUsersTreeModel());
    auto* dialog = new SafetyNumberDialog(peerName.isEmpty() ? peerKey : peerName, number, peer.verified, peer.verifiedAtMs);

    // Rejected means the user closed without deciding - leave the stored state
    // exactly as it was rather than rewriting it with itself. The keys are read
    // again when the answer comes: they must still be the ones the words were of.
    const QByteArray shownDh = peer.dhPublicKey;
    const QByteArray shownSign = peer.signPublicKey;
    connect(dialog, &QDialog::accepted, this, [this, dialog, accountId, peerKey, shownDh, shownSign] {
        if (owner_.session_->dmAccountId() != accountId) return;
        const auto now = network::DmPeerIdentityStore::load(accountId, peerKey, owner_.session_->dmMasterKey());
        if (now.dhPublicKey != shownDh || now.signPublicKey != shownSign) {
            qWarning() << "DM: the keys of" << peerKey << "changed while their safety words were up; nothing recorded";
            return;
        }
        markVerified(peerKey, dialog->verified(), QStringLiteral("words"));
    });

    // Its own title, with the cross beside it.
    ui::Overlay::openSelfTitled(dialog, owner_.ui_->dmConversationsView->window());
}

QString DmPeerTrust::safetyNumberFor(const QString& peerKey) const {
    const QString accountId = owner_.session_->dmAccountId();
    if (accountId.isEmpty() || owner_.session_->dmMasterKey().isEmpty()) return {};

    const auto peer = network::DmPeerIdentityStore::load(accountId, peerKey, owner_.session_->dmMasterKey());
    if (!peer.isValid()) return {};
    return safetyNumberWith(peerKey, peer.dhPublicKey, peer.signPublicKey);
}

QString DmPeerTrust::safetyNumberWith(const QString& peerKey, const QByteArray& dhPublicKey, const QByteArray& signPublicKey) const {
    const auto& own = owner_.session_->dmIdentity();
    if (dhPublicKey.isEmpty() || signPublicKey.isEmpty() || own.dhPublicKey.isEmpty()) return {};
    return network::DmPeerIdentityStore::safetyNumber(owner_.self(), own.dhPublicKey, own.signPublicKey, owner_.here(peerKey),
                                                      dhPublicKey, signPublicKey);
}

bool DmPeerTrust::markVerified(const QString& peerKey, bool verified, const QString& by) {
    const QString accountId = owner_.session_->dmAccountId();
    if (accountId.isEmpty() || owner_.session_->dmMasterKey().isEmpty()) return false;

    try {
        network::DmPeerIdentityStore::setVerified(accountId, peerKey, owner_.session_->dmMasterKey(), verified, by);
    } catch (const std::exception& e) {
        qWarning() << "DM: could not record the verified state of" << peerKey << "-" << e.what();
        return false;
    }
    emit verifiedChanged(peerKey, verified);
    return true;
}

bool DmPeerTrust::pinVerified(const QString& peerKey, const QByteArray& dhPublicKey, const QByteArray& signPublicKey,
                              const QString& by) {
    const QString accountId = owner_.session_->dmAccountId();
    const QByteArray masterKey = owner_.session_->dmMasterKey();
    if (accountId.isEmpty() || masterKey.isEmpty() || peerKey == owner_.ownUserId()) return false;

    // What a human compared is the key shown now: pinned in place of anything held, then marked.
    const auto held = network::DmPeerIdentityStore::load(accountId, peerKey, masterKey);
    const bool same = held.isValid() && held.dhPublicKey == dhPublicKey && held.signPublicKey == signPublicKey;

    // A contact link compared nothing with a human: it never replaces a key pinned, and never turns a
    // verification by words or in a call into one by link.
    if (by == QLatin1String("link") && held.isValid()) {
        if (!same) {
            qWarning() << "DM: a contact link for" << peerKey << "holds another key than the one pinned; not replaced";
            return false;
        }
        if (held.verified) return true;
    }
    try {
        if (!same) network::DmPeerIdentityStore::pin(accountId, peerKey, masterKey, dhPublicKey, signPublicKey, knownName(peerKey));
        network::DmPeerIdentityStore::setVerified(accountId, peerKey, masterKey, true, by);
    } catch (const std::exception& e) {
        qWarning() << "DM: could not pin the checked identity of" << peerKey << "-" << e.what();
        return false;
    }
    reportDamaged();

    // A key replaced: sessions made with the old one are of no use, and are set up again when needed.
    if (held.isValid() && !same) owner_.invalidateSessions(peerKey);
    emit verifiedChanged(peerKey, true);
    return true;
}

void DmPeerTrust::fetchIdentity(const QString& peerKey) {
    if (peerKey.isEmpty() || owner_.session_->dmAccountId().isEmpty()) return;
    wanted_.insert(peerKey);
    owner_.socketManager_->requestDmIdentity(peerKey);
}

void DmPeerTrust::refreshBadge(const QString& peerKey) {
    const QString accountId = owner_.session_->dmAccountId();
    const QByteArray masterKey = owner_.session_->dmMasterKey();
    if (accountId.isEmpty() || masterKey.isEmpty()) return;

    const auto peer = network::DmPeerIdentityStore::load(accountId, peerKey, masterKey);
    emit verifiedChanged(peerKey, peer.isValid() && peer.verified);
    reportDamaged();
}

void DmPeerTrust::reportDamaged() {
    if (!network::DmPeerIdentityStore::takeDamaged()) return;

    QMetaObject::invokeMethod(this, [this] {
        owner_.prompts_->warn(
            QCoreApplication::translate("DmSessionController", "messageBox.dmPeersDamaged.title"),
            QCoreApplication::translate("DmSessionController", "messageBox.dmPeersDamaged.body"));
    }, Qt::QueuedConnection);
}

QString DmPeerTrust::knownName(const QString& peerKey) const {
    const QString knownAs = dmnames::username(peerKey, owner_.uiController_->getUsersTreeModel());
    return knownAs == peerKey ? QString() : knownAs;
}

bool DmPeerTrust::trustIdentity(const QString& peerKey, const QByteArray& dhPublicKey, const QByteArray& signPublicKey) {
    const QString accountId = owner_.session_->dmAccountId();
    const QByteArray masterKey = owner_.session_->dmMasterKey();
    if (accountId.isEmpty() || masterKey.isEmpty()) {
        qWarning() << "No open vault; refusing to agree a DM key with" << peerKey;
        return false;
    }

    using Trust = network::DmPeerIdentityStore::Trust;
    const Trust trust = network::DmPeerIdentityStore::check(accountId, peerKey, masterKey, dhPublicKey, signPublicKey);
    const QString name = knownName(peerKey);
    reportDamaged();

    // A key is agreed on only once it is pinned: one that cannot be written
    // (a full disk, a read-only folder) ends the handshake, not the app.
    const auto pinKeys = [&]() {
        try {
            network::DmPeerIdentityStore::pin(accountId, peerKey, masterKey, dhPublicKey, signPublicKey, name);
            return true;
        } catch (const std::exception& e) {
            qWarning() << "DM: could not pin the identity of" << peerKey << "-" << e.what();
            return false;
        }
    };

    // A name that could not be written is no reason to refuse a key that matches.
    if (trust == Trust::Match) {
        try {
            network::DmPeerIdentityStore::noteName(accountId, peerKey, masterKey, name);
        } catch (const std::exception& e) {
            qWarning() << "DM: could not note the name of" << peerKey << "-" << e.what();
        }
        return true;
    }

    // The login may have ended or another vault opened while asked; a key a rotation replaced meanwhile is still this vault's.
    const auto stillThisVault = [&] {
        return owner_.session_->dmAccountId() == accountId && network::LocalVault::isSucceededBy(masterKey, owner_.session_->dmMasterKey());
    };

    if (trust == Trust::FirstContact) {
        // First contact for these keys under a name already talked to on another account: told, nothing pinned unless they go on.
        if (network::DmPeerIdentityStore::nameTakenByAnother(accountId, peerKey, masterKey, name)) {
            const bool goOn = owner_.prompts_->confirm(
                QCoreApplication::translate("DmSessionController", "messageBox.dmSameNameNewAccount.title"),
                QCoreApplication::translate("DmSessionController", "messageBox.dmSameNameNewAccount.body").arg(name));
            if (!goOn || !stillThisVault()) return false;
        }

        if (!pinKeys()) return false;
        qInfo() << "Pinned DM identity for" << peerKey << "- safety number" << safetyNumberWith(peerKey, dhPublicKey, signPublicKey);
        return true;
    }

    // A reinstall looks just like a server handing over a key it can read: only the user can tell, so ask, stakes plain.
    const QString peerName = dmnames::onServer(peerKey, owner_.uiController_->getUsersTreeModel());
    const bool accept = owner_.prompts_->confirm(
        QCoreApplication::translate("DmSessionController", "messageBox.dmIdentityChanged.title"),
        QCoreApplication::translate("DmSessionController", "messageBox.dmIdentityChanged.body")
            .arg(peerName.isEmpty() ? peerKey : peerName));
    if (!accept) {
        qWarning() << "DM identity change rejected for" << peerKey << "- no key agreed.";
        return false;
    }
    if (!stillThisVault()) {
        qWarning() << "The account changed while the identity question was up; not pinning for" << peerKey;
        return false;
    }

    if (!pinKeys()) return false;
    qWarning() << "DM identity change accepted for" << peerKey << "- new safety number" << safetyNumberWith(peerKey, dhPublicKey, signPublicKey);
    return true;
}

}
