/**
 * @file SavedMessages.cpp
 * @brief Implementation of SavedMessages.h.
 * @author SashexSRB
 */

#include "SavedMessages.h"
#include "LocalVault.h"

#include "src/utils/TextSanitize.h"

#include <sodium.h>

#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace synapsys::network {

namespace {
    /** @brief A channel's or a person's id, or a channel message's: a positive number, written plainly. */
    bool isNumber(const QString& id) {
        bool ok = false;
        return id.size() <= 20 && id.toULongLong(&ok) != 0 && ok && id == QString::number(id.toULongLong());
    }

    /** @brief A direct message's id: 32 lowercase hex digits. */
    bool isDmMessageId(const QString& id) {
        if (id.size() != 32) return false;
        return std::all_of(id.cbegin(), id.cend(), [](QChar c) { return (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f'); });
    }

    /** @brief A time worth keeping: after 2000 and before 2200, so a file changed by hand cannot overflow anything. */
    qint64 sane(qint64 ms) {
        constexpr qint64 kFrom = 946684800000;   // 2000-01-01
        constexpr qint64 kTo = 7258118400000;    // 2200-01-01
        return ms >= kFrom && ms < kTo ? ms : 0;
    }

    QJsonObject toJson(const SavedMessages::Entry& e) {
        return QJsonObject{
            { "dm", e.dm }, { "place", e.placeId }, { "message", e.messageId }, { "authorId", e.authorId },
            { "author", e.author }, { "where", e.where }, { "text", e.text },
            { "sent", QString::number(e.sentMs) }, { "saved", QString::number(e.savedMs) },
            { "remind", QString::number(e.remindMs) }, { "reminded", e.reminded }
        };
    }

    SavedMessages::Entry fromJson(const QJsonObject& o) {
        SavedMessages::Entry e;
        e.dm = o.value("dm").toBool();
        e.placeId = o.value("place").toString();
        e.messageId = o.value("message").toString();
        e.authorId = o.value("authorId").toString();
        e.author = o.value("author").toString();
        e.where = o.value("where").toString();
        e.text = o.value("text").toString();
        e.sentMs = o.value("sent").toString().toLongLong();
        e.savedMs = o.value("saved").toString().toLongLong();
        e.remindMs = o.value("remind").toString().toLongLong();
        e.reminded = o.value("reminded").toBool();
        return e;
    }
}

SavedMessages& SavedMessages::instance() {
    static SavedMessages list;
    return list;
}

void SavedMessages::open(const QString& accountId, const QByteArray& masterKey) {
    close();
    if (masterKey.isEmpty() || pathFor(accountId).isEmpty()) return;

    accountId_ = accountId;
    masterKey_ = masterKey;

    const QString path = pathFor(accountId);
    if (QFile::exists(path)) {
        try {
            const QJsonObject envelope = LocalVault::readJson(path);
            QByteArray plain = envelope.contains("cipher") ? LocalVault::open(masterKey_, envelope) : QByteArray();
            const QJsonArray saved = QJsonDocument::fromJson(plain).object().value("saved").toArray();
            sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

            // Only entries that are entries, each once, no more than the limit: a file changed by hand is read no further.
            QSet<QString> keys;
            for (const QJsonValue& v : saved) {
                if (entries_.size() >= kMaxEntries) break;

                Entry e = fromJson(v.toObject());
                if (!cleaned(e) || keys.contains(e.key())) continue;
                keys.insert(e.key());
                entries_.append(e);
            }
        } catch (const std::exception& e) {
            qWarning() << "SavedMessages: could not open the saved list:" << e.what();
        }
    }

    reindex();
    emit changed();
}

void SavedMessages::close() {
    const bool had = !entries_.isEmpty();
    accountId_.clear();
    if (!masterKey_.isEmpty()) sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_.clear();
    entries_.clear();
    messageIds_.clear();
    if (had) emit changed();
}

void SavedMessages::replaceKey(const QByteArray& newKey) {
    if (!isOpen() || newKey.isEmpty()) return;

    sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_ = QByteArray(newKey.constData(), newKey.size());
}

const SavedMessages::Entry* SavedMessages::find(const QString& key) const {
    for (const Entry& e : entries_)
        if (e.key() == key) return &e;
    return nullptr;
}

bool SavedMessages::add(Entry entry) {
    if (!isOpen() || entries_.size() >= kMaxEntries) return false;

    entry.savedMs = QDateTime::currentMSecsSinceEpoch();
    entry.reminded = false;
    if (!cleaned(entry) || find(entry.key())) return false;

    entries_.prepend(entry);
    messageIds_.insert(entry.messageId);
    save();
    emit changed();
    return true;
}

void SavedMessages::remove(const QString& key) {
    const auto gone = std::remove_if(entries_.begin(), entries_.end(), [&key](const Entry& e) { return e.key() == key; });
    if (gone == entries_.end()) return;

    entries_.erase(gone, entries_.end());
    reindex();
    save();
    emit changed();
}

void SavedMessages::setReminder(const QString& key, qint64 atMs) {
    for (Entry& e : entries_) {
        if (e.key() != key) continue;

        e.remindMs = atMs > 0 ? sane(atMs) : 0;
        e.reminded = false;
        save();
        emit changed();
        return;
    }
}

void SavedMessages::markReminded(const QString& key) {
    for (Entry& e : entries_) {
        if (e.key() != key || e.reminded) continue;

        e.reminded = true;
        save();
        emit changed();
        return;
    }
}

QStringList SavedMessages::due(qint64 nowMs) const {
    QVector<const Entry*> ready;
    for (const Entry& e : entries_)
        if (e.remindMs > 0 && !e.reminded && e.remindMs <= nowMs) ready.append(&e);
    std::sort(ready.begin(), ready.end(), [](const Entry* a, const Entry* b) { return a->remindMs < b->remindMs; });

    QStringList keys;
    for (const Entry* e : ready) keys << e->key();
    return keys;
}

qint64 SavedMessages::nextReminderMs() const {
    qint64 next = 0;
    for (const Entry& e : entries_)
        if (e.remindMs > 0 && !e.reminded && (next == 0 || e.remindMs < next)) next = e.remindMs;
    return next;
}

bool SavedMessages::cleaned(Entry& e) {
    // Ids that are ids: a channel's message by its number, a DM's by its hex.
    const bool place = isNumber(e.placeId);
    const bool message = e.dm ? isDmMessageId(e.messageId) : isNumber(e.messageId);
    if (!place || !message) return false;
    if (!e.authorId.isEmpty() && !isNumber(e.authorId)) e.authorId.clear();

    e.author = text::displayName(e.author, kMaxName);
    e.where = text::displayName(e.where, kMaxName);
    e.text = text::withoutControlsKeepingLines(e.text, kMaxText);
    e.sentMs = sane(e.sentMs);
    e.savedMs = sane(e.savedMs);
    e.remindMs = sane(e.remindMs);
    return true;
}

void SavedMessages::reindex() {
    messageIds_.clear();
    for (const Entry& e : entries_) messageIds_.insert(e.messageId);
}

void SavedMessages::save() const {
    if (!isOpen()) return;

    // Losing a save costs what was saved since, not a message, so it is not fatal.
    try {
        QJsonArray list;
        for (const Entry& e : entries_) list.append(toJson(e));
        QByteArray plain = QJsonDocument(QJsonObject{ {"saved", list} }).toJson(QJsonDocument::Compact);
        const QJsonObject envelope = LocalVault::seal(masterKey_, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        LocalVault::writeJsonAtomically(pathFor(accountId_), envelope);
    } catch (const std::exception& e) {
        qWarning() << "SavedMessages: could not save the list:" << e.what();
    }
}

QString SavedMessages::pathFor(const QString& accountId) {
    return LocalVault::accountFile(QStringLiteral("saved_messages_"), accountId);
}

}
