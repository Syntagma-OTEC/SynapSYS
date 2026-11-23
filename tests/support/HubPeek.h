// What the UI harness reads and clicks in the hub's and the members column's widgets; reaches their insides (the
// harness compiles with private access), so the shipped widgets carry nothing for it.
#pragma once

#include "src/controllers/chat/SearchController.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/ui/components/elements/Hub/HubBanners.h"
#include "src/ui/components/elements/Hub/HubsPage.h"
#include "src/ui/components/elements/Members/MembersPanel.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/components/views/ChannelTreeView.h"
#include "src/ui/components/views/UsersTreeView.h"

#include <QCoreApplication>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardItemModel>
#include <QTimer>

namespace peek {

    inline bool showsFacts(MembersPanel* p) { return !p->factsScroll_->isHidden(); }

    inline QModelIndex rowOf(MembersPanel* p, const QString& server, const QString& userId) {
        const QAbstractItemModel* rows = p->list_->model();
        if (!rows) return {};
        for (int g = 0; g < rows->rowCount(); ++g)
            for (int r = 0; r < rows->rowCount(rows->index(g, 0)); ++r) {
                const QModelIndex row = rows->index(r, 0, rows->index(g, 0));
                if (row.data(UsersTreeModel::PeerServerRole).toString() == server && row.data(UsersTreeModel::PeerUserRole).toString() == userId)
                    return row;
            }
        return {};
    }

    inline QStringList texts(MembersPanel* p) {
        QStringList out{ p->frame_.title };
        if (showsFacts(p)) {
            for (const MembersPanel::Fact& fact : p->frame_.facts) out << fact.text;
            return out;
        }
        out << p->frame_.count;
        if (const QAbstractItemModel* rows = p->list_->model())
            for (int g = 0; g < rows->rowCount(); ++g) {
                const QModelIndex group = rows->index(g, 0);
                out << group.data(Qt::DisplayRole).toString();
                for (int r = 0; r < rows->rowCount(group); ++r) {
                    const QModelIndex row = rows->index(r, 0, group);
                    out << row.data(UsersTreeModel::ShownNameRole).toString() + QStringLiteral(" / ") + row.data(UsersTreeModel::DetailRole).toString();
                }
            }
        out << p->frame_.note;
        return out;
    }

    inline QModelIndex rowOf(HubsPage* p, const QString& hubKey, const QString& channelId) {
        QStandardItem* item = p->itemOf(hubKey, channelId);
        return item ? item->index() : QModelIndex();
    }

    inline QModelIndex rowNamed(HubsPage* p, const QString& name) {
        for (int h = 0; h < p->model_->rowCount(); ++h) {
            const QStandardItem* head = p->model_->item(h);
            if (!p->tree_->isExpanded(head->index())) continue;
            for (int r = 0; r < head->rowCount(); ++r)
                if (head->child(r)->text() == name) return head->child(r)->index();
        }
        return {};
    }

    inline void clickRow(HubsPage* p, const QModelIndex& row) {
        if (!row.isValid()) return;
        const QRect at = p->tree_->visualRect(row);
        const QPoint inRows = p->tree_->viewport()->mapTo(p->rows_, at.center());
        p->scroll_->ensureVisible(inRows.x(), inRows.y(), 0, at.height());
        const QPoint point = at.center();
        const QPoint global = p->tree_->viewport()->mapToGlobal(point);
        QMouseEvent press(QEvent::MouseButtonPress, point, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(p->tree_->viewport(), &press);
        QMouseEvent release(QEvent::MouseButtonRelease, point, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(p->tree_->viewport(), &release);
    }

    inline QStringList texts(HubsPage* p) {
        QStringList out;
        if (!p->joined_.isEmpty()) out << static_cast<ElidedLabel*>(p->joinedHeading_)->fullText();
        for (const HubsPage::Hub& hub : p->joined_) {
            out << hub.name;
            if (hub.offline) out << QCoreApplication::translate("HubsPage", "label.hubHostOffline");
            if (p->folded_.contains(hub.key)) continue;
            for (const HubsPage::Channel& c : hub.channels) out << c.name;
        }
        for (QWidget* w : p->othersBox_->findChildren<QWidget*>()) {
            if (auto* e = dynamic_cast<ElidedLabel*>(w)) out << e->fullText();
            else if (auto* l = qobject_cast<QLabel*>(w)) out << l->text();
            else if (auto* b = qobject_cast<QPushButton*>(w)) out << b->text();
        }
        for (const HubsPage::Hub& hub : p->joined_)
            for (const HubsPage::Channel& c : hub.channels)
                for (const HubsPage::CallPerson& person : p->people_.value(hub.key + QLatin1Char('|') + c.id)) out << person.name;
        out << p->note_->text();
        return out;
    }

    inline QString callNote(HubBanners* b) { return b->callNote_->isHidden() ? QString() : b->callNote_->text(); }

    inline QString moveBannerText(HubBanners* b) {
        if (b->move_->isHidden()) return {};
        return b->moveLine_->isHidden() ? b->moveTitle_->text() : b->moveTitle_->text() + QLatin1Char('\n') + b->moveLine_->text();
    }

    inline void runNow(synapsys::controller::SearchController* s) {
        s->debounce_->stop();
        s->run(true);
    }
}
