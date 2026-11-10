/**
 * @file PersonalNotes.cpp
 * @brief Implementation of PersonalNotes.h.
 * @author SashexSRB
 */

#include "PersonalNotes.h"
#include "LocalVault.h"
#include "src/utils/AppPaths.h"
#include "src/utils/CredentialStore.h"
#include "src/utils/TextSanitize.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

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
    emit aboutToLock();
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

qsizetype PersonalNotes::wordsLength(const QString& text) {
    static const QRegularExpression tokens(QStringLiteral("\\A(?:<(?:img|file|video|audio|link|reply|fwd):[^<>\\n]*>)*"));
    return text.size() - tokens.match(text).capturedLength();
}

QString PersonalNotes::noteText(const QString& text) {
    QString out = text;
    while (!out.isEmpty() && out.back().isSpace()) out.chop(1);
    return out;
}

QJsonObject PersonalNotes::cleanSource(const QJsonObject& source) {
    QJsonObject out;
    for (const char* key : { "server", "place", "author" }) {
        const QString name = synapsys::text::leftCodePoints(oneLine(source.value(QLatin1String(key)).toString()), kMaxSourceChars);
        if (!name.isEmpty()) out.insert(QLatin1String(key), name);
    }
    static const QRegularExpression digits(QStringLiteral("^[0-9]{1,20}$"));
    for (const char* key : { "placeId", "messageId", "authorId" }) {
        const QString id = source.value(QLatin1String(key)).toString();
        if (digits.match(id).hasMatch()) out.insert(QLatin1String(key), id);
    }
    static const QRegularExpression serverId(QStringLiteral("^[A-Za-z0-9_.:-]{1,64}$"));
    if (const QString id = source.value("serverId").toString(); serverId.match(id).hasMatch()) out.insert("serverId", id);
    if (const qint64 sent = source.value("sentMs").toString().toLongLong(); sent > 0) out.insert("sentMs", QString::number(sent));
    if (source.value("dm").toBool()) out.insert("dm", true);
    static const QRegularExpression base64(QStringLiteral("^[A-Za-z0-9+/]+={0,2}$"));
    for (const char* key : { "avatar", "serverIcon" }) {
        const QString picture = source.value(QLatin1String(key)).toString();
        if (picture.size() <= kMaxSourcePictureChars && base64.match(picture).hasMatch()) out.insert(QLatin1String(key), picture);
    }
    return out;
}

PersonalNotes::Result PersonalNotes::addNote(const QString& notebookId, const QString& text, DmHistoryStore::MessageRecord* added,
                                             const QJsonObject& source) {
    if (!isOpen()) return Result::Locked;
    Notebook* n = find(notebookId);
    if (!n) return Result::NoSuchNotebook;
    const QString kept = noteText(text);
    if (kept.trimmed().isEmpty()) return Result::Empty;
    if (wordsLength(kept) > kMaxNoteChars || kept.size() > kMaxNoteTextChars) return Result::TooLong;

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
    record.source = cleanSource(source);
    do { record.id = noteId(); } while (DmHistoryStore::hasId(all, record.id));
    DmHistoryStore::appendMessage(QLatin1String(kNotesOwner), notebookId, key_, record);

    if (added) *added = record;
    touch(notebookId, 1);
    emit notesChanged(notebookId);
    return Result::Ok;
}

PersonalNotes::Result PersonalNotes::moveNote(const QString& from, const QString& noteId, const QString& to) {
    if (!isOpen()) return Result::Locked;
    if (!find(from) || !find(to)) return Result::NoSuchNotebook;
    if (from == to) return Result::Ok;

    QVector<DmHistoryStore::MessageRecord> source = notes(from);
    const auto it = std::find_if(source.cbegin(), source.cend(), [&](const auto& r) { return r.event.isEmpty() && r.id == noteId; });
    if (it == source.cend()) return Result::NoSuchNote;
    DmHistoryStore::MessageRecord moved = *it;

    // Within what the other notebook holds.
    QVector<DmHistoryStore::MessageRecord> target = notes(to);
    if (target.size() >= kMaxNotes) return Result::Full;
    qint64 chars = moved.plaintext.size();
    for (const auto& r : target) chars += r.plaintext.size();
    if (chars > kMaxNotebookChars) return Result::Full;
    while (DmHistoryStore::hasId(target, moved.id)) moved.id = ::synapsys::network::noteId();

    // In its place by time: at the end when it is the newest, else the notebook written anew.
    if (target.isEmpty() || target.last().timestampMs <= moved.timestampMs) {
        DmHistoryStore::appendMessage(QLatin1String(kNotesOwner), to, key_, moved);
    } else {
        target.append(moved);
        rewrite(to, target);
    }
    DmHistoryStore::deleteMessageRecord(QLatin1String(kNotesOwner), from, key_, QLatin1String(kAuthor), noteId);

    touch(from, -1);
    touch(to, 1);
    emit notesChanged(from);
    emit notesChanged(to);
    return Result::Ok;
}

PersonalNotes::Result PersonalNotes::importNotes(const QString& notebookId, const QVector<Incoming>& incoming, int* kept) {
    if (kept) *kept = 0;
    if (!isOpen()) return Result::Locked;
    if (!find(notebookId)) return Result::NoSuchNotebook;

    QVector<DmHistoryStore::MessageRecord> all = notes(notebookId);
    qint64 chars = 0;
    for (const auto& r : all) chars += r.plaintext.size();
    const qint64 newestBefore = all.isEmpty() ? 0 : all.last().timestampMs;

    // Each that fits, as written; the rest left out.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    int added = 0;
    bool inOrder = true;
    qint64 previous = newestBefore;
    for (const Incoming& in : incoming) {
        const QString text = noteText(in.text);
        if (text.trimmed().isEmpty() || wordsLength(text) > kMaxNoteChars || text.size() > kMaxNoteTextChars) continue;
        if (all.size() >= kMaxNotes || chars + text.size() > kMaxNotebookChars) break;

        DmHistoryStore::MessageRecord record;
        record.fromUserId = QLatin1String(kAuthor);
        record.toUserId = QLatin1String(kAuthor);
        record.plaintext = text;
        record.timestampMs = in.timestampMs > 0 && in.timestampMs <= now ? in.timestampMs : now;
        record.pinnedAtMs = in.pinned ? now : 0;
        record.pinnedBy = in.pinned ? QLatin1String(kAuthor) : QString();
        record.source = cleanSource(in.source);
        do { record.id = ::synapsys::network::noteId(); } while (DmHistoryStore::hasId(all, record.id));

        inOrder = inOrder && record.timestampMs >= previous;
        previous = record.timestampMs;
        chars += text.size();
        all.append(record);
        ++added;
    }
    if (added == 0) return Result::Empty;

    // Newer than all there was, in order: added at the end. Else the notebook written anew, by time.
    if (inOrder) {
        for (qsizetype i = all.size() - added; i < all.size(); ++i)
            DmHistoryStore::appendMessage(QLatin1String(kNotesOwner), notebookId, key_, all.at(i));
    } else {
        rewrite(notebookId, all);
    }

    if (kept) *kept = added;
    touch(notebookId, added);
    emit notesChanged(notebookId);
    return Result::Ok;
}

void PersonalNotes::rewrite(const QString& notebookId, QVector<DmHistoryStore::MessageRecord> records) {
    std::stable_sort(records.begin(), records.end(), [](const auto& a, const auto& b) { return a.timestampMs < b.timestampMs; });
    DmHistoryStore::remove(QLatin1String(kNotesOwner), notebookId);
    for (const auto& r : records) DmHistoryStore::appendMessage(QLatin1String(kNotesOwner), notebookId, key_, r);
    DmHistoryStore::flushWrites();
}

PersonalNotes::Result PersonalNotes::editNote(const QString& notebookId, const QString& noteId, const QString& text) {
    if (!isOpen()) return Result::Locked;
    if (!find(notebookId)) return Result::NoSuchNotebook;
    const QString kept = noteText(text);
    if (kept.trimmed().isEmpty()) return Result::Empty;
    if (wordsLength(kept) > kMaxNoteChars || kept.size() > kMaxNoteTextChars) return Result::TooLong;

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
    // My calendar is sealed under the same key: it goes with it (PersonalCalendar::path()).
    QFile::remove(LocalVault::dataDir() + QStringLiteral("/calendar.json"));
    QDir(utils::noteFilesDir()).removeRecursively();
    if (utils::CredentialStore::available()) utils::CredentialStore::remove(kKeyringKey);

    if (!key_.isEmpty()) sodium_memzero(key_.data(), key_.size());
    key_.clear();
    notebooks_.clear();
    lockedElsewhere_ = false;
    emit openChanged();
    emit notebooksChanged();
}

QJsonObject PersonalNotes::seal(const QByteArray& plain) const {
    if (!isOpen()) return {};
    return LocalVault::seal(key_, plain);
}

QByteArray PersonalNotes::open(const QJsonObject& sealed) const {
    if (!isOpen() || sealed.isEmpty()) return {};
    try {
        return LocalVault::open(key_, sealed);
    } catch (const std::exception&) {
        return {};
    }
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
