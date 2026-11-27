/**
 * @file GifEncoder.h
 * @brief Writes frames of one size out as an animated GIF.
 * @author SashexSRB
 *
 * Qt reads GIFs but cannot write them, and an animated avatar or banner has
 * to be cropped and scaled frame by frame before it goes up. Each frame gets
 * a palette of its own, cut from its colours; after the first, only what
 * changed is written and the rest left showing through, unless the picture
 * has see-through parts, in which case every frame is written whole.
 */

#pragma once

#include <QByteArray>
#include <QImage>
#include <QVector>

namespace synapsys::utils::GifEncoder {

    /** @brief One frame and how long it shows. */
    struct Frame {
        QImage image;    ///< Every frame the same size.
        int    delayMs;  ///< How long it shows; 0 for the usual tenth of a second.
    };

    /** @brief Encodes the frames. @p loopCount: How often it plays; 0 for forever. */
    QByteArray encode(const QVector<Frame>& frames, int maxColours = 256, int loopCount = 0);
}
