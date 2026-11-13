/**
 * @file BlockedUsers.cpp
 * @brief Implementation of BlockedUsers.h.
 * @author SashexSRB
 */

#include "BlockedUsers.h"
#include "PeerRef.h"

#include <QJsonObject>
#include <QSettings>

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

    // No more than the server would keep: a list past it did not come from one.
    for (const QJsonValue& v : blocks) {
        if (blocks_.size() >= kMaxEntries) break;

        const QJsonObject o = v.toObject();
        const QString id = o.value("userId").toString();
        if (isUserId(id)) blocks_.insert(id, qMax<qint64>(0, o.value("at").toString().toLongLong()));
    }

    emit changed(QString());
}

void BlockedUsers::clear() {
    const bool had = !blocks_.isEmpty();
    blocks_.clear();
    blockedBy_.clear();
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

    emit changed(userId);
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
