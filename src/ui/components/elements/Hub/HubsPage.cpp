/**
 * @file HubsPage.cpp
 * @brief Implementation of HubsPage.h.
 * @author SashexSRB
 */

#include "HubsPage.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Avatars.h"
#include "src/ui/Icons.h"
#include "src/ui/Menu.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/ui/components/elements/Hub/HubBadgeIcon.h"
#include "src/ui/components/elements/Plexus/PlexusBadge.h"
#include "src/ui/components/elements/Voice/VoiceRoomsPanel.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/views/ChannelTreeView.h"
#include "src/ui/components/views/UnreadBadge.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/AvatarStore.h"

#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QVBoxLayout>

namespace {
    QString wordsOf(const char* key) { return QCoreApplication::translate("HubsPage", key); }

    /** @return "<hubKey>|<channel>", how a channel's call people are kept. */
    QString keyOf(const QString& hubKey, const QString& channelId) { return hubKey + QLatin1Char('|') + channelId; }

    QLabel* heading(QWidget* parent) {
        auto* l = new ElidedLabel(parent);
        l->setObjectName(QStringLiteral("hubsHeading"));
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        return l;
    }
}

HubsPage::HubsPage(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("hubsPage"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    // The board's nav: the rows scroll, the note stays at the foot. The tree's rows keep 4 px of their own from the sides
    // (ChannelItemDelegate::kRowInset), so the page keeps 4 and the rest 8 as before.
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 8);
    v->setSpacing(0);

    scroll_ = new QScrollArea(this);
    scroll_->setObjectName(QStringLiteral("hubsScroll"));
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rows_ = new QWidget(scroll_);
    rows_->setObjectName(QStringLiteral("hubsRows"));
    rowsLayout_ = new QVBoxLayout(rows_);
    rowsLayout_->setContentsMargins(0, 0, 0, 0);
    rowsLayout_->setSpacing(0);

    // JOINED · n, then the joined hubs as the channel list shows its categories: as tall as their rows, scrolling with
    // the page.
    joinedHeading_ = heading(rows_);
    joinedHeading_->setContentsMargins(8, 12, 8, 2);
    rowsLayout_->addWidget(joinedHeading_);
    tree_ = new ChannelTreeView(rows_);
    tree_->setObjectName(QStringLiteral("hubTree"));
    tree_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    tree_->setHeaderHidden(true);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->setSelectionMode(QAbstractItemView::NoSelection);
    tree_->setMouseTracking(true);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->setActiveRow(QModelIndex());
    model_ = new QStandardItemModel(this);
    tree_->setModel(model_);
    tree_->setFitsRows(true);
    rowsLayout_->addWidget(tree_);

    // Who is in a call channel's call, as faces under its row.
    static_cast<ChannelItemDelegate*>(tree_->itemDelegate())->setCallFaces([this](const QModelIndex& channel) {
        QVector<VoiceFace> faces;
        for (const CallPerson& person : people_.value(keyOf(channel.data(HubKeyRole).toString(), channel.data(PersistentIdRole).toString()))) {
            VoiceFace face;
            face.name = person.name;
            face.username = person.letter;
            const QString b64 = person.pictureHash.isEmpty() ? QString() : synapsys::utils::AvatarStore::instance().get(person.pictureHash);
            face.picture = synapsys::ui::avatar::of(person.letter, b64, 20, true,
                                                    b64.isEmpty() ? QString() : synapsys::ui::plexus::pictureKey(person.pictureHash));
            faces.append(face);
        }
        return faces;
    });
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, tree_->viewport(), qOverload<>(&QWidget::update));

    // A channel's row opens it; a hub's row folds (the tree's own), its right click opens the hub's menu.
    connect(tree_, &QAbstractItemView::clicked, this, [this](const QModelIndex& row) {
        if (!row.parent().isValid() || !(row.flags() & Qt::ItemIsEnabled)) return;
        emit channelClicked(row.data(HubKeyRole).toString(), row.data(PersistentIdRole).toString());
    });
    connect(tree_, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QModelIndex row = tree_->indexAt(pos);
        if (row.isValid() && !row.parent().isValid()) openHeaderMenu(row.data(HubKeyRole).toString(), tree_->viewport()->mapToGlobal(pos));
    });
    connect(tree_, &QTreeView::collapsed, this, [this](const QModelIndex& hub) { if (!filling_) folded_.insert(hub.data(HubKeyRole).toString()); });
    connect(tree_, &QTreeView::expanded, this, [this](const QModelIndex& hub) { if (!filling_) folded_.remove(hub.data(HubKeyRole).toString()); });

    // ON <SERVER> · NOT JOINED · n and their cards, 8 px in as before.
    othersBox_ = new QWidget(rows_);
    othersBox_->setObjectName(QStringLiteral("hubsOthers"));
    othersLayout_ = new QVBoxLayout(othersBox_);
    othersLayout_->setContentsMargins(4, 0, 4, 0);
    othersLayout_->setSpacing(0);
    rowsLayout_->addWidget(othersBox_);
    rowsLayout_->addStretch(1);
    scroll_->setWidget(rows_);
    v->addWidget(scroll_, 1);

    // The note: the triquetra 14 px and the words, 10 px 6 px 2 px in, a line over it.
    auto* footBox = new QHBoxLayout;
    footBox->setContentsMargins(4, 0, 4, 0);
    auto* foot = new QFrame(this);
    foot->setObjectName(QStringLiteral("hubsFoot"));
    auto* footRow = new QHBoxLayout(foot);
    footRow->setContentsMargins(6, 10, 6, 2);
    footRow->setSpacing(8);
    noteIcon_ = new QLabel(foot);
    noteIcon_->setFixedSize(14, 16);
    noteIcon_->setAlignment(Qt::AlignHCenter | Qt::AlignBottom);
    note_ = synapsys::ui::plainLabel(new QLabel(foot));
    note_->setObjectName(QStringLiteral("hubsNote"));
    note_->setWordWrap(true);
    note_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    footRow->addWidget(noteIcon_, 0, Qt::AlignTop);
    footRow->addWidget(note_, 1);
    footBox->addWidget(foot);
    v->addLayout(footBox);

    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, &HubsPage::rebuild);
    rebuild();
}

void HubsPage::setHubs(const QString& serverName, const QVector<Hub>& joined, const QVector<Hub>& others) {
    serverName_ = serverName;
    joined_ = joined;
    others_ = others;
    people_.clear();
    for (const Hub& hub : std::as_const(joined_))
        for (const Channel& c : hub.channels)
            if (c.isCall()) people_.insert(keyOf(hub.key, c.id), c.people);
    rebuild();
}

void HubsPage::setChosen(const QString& hubKey, const QString& channelId) {
    if (hubKey == chosenHub_ && channelId == chosenChannel_) return;
    chosenHub_ = hubKey;
    chosenChannel_ = channelId;
    QStandardItem* item = itemOf(hubKey, channelId);
    tree_->setActiveRow(item ? item->index() : QModelIndex());
}

void HubsPage::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) rebuild();
    QFrame::changeEvent(event);
}

void HubsPage::fillTree() {
    filling_ = true;
    model_->clear();
    for (const Hub& hub : std::as_const(joined_)) {
        auto* head = new QStandardItem(hub.name.toUpper());
        head->setFlags(Qt::ItemIsEnabled);
        head->setData(hub.name, Qt::AccessibleTextRole);
        head->setData(hub.key, HubKeyRole);
        head->setData(hub.host, CategoryBadgeRole);
        head->setData(hub.hostKey, CategoryBadgeKeyRole);
        head->setData(hub.hostIcon, CategoryBadgeIconRole);
        // One call: a name holding "%2" stays a name.
        head->setData(wordsOf("tooltip.hubHostedOn").arg(hub.host), CategoryBadgeTipRole);
        if (hub.offline) head->setData(wordsOf("label.hubHostOffline"), CategoryNoteRole);

        for (const Channel& c : hub.channels) {
            auto* row = new QStandardItem(c.name);
            row->setData(c.name, Qt::AccessibleTextRole);
            row->setData(c.id, PersistentIdRole);
            row->setData(hub.key, HubKeyRole);
            row->setData(int(c.kind), ChannelTypeRole);
            row->setData(c.unread > 0, UnreadBadge::ChannelUnreadRole);
            // A call that cannot be joined from here: off, and its tooltip says why (17g-6c).
            const bool off = c.isCall() && c.callBlocked;
            row->setFlags(off ? Qt::NoItemFlags : Qt::ItemIsEnabled);
            if (off) row->setData(synapsys::ui::plainToolTip(c.callTip), Qt::ToolTipRole);
            head->appendRow(row);
        }
        model_->appendRow(head);
        if (!folded_.contains(hub.key)) tree_->expand(head->index());
    }
    QStandardItem* chosen = itemOf(chosenHub_, chosenChannel_);
    tree_->setActiveRow(chosen ? chosen->index() : QModelIndex());
    filling_ = false;
}

void HubsPage::rebuild() {
    const int scrolled = scroll_->verticalScrollBar() ? scroll_->verticalScrollBar()->value() : 0;
    const QLocale locale;

    // JOINED · n, then each joined hub with its channels.
    static_cast<ElidedLabel*>(joinedHeading_)->setFullText(wordsOf("label.hubsJoined").arg(joined_.size()));
    joinedHeading_->setVisible(!joined_.isEmpty());
    tree_->setVisible(!joined_.isEmpty());
    fillTree();

    // ON <SERVER> · NOT JOINED · n: a card each with Join hub.
    while (QLayoutItem* item = othersLayout_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    if (!others_.isEmpty()) {
        QLabel* head = heading(othersBox_);
        // One call: a name holding "%2" stays a name.
        static_cast<ElidedLabel*>(head)->setFullText(wordsOf("label.hubsNotJoined").arg(serverName_.toUpper(), QString::number(others_.size())));
        head->setContentsMargins(4, joined_.isEmpty() ? 12 : 18, 4, 4);
        othersLayout_->addWidget(head);
        for (const Hub& hub : std::as_const(others_)) {
            auto* card = new QFrame(othersBox_);
            card->setObjectName(QStringLiteral("hubJoinCard"));
            card->setAttribute(Qt::WA_StyledBackground, true);
            auto* v = new QVBoxLayout(card);
            v->setContentsMargins(8, 8, 8, 8);
            v->setSpacing(6);
            auto* top = new QHBoxLayout;
            top->setSpacing(6);
            auto* name = new ElidedLabel(card);
            name->setFullText(hub.name);
            name->setObjectName(QStringLiteral("hubJoinCardName"));
            name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            auto* badge = new HubBadgeIcon(16, 4, card);
            badge->setServer(hub.host, hub.hostKey, hub.hostIcon);
            badge->setToolTip(synapsys::ui::plainToolTip(wordsOf("tooltip.hubHostedOn").arg(hub.host)));
            top->addWidget(name, 1);
            top->addWidget(badge, 0, Qt::AlignVCenter);
            v->addLayout(top);
            auto* line = synapsys::ui::plainLabel(new QLabel(card));
            line->setObjectName(QStringLiteral("hubJoinCardLine"));
            line->setWordWrap(true);
            line->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            // One server or n, one member or n (17h-fix); one call: a host's name holding "%2" stays a name.
            const QString servers = hub.servers == 1 ? wordsOf("label.hubServersOne") : wordsOf("label.hubServersMany").arg(locale.toString(hub.servers));
            const QString members = hub.members == 1 ? wordsOf("label.hubMembersOne") : wordsOf("label.hubMembersMany").arg(locale.toString(hub.members));
            line->setText(wordsOf("label.hubCardLine").arg(hub.host, servers, members));
            v->addWidget(line);
            auto* join = new QPushButton(hub.joining ? wordsOf("button.hubJoining") : wordsOf("button.joinHub"), card);
            join->setObjectName(QStringLiteral("hubJoinButton"));
            join->setCursor(Qt::PointingHandCursor);
            join->setEnabled(!hub.joining && hub.mayJoin);
            if (!hub.mayJoin) join->setToolTip(wordsOf("tooltip.hubJoinsStopped"));
            const QString key = hub.key;
            connect(join, &QPushButton::clicked, this, [this, key] { emit joinClicked(key); });
            v->addWidget(join);
            othersLayout_->addWidget(card);
        }
    }
    othersBox_->setVisible(!others_.isEmpty());

    noteIcon_->setPixmap(synapsys::ui::iconPixmap(u"plexus", 14, synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")),
                                                  devicePixelRatioF()));
    // One call: a server name holding "%2" stays a name.
    note_->setText(wordsOf("label.hubsNote").arg(serverName_));
    if (scroll_->verticalScrollBar()) scroll_->verticalScrollBar()->setValue(scrolled);
}

QStandardItem* HubsPage::itemOf(const QString& hubKey, const QString& channelId) const {
    if (hubKey.isEmpty() || channelId.isEmpty()) return nullptr;
    for (int h = 0; h < model_->rowCount(); ++h) {
        QStandardItem* head = model_->item(h);
        if (head->data(HubKeyRole).toString() != hubKey) continue;
        for (int r = 0; r < head->rowCount(); ++r)
            if (head->child(r)->data(PersistentIdRole).toString() == channelId) return head->child(r);
    }
    return nullptr;
}

QModelIndex HubsPage::rowOf(const QString& hubKey, const QString& channelId) const {
    QStandardItem* item = itemOf(hubKey, channelId);
    return item ? item->index() : QModelIndex();
}

QModelIndex HubsPage::rowNamed(const QString& name) const {
    for (int h = 0; h < model_->rowCount(); ++h) {
        const QStandardItem* head = model_->item(h);
        if (!tree_->isExpanded(head->index())) continue;
        for (int r = 0; r < head->rowCount(); ++r)
            if (head->child(r)->text() == name) return head->child(r)->index();
    }
    return {};
}

void HubsPage::clickRow(const QModelIndex& row) {
    if (!row.isValid()) return;
    const QRect at = tree_->visualRect(row);
    const QPoint inRows = tree_->viewport()->mapTo(rows_, at.center());
    scroll_->ensureVisible(inRows.x(), inRows.y(), 0, at.height());
    const QPoint point = at.center();
    const QPoint global = tree_->viewport()->mapToGlobal(point);
    QMouseEvent press(QEvent::MouseButtonPress, point, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(tree_->viewport(), &press);
    QMouseEvent release(QEvent::MouseButtonRelease, point, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(tree_->viewport(), &release);
}

void HubsPage::setUnread(const QString& hubKey, const QString& channelId, int count) {
    for (Hub& hub : joined_)
        if (hub.key == hubKey)
            for (Channel& c : hub.channels)
                if (c.id == channelId) c.unread = count;
    if (QStandardItem* item = itemOf(hubKey, channelId)) item->setData(count > 0, UnreadBadge::ChannelUnreadRole);
}

bool HubsPage::setCallPeople(const QString& hubKey, const QString& channelId, const QVector<CallPerson>& people) {
    bool listed = false;
    for (Hub& hub : joined_)
        if (hub.key == hubKey)
            for (Channel& c : hub.channels)
                if (c.id == channelId && c.isCall()) {
                    c.people = people;
                    listed = true;
                }
    if (!listed) return false;

    // The faces' row comes or goes with the first or the last person: the rows laid out again.
    const QString key = keyOf(hubKey, channelId);
    const bool taller = people_.value(key).isEmpty() != people.isEmpty();
    people_.insert(key, people);
    if (taller) {
        tree_->doItemsLayout();
        tree_->fitRows();
    }
    tree_->viewport()->update();
    return true;
}

void HubsPage::openHeaderMenu(const QString& hubKey, const QPoint& at) {
    emit headerMenuOpened(hubKey);
    auto* menu = new synapsys::ui::Menu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    for (const Hub& hub : std::as_const(joined_)) {
        if (hub.key != hubKey || !hub.mayEditChannels) continue;
        QAction* edit = menu->addAction(wordsOf("action.hubEditChannels"));
        edit->setIcon(synapsys::ui::themedIcon(u"edit"));
        connect(edit, &QAction::triggered, this, [this, hubKey] { emit editChannelsRequested(hubKey); });
        menu->addSeparator();
    }
    // Its owner moves it to another of its servers, or cancels the move until the switch (17g-6d).
    for (const Hub& hub : std::as_const(joined_)) {
        if (hub.key != hubKey || (!hub.mayMove && !hub.mayCancelMove)) continue;
        if (hub.mayMove) {
            QAction* move = menu->addAction(wordsOf("action.hubMove"));
            move->setIcon(synapsys::ui::themedIcon(u"plexus"));
            connect(move, &QAction::triggered, this, [this, hubKey] { emit moveRequested(hubKey); });
        } else {
            QAction* cancel = menu->addAction(wordsOf("action.hubCancelMove"));
            cancel->setIcon(synapsys::ui::themedIcon(u"close"));
            connect(cancel, &QAction::triggered, this, [this, hubKey] { emit cancelMoveRequested(hubKey); });
        }
        menu->addSeparator();
    }
    QAction* leave = synapsys::ui::Menu::markDanger(menu->addAction(wordsOf("action.hubLeave")), u"leave");
    connect(leave, &QAction::triggered, this, [this, hubKey] { emit leaveRequested(hubKey); });
    menu->popup(at);
}

QStringList HubsPage::texts() const {
    QStringList out;
    if (!joined_.isEmpty()) out << static_cast<ElidedLabel*>(joinedHeading_)->fullText();
    for (const Hub& hub : joined_) {
        out << hub.name;
        if (hub.offline) out << wordsOf("label.hubHostOffline");
        if (folded_.contains(hub.key)) continue;
        for (const Channel& c : hub.channels) out << c.name;
    }
    for (QWidget* w : othersBox_->findChildren<QWidget*>()) {
        if (auto* e = dynamic_cast<ElidedLabel*>(w)) out << e->fullText();
        else if (auto* l = qobject_cast<QLabel*>(w)) out << l->text();
        else if (auto* b = qobject_cast<QPushButton*>(w)) out << b->text();
    }
    for (const Hub& hub : joined_)
        for (const Channel& c : hub.channels)
            for (const CallPerson& person : people_.value(keyOf(hub.key, c.id))) out << person.name;
    out << note_->text();
    return out;
}
