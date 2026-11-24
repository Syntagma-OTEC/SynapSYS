/**
 * @file InboxPanel.cpp
 * @brief Implementation of InboxPanel.h.
 * @author SashexSRB
 */

#include "InboxPanel.h"
#include "SavedPanel.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/base/panels/MessageCardDelegate.h"
#include "src/ui/base/widgets/BoldSafe.h"
#include "src/ui/base/widgets/BusyOverlay.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QListView>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    QString text(const char* key) { return QCoreApplication::translate("InboxPanel", key); }

    QString kindText(InboxPanel::Kind kind) {
        switch (kind) {
            case InboxPanel::Kind::Reply:    return text("label.kindReply");
            case InboxPanel::Kind::Role:     return text("label.kindRole");
            case InboxPanel::Kind::Everyone: return text("label.kindEveryone");
            case InboxPanel::Kind::Reminder: return text("label.kindReminder");
            default:                         return text("label.kindYou");
        }
    }

    /** @brief A ping's card: the kind of ping at the right, a dot for new; a hairline's room under it. */
    class InboxCardDelegate : public synapsys::ui::MessageCardDelegate {
    public:
        explicit InboxCardDelegate(QObject* parent) : MessageCardDelegate(16, 4, parent) {}

    protected:
        const synapsys::ui::MessageRef* refAt(const QModelIndex& index) const override { return itemAt(index); }

        QColor dotAt(const QModelIndex& index) const override {
            const InboxPanel::Item* item = itemAt(index);
            return item && item->fresh ? synapsys::theme::ThemeColors::instance().color(QStringLiteral("accent")) : QColor();
        }

        int paintTag(QPainter* p, const QRect& head, const QModelIndex& index) const override {
            const QString tag = kindText(itemAt(index)->kind);
            const QFont meta = smallOf(p->font());
            const int width = QFontMetrics(meta).horizontalAdvance(tag);
            p->setFont(meta);
            p->setPen(synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-faint")));
            p->drawText(QRect(head.right() - width + 1, head.top(), width, head.height()), Qt::AlignRight | Qt::AlignVCenter, tag);
            return width;
        }

        int footHeight() const override { return 1; }

    private:
        static const InboxPanel::Item* itemAt(const QModelIndex& index) {
            const auto* rows = static_cast<const synapsys::ui::RowsModel<InboxPanel::Item>*>(index.model());
            return index.row() >= 0 && index.row() < rows->rowCount() ? &rows->at(index.row()) : nullptr;
        }
    };
}

InboxPanel::InboxPanel(QWidget* parent)
    : PagedListPanel(QStringLiteral("inboxPanel"), text("label.inbox"), text("tooltip.closeInbox"), parent) {
    markRead_ = new QPushButton(this);
    markRead_->setObjectName(QStringLiteral("inboxMarkRead"));
    markRead_->setProperty("class", "link");
    markRead_->setCursor(Qt::PointingHandCursor);
    addHeaderWidget(markRead_);

    // Mentions and Saved, one page at a time: words over a line, the one shown underscored.
    auto* tabBar = new QWidget(this);
    tabBar->setObjectName(QStringLiteral("inboxTabs"));
    auto* tabs = new QHBoxLayout(tabBar);
    tabs->setContentsMargins(0, 0, 0, 0);
    tabs->setSpacing(18);
    tabs_ = new QButtonGroup(this);
    tabs_->setExclusive(true);
    for (Tab t : { Tab::Mentions, Tab::Saved }) {
        auto* tab = new synapsys::ui::BoldSafe<QPushButton>(tabBar);
        tab->setObjectName(QStringLiteral("inboxTab"));
        tab->setCheckable(true);
        tab->setCursor(Qt::PointingHandCursor);
        tabs_->addButton(tab, static_cast<int>(t));
        tabs->addWidget(tab);
    }
    tabs->addStretch(1);
    column()->insertWidget(0, tabBar);

    // Which pings: one at a time, picked from a list that takes the width of the column.
    filter_ = new QComboBox(this);
    filter_->setObjectName(QStringLiteral("inboxFilter"));
    filter_->setCursor(Qt::PointingHandCursor);
    for (Filter f : { Filter::All, Filter::You, Filter::Roles, Filter::Everyone }) filter_->addItem(QString(), static_cast<int>(f));
    column()->insertWidget(1, filter_);
    connect(filter_, &QComboBox::activated, this, [this] { emit filterChanged(); });

    model_ = new synapsys::ui::RowsModel<Item>(this);
    list()->setObjectName(QStringLiteral("inboxCards"));
    list()->setResizeMode(QListView::Adjust);
    list()->setCursor(Qt::PointingHandCursor);
    list()->setModel(model_);
    list()->setItemDelegate(new InboxCardDelegate(list()));
    setRowStep(40);
    spinner_ = new BusyOverlay(list(), BusyOverlay::Backdrop::Panel);

    saved_ = new SavedPanel(this);
    column()->addWidget(saved_, 1);

    connect(tabs_, &QButtonGroup::idToggled, this, [this](int id, bool on) {
        if (!on) return;
        markRead_->setVisible(id == static_cast<int>(Tab::Mentions));
        refreshPage();
        emit tabChanged();
    });
    connect(markRead_, &QPushButton::clicked, this, &InboxPanel::markAllReadRequested);
    connect(list(), &QListView::clicked, this, [this](const QModelIndex& index) { emit itemActivated(index.row()); });

    setFilter(Filter::You);
    tabs_->button(static_cast<int>(Tab::Mentions))->setChecked(true);
    retranslate();
}

InboxPanel::Tab InboxPanel::tab() const {
    return tabs_->checkedId() == static_cast<int>(Tab::Saved) ? Tab::Saved : Tab::Mentions;
}

void InboxPanel::setTab(Tab tab) {
    if (QAbstractButton* button = tabs_->button(static_cast<int>(tab))) button->setChecked(true);
}

void InboxPanel::setSavedCount(int count) {
    savedCount_ = std::max(0, count);
    tabs_->button(static_cast<int>(Tab::Saved))->setText(savedCount_ > 0 ? text("tab.savedCount").arg(savedCount_)
                                                                          : text("tab.saved"));
}

InboxPanel::Filter InboxPanel::filter() const {
    return static_cast<Filter>(std::max(0, filter_->currentData().toInt()));
}

void InboxPanel::setFilter(Filter filter) {
    const int row = filter_->findData(static_cast<int>(filter));
    if (row >= 0) filter_->setCurrentIndex(row);
}

void InboxPanel::setNewCount(int count) {
    newCount_ = std::max(0, count);
    tabs_->button(static_cast<int>(Tab::Mentions))->setText(newCount_ > 0 ? text("label.mentionsNew").arg(newCount_)
                                                                            : text("label.mentions"));
}

void InboxPanel::setLoading() {
    model_->set({});
    setMore(false);
    message_.clear();
    wordOnly_ = false;
    refreshPage();
    spinner_->start(QString(), 200, true);
}

void InboxPanel::setItems(const QVector<Item>& items, bool more, bool append) {
    spinner_->stop();
    if (append) model_->append(items);
    else model_->set(items);
    setMore(more);
    message_ = text("label.inboxEmpty");
    wordOnly_ = false;
    refreshPage();
}

void InboxPanel::setMessage(const QString& words) {
    spinner_->stop();
    setMore(false);
    message_ = words;
    wordOnly_ = true;
    refreshPage();
}

void InboxPanel::refreshPage() {
    const bool mentions = tab() == Tab::Mentions;
    filter_->setVisible(mentions);
    saved_->setVisible(!mentions);
    if (!mentions) hideRows();
    else if ((wordOnly_ || model_->rows().isEmpty()) && !message_.isEmpty()) showEmpty(message_);
    else showRows();
}

void InboxPanel::clearFresh() {
    model_->forEach([](Item& item) { item.fresh = false; });
}

void InboxPanel::retranslate() {
    setTitle(text("label.inbox"));
    markRead_->setText(text("button.markAllRead"));
    setClosable(true, text("tooltip.closeInbox"));
    const char* filters[] = { "chip.all", "chip.you", "chip.roles", "chip.everyone" };
    for (int i = 0; i < 4; ++i) filter_->setItemText(i, text(filters[i]));
    setNewCount(newCount_);
    setSavedCount(savedCount_);
}

void InboxPanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    PagedListPanel::changeEvent(event);
}
