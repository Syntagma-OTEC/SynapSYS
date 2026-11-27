/**
 * @file PresenceMenu.h
 * @brief Choosing a presence: Online, Idle, Do Not Disturb or Invisible.
 * @author SashexSRB
 */

#pragma once

#include <QIcon>
#include <QPoint>
#include <QString>

#include <functional>

#include "src/model/Presence.h"
#include "src/ui/base/rows/PresenceAvatar.h"

class QWidget;

namespace PresenceMenu {

    /** @brief A presence's name, as the user reads it. @return "Online", "Idle", "Do Not Disturb" or "Invisible", translated. */
    QString label(synapsys::model::Presence presence);

    /** @brief What choosing a presence does. @return One sentence, translated. */
    QString description(synapsys::model::Presence presence);

    /** @brief The mark one's own presence puts in the corner of one's picture. @return Its mark; a grey ring for Invisible. */
    PresenceAvatar::Mark markFor(synapsys::model::Presence presence);

    /** @brief A presence's mark on its own, for a menu entry or a button. @return The icon. */
    QIcon icon(synapsys::model::Presence presence, int size, qreal dpr);

    /** @brief Opens the menu; the current choice is ticked. */
    void popUp(QWidget* parent, const QPoint& globalPos, synapsys::model::Presence current,
               const std::function<void(synapsys::model::Presence)>& chosen,
               const std::function<void()>& shortcuts = {},
               const std::function<void()>& shareContact = {});

}
