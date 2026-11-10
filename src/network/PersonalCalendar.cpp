/**
 * @file PersonalCalendar.cpp
 * @brief Implementation of PersonalCalendar.h.
 * @author SashexSRB
 */

#include "PersonalCalendar.h"
#include "LocalVault.h"
#include "PersonalNotes.h"
#include "src/model/Lists.h"
#include "src/utils/TextSanitize.h"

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
        e.repeat = ev::repeatFromKey(o.value("repeat").toString()).value_or(ev::Repeat::None);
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
    return LocalVault::dataDir() + QStringLiteral("/calendar.json");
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
    if (e.untilMs != 0 && (e.untilMs < e.startMs || e.repeat == ev::Repeat::None)) e.untilMs = 0;
    if (!ev::isZone(e.zone)) e.zone = QString::fromUtf8(QTimeZone::systemTimeZoneId());
    e.colour = std::clamp(e.colour, 0, model::lists::kColours - 1);
    if (std::find(std::begin(kReminders), std::end(kReminders), e.reminder) == std::end(kReminders)) e.reminder = -1;
    return e;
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
    save_->start();
}

void PersonalCalendar::flush() {
    save_->stop();
    if (!open_) return;

    QJsonArray list;
    for (const Event& e : std::as_const(events_)) list.append(toJson(e));
    const QJsonObject plain{ { "events", list }, { "remindedUntil", QString::number(remindedUntil_) } };
    QByteArray bytes = QJsonDocument(plain).toJson(QJsonDocument::Compact);
    const QJsonObject sealed = PersonalNotes::instance().seal(bytes);
    sodium_memzero(bytes.data(), static_cast<size_t>(bytes.size()));
    if (sealed.isEmpty()) return;
    LocalVault::writeJsonAtomically(path(), QJsonObject{ { "version", kVersion }, { "sealed", sealed } });
}

void PersonalCalendar::load() {
    events_.clear();
    remindedUntil_ = 0;
    open_ = true;

    const QJsonObject file = LocalVault::readJson(path());
    if (!file.isEmpty()) {
        QByteArray plain = PersonalNotes::instance().open(file.value("sealed").toObject());
        const QJsonObject read = QJsonDocument::fromJson(plain).object();
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

        // One that does not read is put aside, never written over: a fresh calendar starts beside it.
        if (file.value("version").toInt() != kVersion || read.isEmpty()) {
            QFile::rename(path(), path() + QStringLiteral(".broken-") + QString::number(QDateTime::currentMSecsSinceEpoch()));
        } else {
            for (const QJsonValue& v : read.value("events").toArray()) {
                if (events_.size() >= kMaxEvents) break;
                if (const auto e = fromJson(v.toObject()); e && !event(e->id)) events_.append(*e);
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
