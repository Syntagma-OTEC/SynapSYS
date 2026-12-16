#include "SealedAccountStore.h"

#include "src/vault/SealedFiles.h"
#include "src/platform/DevicePrivateFile.h"

#include <QDebug>
#include <QFileInfo>
#include <QVector>

#include <sodium.h>

namespace synapsys::network {

SealedAccountStore::SealedAccountStore(StorePolicy policy) : policy_(policy) {}

void SealedAccountStore::open(const QString& accountId, const QByteArray& masterKey) {
    close();
    const QString path = policy_.pathFor(accountId);
    if (masterKey.isEmpty() || path.isEmpty()) return;

    accountId_ = accountId;
    masterKey_ = QByteArray(masterKey.constData(), masterKey.size());

    // Damaged, or from a later client: nothing in it is read, nothing written over it, and nothing else stops.
    QJsonDocument saved;
    try {
        saved = SealedFiles::readSealed(path, masterKey_);
    } catch (const std::exception& e) {
        qWarning() << metaObject()->className() << "could not be opened, left as it is:" << e.what();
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

bool SealedAccountStore::isReadOnly() const {
    return isOpen() && synapsys::utils::DevicePrivateFile::held(policy_.pathFor(accountId_));
}

void SealedAccountStore::save() const {
    // Not open yet: what a store holds before its account opens is saved by its open().
    if (!isOpen() || isReadOnly()) return;

    try {
        SealedFiles::writeSealed(policy_.pathFor(accountId_), masterKey_, writePlain());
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

    QVector<StorePolicy>& files() {
        static QVector<StorePolicy> others;
        return others;
    }
}

bool add(SealedAccountStore& (*instance)()) {
    all().append(instance);
    return true;
}

bool addFile(StorePolicy policy) {
    files().append(policy);
    return true;
}

QSet<QString> linkFiles(const QString& accountId) {
    QVector<StorePolicy> policies = files();
    for (auto instance : std::as_const(all())) policies.append(instance().policy());

    QSet<QString> names;
    for (const StorePolicy& p : std::as_const(policies)) {
        const QString path = p.linkExport ? p.pathFor(accountId) : QString();
        if (!path.isEmpty()) names.insert(QFileInfo(path).fileName());
    }
    return names;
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
