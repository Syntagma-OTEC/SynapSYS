/**
 * @file Wallpaper.h
 * @brief An optional picture behind the chat, with see-through panels over it.
 * @author SashexSRB
 *
 * Off until the user picks one. The picture is copied into the app's data
 * folder when chosen, so the original can move or go, and scaled down to
 * about screen size. The theme keeps colouring every element; only the
 * panels turn see-through, by an amount the user sets, and the picture can
 * be blurred behind them. One wallpaper for every theme, kept on this device.
 */

#pragma once

#include <QImage>
#include <QObject>
#include <QPixmap>
#include <QSize>
#include <QString>

namespace synapsys::theme {

    /**
     * @class Wallpaper
     * @brief The wallpaper setting and the picture it draws.
     */
    class Wallpaper : public QObject {
        Q_OBJECT
    public:
        /** @brief Least panel opacity offered, in percent: below it text stops being readable. */
        static constexpr int kMinOpacity = 40;
        /** @brief Default panel opacity, in percent. */
        static constexpr int kDefaultOpacity = 85;
        /** @brief Strongest blur offered, in pixels of radius. */
        static constexpr int kMaxBlur = 40;
        /** @brief Longest edge a wallpaper is kept at. */
        static constexpr int kStoredEdge = 2560;

        /** @return The one instance. */
        static Wallpaper& instance();

        /** @return Whether a wallpaper is set. */
        bool enabled() const { return !image_.isNull(); }

        /** @return Panel opacity, in percent, from kMinOpacity to 100. */
        int opacity() const { return opacity_; }

        /** @return Blur radius, in pixels, from 0 to kMaxBlur. */
        int blur() const { return blur_; }

        /**
         * @brief Takes a picture as the wallpaper, copying it into the app's data folder.
         * @param path The file the user picked.
         * @return false if it could not be read as an image, or written.
         */
        bool setImage(const QString& path);

        /** @brief Removes the wallpaper, and its copy. */
        void clear();

        /**
         * @param percent Panel opacity, clamped to kMinOpacity..100.
         */
        void setOpacity(int percent);

        /**
         * @param radius Blur radius, clamped to 0..kMaxBlur.
         */
        void setBlur(int radius);

        /**
         * @brief The picture scaled to cover an area, blurred as set, cropped from the centre.
         * @param size The area, in device-independent pixels.
         * @param ratio The device pixel ratio.
         * @return The pixmap; null when no wallpaper is set.
         */
        QPixmap coverFor(const QSize& size, qreal ratio);

        /**
         * @brief Blurs an image in place: three box passes, which look like a Gaussian.
         * @param image The image, in ARGB32 premultiplied.
         * @param radius The radius in pixels; 0 leaves it alone.
         */
        static void boxBlur(QImage& image, int radius);

    signals:
        /** @brief The picture, the opacity or the blur changed. */
        void changed();

    private:
        Wallpaper();

        /** @return Where the copy lives. */
        static QString storedPath();

        /** @brief Rebuilds the blurred copy and drops the scaled ones; a blur is made off the GUI thread. */
        void rebuild();

        /** @brief Blurs the picture as set on a worker thread; changed() when it is in. */
        void startBlur();

        /** @brief Counts rebuilds: a blur finished for an older one is not shown. */
        quint64 generation_ = 0;

        /** @brief A blur is being made. */
        bool blurring_ = false;

        /** @brief The setting moved while one was being made: another follows it. */
        bool blurAgain_ = false;

        /** @brief The picture as stored. */
        QImage image_;

        /** @brief The picture blurred as set, before scaling; kept so a resize only rescales. */
        QImage blurred_;

        /** @brief The last cover, and what it was made for. */
        QPixmap cover_;
        QSize coverSize_;
        qreal coverRatio_ = 0;

        int opacity_ = kDefaultOpacity;
        int blur_ = 0;
    };

}
