/**
 * @file PresenceMenu.h
 * @brief Choosing a presence: Online, Idle, Do Not Disturb or Invisible.
 * @author SashexSRB
 *
 * The one menu for it, opened from the account panel under the channels
 * and from one's own card, with its mark beside each choice and what it
 * does in its tooltip.
 */

#pragma once

#include <QIcon>
#include <QPoint>
#include <QString>

#include <functional>

#include "src/model/Presence.h"
#include "src/ui/components/delegates/PresenceAvatar.h"

class QWidget;

namespace PresenceMenu {

    /**
     * @brief A presence's name, as the user reads it.
     * @param presence The presence.
     * @return "Online", "Idle", "Do Not Disturb" or "Invisible", translated.
     */
    QString label(synapsys::model::Presence presence);

    /**
     * @brief What choosing a presence does.
     * @param presence The presence.
     * @return One sentence, translated.
     */
    QString description(synapsys::model::Presence presence);

    /**
     * @brief The mark one's own presence puts in the corner of one's picture.
     * @param presence What this session shows of itself; see ClientSession::shownPresence().
     * @return Its mark; a grey ring for Invisible.
     */
    PresenceAvatar::Mark markFor(synapsys::model::Presence presence);

    /**
     * @brief A presence's mark on its own, for a menu entry or a button.
     * @param presence The presence.
     * @param size Its side, in logical pixels.
     * @param dpr The device pixel ratio to render at.
     * @return The icon.
     */
    QIcon icon(synapsys::model::Presence presence, int size, qreal dpr);

    /**
     * @brief Opens the menu; the current choice is ticked.
     * @param parent What it belongs to.
     * @param globalPos Where it opens.
     * @param current The presence chosen now.
     * @param chosen Called with the one picked, if any is.
     * @param shortcuts Opens the keyboard shortcuts sheet; no entry for it when empty.
     * @param shareContact Opens "Share your contact" (17b); no entry for it when empty.
     */
    void popUp(QWidget* parent, const QPoint& globalPos, synapsys::model::Presence current,
               const std::function<void(synapsys::model::Presence)>& chosen,
               const std::function<void()>& shortcuts = {},
               const std::function<void()>& shareContact = {});

}
