/**
 * @file NotifyMenus.cpp
 * @brief Implementation of NotifyMenus.h.
 * @author SashexSRB
 */

#include "NotifyMenus.h"

#include "src/store/NotifySettings.h"
#include "src/ui/base/Menu.h"
#include "src/prefs/DateTimeFormat.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>

namespace synapsys::ui::notify {

namespace {
    QString text(const char* key) { return QCoreApplication::translate("NotifyMenus", key); }

    constexpr qint64 kMinute = 60 * 1000;
}

const QVector<qint64>& muteLengths() {
    static const QVector<qint64> lengths{ 15 * kMinute, 60 * kMinute, 8 * 60 * kMinute, 24 * 60 * kMinute,
                                          network::NotifySettings::kForever };
    return lengths;
}

QString lengthText(qint64 ms) {
    if (ms == network::NotifySettings::kForever) return text("label.muteForever");
    if (ms == 15 * kMinute) return text("label.mute15Minutes");
    if (ms == 60 * kMinute) return text("label.mute1Hour");
    if (ms == 8 * 60 * kMinute) return text("label.mute8Hours");
    return text("label.mute24Hours");
}

QString mutedText(qint64 untilMs) {
    if (untilMs == network::NotifySettings::kForever) return text("label.mutedForever");

    // The time alone today; with the weekday within the week ahead.
    const QDateTime until = QDateTime::fromMSecsSinceEpoch(untilMs);
    const QString time = DateTimeFormat::instance().formatTime(until.time());
    if (until.date() == QDate::currentDate()) return text("label.mutedUntil").arg(time);
    return text("label.mutedUntil").arg(QLocale().dayName(until.date().dayOfWeek(), QLocale::ShortFormat) + QLatin1Char(' ') + time);
}

void addDmMuteEntry(QMenu& menu, const QString& peerKey) {
    using Settings = network::NotifySettings;
    auto& settings = Settings::instance();

    if (settings.isMuted(Settings::Kind::Dm, peerKey)) {
        const qint64 until = settings.place(Settings::Kind::Dm, peerKey).mutedUntilMs;
        menu.addAction(menuIcon(u"bell"), withHint(text("menu.unmuteDms"), mutedText(until)), &menu,
                       [peerKey] { Settings::instance().unmute(Settings::Kind::Dm, peerKey); });
        return;
    }

    auto* lengths = new Menu(&menu);
    lengths->setTitle(text("menu.muteDms"));
    lengths->setIcon(menuIcon(u"mute"));
    for (qint64 length : muteLengths())
        lengths->addAction(lengthText(length), lengths, [peerKey, length] {
            Settings::instance().mute(Settings::Kind::Dm, peerKey, length);
        });
    menu.addMenu(lengths)->setEnabled(settings.isOpen());
}

}
