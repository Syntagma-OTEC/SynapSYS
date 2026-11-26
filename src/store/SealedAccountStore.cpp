#include "SealedAccountStore.h"

#include "src/vault/LocalVault.h"

#include <QDebug>
#include <QVector>

#include <sodium.h>

namespace synapsys::network {

SealedAccountStore::SealedAccountStore(QString (*pathFor)(const QString& accountId)) : pathFor_(pathFor) {}

void SealedAccountStore::open(const QString& accountId, const QByteArray& masterKey) {
    close();
    const QString path = pathFor_(accountId);
    if (masterKey.isEmpty() || path.isEmpty()) return;

    accountId_ = accountId;
    masterKey_ = QByteArray(masterKey.constData(), masterKey.size());

    // Sealed under another key (a reset vault) or damaged: nothing in it can be read, and nothing else stops.
    QJsonObject saved;
    try {
        saved = LocalVault::readSealedJson(path, masterKey_);
    } catch (const std::exception& e) {
        qWarning() << metaObject()->className() << "could not be opened:" << e.what();
    }
    readPlain(saved);
}

void SealedAccountStore::close() {
    accountId_.clear();
    if (!masterKey_.isEmpty()) sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_.clear();
    clearState();
}

void SealedAccountStore::replaceKey(const QByteArray& newKey) {
    if (!isOpen() || newKey.isEmpty()) return;

    sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_ = QByteArray(newKey.constData(), newKey.size());
}

void SealedAccountStore::save() const {
    if (!isOpen()) return;

    try {
        LocalVault::writeSealedJson(pathFor_(accountId_), masterKey_, writePlain());
    } catch (const std::exception& e) {
        qWarning() << metaObject()->className() << "could not be saved:" << e.what();
    }
}

namespace SealedStores {

namespace {
    QVector<SealedAccountStore& (*)()>& all() {
        static QVector<SealedAccountStore& (*)()> stores;
        return stores;
    }
}

bool add(SealedAccountStore& (*instance)()) {
    all().append(instance);
    return true;
}

void openAll(const QString& accountId, const QByteArray& masterKey) {
    for (auto instance : std::as_const(all())) instance().open(accountId, masterKey);
}

void closeAll() {
    for (auto instance : std::as_const(all())) instance().close();
}

void replaceKeyAll(const QByteArray& newKey) {
    for (auto instance : std::as_const(all())) instance().replaceKey(newKey);
}

}

}
