/**
 * @file PersonalCalendar.cpp
 * @brief Implementation of PersonalCalendar.h.
 * @author SashexSRB
 */

#include "PersonalCalendar.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/SealedFiles.h"
#include "PersonalNotes.h"
#include "src/model/Lists.h"
#include "src/content/TextSanitize.h"

#include <QCoreApplication>
#include <QSet>
#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTimeZone>
#include <QTimer>

#include <algorithm>

#include <sodium.h>

namespace synapsys::network {

namespace ev = synapsys::model::events;

namespace {

    /** @brief How long a change waits to be written, so a burst of them is one write. */
    constexpr int kSaveDelayMs = 400;

    /** @brief How long a write that failed waits before it is tried again. */
    constexpr int kRetryMs = 30000;

    /** @brief The file's shape; one this side does not know is put aside. */
    constexpr int kVersion = 1;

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

    QString newId() {
        QByteArray raw(16, 0);
        randombytes_buf(raw.data(), static_cast<size_t>(raw.size()));
        return QString::fromLatin1(raw.toHex());
    }

    QJsonObject toJson(const PersonalCalendar::Event& e) {
        QJsonObject o{
            { "id", e.id }, { "title", e.title }, { "start", QString::number(e.startMs) }, { "end", QString::number(e.endMs) },
            { "repeat", ev::repeatKey(e.repeat) }, { "zone", e.zone }, { "colour", e.colour }, { "reminder", e.reminder },
            { "changed", QString::number(e.changedMs) } };
        if (!e.description.isEmpty()) o.insert("description", e.description);
        if (!e.place.isEmpty()) o.insert("place", e.place);
        if (e.allDay) o.insert("allDay", true);
        if (e.untilMs > 0) o.insert("until", QString::number(e.untilMs));
        if (!e.source.isEmpty()) o.insert("source", e.source);
        return o;
    }

    std::optional<PersonalCalendar::Event> fromJson(const QJsonObject& o) {
        PersonalCalendar::Event e;
        e.id = o.value("id").toString();
        e.title = o.value("title").toString();
        e.description = o.value("description").toString();
        e.place = o.value("place").toString();
        e.startMs = o.value("start").toString().toLongLong();
        e.endMs = o.value("end").toString().toLongLong();
        e.allDay = o.value("allDay").toBool();
        e.repeat = ev::repeatFromKey(o.value("repeat").toString()).value_or(ev::Repeat::NoRepeat);
        e.untilMs = o.value("until").toString().toLongLong();
        e.zone = o.value("zone").toString();
        e.colour = o.value("colour").toInt(1);
        e.reminder = o.value("reminder").toInt(-1);
        e.changedMs = o.value("changed").toString().toLongLong();
        e.source = o.value("source").toObject();
        static const QRegularExpression hex(QStringLiteral("^[0-9a-f]{32}$"));
        if (!hex.match(e.id).hasMatch()) return std::nullopt;
        return PersonalCalendar::clean(e);
    }
}

model::events::EventInfo PersonalCalendar::Event::info() const {
    ev::EventInfo info;
    info.startMs = startMs;
    info.endMs = endMs;
    info.allDay = allDay;
    info.repeat = repeat;
    info.untilMs = untilMs;
    info.zone = zone;
    info.colour = colour;
    return info;
}

PersonalCalendar::PersonalCalendar(QObject* parent) : QObject(parent) {
    save_ = new QTimer(this);
    save_->setSingleShot(true);
    save_->setInterval(kSaveDelayMs);
    connect(save_, &QTimer::timeout, this, &PersonalCalendar::flush);

    // Written before the app goes: a change made in the last moment is not left behind.
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, &PersonalCalendar::flush);

    // Open with the notes, locked with them; written while their key is still there.
    connect(&PersonalNotes::instance(), &PersonalNotes::aboutToLock, this, &PersonalCalendar::flush);
    connect(&PersonalNotes::instance(), &PersonalNotes::openChanged, this, [this] {
        if (PersonalNotes::instance().isOpen()) load();
        else unload();
    });
    if (PersonalNotes::instance().isOpen()) load();
}

PersonalCalendar& PersonalCalendar::instance() {
    static PersonalCalendar* calendar = new PersonalCalendar;
    return *calendar;
}

QString PersonalCalendar::path() {
    return AccountFiles::dataDir() + QStringLiteral("/calendar.json");
}

const PersonalCalendar::Event* PersonalCalendar::event(const QString& id) const {
    for (const Event& e : events_)
        if (e.id == id) return &e;
    return nullptr;
}

std::optional<PersonalCalendar::Event> PersonalCalendar::clean(Event e) {
    e.title = synapsys::text::leftCodePoints(oneLine(e.title), ev::kMaxTitleChars);
    e.place = synapsys::text::leftCodePoints(oneLine(e.place), ev::kMaxPlaceChars);
    e.description = synapsys::text::withoutControlsKeepingLines(e.description, ev::kMaxDescriptionChars);
    if (e.title.isEmpty()) return std::nullopt;

    // Within the years a calendar shows, never ending before it starts, nor longer than a fortnight.
    const qint64 earliest = QDateTime(QDate(1900, 1, 1), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
    const qint64 latest = QDateTime(QDate(9000, 1, 1), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
    if (e.startMs < earliest || e.startMs > latest || e.endMs < e.startMs || e.endMs - e.startMs > ev::kMaxDurationMs) return std::nullopt;
    if (e.untilMs != 0 && (e.untilMs < e.startMs || e.repeat == ev::Repeat::NoRepeat)) e.untilMs = 0;
    if (!ev::isZone(e.zone)) e.zone = QString::fromUtf8(QTimeZone::systemTimeZoneId());
    e.colour = std::clamp(e.colour, 0, model::lists::kColours - 1);
    e.source = cleanSource(e.source);
    if (std::find(std::begin(kReminders), std::end(kReminders), e.reminder) == std::end(kReminders)) e.reminder = -1;
    return e;
}

namespace {
    /** @return A server event's times and words as a copy remembers them: what it was, or what it became. */
    QJsonObject cleanSnapshot(const QJsonObject& snap) {
        QJsonObject out;
        for (const char* key : { "start", "end", "until" })
            if (const qint64 ms = snap.value(QLatin1String(key)).toString().toLongLong(); ms > 0) out.insert(QLatin1String(key), QString::number(ms));
        if (const QString title = synapsys::text::leftCodePoints(oneLine(snap.value("title").toString()), ev::kMaxTitleChars); !title.isEmpty())
            out.insert("title", title);
        out.insert("repeat", ev::repeatKey(ev::repeatFromKey(snap.value("repeat").toString()).value_or(ev::Repeat::NoRepeat)));
        if (snap.value("allDay").toBool()) out.insert("allDay", true);
        return out;
    }
}

QJsonObject PersonalCalendar::cleanSource(const QJsonObject& source) {
    QJsonObject out;
    const QString kind = source.value("kind").toString();
    static const QRegularExpression digits(QStringLiteral("^[0-9]{1,20}$"));
    static const QRegularExpression hex(QStringLiteral("^[0-9a-f]{32}$"));
    auto name = [&](const char* key) {
        const QString n = synapsys::text::leftCodePoints(oneLine(source.value(QLatin1String(key)).toString()), PersonalNotes::kMaxSourceChars);
        if (!n.isEmpty()) out.insert(QLatin1String(key), n);
    };
    auto id = [&](const char* key, const QRegularExpression& shape) {
        if (const QString v = source.value(QLatin1String(key)).toString(); shape.match(v).hasMatch()) out.insert(QLatin1String(key), v);
    };

    if (kind == QLatin1String("server")) {
        out.insert("kind", kind);
        for (const char* key : { "server", "channel", "organiser" }) name(key);
        for (const char* key : { "channelId", "eventId" }) id(key, digits);
        static const QRegularExpression serverId(QStringLiteral("^[A-Za-z0-9_.:-]{1,64}$"));
        id("serverId", serverId);
        if (const QString icon = source.value("serverIcon").toString(); PersonalNotes::sourcePicture(icon))
            out.insert("serverIcon", icon);
        if (const qint64 saved = source.value("savedMs").toString().toLongLong(); saved > 0) out.insert("savedMs", QString::number(saved));
        out.insert("snap", cleanSnapshot(source.value("snap").toObject()));
        if (source.value("pending").isObject()) out.insert("pending", cleanSnapshot(source.value("pending").toObject()));
        if (source.value("gone").toBool()) out.insert("gone", true);
        if (source.value("kept").toBool()) out.insert("kept", true);
        return out;
    }
    if (kind == QLatin1String("note")) {
        out.insert("kind", kind);
        name("notebook");
        id("notebookId", digits);
        id("noteId", hex);
        if (const qint64 at = source.value("noteMs").toString().toLongLong(); at > 0) out.insert("noteMs", QString::number(at));
        return out;
    }
    return out;
}

int PersonalCalendar::removeFromServer(const QString& serverId) {
    if (!open_ || serverId.isEmpty()) return 0;
    const qsizetype before = events_.size();
    events_.removeIf([&](const Event& e) {
        return e.source.value("kind").toString() == QLatin1String("server") && e.source.value("serverId").toString() == serverId;
    });
    const int removed = int(before - events_.size());
    if (removed > 0) {
        saveSoon();
        emit changed();
    }
    return removed;
}

QJsonObject PersonalCalendar::snapshotOf(const model::events::EventInfo& info, const QString& title) {
    QJsonObject snap{ { "start", QString::number(info.startMs) }, { "end", QString::number(info.endMs) }, { "title", title },
                      { "repeat", ev::repeatKey(info.repeat) } };
    if (info.untilMs > 0) snap.insert("until", QString::number(info.untilMs));
    if (info.allDay) snap.insert("allDay", true);
    return cleanSnapshot(snap);
}

const PersonalCalendar::Event* PersonalCalendar::savedFrom(const QString& serverId, const QString& eventId) const {
    for (const Event& e : events_)
        if (e.source.value("kind").toString() == QLatin1String("server") && e.source.value("serverId").toString() == serverId
            && e.source.value("eventId").toString() == eventId)
            return &e;
    return nullptr;
}

void PersonalCalendar::noteServerEvent(const QString& serverId, const QString& eventId, const QJsonObject& snapshot) {
    if (!open_ || serverId.isEmpty()) return;
    const QJsonObject now = cleanSnapshot(snapshot);
    bool any = false;
    for (Event& e : events_) {
        if (e.source.value("kind").toString() != QLatin1String("server") || e.source.value("serverId").toString() != serverId
            || e.source.value("eventId").toString() != eventId)
            continue;

        // As it was when saved, or as last decided: nothing to say. Else the change, once.
        QJsonObject source = e.source;
        const bool same = source.value("snap").toObject() == now;
        if (same) {
            source.remove("pending");
        } else {
            source.insert("pending", now);
        }
        source.remove("gone");
        source.remove("kept");
        if (source == e.source) continue;
        e.source = source;
        any = true;
    }
    if (any) {
        saveSoon();
        emit changed();
    }
}

void PersonalCalendar::noteServerGone(const QString& serverId, const QString& eventId) {
    if (!open_ || serverId.isEmpty()) return;
    bool any = false;
    for (Event& e : events_) {
        if (e.source.value("kind").toString() != QLatin1String("server") || e.source.value("serverId").toString() != serverId
            || e.source.value("eventId").toString() != eventId || e.source.value("gone").toBool())
            continue;
        e.source.insert("gone", true);
        e.source.remove("pending");
        any = true;
    }
    if (any) {
        saveSoon();
        emit changed();
    }
}

void PersonalCalendar::noteServerSpan(const QString& serverId, const QString& channelId, qint64 fromMs, qint64 toMs,
                                      const QSet<QString>& eventIds) {
    if (!open_ || serverId.isEmpty() || toMs <= fromMs) return;
    QStringList gone;
    for (const Event& e : std::as_const(events_)) {
        const QJsonObject& s = e.source;
        if (s.value("kind").toString() != QLatin1String("server") || s.value("serverId").toString() != serverId
            || s.value("channelId").toString() != channelId || eventIds.contains(s.value("eventId").toString()) || s.value("gone").toBool())
            continue;

        // Only one that would have been shown in the stretch: elsewhere, it may simply not have been asked for.
        const QJsonObject snap = s.value("snap").toObject();
        ev::EventInfo was;
        was.startMs = snap.value("start").toString().toLongLong();
        was.endMs = snap.value("end").toString().toLongLong();
        was.allDay = snap.value("allDay").toBool();
        was.repeat = ev::repeatFromKey(snap.value("repeat").toString()).value_or(ev::Repeat::NoRepeat);
        was.untilMs = snap.value("until").toString().toLongLong();
        was.zone = e.zone;
        if (was.startMs <= 0 || ev::occurrences(was, fromMs, toMs, 1).isEmpty()) continue;
        gone << s.value("eventId").toString();
    }
    for (const QString& id : std::as_const(gone)) noteServerGone(serverId, id);
}

PersonalCalendar::Result PersonalCalendar::resolveChange(const QString& id, bool take) {
    if (!open_) return Result::Locked;
    const auto it = std::find_if(events_.begin(), events_.end(), [&](const Event& x) { return x.id == id; });
    if (it == events_.end()) return Result::NoSuchEvent;
    QJsonObject source = it->source;

    // Deleted there: kept here as it is, and not asked about again.
    if (source.value("gone").toBool()) {
        source.insert("kept", true);
        it->source = cleanSource(source);
        saveSoon();
        emit changed();
        return Result::Ok;
    }

    const QJsonObject pending = source.value("pending").toObject();
    if (pending.isEmpty()) return Result::Ok;
    Event copy = *it;
    if (take) {
        copy.startMs = pending.value("start").toString().toLongLong();
        copy.endMs = pending.value("end").toString().toLongLong();
        if (const QString title = pending.value("title").toString(); !title.isEmpty()) copy.title = title;
        copy.repeat = ev::repeatFromKey(pending.value("repeat").toString()).value_or(ev::Repeat::NoRepeat);
        copy.untilMs = pending.value("until").toString().toLongLong();
        copy.allDay = pending.value("allDay").toBool();
    }
    source.insert("snap", pending);
    source.remove("pending");
    copy.source = source;
    return update(copy);
}

PersonalCalendar::Result PersonalCalendar::add(const Event& e, QString* id) {
    if (!open_) return Result::Locked;
    if (events_.size() >= kMaxEvents) return Result::Full;
    std::optional<Event> kept = clean(e);
    if (!kept) return Result::Invalid;

    do { kept->id = newId(); } while (event(kept->id));
    kept->changedMs = QDateTime::currentMSecsSinceEpoch();
    events_.append(*kept);
    if (id) *id = kept->id;
    saveSoon();
    emit changed();
    return Result::Ok;
}

int PersonalCalendar::addMany(const QVector<Event>& events) {
    if (!open_) return 0;

    QSet<QString> ids;
    for (const Event& e : std::as_const(events_)) ids.insert(e.id);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    int added = 0;
    for (const Event& e : events) {
        if (events_.size() >= kMaxEvents) break;
        std::optional<Event> kept = clean(e);
        if (!kept) continue;
        do { kept->id = newId(); } while (ids.contains(kept->id));
        ids.insert(kept->id);
        kept->changedMs = now;
        events_.append(*kept);
        ++added;
    }
    if (added == 0) return 0;
    saveSoon();
    emit changed();
    return added;
}

PersonalCalendar::Result PersonalCalendar::update(const Event& e) {
    if (!open_) return Result::Locked;
    const auto it = std::find_if(events_.begin(), events_.end(), [&](const Event& x) { return x.id == e.id; });
    if (it == events_.end()) return Result::NoSuchEvent;
    std::optional<Event> kept = clean(e);
    if (!kept) return Result::Invalid;

    kept->changedMs = QDateTime::currentMSecsSinceEpoch();
    *it = *kept;
    saveSoon();
    emit changed();
    return Result::Ok;
}

PersonalCalendar::Result PersonalCalendar::remove(const QString& id) {
    if (!open_) return Result::Locked;
    const qsizetype before = events_.size();
    events_.removeIf([&](const Event& e) { return e.id == id; });
    if (events_.size() == before) return Result::NoSuchEvent;
    saveSoon();
    emit changed();
    return Result::Ok;
}

void PersonalCalendar::setRemindedUntil(qint64 ms) {
    if (!open_ || ms <= remindedUntil_) return;
    remindedUntil_ = ms;
    saveSoon();
}

void PersonalCalendar::saveSoon() {
    save_->start(kSaveDelayMs);
}

void PersonalCalendar::flush() {
    save_->stop();
    if (!open_) return;

    // Each server's picture once in the file, not once in each event saved from it.
    QJsonArray list;
    QJsonObject icons;
    for (const Event& e : std::as_const(events_)) {
        QJsonObject o = toJson(e);
        QJsonObject source = o.value("source").toObject();
        const QString icon = source.take("serverIcon").toString();
        const QString server = source.value("serverId").toString();
        if (!icon.isEmpty() && !server.isEmpty()) {
            icons.insert(server, icon);
            o.insert("source", source);
        }
        list.append(o);
    }
    const QJsonObject plain{ { "events", list }, { "icons", icons }, { "remindedUntil", QString::number(remindedUntil_) } };
    QByteArray bytes = QJsonDocument(plain).toJson(QJsonDocument::Compact);
    const QJsonObject sealed = PersonalNotes::instance().seal(bytes);
    sodium_memzero(bytes.data(), static_cast<size_t>(bytes.size()));
    if (sealed.isEmpty()) return;

    // A disk that is full or a file held by another program: kept in memory, and tried again in a while.
    try {
        SealedFiles::writeJsonAtomically(path(), QJsonObject{ { "version", kVersion }, { "sealed", sealed } });
    } catch (const std::exception& e) {
        qWarning() << "My calendar could not be written:" << e.what();
        save_->start(kRetryMs);
        emit writeFailed();
    }
}

void PersonalCalendar::load() {
    events_.clear();
    remindedUntil_ = 0;
    open_ = true;

    const QJsonObject file = SealedFiles::readJson(path());
    if (!file.isEmpty()) {
        QByteArray plain = PersonalNotes::instance().open(file.value("sealed").toObject());
        const QJsonObject read = QJsonDocument::fromJson(plain).object();
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

        // One of a later client stays shut and as it is; one that does not read is put aside, a fresh calendar beside it.
        if (file.value("version").toInt() > kVersion) {
            open_ = false;
        } else if (file.value("version").toInt() != kVersion || read.isEmpty()) {
            QFile::rename(path(), path() + QStringLiteral(".broken-") + QString::number(QDateTime::currentMSecsSinceEpoch()));
        } else {
            // Each server's picture put back on the events saved from it (a file from before kept one in each).
            const QJsonObject icons = read.value("icons").toObject();
            QSet<QString> ids;
            for (const QJsonValue& v : read.value("events").toArray()) {
                if (events_.size() >= kMaxEvents) break;
                QJsonObject o = v.toObject();
                QJsonObject source = o.value("source").toObject();
                if (const QString icon = icons.value(source.value("serverId").toString()).toString(); !icon.isEmpty() && !source.contains("serverIcon")) {
                    source.insert("serverIcon", icon);
                    o.insert("source", source);
                }
                if (const auto e = fromJson(o); e && !ids.contains(e->id)) {
                    ids.insert(e->id);
                    events_.append(*e);
                }
            }
            remindedUntil_ = read.value("remindedUntil").toString().toLongLong();
        }
    }
    emit changed();
}

void PersonalCalendar::unload() {
    if (!open_) return;
    flush();
    open_ = false;
    events_.clear();
    remindedUntil_ = 0;
    emit changed();
}

}
