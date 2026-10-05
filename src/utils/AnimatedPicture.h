/**
 * @file AnimatedPicture.h
 * @brief Turns an animated file the user picked into the GIF their avatar or banner becomes.
 * @author SashexSRB
 *
 * The crop is chosen on the first frame, as for a still picture, and then
 * applied to every frame, each scaled to the size the picture is stored at
 * and the lot written out as a GIF (see GifEncoder.h). The file is the
 * user's own, read under the same limits as anything else.
 */

#pragma once

#include <QByteArray>
#include <QRectF>
#include <QSize>

namespace synapsys::utils::AnimatedPicture {

    /** @brief Largest file accepted for an avatar or a banner, still or animated. */
    inline constexpr qint64 kMaxSourceBytes = 10ll * 1024 * 1024;

    /** @brief Largest an animated avatar may be once made; the server's own bound. */
    inline constexpr qint64 kMaxAvatarBytes = 1024ll * 1024;

    /** @brief Largest an animated banner may be once made; the server's own bound. */
    inline constexpr qint64 kMaxBannerBytes = 2048ll * 1024;

    /** @brief Most frames kept; the server's own bound. */
    inline constexpr int kMaxFrames = 1000;

    /** @brief Most pixels all the scaled frames may hold together while they are encoded. */
    inline constexpr qint64 kMaxOutputPixels = 50'000'000;

    /**
     * @brief Whether a file is an animation this can make a picture of.
     * @param bytes The file.
     * @return true for a GIF or WebP of more than one frame, within the decode limits.
     */
    bool isAnimation(const QByteArray& bytes);

    /** @brief Why a picture could not be made. */
    enum class Error { None, Unreadable, TooManyFrames, TooLarge };

    /** @brief The made picture, or why there is none. */
    struct Result {
        Error      error = Error::None;
        QByteArray gif;    ///< The picture, on success.
        qint64     bytes;  ///< Its size, or the smallest it came to when TooLarge.
    };

    /**
     * @brief Crops, scales and encodes every frame.
     *
     * Runs anywhere; it touches nothing but its arguments. If the result is
     * over @p maxBytes it is made again with fewer colours, twice, before
     * giving up.
     *
     * @param source The file.
     * @param crop The part of each frame to keep, in the frames' own pixels.
     * @param size What each frame is scaled to.
     * @param maxBytes Largest the GIF may be.
     * @return The GIF, or why not.
     */
    Result make(const QByteArray& source, const QRectF& crop, const QSize& size, qint64 maxBytes);
}
