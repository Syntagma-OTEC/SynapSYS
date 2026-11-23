/**
 * @file ServerBadge.h
 * @brief A server's picture as a rounded square, or its initials on the accent.
 * @author SashexSRB
 *
 * Where a server is named beside settings and about it, rather than in a list
 * of members: the Server Settings column and About this server.
 */

#pragma once

#include <QPixmap>
#include <QString>

namespace synapsys::ui {

    /**
     * @brief Draws a server's badge.
     * @param name The server's name, for its initials when there is no picture.
     * @param iconBase64 Its picture as the server sent it; empty for none.
     * @param size The side, in device-independent pixels.
     * @param ratio The screen's device pixel ratio.
     * @return The badge, size × size.
     */
    QPixmap serverBadge(const QString& name, const QString& iconBase64, int size, qreal ratio);

    /** @brief Up to two letters for a server's name: the first of its first two words, or its first two. */
    QString serverInitials(const QString& name);

}
