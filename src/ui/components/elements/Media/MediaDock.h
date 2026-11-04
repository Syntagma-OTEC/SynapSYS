/**
 * @file MediaDock.h
 * @brief A bar showing what the sound queue plays, and its buttons: along a media channel's foot, in a message's card,
 *        or in the sidebar while one is elsewhere.
 * @author SashexSRB
 *
 * It holds no player: every bar shows the one queue (SoundQueue), so they
 * all say the same, and what one does the others show.
 */

#pragma once

#include <QFrame>

class ElidedLabel;
class QLabel;
class QPushButton;
class QSlider;
class SoundQueue;

/**
 * @class MediaDock
 * @brief One view of the sound queue.
 */
class MediaDock : public QFrame {
    Q_OBJECT
public:
    /** @brief Where it is. */
    enum class Place {
        Foot,   ///< Along a media channel's foot: everything.
        Card,   ///< Over a message's card: the card is its picture, one sound, nothing to step through.
        Side    ///< In the sidebar, away from where it plays: two lines, the buttons only.
    };

    MediaDock(SoundQueue* queue, Place place, QWidget* parent = nullptr);

    /** @return The queue it shows. */
    SoundQueue* queue() const { return queue_; }

    /** @return As narrow as it gets with what it drops when narrow dropped, so it never holds the panel wide. */
    QSize minimumSizeHint() const override;

    /** @return No wider than that either: it takes the width it is given, and asks the window for none. */
    QSize sizeHint() const override;

signals:
    /** @brief The sidebar's title was clicked: back to where it plays from. */
    void sourceRequested(const QString& channelId);

protected:
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /** @brief The cover, the words and the buttons, as the queue stands. */
    void showCurrent();
    void showTime();
    void fitWidth();

    SoundQueue* queue_;
    Place place_;

    QLabel* cover_ = nullptr;
    QWidget* words_ = nullptr;
    ElidedLabel* title_ = nullptr;
    ElidedLabel* by_ = nullptr;
    QPushButton* previous_ = nullptr;
    QPushButton* play_ = nullptr;
    QPushButton* next_ = nullptr;
    QLabel* at_ = nullptr;
    QSlider* position_ = nullptr;
    QLabel* length_ = nullptr;
    QLabel* volumeIcon_ = nullptr;
    QSlider* volume_ = nullptr;
    QPushButton* shuffle_ = nullptr;
    QPushButton* loop_ = nullptr;
    QPushButton* stop_ = nullptr;
};
