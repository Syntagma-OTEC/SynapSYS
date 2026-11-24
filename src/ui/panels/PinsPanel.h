/**
 * @file PinsPanel.h
 * @brief The pinned messages of the open channel or conversation, in the right-hand column.
 * @author SashexSRB
 *
 * Newest pin first, each with its author, when it was sent and a line or two
 * of what it says. A click goes to the message; the cross that appears while
 * a row is pointed at unpins it, for those who may. A place may hold any
 * number of pins: they come a page at a time as the list is scrolled, and
 * the field over them looks for words among them.
 */

#pragma once

#include "src/ui/base/panels/PagedListPanel.h"
#include "src/ui/base/panels/RowsModel.h"

#include <QDateTime>
#include <QString>
#include <QVector>

class QLabel;
class QLineEdit;
class QTimer;

/** @brief A list of pinned messages, a page of the right-hand column like the search and the inbox. */
class PinsPanel : public synapsys::ui::PagedListPanel {
    Q_OBJECT
public:
    /** @brief One pinned message, as the panel shows it. */
    struct Entry {
        QString   messageId; ///< The message.
        QString   author;    ///< Who wrote it.
        QDateTime sent;      ///< When.
        QString   excerpt;   ///< What it says, shortened and plain.
    };

    /** @brief Builds the panel, a page of @p parent. */
    explicit PinsPanel(QWidget* parent);

    /** @brief Shows that the list is on its way. */
    void setLoading();

    /** @brief The first page of @p pins (newest first), @p total in all (-1: not said); @p mayUnpin offers the cross. */
    void setPins(const QVector<Entry>& pins, int total, bool more, bool mayUnpin);

    /** @brief The next page of @p pins under the ones shown. */
    void appendPins(const QVector<Entry>& pins, bool more);

    /** @return What is typed in the field; empty while all pins are listed. */
    QString searchText() const;

    /** @brief Empties the field, without asking for anything. */
    void clearSearch();

    /** @brief Shows the field looking among the pins, or not: a hub's pins have no search. */
    void setSearchShown(bool shown);

    /** @return The pins shown, in order. */
    const QVector<Entry>& pins() const { return model_->rows(); }

    /** @return Whether the cross is offered. */
    bool mayUnpin() const { return mayUnpin_; }

signals:
    /** @brief A pin was clicked: go to message @p messageId. */
    void jumpRequested(const QString& messageId);

    /** @brief A pin's cross was clicked. */
    void unpinRequested(const QString& messageId);

    /** @brief What is typed in the field changed, and the typing paused; empty for all the pins again. */
    void searchChanged(const QString& text);

private:
    /** @brief Shows the count and the rows, or says what is empty. */
    void refresh();

    QLabel*      count_ = nullptr;
    QLineEdit*   search_ = nullptr;
    QTimer*      searchPause_ = nullptr;
    synapsys::ui::RowsModel<Entry>* model_ = nullptr;
    int  total_ = -1;
    bool mayUnpin_ = false;
};
