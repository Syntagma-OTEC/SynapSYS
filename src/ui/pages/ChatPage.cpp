#include "ChatPage.h"
#include "ChatColumns.h"
#include "src/ui/CurrentPageStack.h"
#include "src/ui/components/elements/CommandForm/CommandForm.h"
#include "ui_chatPage.h"

#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/NoticeBar/NoticeBar.h"
#include "src/ui/components/elements/ModerationNotice/ModerationNotice.h"
#include "src/ui/components/elements/ChannelViews/ChannelPlaceholder.h"
#include "src/ui/components/elements/Search/SearchPanel.h"
#include "src/ui/components/elements/Inbox/InboxPanel.h"
#include "src/ui/components/elements/Members/MembersPanel.h"
#include "src/ui/components/elements/Pins/PinsPanel.h"
#include "src/ui/components/elements/ServerSwitch/ServerColumn.h"
#include "src/ui/components/elements/ServerSwitch/SwitchingPanel.h"
#include "src/ui/components/elements/Sidebar/SelfPanel.h"
#include "src/ui/components/elements/Voice/VoiceConnectedPanel.h"
#include "src/ui/components/elements/Voice/DmCallPanel.h"
#include "src/ui/components/elements/Voice/StreamPanel.h"
#include "src/ui/components/elements/Voice/StreamSide.h"
#include "src/ui/components/elements/Voice/VoiceRoomsPanel.h"
#include "src/ui/components/elements/Voice/RoomSharePanel.h"
#include "src/ui/components/elements/Sidebar/ServerHeader.h"
#include "src/ui/components/elements/Sidebar/SidebarSwitch.h"
#include "src/ui/components/elements/Sidebar/PersonalList.h"
#include "src/ui/components/elements/Threads/ThreadListPanel.h"
#include "src/ui/components/elements/Threads/ThreadPanel.h"
#include "src/ui/components/elements/Docs/DocsView.h"
#include "src/ui/components/elements/Lists/ListView.h"
#include "src/ui/components/elements/Calendar/CalendarView.h"
#include "src/ui/components/elements/Media/MediaDock.h"
#include "src/ui/components/elements/Media/MediaView.h"
#include "src/ui/components/elements/Media/SoundQueue.h"
#include "src/ui/components/elements/Scheduling/SchedulingView.h"
#include "src/ui/components/elements/Forum/ForumView.h"
#include "src/ui/components/elements/Rules/RulesView.h"
#include "src/ui/components/elements/Roles/RolesView.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/ui/components/views/UsersTreeView.h"
#include "src/ui/components/elements/Plexus/RequestsView.h"
#include "src/ui/components/elements/Friends/FriendsView.h"
#include "src/ui/components/elements/Sidebar/MessagesList.h"
#include "src/ui/components/elements/Hub/HubsPage.h"
#include "src/ui/components/elements/Hub/HubBanners.h"
#include "src/theme/WallpaperSurface.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/Icons.h"

#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QEvent>
#include <QHBoxLayout>
#include <QStackedWidget>
#include <QToolButton>

ChatPage::ChatPage(QWidget* parent) : QWidget(parent), ui_(new Ui::ChatPage) {
    // What plays, before the sidebar and the media view that show it.
    sounds_ = new SoundQueue(this, this);
    setObjectName("chatPage");
    ui_->setupUi(this);

    // The side columns hold their panels; buildColumns() puts them in the row once they are filled.
    leftColumn_ = new synapsys::ui::ChatColumn(QStringLiteral("chatLeftColumn"), this);
    rightColumn_ = new synapsys::ui::ChatColumn(QStringLiteral("chatRightColumn"), this);

    buildSidebar();
    buildMiddle();

    buildControls();
    buildSearch();
    buildColumns();
    alignHeaders();
    connect(serverHeader_, &ServerHeader::heightChanged, this, &ChatPage::alignHeaders);
}

void ChatPage::buildMiddle() {
    QVBoxLayout* middle = ui_->chatLeftLayout;
    channelBar_ = new ChannelBar(this);

    // The messages with what goes with them, as one page; each other kind of
    // channel on a page of its own.
    messagesPage_ = new QWidget(this);
    messagesPage_->setObjectName(QStringLiteral("messagesPage"));
    auto* messages = new QVBoxLayout(messagesPage_);
    messages->setContentsMargins(0, 0, 0, 0);
    messages->setSpacing(middle->spacing());
    // An open hub channel's banners first: the host away, a move, why its call cannot be joined.
    hubBanners_ = new HubBanners(messagesPage_);
    messages->addWidget(hubBanners_);
    // A voice channel's rooms come next, over its chat.
    voiceRooms_ = new VoiceRoomsPanel(messagesPage_);
    voiceRooms_->hide();
    messages->addWidget(voiceRooms_);
    // In its place, the screen shared in one's room while one watches it, taking most of the height.
    roomShare_ = new RoomSharePanel(messagesPage_);
    roomShare_->hide();
    messages->addWidget(roomShare_, 3);
    // A streaming channel's streams likewise, taking most of the height.
    streamPanel_ = new StreamPanel(messagesPage_);
    streamPanel_->hide();
    messages->addWidget(streamPanel_, 3);
    // A DM call over its conversation: the faces at their height, pictures taking most of it.
    dmCallPanel_ = new DmCallPanel(messagesPage_);
    dmCallPanel_->hide();
    messages->addWidget(dmCallPanel_, 3);
    // Over every conversation while the server's key log contradicts itself: red, above
    // the unverified banner, never dismissible; 12 px 14 px, the shield, the title over the words, Details.
    keyLogAlarm_ = new QFrame(messagesPage_);
    keyLogAlarm_->setObjectName(QStringLiteral("keyLogAlarm"));
    auto* alarm = new QHBoxLayout(keyLogAlarm_);
    alarm->setContentsMargins(14, 12, 14, 12);
    alarm->setSpacing(12);
    keyLogAlarmIcon_ = new QLabel(keyLogAlarm_);
    keyLogAlarmIcon_->setObjectName(QStringLiteral("keyLogAlarmIcon"));
    keyLogAlarmIcon_->setFixedSize(20, 20);
    auto* alarmWords = new QVBoxLayout;
    alarmWords->setContentsMargins(0, 0, 0, 0);
    alarmWords->setSpacing(2);
    keyLogAlarmTitle_ = new QLabel(keyLogAlarm_);
    keyLogAlarmTitle_->setObjectName(QStringLiteral("keyLogAlarmTitle"));
    keyLogAlarmTitle_->setWordWrap(true);
    keyLogAlarmTitle_->setTextFormat(Qt::PlainText);
    keyLogAlarmText_ = new QLabel(keyLogAlarm_);
    keyLogAlarmText_->setObjectName(QStringLiteral("keyLogAlarmText"));
    keyLogAlarmText_->setWordWrap(true);
    keyLogAlarmText_->setTextFormat(Qt::PlainText);
    alarmWords->addWidget(keyLogAlarmTitle_);
    alarmWords->addWidget(keyLogAlarmText_);
    keyLogAlarmDetails_ = new QPushButton(keyLogAlarm_);
    keyLogAlarmDetails_->setObjectName(QStringLiteral("keyLogAlarmDetails"));
    keyLogAlarmDetails_->setCursor(Qt::PointingHandCursor);
    alarm->addWidget(keyLogAlarmIcon_, 0, Qt::AlignVCenter);
    alarm->addLayout(alarmWords, 1);
    alarm->addWidget(keyLogAlarmDetails_, 0, Qt::AlignVCenter);
    keyLogAlarm_->hide();
    messages->addWidget(keyLogAlarm_);
    connect(keyLogAlarmDetails_, &QPushButton::clicked, this, &ChatPage::keyLogAlarmDetailsClicked);
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, [this] {
        setKeyLogBanner(keyLogBanner_, keyLogAlarmPeer_, keyLogAlarmServer_);
    });

    // Over a conversation not verified yet: quiet, above the gap banner; 8 px 10 px 8 px 14 px,
    // the shield, the words, Compare and the cross.
    firstContactBanner_ = new QFrame(messagesPage_);
    firstContactBanner_->setObjectName(QStringLiteral("firstContactBanner"));
    auto* first = new QHBoxLayout(firstContactBanner_);
    first->setContentsMargins(14, 8, 10, 8);
    first->setSpacing(10);
    firstContactIcon_ = new QLabel(firstContactBanner_);
    firstContactIcon_->setObjectName(QStringLiteral("firstContactIcon"));
    firstContactIcon_->setFixedSize(16, 16);
    firstContactText_ = new QLabel(firstContactBanner_);
    firstContactText_->setObjectName(QStringLiteral("firstContactText"));
    firstContactText_->setWordWrap(true);
    firstContactText_->setTextFormat(Qt::PlainText);
    firstContactCompare_ = new QPushButton(firstContactBanner_);
    firstContactCompare_->setObjectName(QStringLiteral("firstContactCompare"));
    firstContactCompare_->setProperty("class", "secondary");
    firstContactCompare_->setCursor(Qt::PointingHandCursor);
    auto* dismiss = new QPushButton(firstContactBanner_);
    firstContactDismiss_ = dismiss;
    dismiss->setObjectName(QStringLiteral("firstContactDismiss"));
    dismiss->setFixedSize(32, 32);
    dismiss->setIconSize(QSize(14, 14));
    dismiss->setIcon(synapsys::ui::themedIcon(u"close"));
    dismiss->setCursor(Qt::PointingHandCursor);
    dismiss->setToolTip(tr("tooltip.firstContactDismiss"));
    dismiss->setAccessibleName(dismiss->toolTip());
    first->addWidget(firstContactIcon_, 0, Qt::AlignVCenter);
    first->addWidget(firstContactText_, 1);
    first->addWidget(firstContactCompare_, 0, Qt::AlignVCenter);
    first->addWidget(dismiss, 0, Qt::AlignVCenter);
    firstContactBanner_->hide();
    messages->addWidget(firstContactBanner_);
    dmCallPanel_->installEventFilter(this);
    connect(firstContactCompare_, &QPushButton::clicked, this, &ChatPage::firstContactCompareClicked);
    connect(dismiss, &QPushButton::clicked, this, &ChatPage::firstContactDismissClicked);
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, [this] {
        if (firstContactWanted_) setFirstContactShown(true, firstContactPeer_, firstContactRemote_);
    });

    // Over a kept conversation while some entries of another device are missing; 10 px 14 px, the icon and the words.
    syncGapBanner_ = new QFrame(messagesPage_);
    syncGapBanner_->setObjectName(QStringLiteral("syncGapBanner"));
    auto* gap = new QHBoxLayout(syncGapBanner_);
    gap->setContentsMargins(14, 10, 14, 10);
    gap->setSpacing(10);
    syncGapIcon_ = new QLabel(syncGapBanner_);
    syncGapIcon_->setObjectName(QStringLiteral("syncGapIcon"));
    syncGapIcon_->setFixedSize(18, 18);
    syncGapText_ = new QLabel(syncGapBanner_);
    syncGapText_->setObjectName(QStringLiteral("syncGapText"));
    syncGapText_->setWordWrap(true);
    syncGapText_->setTextFormat(Qt::PlainText);
    gap->addWidget(syncGapIcon_, 0, Qt::AlignVCenter);
    gap->addWidget(syncGapText_, 1);
    syncGapBanner_->hide();
    messages->addWidget(syncGapBanner_);
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, [this] {
        if (!syncGapBanner_->isHidden()) setSyncGapShown(true);
    });

    for (QWidget* w : std::initializer_list<QWidget*>{ ui_->listMessages, ui_->lblTypingIndicator, ui_->inputMessage }) {
        middle->removeWidget(w);
        messages->addWidget(w, w == ui_->listMessages ? 1 : 0);
    }
    hubBanners_->setList(ui_->listMessages);
    composerNotice_ = new synapsys::ui::ComposerNotice(messagesPage_);
    composerNotice_->hide();
    messages->addWidget(composerNotice_);
    commandForm_ = new CommandForm(messagesPage_);
    commandForm_->hide();
    messages->addWidget(commandForm_);

    placeholder_ = new ChannelPlaceholder(this);
    rulesView_ = new RulesView(this);
    rolesView_ = new RolesView(this);
    forumView_ = new ForumView(this);
    docsView_ = new DocsView(this);
    listView_ = new ListView(this);
    mediaView_ = new MediaView(sounds_, this);
    calendarView_ = new CalendarView(this);
    myCalendarView_ = new CalendarView(this);
    schedulingView_ = new SchedulingView(this);
    requestsView_ = new RequestsView(this);
    friendsView_ = new FriendsView(this);

    // As small as the kind open asks for: a docs editor nobody has open keeps no window wide.
    middlePages_ = new synapsys::ui::CurrentPageStack(this);
    middlePages_->setObjectName(QStringLiteral("middlePages"));
    middlePages_->addWidget(messagesPage_);
    middlePages_->addWidget(placeholder_);
    middlePages_->addWidget(rulesView_);
    middlePages_->addWidget(rolesView_);
    middlePages_->addWidget(forumView_);
    middlePages_->addWidget(docsView_);
    middlePages_->addWidget(listView_);
    middlePages_->addWidget(mediaView_);
    middlePages_->addWidget(calendarView_);
    middlePages_->addWidget(myCalendarView_);
    middlePages_->addWidget(schedulingView_);
    middlePages_->addWidget(requestsView_);
    middlePages_->addWidget(friendsView_);
    using synapsys::model::ChannelType;
    typePages_ = {
        { ChannelType::Media, mediaView_ },       { ChannelType::Rules, rulesView_ },
        { ChannelType::Roles, rolesView_ },       { ChannelType::Docs, docsView_ },
        { ChannelType::List, listView_ },         { ChannelType::Calendar, calendarView_ },
        { ChannelType::Scheduling, schedulingView_ },
    };
    connect(middlePages_, &QStackedWidget::currentChanged, this, [this] {
        emit requestsShownChanged(isRequestsShown());
        // Another page closes an open hub channel; the channel's page comes back without it.
        if (middlePages_->currentWidget() != messagesPage_ && hubOpen_) {
            hubOpen_ = false;
            hubBanners_->clear();
        }
        sayHubShown();
        emit friendsShownChanged(isFriendsShown());
    });
    switchingPanel_ = new SwitchingPanel(this);
    middlePages_->addWidget(switchingPanel_);

    // A notice worth acting on sits under the bar, over whatever the channel shows.
    noticeBar_ = new NoticeBar(this);

    middle->addWidget(channelBar_);
    middle->addWidget(noticeBar_);
    middle->addWidget(middlePages_, 1);
}

void ChatPage::showMessages() {
    // Picked from the folded channels, which go away again once something is open.
    if (columns_ && columns_->isOpen(synapsys::ui::ChatColumns::Side::Left)) columns_->close();

    // A conversation, or nothing open: the composer is there again, or its notice.
    showMessagesPage();
    setChatBeside(false);
}

void ChatPage::showMessagesPage() {
    composerWanted_ = true;
    refreshComposer();
    voiceRooms_->hide();
    roomShare_->hide();
    streamPanel_->hide();
    middlePages_->setCurrentWidget(messagesPage_);
}

void ChatPage::setChatBeside(bool beside) {
    if (beside == chatBeside_) return;
    chatBeside_ = beside;

    // In the same order either way; the messages take the height.
    auto* from = static_cast<QBoxLayout*>(beside ? messagesPage_->layout() : streamSide_->chatHost()->layout());
    auto* to = static_cast<QBoxLayout*>(beside ? streamSide_->chatHost()->layout() : messagesPage_->layout());
    for (QWidget* w : std::initializer_list<QWidget*>{ ui_->listMessages, ui_->lblTypingIndicator, ui_->inputMessage,
                                                       composerNotice_, commandForm_ }) {
        const bool shown = !w->isHidden();
        from->removeWidget(w);
        to->addWidget(w, w == ui_->listMessages ? 1 : 0);
        w->setVisible(shown);
    }

    if (beside) setSidePanel(streamSide_);
    else if (sidePanel_ == streamSide_) setSidePanel(nullptr);
}

void ChatPage::setComposerNotice(synapsys::ui::ModerationTone tone, const QString& text, const QString& action) {
    composerNotice_->setNotice(tone, text, action);
    noticeWanted_ = true;
    refreshComposer();
}

void ChatPage::clearComposerNotice() {
    noticeWanted_ = false;
    refreshComposer();
}

void ChatPage::setCommandFormShown(bool shown) {
    formWanted_ = shown;
    refreshComposer();
}

void ChatPage::refreshComposer() {
    // A notice closes the composer and any command with it.
    ui_->inputMessage->setVisible(composerWanted_ && !noticeWanted_ && !formWanted_);
    commandForm_->setVisible(composerWanted_ && !noticeWanted_ && formWanted_);
    composerNotice_->setVisible(composerWanted_ && noticeWanted_);
}

void ChatPage::showMyCalendar() {
    if (columns_ && columns_->isOpen(synapsys::ui::ChatColumns::Side::Left)) columns_->close();
    setChatBeside(false);
    middlePages_->setCurrentWidget(myCalendarView_);
}

void ChatPage::showRequests() {
    if (columns_ && columns_->isOpen(synapsys::ui::ChatColumns::Side::Left)) columns_->close();
    setChatBeside(false);
    middlePages_->setCurrentWidget(requestsView_);
}

bool ChatPage::isRequestsShown() const {
    return middlePages_->currentWidget() == requestsView_;
}

void ChatPage::clearChosenRows(bool conversations) {
    QAbstractItemView* lists[] = { ui_->channelTree, conversations ? ui_->dmConversationsView : nullptr };
    for (QAbstractItemView* list : lists) {
        if (!list) continue;
        {
            const QSignalBlocker hold(list->selectionModel());
            list->selectionModel()->clearCurrentIndex();
        }
        list->clearSelection();
    }
    ui_->channelTree->viewport()->update();
}

void ChatPage::showFriends() {
    if (columns_ && columns_->isOpen(synapsys::ui::ChatColumns::Side::Left)) columns_->close();
    setChatBeside(false);
    middlePages_->setCurrentWidget(friendsView_);
}

bool ChatPage::isFriendsShown() const {
    return middlePages_->currentWidget() == friendsView_;
}

void ChatPage::showHub() {
    if (columns_ && columns_->isOpen(synapsys::ui::ChatColumns::Side::Left)) columns_->close();
    setChatBeside(false);
    hubOpen_ = true;
    // The channel's page with its composer; a call channel's panels as HubCallUi shows them.
    showMessagesPage();
    sayHubShown();
}

void ChatPage::leaveHub() {
    if (!hubOpen_) return;
    hubOpen_ = false;
    hubBanners_->clear();
    sayHubShown();
}

bool ChatPage::isHubShown() const {
    return hubOpen_ && middlePages_->currentWidget() == messagesPage_;
}

void ChatPage::sayHubShown() {
    const bool shown = isHubShown();
    if (shown == hubShownSaid_) return;
    hubShownSaid_ = shown;
    emit hubShownChanged(shown);
}

void ChatPage::showSwitching(const QString& title, const QString& line, const QString& back) {
    if (columns_ && columns_->isOpen(synapsys::ui::ChatColumns::Side::Left)) columns_->close();
    setChatBeside(false);
    switchingPanel_->setStep(title, line, back);
    middlePages_->setCurrentWidget(switchingPanel_);
    channelBar_->clear();

    // Nothing to write in until a channel of the other server is open.
    composerWanted_ = false;
    refreshComposer();
    ui_->channelTree->hide();
    favouritesTree_->hide();
    switchingRows_->show();
}

void ChatPage::setServerColumnShown(bool shown) {
    columns_->setLeadShown(shown);
    sidebarSwitch_->setPersonalShown(!shown);
    serverHeader_->setSwitcherShown(!shown);
    serverColumn_->setPersonalChosen(sidebarSwitch_->page() == SidebarSwitch::Page::Personal);
}

void ChatPage::endSwitching() {
    if (!switchingRows_->isVisible() && middlePages_->currentWidget() != switchingPanel_) return;
    switchingRows_->hide();
    ui_->channelTree->show();
    if (middlePages_->currentWidget() == switchingPanel_) middlePages_->setCurrentWidget(messagesPage_);
    composerWanted_ = true;
    refreshComposer();
}

void ChatPage::showChannelView(synapsys::model::ChannelType type) {
    using synapsys::model::ChannelType;

    // Picked from the folded channels, as a conversation is in showMessages().
    if (columns_ && columns_->isOpen(synapsys::ui::ChatColumns::Side::Left)) columns_->close();

    // A streaming channel keeps its chat beside the streams; nothing else does.
    if (type != ChannelType::Streaming) setChatBeside(false);

    // An announcements channel is read here and written in from "New post": no composer.
    // A forum lists its posts; one opened shows its replies there instead.
    if (type == ChannelType::Forum) {
        middlePages_->setCurrentWidget(threadInMiddle_ && threadShown_ ? static_cast<QWidget*>(threadPanel_)
                                                                       : static_cast<QWidget*>(forumView_));
        return;
    }

    // A page of its own. A media channel's items are messages, shown as its gallery instead.
    if (QWidget* page = typePages_.value(type)) {
        middlePages_->setCurrentWidget(page);
        return;
    }

    if (synapsys::model::holdsMessages(type)) {
        showMessagesPage();
        voiceRooms_->setVisible(type == ChannelType::Voice);
        roomShare_->hide();  // Shown again by VoiceViewController while one watches this call's room screen.
        streamPanel_->setVisible(type == ChannelType::Streaming);
        setChatBeside(type == ChannelType::Streaming);
        if (type == ChannelType::Announcements) {
            composerWanted_ = false;
            refreshComposer();
            ui_->lblTypingIndicator->hide();
        }
        return;
    }

    placeholder_->setType(type);
    middlePages_->setCurrentWidget(placeholder_);
}

bool ChatPage::showsMessages() const {
    return middlePages_->currentWidget() == messagesPage_;
}

void ChatPage::alignHeaders() {
    // The server's header grows with its message; the bar naming what is open
    // and the controls over the members keep to one line, as tall as the
    // header with its name alone.
    serverHeader_->setFixedHeight(serverHeader_->sizeHint().height());
    channelBar_->setFixedHeight(ServerHeader::lineHeight());
    if (controls_) controls_->setFixedHeight(ServerHeader::lineHeight());
}

void ChatPage::buildSearch() {
    // In the members list's place, as wide as the column: the column has the
    // width, and nothing on these pages asks for one of its own. Anything that
    // did would pass on the search field's wish to grow, and the column would
    // take half the window.
    rightPages_ = new synapsys::ui::CurrentPageStack(this);
    rightPages_->setObjectName(QStringLiteral("rightPages"));
    rightPages_->setSizePolicy(QSizePolicy::Ignored, ui_->usrTreeView->sizePolicy().verticalPolicy());

    ui_->chatRightLayout->removeWidget(ui_->usrTreeView);
    // The tree in its panel, which frames it when the place says more of its members (a hub's).
    membersPanel_ = new MembersPanel(static_cast<UsersTreeView*>(ui_->usrTreeView), rightPages_);

    searchPanel_ = new SearchPanel(rightPages_);
    searchPanel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);

    // Asks for no width either: the column is made wider while it shows.
    threadPanel_ = new ThreadPanel(rightPages_);
    threadPanel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);

    inboxPanel_ = new InboxPanel(rightPages_);
    inboxPanel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);

    pinsPanel_ = new PinsPanel(rightPages_);
    pinsPanel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);

    threadListPanel_ = new ThreadListPanel(rightPages_);
    threadListPanel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);

    rightPages_->addWidget(membersPanel_);
    rightPages_->addWidget(searchPanel_);
    rightPages_->addWidget(inboxPanel_);
    rightPages_->addWidget(pinsPanel_);
    rightPages_->addWidget(threadListPanel_);
    rightPages_->addWidget(threadPanel_);
    streamSide_ = new StreamSide(rightPages_);
    rightPages_->addWidget(streamSide_);
    rightColumn_->column()->addWidget(rightPages_, 1);
}

void ChatPage::showRight(QWidget* page) {
    // A conversation wants room the members list does not: the column keeps a width for each.
    if (columns_) columns_->setRightWide(page == threadPanel_);

    rightPages_->setCurrentWidget(page);

    // The button of the list that is up stays lit.
    for (const RightPanel list : { RightPanel::Search, RightPanel::Pins, RightPanel::Threads, RightPanel::Inbox }) {
        PanelButton* button = this->button(list);
        if (!button) continue;
        const bool open = page == pageOf(list);
        if (button->property("open").toBool() == open) continue;
        button->setProperty("open", open);
        button->style()->unpolish(button);
        button->style()->polish(button);
    }
}

QWidget* ChatPage::restingPage() const {
    return threadShown_ && !threadInMiddle_ ? static_cast<QWidget*>(threadPanel_)
         : sidePanel_ ? sidePanel_ : membersPanel_;
}

bool ChatPage::isListShown() const {
    QWidget* current = rightPages_->currentWidget();
    return current == searchPanel_ || current == inboxPanel_ || current == pinsPanel_ || current == threadListPanel_;
}

void ChatPage::showList(QWidget* panel, bool shown) {
    // Closing what is not up leaves what is: the inbox stays when the search is put away behind it.
    if (!shown && rightPages_->currentWidget() != panel) return;
    showRight(shown ? panel : restingPage());

    // Asked for: with the column folded away, it opens over the middle to show it.
    if (shown && columns_) columns_->open(synapsys::ui::ChatColumns::Side::Right);
}

QWidget* ChatPage::pageOf(RightPanel panel) const {
    switch (panel) {
        case RightPanel::Members: return membersPanel_;
        case RightPanel::Search:  return searchPanel_;
        case RightPanel::Pins:    return pinsPanel_;
        case RightPanel::Inbox:   return inboxPanel_;
        case RightPanel::Threads: return threadListPanel_;
        case RightPanel::Thread:  return threadPanel_;
    }
    return nullptr;
}

PanelButton* ChatPage::button(RightPanel panel) const {
    switch (panel) {
        case RightPanel::Search:  return searchButton_;
        case RightPanel::Pins:    return pinsButton_;
        case RightPanel::Inbox:   return inboxButton_;
        case RightPanel::Threads: return threadsButton_;
        case RightPanel::Members:
        case RightPanel::Thread:  return nullptr;
    }
    return nullptr;
}

bool ChatPage::isShown(RightPanel panel) const {
    if (panel == RightPanel::Thread) return threadShown_;
    return rightPages_->currentWidget() == pageOf(panel);
}

void ChatPage::show(RightPanel panel, bool shown) {
    if (panel == RightPanel::Thread) return showThread(shown);
    if (panel == RightPanel::Members) {
        if (shown) showRight(sidePanel_ ? sidePanel_ : membersPanel_);
        return;
    }
    showList(pageOf(panel), shown);
}

void ChatPage::showThread(bool shown) {
    threadShown_ = shown;

    // In the middle: in place of the forum's list, the side panel staying beside it.
    if (threadInMiddle_) {
        // Closed, the list comes back only if the thread was what showed: not over another channel opened since.
        if (shown) middlePages_->setCurrentWidget(threadPanel_);
        else if (middlePages_->currentWidget() == threadPanel_) middlePages_->setCurrentWidget(forumView_);
        return;
    }

    // Opened, it comes over the search, the inbox, the pins or the threads; closed, any of them stays if it is up.
    if (shown) showRight(threadPanel_);
    else if (!isListShown()) showRight(sidePanel_ ? sidePanel_ : membersPanel_);

    // Opened with the column folded away, it is shown over the middle.
    if (shown && columns_) columns_->open(synapsys::ui::ChatColumns::Side::Right);
}

void ChatPage::setThreadInMiddle(bool middle) {
    if (middle == threadInMiddle_) return;
    threadInMiddle_ = middle;

    // The same panel, moved: its list, its composer and all that is bound to them go with it.
    if (middle) {
        if (rightPages_->currentWidget() == threadPanel_) showRight(sidePanel_ ? sidePanel_ : membersPanel_);
        rightPages_->removeWidget(threadPanel_);
        middlePages_->addWidget(threadPanel_);
    } else {
        if (middlePages_->currentWidget() == threadPanel_) middlePages_->setCurrentWidget(forumView_);
        middlePages_->removeWidget(threadPanel_);
        rightPages_->addWidget(threadPanel_);
    }

    threadPanel_->setHeaderVisible(!middle);
}

void ChatPage::addSidePanel(QWidget* panel) {
    // Asks for no width: the column is as wide as the members list.
    panel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    rightPages_->addWidget(panel);
}

void ChatPage::setSidePanel(QWidget* panel) {
    if (panel == sidePanel_) return;
    sidePanel_ = panel;
    // Under the search, the inbox, the pins, the threads and a thread beside the channel, when any is up.
    if (!isListShown() && !(threadShown_ && !threadInMiddle_))
        showRight(sidePanel_ ? sidePanel_ : membersPanel_);
}

void ChatPage::buildControls() {
    // A card of its own over the members, as tall as the bar across from it
    // (alignHeaders), so the two line up.
    auto* card = new QWidget(this);
    card->setObjectName(QStringLiteral("chatControls"));
    card->setAttribute(Qt::WA_StyledBackground, true);
    card->setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    // As wide as the members list under it, never wider.
    card->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

    controlsRow_ = new QHBoxLayout(card);
    controlsRow_->setContentsMargins(8, 0, 8, 0);
    controlsRow_->setSpacing(6);

    // Together at the start, a hand's width apart: not spread over the card.
    controlsRow_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    controls_ = card;

    searchButton_ = addControl(QStringLiteral(":/icons/assets/icons/search.svg"), QStringLiteral("searchButton"));
    pinsButton_ = addControl(QStringLiteral(":/icons/assets/icons/pin.svg"), QStringLiteral("pinsButton"));
    pinsButton_->setEnabled(false);
    threadsButton_ = addControl(QStringLiteral(":/icons/assets/icons/thread.svg"), QStringLiteral("threadsButton"));
    threadsButton_->setEnabled(false);
    inboxButton_ = addControl(QStringLiteral(":/icons/assets/icons/inbox.svg"), QStringLiteral("inboxButton"));

    retranslateControls();
    rightColumn_->column()->addWidget(card);
}

PanelButton* ChatPage::addControl(const QString& svg, const QString& objectName) {
    auto* button = new PanelButton(svg, QStringLiteral("text-bright"), controlsRow_->parentWidget());
    button->setObjectName(objectName);
    // As tall as every other button.
    button->setFixedSize(32, 32);
    // In the order they were added, from the left.
    controlsRow_->addWidget(button, 0, Qt::AlignVCenter);
    return button;
}

void ChatPage::setSyncGapShown(bool shown) {
    if (shown) {
        syncGapText_->setText(tr("label.syncGap"));
        syncGapIcon_->setPixmap(synapsys::ui::iconPixmap(u"alert-circle", 18,
                                                         synapsys::theme::ThemeColors::instance().color(QStringLiteral("warning-icon")),
                                                         devicePixelRatioF()));
    }
    syncGapBanner_->setVisible(shown);
}

bool ChatPage::eventFilter(QObject* watched, QEvent* event) {
    if (watched == dmCallPanel_ && (event->type() == QEvent::Show || event->type() == QEvent::Hide))
        firstContactBanner_->setVisible(firstContactWanted_ && dmCallPanel_->isHidden());
    return QWidget::eventFilter(watched, event);
}

void ChatPage::setFirstContactShown(bool shown, const QString& peerName, bool remote) {
    firstContactWanted_ = shown;
    if (shown) {
        firstContactPeer_ = peerName;
        firstContactRemote_ = remote;

        // A linked server's person: the stronger nudge, 10 px 14 px, the shield with its tick,
        // "Compare safety words", no cross: it stays until the words are compared.
        firstContactBanner_->setProperty("remote", remote);
        firstContactText_->setProperty("remote", remote);
        firstContactCompare_->setProperty("remote", remote);
        for (QWidget* w : std::initializer_list<QWidget*>{ firstContactBanner_, firstContactText_, firstContactCompare_ }) {
            w->style()->unpolish(w);
            w->style()->polish(w);
        }
        firstContactBanner_->layout()->setContentsMargins(14, remote ? 10 : 8, remote ? 14 : 10, remote ? 10 : 8);
        firstContactIcon_->setFixedSize(remote ? 18 : 16, remote ? 18 : 16);
        firstContactDismiss_->setVisible(!remote);

        // One call: a name holding "%2" stays a name.
        firstContactText_->setText(remote ? tr("label.plexusNudge").arg(peerName) : tr("label.firstContactBanner").arg(peerName));
        firstContactCompare_->setText(remote ? tr("button.plexusCompare") : tr("button.firstContactCompare"));
        const auto& colors = synapsys::theme::ThemeColors::instance();
        firstContactIcon_->setPixmap(remote ? synapsys::ui::iconPixmap(u"shield-check", 18, colors.color(QStringLiteral("chip-on-text")),
                                                                       devicePixelRatioF())
                                            : synapsys::ui::iconPixmap(u"shield", 16, colors.color(QStringLiteral("text-muted")),
                                                                       devicePixelRatioF()));
    }
    firstContactBanner_->setVisible(shown && dmCallPanel_->isHidden());
}

void ChatPage::setKeyLogBanner(KeyLogBanner banner, const QString& peerName, const QString& serverName) {
    keyLogBanner_ = banner;
    if (banner == KeyLogBanner::Hidden) {
        keyLogAlarm_->hide();
        return;
    }

    // Red for a contradiction, amber for a log not proven: the same banner, its colors by the "warning" property.
    const bool warning = banner == KeyLogBanner::CannotVerify;
    keyLogAlarmPeer_ = warning ? QString() : peerName;
    keyLogAlarmServer_ = warning ? QString() : serverName;
    for (QWidget* part : std::initializer_list<QWidget*>{ keyLogAlarm_, keyLogAlarmTitle_, keyLogAlarmText_, keyLogAlarmDetails_ }) {
        if (part->property("warning").toBool() == warning) continue;
        part->setProperty("warning", warning);
        part->style()->unpolish(part);
        part->style()->polish(part);
    }
    if (warning) {
        keyLogAlarmTitle_->setText(tr("label.keyLogUnprovenTitle"));
        keyLogAlarmText_->setText(tr("label.keyLogUnprovenText"));
    } else if (!serverName.isEmpty()) {
        // A linked server's log: named, in every conversation with its people. One call each.
        keyLogAlarmTitle_->setText(tr("label.keyLogAlarmTitleLinked").arg(serverName));
        keyLogAlarmText_->setText(tr("label.keyLogAlarmLinked").arg(serverName));
    } else {
        keyLogAlarmTitle_->setText(tr("label.keyLogAlarmTitle"));
        // One call: a name holding "%2" stays a name.
        keyLogAlarmText_->setText(peerName.isEmpty() ? tr("label.keyLogAlarmSelf") : tr("label.keyLogAlarmPeer").arg(peerName));
    }
    keyLogAlarmDetails_->setText(tr("button.keyLogAlarmDetails"));
    keyLogAlarmIcon_->setPixmap(synapsys::ui::iconPixmap(
        u"shield-alert", 20, synapsys::theme::ThemeColors::instance().color(warning ? QStringLiteral("warning-icon") : QStringLiteral("danger")),
        devicePixelRatioF()));
    keyLogAlarm_->show();
}

void ChatPage::retranslateControls() {
    setKeyLogBanner(keyLogBanner_, keyLogAlarmPeer_);
    if (firstContactWanted_) setFirstContactShown(true, firstContactPeer_, firstContactRemote_);
    syncGapText_->setText(tr("label.syncGap"));
    searchButton_->setToolTip(tr("tooltip.search"));
    searchButton_->setAccessibleName(tr("tooltip.search"));
    pinsButton_->setToolTip(tr("tooltip.pinnedMessages"));
    pinsButton_->setAccessibleName(tr("tooltip.pinnedMessages"));
    threadsButton_->setToolTip(tr("tooltip.threads"));
    threadsButton_->setAccessibleName(tr("tooltip.threads"));
    inboxButton_->setToolTip(tr("tooltip.inbox"));
    inboxButton_->setAccessibleName(tr("tooltip.inbox"));
}

ChatPage::~ChatPage() {
    delete ui_;
}

void ChatPage::buildSidebar() {
    ui_->leftSideLayout->removeWidget(ui_->channelTree);
    ui_->leftSideLayout->removeWidget(ui_->dmConversationsView);
    QVBoxLayout* column = leftColumn_->column();

    serverHeader_ = new ServerHeader(this);
    sidebarSwitch_ = new SidebarSwitch(this);

    // Favourites on top of the channel list, as tall as they are, the list under them.
    favouritesTree_ = new ChannelTreeView(this);
    favouritesTree_->setObjectName("favouritesTree");
    favouritesTree_->hide();

    // One card for both, framed as the lists around it are; the two lists inside have no frame of their own.
    channelsPage_ = new QFrame(this);
    channelsPage_->setObjectName("channelsPage");
    channelsPage_->setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    auto* channels = new QVBoxLayout(channelsPage_);
    channels->setContentsMargins(0, 0, 0, 0);
    channels->setSpacing(0);
    channels->addWidget(favouritesTree_);
    channels->addWidget(ui_->channelTree, 1);
    switchingRows_ = new SwitchingRows(channelsPage_);
    switchingRows_->hide();
    channels->addWidget(switchingRows_, 1);

    sidebarPages_ = new QStackedWidget(this);
    sidebarPages_->setObjectName("sidebarPages");
    sidebarPages_->addWidget(channelsPage_);
    messagesList_ = new MessagesList(ui_->dmConversationsView, this);
    sidebarPages_->addWidget(messagesList_);
    personalList_ = new PersonalList(this);
    sidebarPages_->addWidget(personalList_);
    hubsPage_ = new HubsPage(this);
    sidebarPages_->addWidget(hubsPage_);

    selfPanel_ = new SelfPanel(this);
    voiceConnected_ = new VoiceConnectedPanel(this);
    voiceConnected_->hide();
    sideDock_ = new MediaDock(sounds_, MediaDock::Spot::Side, this);
    sideDock_->hide();

    // As wide as the column, which has the width; none of them asks for one of its own.
    for (QWidget* w : std::initializer_list<QWidget*>{ serverHeader_, sidebarSwitch_, sidebarPages_, sideDock_, voiceConnected_, selfPanel_, channelsPage_,
                                                       favouritesTree_, ui_->channelTree, ui_->dmConversationsView, personalList_, messagesList_,
                                                       hubsPage_ }) {
        w->setMaximumWidth(QWIDGETSIZE_MAX);
        w->setSizePolicy(QSizePolicy::Ignored, w->sizePolicy().verticalPolicy());
    }

    sidebarPages_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    ui_->dmConversationsView->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);

    column->addWidget(serverHeader_);
    column->addWidget(sidebarSwitch_);
    column->addWidget(sidebarPages_, 1);
    column->addWidget(sideDock_);
    column->addWidget(voiceConnected_);
    column->addWidget(selfPanel_);

    connect(sidebarSwitch_, &SidebarSwitch::pageChanged, this, [this](SidebarSwitch::Page page) {
        sidebarPages_->setCurrentWidget(page == SidebarSwitch::Page::Messages ? static_cast<QWidget*>(messagesList_)
                                        : page == SidebarSwitch::Page::Personal ? static_cast<QWidget*>(personalList_)
                                        : page == SidebarSwitch::Page::Hubs ? static_cast<QWidget*>(hubsPage_) : channelsPage_);
    });

    connect(ui_->dmConversationsView, &DmConversationsView::heldCountChanged, messagesList_, &MessagesList::setRequestCount);
    connect(ui_->dmConversationsView, &DmConversationsView::unreadTotalChanged, sidebarSwitch_, &SidebarSwitch::setUnreadCount);
    connect(ui_->dmConversationsView, &DmConversationsView::unreadTotalChanged, this, [this](int total) {
        conversationsUnread_ = total;
        refreshUnreadMark();
    });
}

void ChatPage::buildColumns() {
    // The form's side layouts are empty by now, their lists in the columns: they go, the columns take their place.
    for (QLayout* emptied : std::initializer_list<QLayout*>{ ui_->leftSideLayout, ui_->chatRightLayout }) {
        ui_->chatLayout->removeItem(emptied);
        delete emptied;
    }
    ui_->leftSideLayout = nullptr;
    ui_->chatRightLayout = nullptr;

    columns_ = new synapsys::ui::ChatColumns(this, ui_->chatLayout, leftColumn_, rightColumn_);

    // The saved servers' column, before everything, kept at every width; shown when the switcher is set to it.
    serverColumn_ = new ServerColumn(this);
    columns_->setLead(serverColumn_);
    connect(serverColumn_, &ServerColumn::personalRequested, this, [this] {
        sidebarSwitch_->setPage(sidebarSwitch_->page() == SidebarSwitch::Page::Personal ? SidebarSwitch::Page::Channels
                                                                                         : SidebarSwitch::Page::Personal);
    });
    connect(sidebarSwitch_, &SidebarSwitch::pageChanged, serverColumn_, [this](SidebarSwitch::Page page) {
        serverColumn_->setPersonalChosen(page == SidebarSwitch::Page::Personal);
    });
    setServerColumnShown(false);
    connect(columns_, &synapsys::ui::ChatColumns::foldsChanged, this, &ChatPage::showFoldButtons);

    // The bar's buttons open the folded columns, and close them again.
    using Side = synapsys::ui::ChatColumns::Side;
    connect(channelBar_->channelsButton(), &QToolButton::clicked, this, [this] { columns_->toggle(Side::Left); });
    connect(channelBar_->membersButton(), &QToolButton::clicked, this, [this] { columns_->toggle(Side::Right); });

    // A channel or a conversation picked from the folded channels closes them, even the one already open.
    // A category only folds or unfolds its channels, so the drawer stays.
    const auto closeChannels = [this] {
        if (columns_->isOpen(Side::Left)) columns_->close();
    };
    for (QAbstractItemView* tree : std::initializer_list<QAbstractItemView*>{ ui_->channelTree, favouritesTree_ })
        connect(tree, &QAbstractItemView::clicked, this, [closeChannels](const QModelIndex& index) {
            if (index.parent().isValid()) closeChannels();
        });
    connect(ui_->dmConversationsView, &QAbstractItemView::clicked, this, closeChannels);
}

void ChatPage::showFoldButtons(bool left, bool right) {
    channelBar_->channelsButton()->setVisible(left);
    channelBar_->membersButton()->setVisible(right);
    channelBar_->update();
}

void ChatPage::setChannelsUnread(bool unread) {
    if (unread == channelsUnread_) return;

    channelsUnread_ = unread;
    refreshUnreadMark();
}

void ChatPage::refreshUnreadMark() {
    channelBar_->setUnreadMark(channelsUnread_ || conversationsUnread_ > 0);
}

void ChatPage::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        ui_->retranslateUi(this);
        sidebarSwitch_->retranslate();
        retranslateControls();
    }
    QWidget::changeEvent(event);
}

void ChatPage::setSoundInCard(bool shown) {
    if (shown == soundInCard_) return;
    soundInCard_ = shown;
    emit soundPlacementChanged();
}
