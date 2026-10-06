/**
 * @file PinsPanel.h
 * @brief The pinned messages of the open channel or conversation, in a popup under the pin button.
 * @author SashexSRB
 *
 * Newest pin first, each with its author, when it was sent and a line or two
 * of what it says. A click goes to the message; the cross that appears while
 * a row is pointed at unpins it, for those who may.
 */

#pragma once

#include <QDateTime>
#include <QFrame>
#include <QString>
#include <QVector>

class QLabel;
class QListWidget;

/**
 * @class PinsPanel
 * @brief A list of pinned messages that closes when anything else is clicked.
 */
class PinsPanel : public QFrame {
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
     * @brief Builds the panel, hidden.
     * @param parent The window it opens over.
     */
    explicit PinsPanel(QWidget* parent);

    /** @brief Shows that the list is on its way. */
    void setLoading();

    /**
     * @brief Shows the pins.
     * @param pins Newest pin first.
     * @param max How many the place may hold.
     * @param mayUnpin Whether the cross is offered.
     */
    void setPins(const QVector<Entry>& pins, int max, bool mayUnpin);

    /**
     * @brief Opens under a button, its right edge to the button's.
     * @param anchor The button's rectangle, in global coordinates.
     */
    void popUp(const QRect& anchor);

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

protected:
    /** @brief Paints the rounded card. */
    void paintEvent(QPaintEvent* event) override;

private:
    QLabel*      title_ = nullptr;
    QLabel*      count_ = nullptr;
    QWidget*     empty_ = nullptr;      ///< What shows instead of the list: loading, or nothing pinned.
    QLabel*      emptyTitle_ = nullptr;
    QLabel*      emptyHint_ = nullptr;
    QListWidget* list_  = nullptr;
    QVector<Entry> pins_;
    bool mayUnpin_ = false;

    friend class PinRowDelegate;
};
