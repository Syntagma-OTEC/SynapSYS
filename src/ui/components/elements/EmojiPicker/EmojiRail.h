/**
 * @file EmojiRail.h
 * @brief The picker's column of categories, down its left side.
 * @author SashexSRB
 */

#pragma once

#include <QHash>
#include <QPixmap>
#include <QString>
#include <QVector>
#include <QWidget>

/**
 * @class EmojiRail
 * @brief One icon per section, the one being looked at marked; a click goes to it.
 */
class EmojiRail : public QWidget {
    Q_OBJECT
public:
    /** @brief One section's place on the rail: a picture as it is, or an icon in the theme's colours. */
    struct Entry {
        QPixmap icon; ///< Drawn as it is; unused when @c svg is set.
        QString svg;  ///< Resource path of an icon, recoloured to follow the theme.
        QString tip;
    };

    explicit EmojiRail(QWidget* parent = nullptr);

    /** @brief Shows these, none marked yet. */
    void setEntries(QVector<Entry> entries);

    /** @brief Marks @p index as the one being looked at, scrolled into sight; -1 for none. */
    void setCurrent(int index);

    QSize sizeHint() const override;

signals:
    /** @brief An entry was clicked. */
    void chosen(int index);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    bool event(QEvent* event) override;

private:
    int entryAt(const QPoint& pos) const;
    QRect entryRect(int index) const;
    int maxOffset() const;
    /** @return The icon at @p svg in @p colour, @p edge across. */
    QPixmap tinted(const QString& svg, int edge, const QColor& colour) const;

    QVector<Entry> entries_;
    int current_ = -1;
    int hover_ = -1;
    int offset_ = 0; ///< Scrolled down by, when they do not all fit.
    mutable QHash<QString, QPixmap> tinted_;
};
