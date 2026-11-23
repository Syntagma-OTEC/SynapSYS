/**
 * @file NotifySettings.cpp
 * @brief Implementation of NotifySettings.h.
 * @author SashexSRB
 */

#include "NotifySettings.h"
#include "src/vault/LocalVault.h"
#include "src/network/PeerRef.h"

#include <sodium.h>

#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTimer>

#include <algorithm>
#include <limits>

namespace synapsys::network {

namespace {
    bool isId(const QString& id) {
        bool ok = false;
        return id.size() <= 20 && id.toULongLong(&ok) != 0 && ok && id == QString::number(id.toULongLong());
    }

    /** @brief An id for @p kind: a person's may be a linked server's, by store key (PeerRef.h, 17g-2). */
    bool isIdFor(NotifySettings::Kind kind, const QString& id) {
        return isId(id) || (kind == NotifySettings::Kind::Dm && peer::isRemote(id));
    }

    QChar letterOf(NotifySettings::Kind kind) {
        switch (kind) {
            case NotifySettings::Kind::Category: return QLatin1Char('k');
            case NotifySettings::Kind::Dm:       return QLatin1Char('d');
            default:                             return QLatin1Char('c');
        }
    }

    /** @brief A mute in force at @p now. */
    bool mutedAt(const NotifySettings::Settings& p, qint64 now) {
        return p.mutedUntilMs == NotifySettings::kForever || p.mutedUntilMs > now;
    }

    /** @brief The longest a timer waits at once; a later end is reached in steps. */
    constexpr qint64 kLongestWait = 24LL * 3600 * 1000;

    /** @brief The settings group the announcement panel kept its choice per channel in, before. */
    const QString kOldAnnouncementGroup = QStringLiteral("announcements/notify");
}

NotifySettings& NotifySettings::instance() {
    static NotifySettings settings;
    return settings;
}

NotifySettings::NotifySettings() {
    expiry_ = new QTimer(this);
    expiry_->setSingleShot(true);
    connect(expiry_, &QTimer::timeout, this, [this] {
        sweep();
        save();
        // A row's bell, a menu's word: whatever showed the mute shows it over.
        emit changed();
    });
}

QString NotifySettings::keyOf(Kind kind, const QString& id) {
    return QString(letterOf(kind)) + id;
}

qint64 NotifySettings::nowMs() const {
    return clock_ != 0 ? clock_ : QDateTime::currentMSecsSinceEpoch();
}

void NotifySettings::setClockForTests(qint64 ms) {
    clock_ = ms;
    sweep();
}

void NotifySettings::open(const QString& accountId, const QByteArray& masterKey) {
    close();
    if (masterKey.isEmpty() || pathFor(accountId).isEmpty()) return;

    accountId_ = accountId;
    masterKey_ = masterKey;

    const QString path = pathFor(accountId);
    if (QFile::exists(path)) {
        try {
            const QJsonObject envelope = LocalVault::readJson(path);
            QByteArray plain = envelope.contains("cipher") ? LocalVault::open(masterKey_, envelope) : QByteArray();
            const QJsonArray saved = QJsonDocument::fromJson(plain).object().value("places").toArray();
            sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

            // Only what a place can be, each once, no more than the limit: a file changed by hand is read no further.
            for (const QJsonValue& v : saved) {
                if (places_.size() >= kMaxEntries) break;
                const QJsonObject o = v.toObject();
                const QString key = o.value("k").toString();
                if (key.size() < 2 || !QStringLiteral("ckd").contains(key.at(0))
                    || !(isId(key.mid(1)) || (key.at(0) == QLatin1Char('d') && peer::isRemote(key.mid(1)))))
                    continue;

                Settings p;
                const int level = o.value("l").toInt();
                if (level < 0 || level > static_cast<int>(Level::Nothing)) continue;
                p.level = static_cast<Level>(level);
                p.ignoreEveryone = o.value("e").toBool();
                const double until = o.value("m").toDouble();
                p.mutedUntilMs = until == kForever ? kForever : until > 0 && until < 1e15 ? static_cast<qint64>(until) : 0;
                if (!p.isDefault()) places_.insert(key, p);
            }
        } catch (const std::exception& e) {
            qWarning() << "NotifySettings: could not open the saved settings:" << e.what();
        }
    }

    takeOldAnnouncementChoices();
    sweep();
    emit changed();
}

void NotifySettings::close() {
    const bool had = !places_.isEmpty();
    accountId_.clear();
    if (!masterKey_.isEmpty()) sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_.clear();
    places_.clear();
    expiry_->stop();
    if (had) emit changed();
}

void NotifySettings::replaceKey(const QByteArray& newKey) {
    if (!isOpen() || newKey.isEmpty()) return;

    sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_ = QByteArray(newKey.constData(), newKey.size());
}

void NotifySettings::takeOldAnnouncementChoices() {
    // The announcement panel's All / Mentions / Off, kept in the open per device before: now this
    // account's, sealed, and gone from there.
    QSettings settings;
    settings.beginGroup(kOldAnnouncementGroup);
    const QStringList ids = settings.childKeys();
    bool moved = false;
    for (const QString& id : ids) {
        const QString value = settings.value(id).toString();
        settings.remove(id);
        if (!isId(id) || places_.contains(keyOf(Kind::Channel, id)) || places_.size() >= kMaxEntries) continue;

        Settings p;
        if (value == QLatin1String("mentions")) p.level = Level::Mentions;
        else if (value == QLatin1String("off")) p.level = Level::Nothing;
        else continue;   // "all" is what an announcement channel does anyway
        places_.insert(keyOf(Kind::Channel, id), p);
        moved = true;
    }
    settings.endGroup();
    if (moved) save();
}

NotifySettings::Settings NotifySettings::place(Kind kind, const QString& id) const {
    Settings p = places_.value(keyOf(kind, id));
    // A mute that ended is no mute, whether or not the timer has swept it yet.
    if (p.mutedUntilMs != 0 && !mutedAt(p, nowMs())) p.mutedUntilMs = 0;
    return p;
}

bool NotifySettings::setPlace(Kind kind, const QString& id, const Settings& place) {
    if (!isOpen() || !isIdFor(kind, id)) return false;

    const QString key = keyOf(kind, id);
    if (place.isDefault()) {
        if (places_.remove(key) == 0) return true;
    } else {
        if (!places_.contains(key) && places_.size() >= kMaxEntries) return false;
        if (places_.value(key) == place && places_.contains(key)) return true;
        places_.insert(key, place);
    }

    sweep();
    save();
    emit changed();
    return true;
}

bool NotifySettings::mute(Kind kind, const QString& id, qint64 forMs) {
    if (forMs != kForever && (forMs <= 0 || forMs > 366LL * 24 * 3600 * 1000)) return false;

    Settings p = place(kind, id);
    p.mutedUntilMs = forMs == kForever ? kForever : nowMs() + forMs;
    return setPlace(kind, id, p);
}

void NotifySettings::unmute(Kind kind, const QString& id) {
    Settings p = place(kind, id);
    if (p.mutedUntilMs == 0) return;
    p.mutedUntilMs = 0;
    setPlace(kind, id, p);
}

bool NotifySettings::isMuted(Kind kind, const QString& id) const {
    const auto it = places_.constFind(keyOf(kind, id));
    return it != places_.constEnd() && it->mutedUntilMs != 0 && mutedAt(*it, nowMs());
}

bool NotifySettings::channelMuted(const QString& channelId, const QString& categoryId) const {
    if (places_.isEmpty()) return false;
    return isMuted(Kind::Channel, channelId) || (!categoryId.isEmpty() && isMuted(Kind::Category, categoryId));
}

NotifySettings::Level NotifySettings::levelFor(const QString& channelId, const QString& categoryId, bool posts) const {
    const Level own = places_.value(keyOf(Kind::Channel, channelId)).level;
    if (own != Level::Follow) return own;

    const Level category = categoryId.isEmpty() ? Level::Follow : places_.value(keyOf(Kind::Category, categoryId)).level;
    if (category != Level::Follow) return category;

    return posts ? Level::All : Level::Mentions;
}

bool NotifySettings::ignoresEveryone(const QString& channelId, const QString& categoryId) const {
    return places_.value(keyOf(Kind::Channel, channelId)).ignoreEveryone
        || (!categoryId.isEmpty() && places_.value(keyOf(Kind::Category, categoryId)).ignoreEveryone);
}

QVector<NotifySettings::Entry> NotifySettings::entries() const {
    QVector<Entry> out;
    out.reserve(places_.size());
    const qint64 now = nowMs();
    for (auto it = places_.constBegin(); it != places_.constEnd(); ++it) {
        Settings p = *it;
        if (p.mutedUntilMs != 0 && !mutedAt(p, now)) p.mutedUntilMs = 0;
        if (p.isDefault()) continue;

        const QChar letter = it.key().at(0);
        const Kind kind = letter == QLatin1Char('k') ? Kind::Category : letter == QLatin1Char('d') ? Kind::Dm : Kind::Channel;
        out.append({ kind, it.key().mid(1), p });
    }

    // Muted first, soonest to end first (until turned back on last), then by kind and id: the same order every time.
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
        const bool am = a.place.mutedUntilMs != 0, bm = b.place.mutedUntilMs != 0;
        if (am != bm) return am;
        if (am) {
            const qint64 ae = a.place.mutedUntilMs == kForever ? std::numeric_limits<qint64>::max() : a.place.mutedUntilMs;
            const qint64 be = b.place.mutedUntilMs == kForever ? std::numeric_limits<qint64>::max() : b.place.mutedUntilMs;
            if (ae != be) return ae < be;
        }
        if (a.kind != b.kind) return a.kind < b.kind;
        if (a.id.toULongLong() != b.id.toULongLong()) return a.id.toULongLong() < b.id.toULongLong();
        return a.id < b.id;
    });
    return out;
}

QStringList NotifySettings::mutedPlaces() const {
    QStringList out;
    const qint64 now = nowMs();
    for (auto it = places_.constBegin(); it != places_.constEnd(); ++it)
        if (it.key().at(0) != QLatin1Char('d') && it->mutedUntilMs != 0 && mutedAt(*it, now)) out.append(it.key().mid(1));
    return out;
}

void NotifySettings::sweep() {
    // Ended mutes go; the soonest end still to come arms the timer.
    const qint64 now = nowMs();
    qint64 next = 0;
    for (auto it = places_.begin(); it != places_.end();) {
        if (it->mutedUntilMs > 0 && it->mutedUntilMs <= now) it->mutedUntilMs = 0;
        if (it->isDefault()) {
            it = places_.erase(it);
            continue;
        }
        if (it->mutedUntilMs > 0 && (next == 0 || it->mutedUntilMs < next)) next = it->mutedUntilMs;
        ++it;
    }

    if (next == 0 || clock_ != 0) {
        expiry_->stop();
        return;
    }
    expiry_->start(static_cast<int>(std::clamp<qint64>(next - now + 50, 50, kLongestWait)));
}

void NotifySettings::save() const {
    if (!isOpen()) return;

    // Losing a save costs a mute or a level, not a message, so it is not fatal.
    try {
        QJsonArray list;
        for (auto it = places_.constBegin(); it != places_.constEnd(); ++it) {
            QJsonObject o{ {"k", it.key()}, {"l", static_cast<int>(it->level)} };
            if (it->ignoreEveryone) o["e"] = true;
            if (it->mutedUntilMs != 0) o["m"] = static_cast<double>(it->mutedUntilMs);
            list.append(o);
        }

        QByteArray plain = QJsonDocument(QJsonObject{ {"places", list} }).toJson(QJsonDocument::Compact);
        const QJsonObject envelope = LocalVault::seal(masterKey_, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        LocalVault::writeJsonAtomically(pathFor(accountId_), envelope);
    } catch (const std::exception& e) {
        qWarning() << "NotifySettings: could not save the settings:" << e.what();
    }
}

QString NotifySettings::pathFor(const QString& accountId) {
    return LocalVault::accountFile(QStringLiteral("notify_settings_"), accountId);
}

}
