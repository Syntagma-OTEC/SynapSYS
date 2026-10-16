/**
 * @file SavedPanel.h
 * @brief The inbox's Saved page: the messages this account saved, each a card with Jump, Remind me and Done.
 * @author SashexSRB
 */

#pragma once

#include <QDateTime>
#include <QVector>
#include <QWidget>

class QLabel;
class QListWidget;
class QStackedWidget;
class SavedCardDelegate;

/**
 * @class SavedPanel
 * @brief Shows the saved cards; the controller fills it and does what the buttons ask.
 */
class SavedPanel : public QWidget {
    Q_OBJECT

public:
    /** @brief One card. Every text is anyone's: drawn as it is, never as markup. */
    struct Item {
        QString   key;      ///< The entry, see network::SavedMessages::Entry::key().
        QString   where;    ///< "#channel", "#channel › thread", "DM · name".
        QString   author;   ///< Who wrote it.
        QDateTime sent;     ///< When.
        QString   text;     ///< What it says, on one line.
        QString   remind;   ///< The reminder's chip: "Tomorrow 09:00", "Due now", "No reminder".
        bool      due = false; ///< A reminder came due: the card is marked.
    };

    /** @brief The buttons on a card, left to right. */
    enum class Button { None = -1, Jump, Remind, Done };

    explicit SavedPanel(QWidget* parent);

    /** @brief Shows these cards, in this order; none shows a word about how to save one. */
    void setItems(const QVector<Item>& items);

    const QVector<Item>& items() const { return items_; }

signals:
    void jumpRequested(const QString& key);
    /** @param at Where to show the choice of times, on screen. */
    void remindRequested(const QString& key, const QPoint& at);
    void doneRequested(const QString& key);

protected:
    void changeEvent(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    friend class SavedCardDelegate;
    void retranslate();

    /** @brief The button of card @p row under @p pos, in the list's viewport. */
    Button buttonAt(int row, const QPoint& pos) const;

    QStackedWidget* stack_ = nullptr;
    QListWidget*    list_ = nullptr;
    QLabel*         empty_ = nullptr;
    QLabel*         footnote_ = nullptr;
    QVector<Item>   items_;
};
