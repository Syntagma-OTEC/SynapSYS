/**
 * @file InboxPanel.h
 * @brief The inbox in the right column: recent messages that ping the account, newest first, each a card to jump to;
 *        and, on its second page, the messages the account saved.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/panels/MessageRef.h"
#include "src/ui/base/panels/PagedListPanel.h"
#include "src/ui/base/panels/RowsModel.h"

#include <QVector>

class BusyOverlay;
class QButtonGroup;
class QComboBox;
class QPushButton;
class SavedPanel;

/** @brief Shows the inbox's cards; the controller asks for them and says where a card leads. */
class InboxPanel : public synapsys::ui::PagedListPanel {
    Q_OBJECT

public:
    /** @brief How a card's message pinged the account. */
    enum class Kind { You, Reply, Role, Everyone, Reminder };

    /** @brief Which pings are listed; the protocol's model::search::Pings bits, and whether muted places count. */
    enum class Filter { All, You, Roles, Everyone };

    /** @brief One card: the message, how it pinged, whether it is new since the inbox was last looked at. */
    struct Item : synapsys::ui::MessageRef {
        Kind      kind = Kind::You;
        bool      fresh = false;
    };

    /** @brief Its two pages. */
    enum class Tab { Mentions, Saved };

    /** @brief Builds the panel, a page of @p parent. */
    explicit InboxPanel(QWidget* parent);

    /** @return The page shown. */
    Tab tab() const;

    /** @brief Shows page @p tab. */
    void setTab(Tab tab);

    /** @brief The Saved page, which SavedController fills. */
    SavedPanel* saved() const { return saved_; }

    /** @brief How many are saved, on the Saved tab: "Saved · 4". */
    void setSavedCount(int count);

    /** @return Which pings are listed. */
    Filter filter() const;

    /** @brief Lists the pings @p filter picks. */
    void setFilter(Filter filter);

    /** @brief How many are new, in the heading: "Mentions · 3 new". */
    void setNewCount(int count);

    /** @brief Asked for, nothing to show yet. */
    void setLoading();

    /** @brief Shows @p items after those shown (@p append, the next page) or in their place. */
    void setItems(const QVector<Item>& items, bool more, bool append);

    /** @brief A word in place of the cards: nothing found, too fast, offline. */
    void setMessage(const QString& text);

    /** @brief Takes the fresh mark off every card. */
    void clearFresh();

    /** @return The cards shown, in order. */
    const QVector<Item>& items() const { return model_->rows(); }

signals:
    void tabChanged();
    void filterChanged();
    void itemActivated(int index);
    void markAllReadRequested();

protected:
    void changeEvent(QEvent* event) override;

private:
    void retranslate();

    /** @brief The Mentions page's cards or its word, or the Saved page. */
    void refreshPage();

    QPushButton*    markRead_ = nullptr;
    QButtonGroup*   tabs_ = nullptr;
    SavedPanel*     saved_ = nullptr;
    QComboBox*      filter_ = nullptr;
    BusyOverlay*    spinner_ = nullptr;
    synapsys::ui::RowsModel<Item>* model_ = nullptr;
    QString message_;        ///< The word shown while there are no cards, or in their place.
    bool    wordOnly_ = false; ///< The word in place of the cards there are.
    int  newCount_ = 0;
    int  savedCount_ = 0;
};
