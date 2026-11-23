/** @file FriendsList.h @brief The Friends page's painted rows: headings, friends and pending requests. */

#pragma once

#include "FriendsWords.h"

#include <QAbstractScrollArea>
#include <QVector>

#include <functional>

/** @brief The rows under the search field: group headings, friends (52 px) and pending requests, with their buttons. */
class FriendsList : public QAbstractScrollArea {
    Q_OBJECT
public:
    using Friend = synapsys::ui::friends::Friend;
    using Pending = synapsys::ui::friends::Pending;
    using Look = synapsys::ui::friends::Look;

    /** @brief One row as laid out. */
    struct Row {
        enum class Kind { Heading, Friend, Incoming, Outgoing };
        Kind kind = Kind::Heading;
        QString heading;      ///< A heading's words.
        int index = -1;       ///< Into friends_ or pending_.
        int top = 0;          ///< Where it starts, in the list's own coordinates.
        int height = 0;
    };

    /** @brief What a part of a row does when clicked. */
    enum class Part { None, Body, Message, More, Accept, Ignore, Block, Cancel };

    explicit FriendsList(QWidget* parent = nullptr);

    /** @brief How someone looks (their picture and display name), asked while painting. */
    void setLookSource(std::function<Look(const QString& fp, const QString& userId)> lookOf);

    /** @brief The rows to show: @p friends and @p pending in that order, headed by @p headings at the given rows. */
    void setRows(const QVector<Friend>& friends, const QVector<Pending>& pending, const QVector<Row>& rows);

    /** @brief The words shown in the middle when there are no rows; empty for none. */
    void setEmptyText(const QString& title, const QString& line);

    /** @brief Marks a friend by key ("<fp>/<userId>"); empty for none. */
    void setSelectedKey(const QString& key);
    QString selectedKey() const { return selected_; }

    /** @return The rows as laid out, for the UI harness. */
    const QVector<Row>& rows() const { return rows_; }

    /** @return Where a part of a row is, in viewport coordinates, for the UI harness; empty when it has none. */
    QRect partRect(int row, Part part) const;

    /** @return The key ("<fp>/<userId>") of the person on row @p row; empty for a heading or no row. */
    QString keyAt(int row) const;

    /** @return What the row at @p row shows, as its painter would draw it (names and lines), for the UI harness. */
    QStringList rowTexts(int row) const;

signals:
    /** @brief A friend's row was clicked or picked with the keys. */
    void friendSelected(const QString& fp, const QString& userId);

    /** @brief The message button, a double click, or Enter on a friend. */
    void messageRequested(const QString& fp, const QString& userId);

    /** @brief The more button, or a right click, on a friend: their menu at @p globalPos. */
    void moreRequested(const QString& fp, const QString& userId, const QPoint& globalPos);

    /** @brief A pending request's button. */
    void acceptRequested(const QString& fp, const QString& userId);
    void ignoreRequested(const QString& fp, const QString& userId);
    void blockRequested(const QString& fp, const QString& userId);
    void cancelRequested(const QString& fp, const QString& userId);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void leaveEvent(QEvent* event) override;
    bool viewportEvent(QEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    /** @brief A button painted in a row: its place and words. */
    struct Button {
        Part part = Part::None;
        QRect rect;
        QString text;
    };

    /** @return The buttons of @p row, placed for a row at @p rect (viewport coordinates). */
    QVector<Button> buttonsOf(const Row& row, const QRect& rect) const;

    /** @return The row at @p y (viewport), -1 for none. */
    int rowAt(int y) const;

    /** @return Which part of which row is at @p pos (viewport). */
    QPair<int, Part> hit(const QPoint& pos) const;

    /** @return @p row's rectangle in viewport coordinates. */
    QRect rowRect(const Row& row) const;

    /** @brief Fits the scroll bar to the rows. */
    void refitScroll();

    /** @brief Acts on a click on @p part of @p row. */
    void act(int row, Part part, const QPoint& globalPos);

    /** @return fp and userId of the person a row is about. */
    QPair<QString, QString> personOf(const Row& row) const;

    /** @brief Paints one person's picture at @p box: badge for a linked server's, dot for presence here. */
    void paintPicture(QPainter& p, const QRect& box, const QString& name, const QString& alias, const Look& look, bool dot,
                      synapsys::ui::friends::Presence presence) const;

    /** @brief Selects the friend row @p step rows away from the selected one. */
    void step(int step);

    std::function<Look(const QString&, const QString&)> lookOf_;
    QVector<Friend> friends_;
    QVector<Pending> pending_;
    QVector<Row> rows_;
    int contentHeight_ = 0;
    QString selected_;
    int hoverRow_ = -1;
    Part hoverPart_ = Part::None;
    int pressRow_ = -1;
    Part pressPart_ = Part::None;
    QString emptyTitle_;
    QString emptyLine_;
};
