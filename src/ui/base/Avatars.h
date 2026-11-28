/**
 * @file Avatars.h
 * @brief Someone's picture as the app draws it, everywhere: their own, or one made for them.
 * @author SashexSRB
 *
 * Nobody is given a picture by the server. Someone without one is drawn as
 * the first letter of their username on a color picked from it: the same
 * letter and color on every screen, every run and every device, two names
 * side by side most often apart. Every place that draws a person asks here,
 * so a picture and its stand-in never differ between two places.
 */

#pragma once

#include <QColor>
#include <QPixmap>
#include <QString>

namespace synapsys::ui::avatar {

    /** @return The color @p username is drawn on when it has no picture: one of a set, dark enough for white over it. */
    QColor colorFor(const QString& username);

    /** @return What stands for @p username on it: its first letter or digit, in capitals; "?" for none. */
    QString initialOf(const QString& username);

    /** @brief @p ratio: Device pixels per pixel; the app's own when 0. */
    QPixmap initials(const QString& username, int size, qreal ratio = 0);

    /**
     * @return Who @p username is, @p size across and round: the picture in @p base64 once it is decoded,
     *         the one made for them while it is not and when there is none.
     * @param still Its first frame only, for an animated one.
     * @param key What the picture is kept under, where a name alone does not tell two apart (a reflex,
     *        a conversation); the username when empty.
     */
    QPixmap of(const QString& username, const QString& base64, int size, bool still = false, const QString& key = QString());

    /** @brief Paints @p picture over the whole of @p box, centered and cut to it as a cover is (the painter's clip rounds it). */
    void paintCovered(QPainter* p, const QRect& box, const QPixmap& picture);

    /** @brief Paints a banner into @p box: @p picture covering it, or @p band darkened while there is none. */
    void paintBanner(QPainter* p, const QRect& box, const QPixmap& picture, const QColor& band);
}
