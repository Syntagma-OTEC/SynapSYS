/**
 * @file BlockedUsers.cpp
 * @brief Implementation of BlockedUsers.h.
 * @author SashexSRB
 */

#include "BlockedUsers.h"
#include "LocalVault.h"
#include "PeerRef.h"

#include <QDebug>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>

#include <sodium.h>

#include <algorithm>

namespace synapsys::network {

namespace {
    const QString kDisplayKey = QStringLiteral("privacy/blockedMessages");

    /** @return Whether @p id is a userId in its one written form, or a linked server's person (PeerRef.h, 17g-2). */
    bool isUserId(const QString& id) {
        if (peer::isRemote(id)) return true;
        bool ok = false;
        return id.size() <= 20 && id.toULongLong(&ok) != 0 && ok && id == QString::number(id.toULongLong());
    }
}

BlockedUsers& BlockedUsers::instance() {
    static BlockedUsers list;
    return list;
}

BlockedUsers::BlockedUsers() {
    const QString saved = QSettings().value(kDisplayKey).toString();
    display_ = saved == QLatin1String("hidden") ? Display::Hidden : Display::Placeholder;
}

void BlockedUsers::reset(const QJsonArray& blocks) {
    blocks_.clear();
    blockedBy_.clear();
    pending_.clear();

    // No more than the server would keep: a list past it did not come from one.
    for (const QJsonValue& v : blocks) {
        if (blocks_.size() + pending_.size() >= kMaxEntries) break;

        const QJsonObject o = v.toObject();
        const QString id = o.value("userId").toString();
        const qint64 at = qMax<qint64>(0, o.value("at").toString().toLongLong());

        // A linked server's person (17g-3): by their server's fingerprint, never read as someone here.
        if (o.contains("server")) {
            const Pending p{ peer::normalFingerprint(o.value("server").toString()), id, at };
            if (p.fingerprint.isEmpty() || !peer::isUserId(id) || id.toULongLong() >= (quint64(1) << 63)) continue;
            if (!takeRemote(p)) pending_.append(p);
            continue;
        }
        if (!peer::isRemote(id) && isUserId(id)) blocks_.insert(id, at);
    }

    // What only this device holds is no server's to say (17g-7): kept through every login's list.
    for (auto it = local_.constBegin(); it != local_.constEnd(); ++it)
        if (blocks_.size() < kMaxEntries) blocks_.insert(it.key(), it.value());

    emit changed(QString());
}

bool BlockedUsers::takeRemote(const Pending& p) {
    const QString tag = resolver_ ? resolver_(p.fingerprint) : QString();
    const QString key = peer::remoteKey(tag, p.userId);
    if (key.isEmpty()) return false;

    if (!blocks_.contains(key) && blocks_.size() < kMaxEntries) blocks_.insert(key, p.atMs);
    return true;
}

void BlockedUsers::resolvePending() {
    if (pending_.isEmpty()) return;

    const int before = static_cast<int>(pending_.size());
    pending_.erase(std::remove_if(pending_.begin(), pending_.end(), [this](const Pending& p) { return takeRemote(p); }),
                   pending_.end());
    if (pending_.size() != before) emit changed(QString());
}

void BlockedUsers::clear() {
    const bool had = !blocks_.isEmpty();
    blocks_.clear();
    blockedBy_.clear();
    pending_.clear();
    if (had) emit changed(QString());
}

void BlockedUsers::apply(const QString& userId, bool blocked, qint64 atMs) {
    if (!isUserId(userId)) return;

    if (blocked) {
        if (blocks_.contains(userId) || blocks_.size() >= kMaxEntries) return;
        blocks_.insert(userId, qMax<qint64>(0, atMs));
    } else if (blocks_.remove(userId) == 0) {
        return;
    }

    // An address nobody was found at: its block is this device's alone, kept here across restarts (limits 3a.12).
    if (peer::isUnanswered(userId)) {
        if (blocked) local_.insert(userId, blocks_.value(userId));
        else local_.remove(userId);
        saveLocal();
    }

    emit changed(userId);
}

void BlockedUsers::openLocal(const QString& accountId, const QByteArray& masterKey) {
    closeLocal();
    const QString path = localPathFor(accountId);
    if (masterKey.isEmpty() || path.isEmpty()) return;
    localAccount_ = accountId;
    localKey_ = QByteArray(masterKey.constData(), masterKey.size());

    // Only unanswered addresses, no more than the list holds: a file changed by hand is read no further.
    if (QFile::exists(path)) {
        try {
            const QJsonObject envelope = LocalVault::readJson(path);
            QByteArray plain = envelope.contains("cipher") ? LocalVault::open(localKey_, envelope) : QByteArray();
            const QJsonArray saved = QJsonDocument::fromJson(plain).object().value("blocks").toArray();
            sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
            for (const QJsonValue& v : saved) {
                if (local_.size() >= kMaxEntries) break;
                const QJsonObject o = v.toObject();
                const QString id = o.value("id").toString();
                if (peer::isUnanswered(id)) local_.insert(id, qMax<qint64>(0, o.value("at").toString().toLongLong()));
            }
        } catch (const std::exception& e) {
            qWarning() << "BlockedUsers: could not open this device's blocks:" << e.what();
        }
    }

    bool added = false;
    for (auto it = local_.constBegin(); it != local_.constEnd(); ++it)
        if (!blocks_.contains(it.key()) && blocks_.size() < kMaxEntries) {
            blocks_.insert(it.key(), it.value());
            added = true;
        }
    if (added) emit changed(QString());
}

void BlockedUsers::closeLocal() {
    local_.clear();
    localAccount_.clear();
    if (!localKey_.isEmpty()) sodium_memzero(localKey_.data(), static_cast<size_t>(localKey_.size()));
    localKey_.clear();
}

void BlockedUsers::replaceKey(const QByteArray& newKey) {
    if (localKey_.isEmpty() || newKey.isEmpty()) return;

    sodium_memzero(localKey_.data(), static_cast<size_t>(localKey_.size()));
    localKey_ = QByteArray(newKey.constData(), newKey.size());
}

void BlockedUsers::saveLocal() const {
    if (localAccount_.isEmpty() || localKey_.isEmpty()) return;
    QJsonArray blocks;
    for (auto it = local_.constBegin(); it != local_.constEnd(); ++it)
        blocks.append(QJsonObject{ { "id", it.key() }, { "at", QString::number(it.value()) } });

    // Losing a save costs a block set again, never a message.
    try {
        QByteArray plain = QJsonDocument(QJsonObject{ { "blocks", blocks } }).toJson(QJsonDocument::Compact);
        const QJsonObject envelope = LocalVault::seal(localKey_, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        LocalVault::writeJsonAtomically(localPathFor(localAccount_), envelope);
    } catch (const std::exception& e) {
        qWarning() << "BlockedUsers: could not save this device's blocks:" << e.what();
    }
}

QString BlockedUsers::localPathFor(const QString& accountId) {
    return LocalVault::accountFile(QStringLiteral("blocked_local_"), accountId);
}

void BlockedUsers::setDisplay(Display display) {
    if (display == display_) return;

    display_ = display;
    QSettings().setValue(kDisplayKey, display == Display::Hidden ? QStringLiteral("hidden") : QStringLiteral("placeholder"));
    emit displayChanged();
}

void BlockedUsers::noteBlockedBy(const QString& userId) {
    if (!isUserId(userId) || blockedBy_.contains(userId)) return;

    blockedBy_.insert(userId);
    emit blockedByChanged(userId);
}

void BlockedUsers::forgetBlockedBy(const QString& userId) {
    if (blockedBy_.remove(userId)) emit blockedByChanged(userId);
}

}
