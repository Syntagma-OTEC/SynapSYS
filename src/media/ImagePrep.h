/**
 * @file ImagePrep.h
 * @brief Readies an image for sending, and reads a received one safely.
 * @author SashexSRB
 *
 * Before sending, the file is made smaller and made to say less. Location,
 * camera, author and edit history live in metadata nobody sees on screen,
 * so it is removed: EXIF and XMP from JPEG and WebP, text chunks from PNG,
 * comments and foreign extensions from GIF. A JPEG shown rotated by its EXIF
 * is rotated for real first, so dropping the tag does not tip it over. A PNG
 * is re-encoded as lossless WebP when that is smaller, which for screenshots
 * it nearly always is, with every pixel unchanged. The rest is left as it
 * came: a JPEG's pixels are never recompressed unless it had to be rotated.
 *
 * Compression happens here because it cannot happen anywhere later: from here
 * on the file is encrypted, and encrypted bytes do not compress.
 *
 * On receipt, bytes come from whoever sent them, and whatever they claim to be
 * is not trusted. They must be the type the message names, within the pixel
 * limits, and are decoded with format detection off, so a file cannot steer
 * which decoder runs over it.
 */

#pragma once

#include <QByteArray>
#include <QImage>
#include <QSize>
#include <QString>

namespace synapsys::utils::ImagePrep {

    /** @brief Largest image that may be sent, after preparation. */
    inline constexpr qint64 kMaxBytes = 10ll * 1024 * 1024;

    /** @brief Largest file accepted for preparation; a big PNG may still shrink below kMaxBytes. */
    inline constexpr qint64 kMaxSourceBytes = 40ll * 1024 * 1024;

    /** @brief Longest edge, sent or received. */
    inline constexpr int kMaxEdge = 16384;

    /** @brief Most pixels, sent or received: about 200 MB once decoded. */
    inline constexpr qint64 kMaxPixels = 50'000'000;

    /**
     * @brief Most pixels in one frame of an animation: about 32 MB decoded.
     *
     * Far below kMaxPixels, because an animation is decoded again for every
     * frame, over and over while it plays, and several can play at once.
     */
    inline constexpr qint64 kMaxAnimatedPixels = 8'000'000;

    /** @brief Most frames an animation may have. */
    inline constexpr int kMaxAnimationFrames = 2000;

    /** @brief Most pixels all of an animation's frames hold together, the work of playing it once through. */
    inline constexpr qint64 kMaxAnimationTotalPixels = 400'000'000;

    /** @brief Why an image could not be prepared. */
    enum class Error { None, Unsupported, Unreadable, TooLarge, TooManyPixels };

    /**
     * @struct Prepared
     * @brief An image ready to encrypt, or why it is not.
     */
    struct Prepared {
        Error      error = Error::None; ///< None on success.
        QByteArray bytes;               ///< The file to send.
        QString    type;                ///< "png", "jpeg", "webp" or "gif".
        QSize      size;                ///< In pixels, as displayed.
        bool       animated = false;    ///< More than one frame.
    };

    /**
     * @brief The type a file's first bytes say it is.
     * @param bytes The file.
     * @return "png", "jpeg", "webp" or "gif", empty for anything else.
     */
    QString sniff(const QByteArray& bytes);

    /**
     * @brief Strips, rotates and compresses an image for sending.
     * @param source The file as the user picked, pasted or dropped it.
     * @return The prepared image.
     */
    Prepared prepare(const QByteArray& source);

    /**
     * @brief Decodes a received image's first frame, no larger than it needs to be.
     * @param bytes The decrypted file.
     * @param type The type the message says it is.
     * @param bound Largest size wanted; an empty size means full size.
     * @return The image, null if the bytes are not what they claim, or too big;
     *         an animation is held to the animation limits as well.
     */
    QImage decode(const QByteArray& bytes, const QString& type, const QSize& bound = QSize());

    /**
     * @brief Whether a received image has more than one frame.
     * @param bytes The decrypted file.
     * @param type The type the message says it is.
     * @return true for an animated GIF or WebP.
     */
    bool isAnimated(const QByteArray& bytes, const QString& type);

    /**
     * @brief The size an image's frames are decoded at, read from its header alone.
     *
     * For a GIF, the logical screen its frames are drawn onto when that is
     * larger than the first frame, which is what decoding allocates.
     * @param bytes The file.
     * @param type The type the message says it is.
     * @return The size, invalid if the header does not say.
     */
    QSize imageSize(const QByteArray& bytes, const QString& type);

    /**
     * @brief Whether an animation of this shape is within the limits for one.
     * @param frameSize The size of each frame.
     * @param frames How many frames it has.
     * @return true within kMaxAnimatedPixels, kMaxAnimationFrames and kMaxAnimationTotalPixels.
     */
    bool animationWithinLimits(const QSize& frameSize, int frames);

    /**
     * @brief Removes metadata from a JPEG without touching its pixels.
     *
     * Keeps the segments that decide how it looks: JFIF, the ICC profile,
     * Adobe's colour transform, the tables and the scans. Anything after the
     * main image, such as the extra pictures a phone appends, goes too.
     *
     * @param jpeg The file.
     * @return The stripped file, empty if it is not a JPEG that parses.
     */
    QByteArray stripJpeg(const QByteArray& jpeg);

    /**
     * @brief Removes text, EXIF and time chunks from a PNG.
     * @param png The file.
     * @return The stripped file, empty if it is not a PNG that parses.
     */
    QByteArray stripPng(const QByteArray& png);

    /**
     * @brief Removes EXIF and XMP chunks from a WebP.
     * @param webp The file.
     * @return The stripped file, empty if it is not a WebP that parses.
     */
    QByteArray stripWebp(const QByteArray& webp);

    /**
     * @brief Removes comments and application extensions other than looping from a GIF.
     * @param gif The file.
     * @return The stripped file, empty if it is not a GIF that parses.
     */
    QByteArray stripGif(const QByteArray& gif);

}
