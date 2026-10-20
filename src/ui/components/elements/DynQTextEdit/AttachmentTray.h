/**
 * @file AttachmentTray.h
 * @brief The row of images waiting above the composer's text.
 * @author SashexSRB
 */

#pragma once

#include <QPixmap>
#include <QString>
#include <QVector>
#include <QWidget>

/**
 * @class AttachmentTray
 * @brief Shows each image being attached, how far its upload is, and a way to take it off.
 */
class AttachmentTray : public QWidget {
    Q_OBJECT

public:
    /** @brief Where one image is on its way to being sendable. */
    enum class State { Preparing, Uploading, Ready, Failed };

    /**
     * @struct Item
     * @brief One image in the tray.
     */
    struct Item {
        QString key;              ///< Identifies it to removeRequested().
        QString name;             ///< Its file name.
        QPixmap thumb;            ///< A small picture of it, once there is one.
        State   state = State::Preparing;
        double  progress = 0;     ///< Upload progress, 0 to 1.
        QString error;            ///< Why it failed, for its tooltip.
    };

    /** @brief Height the tray takes when it has anything in it. */
    static constexpr int kHeight = 100;

    /**
     * @brief Builds an empty, hidden tray.
     * @param parent The composer.
     */
    explicit AttachmentTray(QWidget* parent = nullptr);

    /**
     * @brief Replaces what the tray shows.
     * @param items The images, in order.
     */
    void setItems(const QVector<Item>& items);

    /**
     * @brief A line beside the images, such as that the message waits for them.
     * @param status The text; empty for none.
     */
    void setStatus(const QString& status);

    /** @return Whether there is anything in it. */
    bool isEmpty() const { return items_.isEmpty(); }

    /**
     * @brief Where the first tile starts, for a tray that lines up with something beside it rather than a composer's edge.
     * @param left From the left edge.
     * @param top From the top edge.
     */
    void setInsets(int left, int top);

    /** @return The height its tiles and their names take, with its insets. */
    int contentHeight() const;

signals:
    /**
     * @brief An image's remove button was clicked.
     * @param key The image.
     */
    void removeRequested(const QString& key);

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    bool event(QEvent* e) override;

private:
    QRect tileRect(int i) const;
    QRect removeRect(int i) const;
    int tileAt(const QPoint& pos) const;

    QVector<Item> items_;
    QString status_;
    int left_;
    int top_;
    QPoint hover_{-1, -1};
};
