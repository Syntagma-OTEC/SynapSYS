/**
 * @file NotifyController.cpp
 * @brief Implementation of NotifyController.h.
 * @author SashexSRB
 */

#include "NotifyController.h"

#include "src/controllers/ReadingController.h"
#include "src/controllers/UiController.h"
#include "src/model/ChannelType.h"
#include "src/session/ClientSession.h"
#include "src/ui/Menu.h"
#include "src/ui/NotifyMenus.h"
#include "src/ui/components/delegates/DmConversationsDelegate.h"
#include "src/ui/components/dialogs/NotifyDialog.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/views/ChannelTreeView.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"

#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QStandardItemModel>

namespace synapsys::controller {

using network::NotifySettings;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("NotifyController", key); }

    quint64 idOf(const QModelIndex& index) {
        const QVariant id = index.data(PersistentIdRole);
        // A string while the server has yet to number it, which is no channel to set.
        return id.userType() == QMetaType::QString ? id.toString().toULongLong() : id.toULongLong();
    }

    QString idText(quint64 id) { return id != 0 ? QString::number(id) : QString(); }
}

NotifyController::NotifyController(ChatPage* page, DmConversationsView* conversations, UiController* uiController,
                                   ReadingController* reading, session::ClientSession* session, QObject* parent)
    : QObject(parent), page_(page), conversations_(conversations), uiController_(uiController), reading_(reading),
      session_(session) {
    Q_ASSERT(page_ && conversations_ && uiController_ && reading_ && session_);
}

void NotifyController::connectSignals() {
    // Muted rows in both channel lists and the conversations, drawn so whenever a setting changes or a mute ends.
    const auto muted = [this](const QModelIndex& index) { return rowMuted(index); };
    page_->form()->channelTree->setMutedTest(muted);
    page_->favouritesTree()->setMutedTest(muted);
    if (auto* delegate = qobject_cast<DmConversationsDelegate*>(conversations_->itemDelegate()))
        delegate->setMutedTest([](const QString& peer) {
            return NotifySettings::instance().isMuted(NotifySettings::Kind::Dm, peer);
        });
    connect(&NotifySettings::instance(), &NotifySettings::changed, this, &NotifyController::repaint);

    // Last on a channel's or a category's menu.
    reading_->setChannelMenuTail([this](ui::Menu& menu, const QModelIndex& index) { fillChannelMenu(menu, index); });
}

bool NotifyController::rowMuted(const QModelIndex& index) const {
    const auto& settings = NotifySettings::instance();
    const quint64 id = idOf(index);
    if (id == 0) return false;

    // A category of the list itself; the favourites' section is no category.
    if (!index.parent().isValid())
        return index.model() == page_->form()->channelTree->model() && settings.isMuted(NotifySettings::Kind::Category, QString::number(id));

    // A thread is as muted as its channel.
    const quint64 parent = session_->threadParent(id);
    const quint64 channel = parent != 0 ? parent : id;
    return settings.channelMuted(QString::number(channel), idText(session_->categoryOfChannel(channel)));
}

void NotifyController::fillChannelMenu(ui::Menu& menu, const QModelIndex& index) {
    const bool category = !index.parent().isValid();
    const quint64 id = idOf(index);
    if (id == 0 || (!category && session_->threadParent(id) != 0)) return;

    // Its mute, if any, said beside it.
    const auto kind = category ? NotifySettings::Kind::Category : NotifySettings::Kind::Channel;
    const auto& settings = NotifySettings::instance();
    const QString hint = settings.isMuted(kind, QString::number(id))
                       ? ui::notify::mutedText(settings.place(kind, QString::number(id)).mutedUntilMs) : QString();

    menu.addSeparator();
    QAction* open = menu.addAction(ui::menuIcon(hint.isEmpty() ? u"bell" : u"mute"),
                                   ui::withHint(text("menu.notifications"), hint), this,
                                   [this, kind, id] { openDialog(kind, QString::number(id)); });
    open->setEnabled(settings.isOpen());
}

QString NotifyController::categoryName(quint64 categoryId) const {
    const QStandardItemModel* model = uiController_->getChannelModel();
    for (int row = 0; model && row < model->rowCount(); ++row)
        if (idOf(model->index(row, 0)) == categoryId) return model->index(row, 0).data(Qt::DisplayRole).toString();
    return QString();
}

void NotifyController::openDialog(NotifySettings::Kind kind, const QString& id) {
    const quint64 number = id.toULongLong();
    if (number == 0 || !NotifySettings::instance().isOpen()) return;

    // What following would come to, and from where: the category's, or the defaults.
    QString name;
    QString from;
    NotifySettings::Level inherited = NotifySettings::Level::Mentions;
    if (kind == NotifySettings::Kind::Category) {
        name = categoryName(number);
    } else {
        const quint64 category = session_->categoryOfChannel(number);
        const bool posts = session_->channelType(number) == model::ChannelType::Announcements;
        name = QStringLiteral("#") + uiController_->getMessageModel()->nameForChannelId(number);
        inherited = NotifySettings::instance().levelFor(QString(), idText(category), posts);
        if (category != 0 && NotifySettings::instance().place(NotifySettings::Kind::Category, QString::number(category)).level
                                 != NotifySettings::Level::Follow)
            from = categoryName(category);
    }

    auto* dialog = new NotifyDialog(kind, id, name, inherited, from);
    connect(dialog, &QDialog::accepted, this, [dialog, kind, id] {
        NotifySettings::instance().setPlace(kind, id, dialog->chosen());
    });
    ui::Overlay::open(dialog, uiController_->chatPage());
}

void NotifyController::repaint() {
    page_->form()->channelTree->viewport()->update();
    page_->favouritesTree()->viewport()->update();
    conversations_->viewport()->update();
}

}
