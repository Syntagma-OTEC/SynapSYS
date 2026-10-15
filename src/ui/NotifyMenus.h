/**
 * @file NotifyMenus.h
 * @brief The words and menu entries every place that mutes shares: the mute lengths, "Muted until", Mute their DMs.
 * @author SashexSRB
 */

#pragma once

#include <QString>
#include <QVector>

class QMenu;

namespace synapsys::ui::notify {

    /** @return The mute lengths offered, in milliseconds, network::NotifySettings::kForever last. */
    const QVector<qint64>& muteLengths();

    /** @return A mute length as a menu or a chip says it: "15 minutes", "Until I turn it back on". */
    QString lengthText(qint64 ms);

    /** @return How long a mute lasts: "Muted until 22:30", "Muted until Tue 22:30", "Muted until you turn it back on". */
    QString mutedText(qint64 untilMs);

    /**
     * @brief Adds "Mute their DMs" with its lengths, or "Unmute their DMs" while they are muted.
     * @param userId Whose; disabled while the settings are closed.
     */
    void addDmMuteEntry(QMenu& menu, const QString& userId);

}
