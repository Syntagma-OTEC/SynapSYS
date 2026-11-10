/**
 * @file PersonalNotes.cpp
 * @brief Implementation of PersonalNotes.h.
 * @author SashexSRB
 */

#include "PersonalNotes.h"
#include "LocalVault.h"
#include "src/utils/CredentialStore.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <sodium.h>

namespace synapsys::network {

namespace {

    /** @brief Where the keyring keeps the notes key, apart from any login. */
    const QString kKeyringKey = QStringLiteral("personal-notes-key");

    /** @brief Size of the notes key. */
    constexpr int kKeyBytes = 32;

    /** @return @p text as one line: no control or format characters, single spaces. */
    QString oneLine(const QString& text) {
        QString out;
        out.reserve(text.size());
        for (const char32_t c : text.toUcs4()) {
            const auto category = QChar::category(c);
            if (category == QChar::Other_Format) continue;
            const bool breaking = category == QChar::Other_Control || category == QChar::Separator_Line
                                  || category == QChar::Separator_Paragraph;
            out += breaking ? QStringLiteral(" ") : QString::fromUcs4(&c, 1);
        }
        return out.simplified();
    }

    /** @return A fresh random id: hex for a note, decimal digits for a notebook (a file name takes them). */
    QString noteId() {
        QByteArray bytes(16, 0);
        randombytes_buf(bytes.data(), bytes.size());
        return QString::fromLatin1(bytes.toHex());
    }
    QString notebookId() {
        return QString::number(randombytes_uniform(900000000) + 100000000ULL) + QString::number(randombytes_uniform(900000) + 100000);
    }
}

PersonalNotes& PersonalNotes::instance() {
    static PersonalNotes* notes = new PersonalNotes(QCoreApplication::instance());
    return *notes;
}

PersonalNotes::PersonalNotes(QObject* parent) : QObject(parent) {}

QString PersonalNotes::indexPath() { return LocalVault::dataDir() + QStringLiteral("/notes_index.json"); }
QString PersonalNotes::keysPath() { return LocalVault::dataDir() + QStringLiteral("/notes_keys.json"); }

bool PersonalNotes::unlock(const QString& accountId, const QByteArray& masterKey) {
    if (masterKey.size() != kKeyBytes || !LocalVault::isAccountId(accountId)) return isOpen();

    QJsonObject keys = LocalVault::readJson(keysPath());
    QJsonObject wraps = keys.value("wraps").toObject();

    // From what this run opened, then the keyring, then this account's own wrap.
    QByteArray key = key_;
    if (key.isEmpty() && utils::CredentialStore::available()) {
        QByteArray stored;
        if (utils::CredentialStore::load(kKeyringKey, stored) && stored.size() == kKeyBytes) key = stored;
    }
    if (key.isEmpty() && wraps.contains(accountId)) {
        try {
            key = LocalVault::open(masterKey, wraps.value(accountId).toObject());
        } catch (const std::exception&) {
            key.clear();
        }
        if (key.size() != kKeyBytes) key.clear();
    }

    // Never made on this device: made now. Made, but by an account this one cannot open: locked.
    if (key.isEmpty()) {
        if (!wraps.isEmpty() || QFile::exists(indexPath())) {
            lockedElsewhere_ = true;
            emit openChanged();
            return false;
        }
        key = QByteArray(kKeyBytes, 0);
        randombytes_buf(key.data(), key.size());
        if (utils::CredentialStore::available()) utils::CredentialStore::store(kKeyringKey, key, QStringLiteral("SynapSYS personal notes"));
    }

    // This account opens them from now on, whatever becomes of the keyring.
    if (!wraps.contains(accountId)) {
        wraps.insert(accountId, LocalVault::seal(masterKey, key));
        keys.insert("version", 1);
        keys.insert("wraps", wraps);
        LocalVault::writeJsonAtomically(keysPath(), keys);
    }

    const bool changed = key_ != key;
    key_ = key;
    lockedElsewhere_ = false;
    if (changed) {
        loadIndex();
        emit openChanged();
        emit notebooksChanged();
    }
    return true;
}

void PersonalNotes::lock() {
    if (key_.isEmpty()) return;
    flush();
    sodium_memzero(key_.data(), key_.size());
    key_.clear();
    notebooks_.clear();
    emit openChanged();
    emit notebooksChanged();
}

const PersonalNotes::Notebook* PersonalNotes::notebook(const QString& id) const {
    for (const Notebook& n : notebooks_)
        if (n.id == id) return &n;
    return nullptr;
}

PersonalNotes::Notebook* PersonalNotes::find(const QString& id) {
    for (Notebook& n : notebooks_)
        if (n.id == id) return &n;
    return nullptr;
}

PersonalNotes::Result PersonalNotes::createNotebook(const QString& name, QString* id) {
    if (!isOpen()) return Result::Locked;
    const QString cleaned = oneLine(name);
    if (cleaned.isEmpty() || cleaned.size() > kMaxNameChars) return Result::NameInvalid;
    if (notebooks_.size() >= kMaxNotebooks) return Result::TooMany;

    Notebook n;
    do { n.id = notebookId(); } while (find(n.id));
    n.name = cleaned;
    n.lastMs = QDateTime::currentMSecsSinceEpoch();
    notebooks_.append(n);
    saveIndex();
    if (id) *id = n.id;
    emit notebooksChanged();
    return Result::Ok;
}

PersonalNotes::Result PersonalNotes::renameNotebook(const QString& id, const QString& name) {
    if (!isOpen()) return Result::Locked;
    Notebook* n = find(id);
    if (!n) return Result::NoSuchNotebook;
    const QString cleaned = oneLine(name);
    if (cleaned.isEmpty() || cleaned.size() > kMaxNameChars) return Result::NameInvalid;

    n->name = cleaned;
    saveIndex();
    emit notebooksChanged();
    return Result::Ok;
}

PersonalNotes::Result PersonalNotes::deleteNotebook(const QString& id) {
    if (!isOpen()) return Result::Locked;
    if (!find(id)) return Result::NoSuchNotebook;

    DmHistoryStore::remove(QLatin1String(kNotesOwner), id);
    notebooks_.removeIf([&id](const Notebook& n) { return n.id == id; });
    saveIndex();
    emit notebooksChanged();
    return Result::Ok;
}

QVector<DmHistoryStore::MessageRecord> PersonalNotes::notes(const QString& notebookId) const {
    if (!isOpen() || !notebook(notebookId)) return {};
    try {
        return DmHistoryStore::load(QLatin1String(kNotesOwner), notebookId, key_);
    } catch (const std::exception& e) {
        qWarning() << "A notebook could not be read:" << e.what();
        return {};
    }
}

QString PersonalNotes::noteText(const QString& text) {
    QString out = text;
    while (!out.isEmpty() && out.back().isSpace()) out.chop(1);
    return out;
}

PersonalNotes::Result PersonalNotes::addNote(const QString& notebookId, const QString& text, DmHistoryStore::MessageRecord* added) {
    if (!isOpen()) return Result::Locked;
    Notebook* n = find(notebookId);
    if (!n) return Result::NoSuchNotebook;
    const QString kept = noteText(text);
    if (kept.trimmed().isEmpty()) return Result::Empty;
    if (kept.size() > kMaxNoteChars) return Result::TooLong;

    // Within what the history store keeps, so it never drops the oldest notes to make room.
    const QVector<DmHistoryStore::MessageRecord> all = notes(notebookId);
    if (all.size() >= kMaxNotes) return Result::Full;
    qint64 chars = kept.size();
    for (const auto& r : all) chars += r.plaintext.size();
    if (chars > kMaxNotebookChars) return Result::Full;

    DmHistoryStore::MessageRecord record;
    record.fromUserId = QLatin1String(kAuthor);
    record.toUserId = QLatin1String(kAuthor);
    record.plaintext = kept;
    record.timestampMs = QDateTime::currentMSecsSinceEpoch();
    do { record.id = noteId(); } while (DmHistoryStore::hasId(all, record.id));
    DmHistoryStore::appendMessage(QLatin1String(kNotesOwner), notebookId, key_, record);

    if (added) *added = record;
    touch(notebookId, 1);
    emit notesChanged(notebookId);
    return Result::Ok;
}

PersonalNotes::Result PersonalNotes::editNote(const QString& notebookId, const QString& noteId, const QString& text) {
    if (!isOpen()) return Result::Locked;
    if (!find(notebookId)) return Result::NoSuchNotebook;
    const QString kept = noteText(text);
    if (kept.trimmed().isEmpty()) return Result::Empty;
    if (kept.size() > kMaxNoteChars) return Result::TooLong;

    if (!DmHistoryStore::editMessage(QLatin1String(kNotesOwner), notebookId, key_, QLatin1String(kAuthor), noteId, kept))
        return Result::NoSuchNote;
    touch(notebookId, 0);
    emit notesChanged(notebookId);
    return Result::Ok;
}

PersonalNotes::Result PersonalNotes::deleteNote(const QString& notebookId, const QString& noteId) {
    if (!isOpen()) return Result::Locked;
    if (!find(notebookId)) return Result::NoSuchNotebook;

    if (!DmHistoryStore::deleteMessageRecord(QLatin1String(kNotesOwner), notebookId, key_, QLatin1String(kAuthor), noteId))
        return Result::NoSuchNote;
    touch(notebookId, -1);
    emit notesChanged(notebookId);
    return Result::Ok;
}

PersonalNotes::Result PersonalNotes::setPinned(const QString& notebookId, const QString& noteId, bool pinned) {
    if (!isOpen()) return Result::Locked;
    if (!find(notebookId)) return Result::NoSuchNotebook;

    const qint64 at = pinned ? QDateTime::currentMSecsSinceEpoch() : 0;
    if (!DmHistoryStore::setPinned(QLatin1String(kNotesOwner), notebookId, key_, noteId, at,
                                   pinned ? QLatin1String(kAuthor) : QString()))
        return Result::NoSuchNote;
    emit notesChanged(notebookId);
    return Result::Ok;
}

void PersonalNotes::deleteAll() {
    // Every notebook on disk, open or not, listed or not; then the index, the wraps and the keyring's copy of the key.
    const QString prefix = QStringLiteral("notes_%1_").arg(QLatin1String(kNotesOwner));
    for (const QString& name : QDir(LocalVault::dataDir()).entryList({ prefix + QStringLiteral("*.json") }, QDir::Files)) {
        const QString id = name.mid(prefix.size()).chopped(5);
        if (LocalVault::isPeerId(id)) DmHistoryStore::remove(QLatin1String(kNotesOwner), id);
    }
    QFile::remove(indexPath());
    QFile::remove(keysPath());
    if (utils::CredentialStore::available()) utils::CredentialStore::remove(kKeyringKey);

    if (!key_.isEmpty()) sodium_memzero(key_.data(), key_.size());
    key_.clear();
    notebooks_.clear();
    lockedElsewhere_ = false;
    emit openChanged();
    emit notebooksChanged();
}

int PersonalNotes::totalNotes() const {
    int total = 0;
    for (const Notebook& n : notebooks_) total += n.count;
    return total;
}

void PersonalNotes::flush() {
    DmHistoryStore::flushWrites();
}

void PersonalNotes::touch(const QString& notebookId, int countDelta) {
    Notebook* n = find(notebookId);
    if (!n) return;
    n->count = std::max(0, n->count + countDelta);
    n->lastMs = QDateTime::currentMSecsSinceEpoch();
    saveIndex();
    emit notebooksChanged();
}

void PersonalNotes::loadIndex() {
    notebooks_.clear();
    const QJsonObject envelope = LocalVault::readJson(indexPath());
    if (envelope.isEmpty()) return;

    QByteArray plain;
    try {
        plain = LocalVault::open(key_, envelope);
    } catch (const std::exception& e) {
        qWarning() << "The notebook index could not be read:" << e.what();
        return;
    }

    // Read with care: only well-formed entries, within the bounds, no id twice.
    const QJsonArray list = QJsonDocument::fromJson(plain).object().value("notebooks").toArray();
    for (const QJsonValue& v : list) {
        if (notebooks_.size() >= kMaxNotebooks) break;
        const QJsonObject o = v.toObject();
        Notebook n;
        n.id = o.value("id").toString();
        n.name = oneLine(o.value("name").toString()).left(kMaxNameChars);
        n.count = std::clamp(o.value("count").toInt(), 0, kMaxNotes);
        n.lastMs = o.value("lastMs").toInteger();
        if (!LocalVault::isPeerId(n.id) || n.name.isEmpty() || find(n.id)) continue;
        notebooks_.append(n);
    }
}

void PersonalNotes::saveIndex() const {
    if (key_.isEmpty()) return;

    QJsonArray list;
    for (const Notebook& n : notebooks_)
        list.append(QJsonObject{ {"id", n.id}, {"name", n.name}, {"count", n.count}, {"lastMs", n.lastMs} });
    const QByteArray plain = QJsonDocument(QJsonObject{ {"version", 1}, {"notebooks", list} }).toJson(QJsonDocument::Compact);
    QJsonObject envelope = LocalVault::seal(key_, plain);
    envelope.insert("version", 1);
    LocalVault::writeJsonAtomically(indexPath(), envelope);
}
}
