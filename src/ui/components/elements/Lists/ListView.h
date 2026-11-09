/**
 * @file ListView.h
 * @brief What a list channel shows in the middle: its items as a board, a table or a checklist.
 * @author SashexSRB
 *
 * The board has a column for each of the list's columns, its items as cards
 * in their order, dragged from one place to another by whoever may move
 * them, and "+ Add" under each. The table has a row for each item, sorted by
 * whichever heading is clicked. The checklist ticks an item off by moving it
 * to the last column. What to show comes from the controller; what is done
 * here is only asked for.
 */

#pragma once

#include <QColor>
#include <QHash>
#include <QString>
#include <QVector>
#include <QWidget>

class QLabel;
class QListWidget;
class QStackedWidget;
class QTableWidget;
class QHBoxLayout;
class QScrollArea;
class ListColumnWidget;

/**
 * @class ListView
 * @brief A list's items, in one of three views.
 */
class ListView : public QWidget {
    Q_OBJECT
public:
    /** @brief The views it has, in the order the bar offers them. */
    enum class Mode { Board, Table, Checklist };

    struct Column {
        QString id;
        QString name;
        QColor colour;
    };

    /** @brief An item as a card, a row and a box show it. */
    struct Card {
        QString id;
        QString column;
        int position = 0;
        QString title;
        QString label;          ///< The label's name; empty for none.
        QColor labelColour;
        int votes = 0;
        bool voted = false;
        QString assignee;       ///< Their name; empty for nobody.
        QString assigneeUsername;   ///< Whose picture, or whose made one, stands for the assignee.
        QString due;            ///< As shown, short; empty for none.
        QString dueSort;        ///< yyyy-MM-dd, for sorting.
        int checksDone = 0;
        int checksTotal = 0;
        bool repeats = false;   ///< It comes back when it is done.
    };

    explicit ListView(QWidget* parent = nullptr);

    /** @brief Shows these columns and items; the open one stays marked. */
    void setItems(const QVector<Column>& columns, const QVector<Card>& cards);

    /** @brief Marks the item open in the side panel; empty for none. */
    /**
     * @brief One card as it is now, in place, when it stays where it is.
     * @return false when its column or its place in it changed, or it is not here: then the whole list is to be set again.
     */
    bool updateCard(const Card& card);

    void setOpenItem(const QString& itemId);

    /** @brief The assignees' pictures, base64 by name; one missing is drawn as an initial. */
    void setPictures(const QHash<QString, QString>& pictures);

    /** @brief Which view it shows. */
    void setMode(Mode mode);
    Mode mode() const { return mode_; }

    /** @brief Offers "+ Add", dragging and ticking, or not. */
    void setCanWrite(bool canWrite);

    /** @brief Something in place of the items: why there are none to show. */
    void showMessage(const QString& words);

signals:
    /** @brief An item was clicked. */
    void itemActivated(const QString& itemId);

    /** @brief "+ Add" under a column. */
    void addRequested(const QString& columnId);

    /** @brief A card was dropped at @p index in @p columnId, counted among what is there without it. */
    void moveRequested(const QString& itemId, const QString& columnId, int index);

    /** @brief An item ticked off, or back on, in the checklist. */
    void checkToggled(const QString& itemId, bool done);

private:
    void rebuildBoard();
    void rebuildTable();
    void rebuildChecklist();

    /** @brief Brings the view of @p mode up to date, if it is behind: only the one shown is kept current. */
    void build(Mode mode);

    QStackedWidget* pages_ = nullptr;
    QScrollArea*    boardScroll_ = nullptr;
    QWidget*        board_ = nullptr;
    QHBoxLayout*    boardRow_ = nullptr;
    QVector<ListColumnWidget*> columnWidgets_;
    QTableWidget*   table_ = nullptr;
    QListWidget*    checklist_ = nullptr;
    QLabel*         message_ = nullptr;

    QVector<Column> columns_;
    QHash<QString, Card> cards_;
    QHash<QString, QString> pictures_;
    QString open_;
    Mode mode_ = Mode::Board;
    bool canWrite_ = false;
    bool filling_ = false;

    /** @brief The views not shown are built when they are, from what is known then. */
    bool boardStale_ = false;
    bool tableStale_ = false;
    bool checklistStale_ = false;
};
