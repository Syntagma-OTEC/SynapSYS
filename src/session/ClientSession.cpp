#include "ClientSession.h"

#include <sodium.h>

namespace synapsys::session {

namespace {

/**
 * @brief Best-effort scrub of a QByteArray.
 *
 * QByteArray is implicitly shared, so this only reliably clears the bytes when
 * this instance holds the sole reference. It is deliberately not presented as a
 * security guarantee — see the warning on DmIdentity.
 */
void scrub(QByteArray& buffer) {
    if (!buffer.isEmpty()) {
        buffer.detach();   // ensure we are zeroing our own copy, not a shared one
        sodium_memzero(buffer.data(), static_cast<size_t>(buffer.size()));
    }
    buffer.clear();
}

void scrub(QString& text) {
    if (!text.isEmpty()) {
        text.detach();
        sodium_memzero(text.data(), static_cast<size_t>(text.size()) * sizeof(QChar));
    }
    text.clear();
}

} // namespace

void DmIdentity::clear() {
    scrub(dhPublicKey);
    scrub(dhPrivateKey);
    scrub(signPublicKey);
    scrub(signPrivateKey);
}

ClientSession::ClientSession(QObject* parent)
    : QObject(parent) {}

void ClientSession::setUser(const model::User& user) {
    user_          = user;
    authenticated_ = true;
    emit userChanged(user_);
}

void ClientSession::setCurrentChannelId(quint64 channelId) {
    if (currentChannelId_ == channelId) return;
    currentChannelId_ = channelId;
    emit currentChannelChanged(currentChannelId_);
}

void ClientSession::setCurrentDmPeerId(const QString& peerUserId) {
    if (currentDmPeerId_ == peerUserId) return;
    currentDmPeerId_ = peerUserId;
    emit currentDmPeerChanged(currentDmPeerId_);
}

void ClientSession::setDmIdentity(const QString& accountId,
                                  const QString& storagePassword,
                                  const DmIdentity& identity) {
    dmAccountId_       = accountId;
    dmStoragePassword_ = storagePassword;
    dmIdentity_        = identity;
    emit dmIdentityChanged();
}

void ClientSession::clear() {
    user_             = model::User{};
    authenticated_    = false;
    currentChannelId_ = 0;
    currentDmPeerId_.clear();

    dmAccountId_.clear();
    scrub(dmStoragePassword_);
    dmIdentity_.clear();

    emit cleared();
}

} // namespace synapsys::session
