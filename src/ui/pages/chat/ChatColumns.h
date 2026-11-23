/**
 * @file ChatColumns.h
 * @brief The chat page's side columns: how wide each is, and when it folds away.
 * @author SashexSRB
 *
 * The channels on the left and the members (or the search, a thread, a
 * channel's panel) on the right sit beside the middle while the window has
 * room for all three. The edge between a column and the middle can be
 * dragged to make the column wider or narrower, within limits, and a double
 * click on it puts the width back; the widths are kept on this device.
 *
 * When the middle would get narrower than it needs, the right column folds
 * away first, then the left one. A folded column keeps everything it held,
 * an open thread or a search included, and opens over the middle on demand,
 * with the rest of the page dimmed behind it; Esc or a click outside closes
 * it again. When the window grows back, the column is beside the middle again.
 */

#pragma once

#include <QObject>
#include <QWidget>

class QBoxLayout;
class QVBoxLayout;

namespace synapsys::ui {

    class PageShade;

    /**
     * @class ChatColumn
     * @brief A side column: in the page's row, or over the middle while folded.
     */
    class ChatColumn : public QWidget {
        Q_OBJECT
    public:
        /**
         * @param name The object name, for the stylesheet.
         * @param parent The chat page.
         */
        ChatColumn(const QString& name, QWidget* parent);

        /** @return The layout the column's panels go in, top to bottom. */
        QVBoxLayout* column() const { return column_; }

        /** @return How wide the column wants to be. */
        int preferredWidth() const { return width_; }

        /** @brief Sets how wide the column wants to be. */
        void setPreferredWidth(int width);

        /** @return Whether it is shown over the middle rather than beside it. */
        bool isFloating() const { return floating_; }

        /** @brief Frames the column as a sheet over the page, or takes the frame away. */
        void setFloating(bool floating);

        /** @return The preferred width, as tall as the panels want. */
        QSize sizeHint() const override;

        /** @return No width of its own: the page folds the column before it would squeeze it. */
        QSize minimumSizeHint() const override;

    signals:
        /** @brief Esc was pressed in the column while it floats. */
        void closeRequested();

    protected:
        /** @brief Paints the sheet under the panels while floating. */
        void paintEvent(QPaintEvent* event) override;

        /** @brief Esc closes a floating column, when nothing inside took it. */
        void keyPressEvent(QKeyEvent* event) override;

    private:
        QVBoxLayout* column_ = nullptr;
        int width_ = 0;
        bool floating_ = false;
    };

    /**
     * @class ChatColumns
     * @brief Sizes, folds and opens the chat page's two side columns.
     */
    class ChatColumns : public QObject {
        Q_OBJECT
    public:
        /** @brief Which column. */
        enum class Side { Left, Right };

        /**
         * @brief Puts the columns and the edges between them into the page's row.
         * @param page The chat page; resizing it folds and unfolds the columns.
         * @param row The page's row, holding only the middle so far.
         * @param left The channels column, put before the middle.
         * @param right The members column, put after it.
         */
        ChatColumns(QWidget* page, QBoxLayout* row, ChatColumn* left, ChatColumn* right);

        /** @return Whether a column is folded away. */
        bool isFolded(Side side) const;

        /** @return Whether a folded column is open over the middle. */
        bool isOpen(Side side) const;

        /** @brief Opens a folded column over the middle; nothing when it is beside it. */
        void open(Side side);

        /** @brief Opens a folded column, or closes it when it is open. */
        void toggle(Side side);

        /** @brief Closes a folded column that is open. */
        void close();

        /**
         * @brief Gives the right column the width for a thread, or its usual one.
         *
         * A thread is read beside the channel and wants more room than the
         * members do; each keeps its own width.
         */
        void setRightWide(bool wide);

        /** @brief Theatre: both columns folded whatever the width, as the streams want the room. */
        void setTheatre(bool on);

        /**
         * @brief Puts @p lead before the channels column, a gap after it, and keeps it there at every width.
         *
         * What it takes is not the columns' room: they fold as if the row were
         * that much narrower, and the channels open over the middle beside it.
         */
        void setLead(QWidget* lead);

        /** @brief Shows or hides the lead; the columns refold for the room it gives or takes. */
        void setLeadShown(bool shown);
        bool theatre() const { return theatre_; }

    signals:
        /**
         * @brief A column folded or came back.
         * @param left Whether the channels are folded.
         * @param right Whether the members are folded.
         */
        void foldsChanged(bool left, bool right);

    protected:
        /** @brief Follows the page's size, and closes an open column when the page goes. */
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        /** @brief Folds or unfolds the columns for the page's width. */
        void relayout();

        /** @brief Takes a column out of the row, or puts it back where it was. */
        void dock(Side side, bool docked);

        /** @brief Places the open column, and the shade behind it, over the page. */
        void placeOpen();

        /** @brief Starts a drag on a column's edge. */
        void startDrag(Side side);

        /**
         * @brief Follows a drag on a column's edge.
         * @param side Whose edge.
         * @param moved How far the pointer has gone right since the press, in pixels.
         */
        void drag(Side side, int moved);

        /** @brief Keeps the widths on this device once a drag ends or a width is put back. */
        void saveWidths() const;

        /** @brief Puts a column's width back to how it started. */
        void resetWidth(Side side);

        /** @return The widest a column may be dragged to, leaving the middle the room it needs. */
        int widest(Side side) const;

        /** @return The room the row has between its margins. */
        int rowWidth() const;

        /** @return The column on one side. */
        ChatColumn* column(Side side) const { return side == Side::Left ? left_ : right_; }

        /** @return The width the right column has now: a thread's, or the usual one. */
        int rightWidth() const { return rightWide_ ? threadWidth_ : sideWidth_; }

        QWidget* page_;
        QBoxLayout* row_;
        ChatColumn* left_;
        ChatColumn* right_;
        QWidget* leftEdge_ = nullptr;
        QWidget* rightEdge_ = nullptr;
        QWidget* lead_ = nullptr;       ///< Before the channels column, kept at every width: the server column.
        QWidget* leadGap_ = nullptr;
        PageShade* shade_ = nullptr;

        int leftWidth_;
        int sideWidth_;
        int threadWidth_;
        bool rightWide_ = false;
        bool theatre_ = false;

        bool leftFolded_ = false;
        bool rightFolded_ = false;
        ChatColumn* openColumn_ = nullptr;   ///< The folded column open over the middle; nullptr for none.

        int dragFrom_ = 0;                   ///< The width when the drag started.
    };

}
