/**
 * @file PlexusBadge.h
 * @brief A server's badge, as the cross-server DM boards draw it: the server's letter on its color (17g-2b).
 *
 * Put at the bottom right of a linked server's person's picture, after their name on a message, and in a
 * conversation's "Carried by" chip. A server's own icon comes with profiles (17g-3).
 * @author SashexSRB
 */

#pragma once

#include <QColor>
#include <QRectF>
#include <QString>

class QPainter;

namespace synapsys::ui::plexus {

    /** @return The color a server's badge is drawn on: picked from its name, as a person's picture is. */
    QColor badgeColor(const QString& serverName);

    /** @return The letter on a server's badge: the first of its name, in upper case. */
    QString badgeLetter(const QString& serverName);

    /**
     * @brief Paints a server's badge.
     * @param painter Where.
     * @param box Its square.
     * @param serverName The server, by the name shown for it (its alias here, or this server's saved name).
     * @param radius Its corners.
     * @param ring A border drawn around it in the color of what it sits on (the board's 2 or 3 px), none when invalid.
     * @param ringWidth How wide that border is.
     */
    void paintBadge(QPainter* painter, const QRectF& box, const QString& serverName, qreal radius,
                    const QColor& ring = QColor(), qreal ringWidth = 0);

    /**
     * @brief Paints a person's round picture with their server's badge at its bottom right, as the boards do.
     * @param painter Where.
     * @param box The picture's square.
     * @param name Whose picture: their initial on their color while no picture is known.
     * @param serverName Their server's alias; no badge when empty.
     * @param badge The badge's side (14 in the list, 16-18 on cards, 22 in the profile).
     * @param ringColor What the picture sits on, for the badge's border.
     */
    void paintPersonWithBadge(QPainter* painter, const QRect& box, const QString& name, const QString& serverName, int badge,
                              const QColor& ringColor);
}
