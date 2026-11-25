/**
 * @file TickPickerPopup.h
 * @brief A pop-up list to tick from: a search field, rows under headings, Add and Cancel, worked from the keyboard.
 * @author SashexSRB
 */

#pragma once

#include "FloatingPopup.h"

#include <QColor>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QVBoxLayout;

namespace synapsys::ui {

    /** @brief The tick list skeleton; the subclass lists its rows, ticks them and hands them out. */
    class TickPickerPopup : public FloatingPopup {
        Q_OBJECT

    public:
        /** @brief Named @p objectName, @p width wide, its field saying @p placeholder, its Add button named @p addName. */
        TickPickerPopup(const QString& objectName, int width, const QString& placeholder, const QString& addName, QWidget* parent);

    protected:
        static constexpr int kRowRole = Qt::UserRole + 1;   ///< A list item's row, by index into the subclass's rows.
        static constexpr int kRowHeight = 30;               ///< At 100 % text.
        static constexpr int kHeadingHeight = 26;
        static constexpr int kMostRows = 10;                ///< Shown before the list scrolls.

        /** @brief Lists the rows that hold the typed words, each heading only above a kept row; says what is empty. */
        void filter();

        /** @return How many rows there are. */
        virtual int rowCount() const = 0;

        /** @return Whether row @p index is a heading. */
        virtual bool headingAt(int index) const = 0;

        /** @return Whether row @p index holds @p words. */
        virtual bool keeps(int index, const QString& words) const = 0;

        /** @return Row @p index's tooltip. */
        virtual QString tipAt(int index) const = 0;

        /** @brief How a row is drawn: its tick box, its dot (round, or square for a person), its name, a quiet note. */
        struct Look {
            QString name;          ///< A heading's words too.
            QString note;
            QColor dot;            ///< Invalid: the muted one.
            bool square = false;
            bool ticked = false;
        };

        /** @return How row @p index is drawn. */
        virtual Look lookAt(int index) const = 0;

        /** @return What is said in place of the list: nothing found (@p anyAtAll), or nothing to pick. */
        virtual QString noneText(bool anyAtAll) const = 0;

        /** @brief After filtering: whether there is anything to pick at all. */
        virtual void filtered(bool anyAtAll) { Q_UNUSED(anyAtAll) }

        /** @brief Ticks or unticks list row @p listRow. */
        virtual void pickRow(int listRow) = 0;

        /** @brief Hands out what is ticked and closes. */
        virtual void accept() = 0;

        /** @return Whether nothing is ticked. */
        virtual bool nothingTicked() const = 0;

        /** @brief Lists every row and opens under @p anchor (above it when there is no room below), the field focused. */
        void openUnder(const QRect& anchor);

        /** @brief The first row that can be picked as the cursor. */
        void cursorToFirst();

        /** @brief Enter adds, Space ticks, the arrows step over the headings; all from the search field. */
        bool eventFilter(QObject* watched, QEvent* event) override;

        QVBoxLayout* column_ = nullptr;
        QLineEdit*   search_ = nullptr;
        QListWidget* list_ = nullptr;
        QLabel*      none_ = nullptr;   ///< Said in place of the list: nothing to pick, or nothing found.
        QWidget*     footer_ = nullptr;
        QPushButton* add_ = nullptr;
        bool stepping_ = false;         ///< The arrows moved the cursor: Space ticks rather than types.

    private:
        friend class TickRowDelegate;
    };
}
