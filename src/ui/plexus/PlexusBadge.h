/**
 * @file PlexusBadge.h
 * @brief A linked server's person: their round picture with their server's icon at its bottom right.
 * @author SashexSRB
 */

#pragma once

#include <QColor>
#include <QRect>
#include <QString>


class QPainter;

namespace synapsys::ui::plexus {

    /**
     * @brief Paints a person's round picture with their server's badge at its bottom right, as the boards do.
     * @param painter Where.
     * @param box The picture's square.
     * @param name Whose picture: their initial on their color while no picture is known.
     * @param serverName Their server's alias; no badge when empty.
     * @param badge The badge's side (14 in the list, 16-18 on cards, 22 in the profile).
     * @param ringColor What the picture sits on, for the badge's border.
     * @param pictureHash Their picture's hash (17g-3): drawn from AvatarStore, cached under "plexus:" + the hash, once
     *        held and decoded; their initial until then, or for none.
     */
    void paintPersonWithBadge(QPainter* painter, const QRect& box, const QString& name, const QString& serverName, int badge,
                              const QColor& ringColor, const QString& pictureHash = QString());

    /** @return The key a linked server's person's picture is cached under: by its hash, never by a name (17g-3). */
    QString pictureKey(const QString& pictureHash);
}
