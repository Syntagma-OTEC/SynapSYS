/**
 * @file PictureMovie.h
 * @brief Plays an animated avatar or banner from the bytes it came as.
 * @author SashexSRB
 *
 * The bytes are another member's choice, put back together by the server
 * but never decoded there, so they are checked here first, with the limits
 * every animated attachment is held to and a canvas no larger than any
 * picture can be stored at. Only a GIF that passes is handed to a decoder
 * frame by frame.
 */

#pragma once

#include <QBuffer>
#include <QByteArray>
#include <QImage>
#include <QObject>
#include <QSize>

class QMovie;

/** @brief One GIF, held in memory and played on demand. */
class PictureMovie : public QObject {
    Q_OBJECT
public:
    /** @brief Widest and tallest any stored picture may be: a banner's width, a square of it. */
    static constexpr int kMaxCanvas = 600;

    /** @brief Whether bytes are a GIF of more than one frame that may be played. @p gif: The bytes. */
    static bool playable(const QByteArray& gif);

    /** @brief Whether bytes are a GIF, still or moving, that may be handed to a decoder. @return true if it may be played. */
    static bool decodable(const QByteArray& gif, int maxCanvas);

    /** @brief Holds the bytes, ready to play. Check playable() first. @p gif: The bytes. */
    explicit PictureMovie(const QByteArray& gif, QObject* parent = nullptr);

    /** @brief Starts or resumes it. */
    void start();

    /** @brief Stops it, keeping the frame it showed. */
    void stop();

    /** @return The frame showing; null before the first. */
    QImage currentImage() const;

    /** @return Which frame that is, to tell when it has moved on. */
    int frameNumber() const;

signals:
    /** @brief The next frame is showing. */
    void frameChanged();

private:
    QByteArray bytes_;
    QBuffer    buffer_;
    QMovie*    movie_ = nullptr;
};
