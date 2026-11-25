/**
 * @file SavedPanel.h
 * @brief The inbox's Saved page: the messages this account saved, each a card with Jump, Remind me and Done.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/panels/MessageRef.h"
#include "src/ui/base/panels/RowsModel.h"

#include <QVector>
#include <QWidget>

class QListView;
class QStackedWidget;

namespace synapsys::ui { class EmptyState; }

/** @brief Shows the saved cards; the controller fills it and does what the buttons ask. */
class SavedPanel : public QWidget {
    Q_OBJECT

public:
    /** @brief One card: the message as saved ("DM · name" where), its entry and its reminder. */
    struct Item : synapsys::ui::MessageRef {
        QString   key;      ///< The entry, see network::SavedMessages::Entry::key().
        QString   remind;   ///< The reminder's chip: "Tomorrow 09:00", "Due now", "No reminder".
        bool      due = false; ///< A reminder came due: the card is marked.
    };

    /** @brief The buttons on a card, left to right. */
    enum class Button { None = -1, Jump, Remind, Done };

    explicit SavedPanel(QWidget* parent);

    /** @brief Shows these cards, in this order; none shows a word about how to save one. */
    void setItems(const QVector<Item>& items);

    /** @return The cards shown, in order. */
    const QVector<Item>& items() const { return model_->rows(); }

signals:
    void jumpRequested(const QString& key);
    /** @param at Where to show the choice of times, on screen. */
    void remindRequested(const QString& key, const QPoint& at);
    void doneRequested(const QString& key);

protected:
    void changeEvent(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void retranslate();

    /** @brief The button of card @p row under @p pos, in the list's viewport. */
    Button buttonAt(int row, const QPoint& pos) const;

    QStackedWidget* stack_ = nullptr;
    QListView*      list_ = nullptr;
    synapsys::ui::EmptyState* empty_ = nullptr;
    synapsys::ui::RowsModel<Item>* model_ = nullptr;
};
