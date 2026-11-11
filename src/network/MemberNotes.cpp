/**
 * @file MemberNotes.cpp
 * @brief Implementation of MemberNotes.h.
 * @author SashexSRB
 */

#include "MemberNotes.h"
#include "LocalVault.h"

#include <sodium.h>

#include <QDebug>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

namespace synapsys::network {

namespace {
    bool isUserId(const QString& id) {
        bool ok = false;
        return id.size() <= 20 && id.toULongLong(&ok) != 0 && ok && id == QString::number(id.toULongLong());
    }
}

MemberNotes& MemberNotes::instance() {
    static MemberNotes notes;
    return notes;
}

void MemberNotes::open(const QString& accountId, const QByteArray& masterKey) {
    close();
    if (masterKey.isEmpty() || pathFor(accountId).isEmpty()) return;

    accountId_ = accountId;
    masterKey_ = masterKey;

    const QString path = pathFor(accountId);
    if (!QFile::exists(path)) return;

    try {
        const QJsonObject envelope = LocalVault::readJson(path);
        QByteArray plain = envelope.contains("cipher") ? LocalVault::open(masterKey_, envelope) : QByteArray();
        const QJsonObject saved = QJsonDocument::fromJson(plain).object().value("notes").toObject();
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

        // Read as if typed again: a file changed by hand gives no more than the editor would.
        for (auto it = saved.constBegin(); it != saved.constEnd() && notes_.size() < kMaxEntries; ++it) {
            const QString text = cleaned(it.value().toString());
            if (isUserId(it.key()) && !text.isEmpty()) notes_.insert(it.key(), text);
        }
    } catch (const std::exception& e) {
        qWarning() << "MemberNotes: could not open the saved notes:" << e.what();
    }
}

void MemberNotes::close() {
    accountId_.clear();
    if (!masterKey_.isEmpty()) sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_.clear();
    notes_.clear();
}

void MemberNotes::replaceKey(const QByteArray& newKey) {
    if (!isOpen() || newKey.isEmpty()) return;

    sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_ = QByteArray(newKey.constData(), newKey.size());
}

bool MemberNotes::setNote(const QString& userId, const QString& text) {
    if (!isOpen() || !isUserId(userId)) return false;

    const QString kept = cleaned(text);
    if (kept == notes_.value(userId)) return true;

    if (kept.isEmpty()) {
        notes_.remove(userId);
    } else {
        if (!notes_.contains(userId) && notes_.size() >= kMaxEntries) return false;
        notes_.insert(userId, kept);
    }

    save();
    emit changed(userId);
    return true;
}

QString MemberNotes::cleaned(const QString& text) {
    QString out;
    out.reserve(qMin(text.size(), kMaxLength));
    for (const QChar c : text) {
        if (c == QLatin1Char('\n') || !(c.category() == QChar::Other_Control || c.category() == QChar::Other_Format))
            out.append(c);
    }

    out = out.trimmed().left(kMaxLength);

    // Not ending on half of a surrogate pair the cut left behind.
    if (!out.isEmpty() && out.back().isHighSurrogate()) out.chop(1);
    return out;
}

void MemberNotes::save() const {
    if (!isOpen()) return;

    // Losing a save costs a note, not a message, so it is not fatal.
    try {
        QJsonObject notes;
        for (auto it = notes_.constBegin(); it != notes_.constEnd(); ++it) notes.insert(it.key(), it.value());

        QByteArray plain = QJsonDocument(QJsonObject{ {"notes", notes} }).toJson(QJsonDocument::Compact);
        const QJsonObject envelope = LocalVault::seal(masterKey_, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        LocalVault::writeJsonAtomically(pathFor(accountId_), envelope);
    } catch (const std::exception& e) {
        qWarning() << "MemberNotes: could not save the notes:" << e.what();
    }
}

QString MemberNotes::pathFor(const QString& accountId) {
    return LocalVault::accountFile(QStringLiteral("member_notes_"), accountId);
}

}
