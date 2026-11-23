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

#include <QDateTime>
#include <QString>
#include <QVector>
#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;
class QTimer;
class QToolButton;

/**
 * @class PinsPanel
 * @brief A list of pinned messages, a page of the right-hand column like the search and the inbox.
 */
class PinsPanel : public QWidget {
    Q_OBJECT
public:
    /**
     * @struct Entry
     * @brief One pinned message, as the panel shows it.
     */
    struct Entry {
        QString   messageId; ///< The message.
        QString   author;    ///< Who wrote it.
        QDateTime sent;      ///< When.
        QString   excerpt;   ///< What it says, shortened and plain.
    };

    /**
     * @brief Builds the panel.
     * @param parent The column it is a page of.
     */
    explicit PinsPanel(QWidget* parent);

    /** @brief Shows that the list is on its way. */
    void setLoading();

    /**
     * @brief Shows the first page of the pins, or of what was found among them.
     * @param pins Newest pin first.
     * @param total How many there are in all, or were found; -1 for not said.
     * @param more Whether another page follows.
     * @param mayUnpin Whether the cross is offered.
     */
    void setPins(const QVector<Entry>& pins, int total, bool more, bool mayUnpin);

    /**
     * @brief Adds the next page under the ones shown.
     * @param pins Newest pin first, older than any shown.
     * @param more Whether another page follows.
     */
    void appendPins(const QVector<Entry>& pins, bool more);

    /** @return What is typed in the field; empty while all pins are listed. */
    QString searchText() const;

    /** @brief Empties the field, without asking for anything. */
    void clearSearch();

    /** @brief Shows the field looking among the pins, or not: a Plexus Hub's pins have no search (17g-6a). */
    void setSearchShown(bool shown);

    /** @return The pins shown, in order. */
    const QVector<Entry>& pins() const { return pins_; }

signals:
    /**
     * @brief A pin was clicked: go to the message.
     * @param messageId The message.
     */
    void jumpRequested(const QString& messageId);

    /**
     * @brief A pin's cross was clicked.
     * @param messageId The message.
     */
    void unpinRequested(const QString& messageId);

    /** @brief The list was scrolled to its end, and there is more. */
    void moreWanted();

    /** @brief The cross at the top was clicked. */
    void closeRequested();

    /**
     * @brief What is typed in the field changed, and the typing paused.
     * @param text The words; empty for all the pins again.
     */
    void searchChanged(const QString& text);

private:
    /** @brief Shows the count and the rows, or says what is empty. */
    void refresh();

    QLabel*      title_ = nullptr;
    QLabel*      count_ = nullptr;
    QToolButton* close_ = nullptr;
    QLineEdit*   search_ = nullptr;
    QTimer*      searchPause_ = nullptr;
    QWidget*     empty_ = nullptr;      ///< What shows instead of the list: loading, or nothing pinned.
    QLabel*      emptyTitle_ = nullptr;
    QLabel*      emptyHint_ = nullptr;
    QListWidget* list_  = nullptr;
    QVector<Entry> pins_;
    int  total_ = -1;
    bool mayUnpin_ = false;
    bool more_ = false;
    bool loadingMore_ = false;

    friend class PinRowDelegate;
};
