/**
 * @file EmojiGrid.h
 * @brief The picker's grid: every section under its heading, in one scrolling list.
 * @author SashexSRB
 *
 * Painted rather than built from a view and a delegate, so that headings sit
 * between the rows and a section can be scrolled to; only what is in sight
 * is drawn, which keeps all two thousand emoji cheap.
 */

#pragma once

#include <QAbstractScrollArea>
#include <QPixmap>
#include <QString>
#include <QVector>

/**
 * @class EmojiGrid
 * @brief Sections of emoji or stickers, each under its heading, to pick one from.
 */
class EmojiGrid : public QAbstractScrollArea {
    Q_OBJECT
public:
    /** @brief One thing to pick: a written emoji, or one of the server's by id. */
    struct Item {
        QString glyph;        ///< The written emoji; empty for one of the server's.
        quint64 customId = 0; ///< The server's emoji or sticker; 0 for a written one.
        bool    sticker = false;
        QString name;         ///< Its name, as :name: says it.
    };

    /** @brief A heading and what is under it. */
    struct Section {
        QString        title;
        QPixmap        icon;  ///< Before the title; null for none.
        QVector<Item>  items;
    };

    explicit EmojiGrid(QWidget* parent = nullptr);

    /**
     * @brief Shows these sections, from the top.
     * @param cell The edge of one cell; ignored when @p columns is set.
     * @param columns How many to a row, each as wide as fits; 0 to fit as many cells as there is room for.
     */
    void setSections(QVector<Section> sections, int cell, int columns = 0);

    /** @brief What is said when there are no sections. */
    void setEmptyText(const QString& text);

    /** @brief Scrolls so that section @p index is at the top. */
    void scrollToSection(int index);

    /** @return The first item of the first section, or null when there is none. */
    const Item* firstItem() const;

    /** @return The width it needs for @p columns cells of @p cell, its scroll bar included. */
    int widthFor(int columns, int cell) const;

signals:
    /** @brief An item was clicked. */
    void activated(const EmojiGrid::Item& item);

    /** @brief The pointer is on an item. */
    void hovered(const EmojiGrid::Item& item);

    /** @brief The section at the top changed, by scrolling or otherwise. */
    void currentSectionChanged(int index);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void scrollContentsBy(int dx, int dy) override;

private:
    /** @brief Where each section goes, for the width there is now. */
    void relayout();

    /** @brief Says which section is at the top, if that changed. */
    void updateCurrentSection();

    /** @brief The item under @p pos, in the viewport, as section and index; {-1, -1} for none. */
    QPair<int, int> itemAt(const QPoint& pos) const;

    /** @brief Where an item is drawn, in the viewport. */
    QRect cellRect(int section, int index) const;

    struct Placed {
        int top = 0;      ///< Of the heading, in the content.
        int itemsTop = 0; ///< Of the first row.
        int bottom = 0;
    };

    QVector<Section> sections_;
    QVector<Placed>  placed_;
    QString emptyText_;
    int cellWanted_ = 40;
    int columnsWanted_ = 0;
    int cell_ = 40;
    int columns_ = 1;
    int contentHeight_ = 0;
    QPair<int, int> hover_{ -1, -1 };
    int current_ = -1;
};
