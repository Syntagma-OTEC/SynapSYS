/**
 * @file BlockedUsers.cpp
 * @brief Implementation of BlockedUsers.h.
 * @author SashexSRB
 */

#include "BlockedUsers.h"
#include "LocalBlocks.h"
#include "src/vault/LocalVault.h"
#include "src/model/PeerRef.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>

#include <algorithm>

namespace synapsys::network {

namespace {
    const QString kDisplayKey = QStringLiteral("privacy/blockedMessages");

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

        // A linked server's person: by their server's fingerprint, never read as someone here.
        if (o.contains("server")) {
            const Pending p{ peer::normalFingerprint(o.value("server").toString()), id, at };
            if (p.fingerprint.isEmpty() || !model::ids::isUserId(id) || id.toULongLong() >= (quint64(1) << 63)) continue;
            if (!takeRemote(p)) pending_.append(p);
            continue;
        }
        if (model::ids::isUserId(id)) blocks_.insert(id, at);
    }

    // What only this device holds is no server's to say: kept through every login's list.
    const QHash<QString, qint64>& local = LocalBlocks::instance().blocks();
    for (auto it = local.constBegin(); it != local.constEnd(); ++it)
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

void BlockedUsers::apply(const QString& peerKey, bool blocked, qint64 atMs) {
    if (!peer::isKey(peerKey)) return;

    if (blocked) {
        if (blocks_.contains(peerKey) || blocks_.size() >= kMaxEntries) return;
        blocks_.insert(peerKey, qMax<qint64>(0, atMs));
    } else if (blocks_.remove(peerKey) == 0) {
        return;
    }

    // An address nobody was found at: its block is this device's alone, kept here across restarts (limits 3a.12).
    if (peer::isUnanswered(peerKey)) LocalBlocks::instance().set(peerKey, blocked, blocks_.value(peerKey));

    emit changed(peerKey);
}

void BlockedUsers::takeLocal(const QHash<QString, qint64>& local) {
    bool added = false;
    for (auto it = local.constBegin(); it != local.constEnd(); ++it)
        if (!blocks_.contains(it.key()) && blocks_.size() < kMaxEntries) {
            blocks_.insert(it.key(), it.value());
            added = true;
        }
    if (added) emit changed(QString());
}

void BlockedUsers::setDisplay(Display display) {
    if (display == display_) return;

    display_ = display;
    QSettings().setValue(kDisplayKey, display == Display::Hidden ? QStringLiteral("hidden") : QStringLiteral("placeholder"));
    emit displayChanged();
}

void BlockedUsers::noteBlockedBy(const QString& peerKey) {
    if (!peer::isKey(peerKey) || blockedBy_.contains(peerKey)) return;

    blockedBy_.insert(peerKey);
    emit blockedByChanged(peerKey);
}

void BlockedUsers::forgetBlockedBy(const QString& peerKey) {
    if (blockedBy_.remove(peerKey)) emit blockedByChanged(peerKey);
}

}
