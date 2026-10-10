#include "ChatPage.h"
#include "src/ui/components/elements/CommandForm/CommandForm.h"
#include "ui_chatPage.h"

#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/NoticeBar/NoticeBar.h"
#include "src/ui/components/elements/ModerationNotice/ModerationNotice.h"
#include "src/ui/components/elements/ChannelViews/ChannelPlaceholder.h"
#include "src/ui/components/elements/Search/SearchPanel.h"
#include "src/ui/components/elements/Sidebar/PanelButton.h"
#include "src/ui/components/elements/Sidebar/SelfPanel.h"
#include "src/ui/components/elements/Sidebar/ServerHeader.h"
#include "src/ui/components/elements/Sidebar/SidebarSwitch.h"
#include "src/ui/components/elements/Threads/ThreadPanel.h"
#include "src/ui/components/elements/Docs/DocsView.h"
#include "src/ui/components/elements/Lists/ListView.h"
#include "src/ui/components/elements/Calendar/CalendarView.h"
#include "src/ui/components/elements/Media/MediaView.h"
#include "src/ui/components/elements/Scheduling/SchedulingView.h"
#include "src/ui/components/elements/Forum/ForumView.h"
#include "src/ui/components/elements/Rules/RulesView.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/theme/WallpaperSurface.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QStackedWidget>

#include <algorithm>

ChatPage::ChatPage(QWidget* parent) : QWidget(parent), ui_(new Ui::ChatPage) {
    setObjectName("chatPage");
    ui_->setupUi(this);
    buildSidebar();
    buildMiddle();

    buildControls();
    buildSearch();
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
    for (QWidget* w : std::initializer_list<QWidget*>{ ui_->listMessages, ui_->lblTypingIndicator, ui_->inputMessage }) {
        middle->removeWidget(w);
        messages->addWidget(w, w == ui_->listMessages ? 1 : 0);
    }
    composerNotice_ = new synapsys::ui::ComposerNotice(messagesPage_);
    composerNotice_->hide();
    messages->addWidget(composerNotice_);
    commandForm_ = new CommandForm(messagesPage_);
    commandForm_->hide();
    messages->addWidget(commandForm_);

    placeholder_ = new ChannelPlaceholder(this);
    rulesView_ = new RulesView(this);
    forumView_ = new ForumView(this);
    docsView_ = new DocsView(this);
    listView_ = new ListView(this);
    mediaView_ = new MediaView(this);
    calendarView_ = new CalendarView(this);
    schedulingView_ = new SchedulingView(this);

    middlePages_ = new QStackedWidget(this);
    middlePages_->setObjectName(QStringLiteral("middlePages"));
    middlePages_->addWidget(messagesPage_);
    middlePages_->addWidget(placeholder_);
    middlePages_->addWidget(rulesView_);
    middlePages_->addWidget(forumView_);
    middlePages_->addWidget(docsView_);
    middlePages_->addWidget(listView_);
    middlePages_->addWidget(mediaView_);
    middlePages_->addWidget(calendarView_);
    middlePages_->addWidget(schedulingView_);

    // A notice worth acting on sits under the bar, over whatever the channel shows.
    noticeBar_ = new NoticeBar(this);

    middle->addWidget(channelBar_);
    middle->addWidget(noticeBar_);
    middle->addWidget(middlePages_, 1);
}

void ChatPage::showMessages() {
    // A conversation, or nothing open: the composer is there again, or its notice.
    composerWanted_ = true;
    refreshComposer();
    middlePages_->setCurrentWidget(messagesPage_);
}

void ChatPage::setComposerNotice(synapsys::ui::ModerationTone tone, const QString& text) {
    composerNotice_->setNotice(tone, text);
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

void ChatPage::showChannelView(synapsys::model::ChannelType type) {
    using synapsys::model::ChannelType;

    // An announcements channel is read here and written in from "New post": no composer.
    // A forum lists its posts; one opened shows its replies there instead.
    if (type == ChannelType::Forum) {
        middlePages_->setCurrentWidget(threadInMiddle_ && threadShown_ ? static_cast<QWidget*>(threadPanel_)
                                                                       : static_cast<QWidget*>(forumView_));
        return;
    }

    // A media channel's items are messages, shown as its gallery instead.
    if (type == ChannelType::Media) {
        middlePages_->setCurrentWidget(mediaView_);
        return;
    }

    if (synapsys::model::holdsMessages(type)) {
        showMessages();
        if (type == ChannelType::Announcements) {
            composerWanted_ = false;
            refreshComposer();
            ui_->lblTypingIndicator->hide();
        }
        return;
    }

    if (type == ChannelType::Rules) { middlePages_->setCurrentWidget(rulesView_); return; }
    if (type == ChannelType::Docs) { middlePages_->setCurrentWidget(docsView_); return; }
    if (type == ChannelType::List) { middlePages_->setCurrentWidget(listView_); return; }
    if (type == ChannelType::Calendar) { middlePages_->setCurrentWidget(calendarView_); return; }
    if (type == ChannelType::Scheduling) { middlePages_->setCurrentWidget(schedulingView_); return; }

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
    // In the members list's place, as wide as it: the list sets the width,
    // the search asks for none of its own.
    rightPages_ = new QStackedWidget(this);
    rightPages_->setObjectName(QStringLiteral("rightPages"));
    // Fixed across: as wide as the list asks. Anything that may grow passes
    // on the search field's wish to, and the column would take half the window.
    rightPages_->setSizePolicy(QSizePolicy::Fixed, ui_->usrTreeView->sizePolicy().verticalPolicy());

    const int at = ui_->chatRightLayout->indexOf(ui_->usrTreeView);
    ui_->chatRightLayout->removeWidget(ui_->usrTreeView);

    searchPanel_ = new SearchPanel(rightPages_);
    searchPanel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);

    // Asks for no width either: the column is made wider while it shows.
    threadPanel_ = new ThreadPanel(rightPages_);
    threadPanel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);

    rightPages_->addWidget(ui_->usrTreeView);
    rightPages_->addWidget(searchPanel_);
    rightPages_->addWidget(threadPanel_);
    ui_->chatRightLayout->insertWidget(at, rightPages_, 1);
}

void ChatPage::showRight(QWidget* page) {
    // A conversation wants room the members list does not.
    constexpr int kThreadWidth = 400;
    if (page == threadPanel_) {
        rightPages_->setFixedWidth(std::max(kThreadWidth, rightPages_->sizeHint().width()));
    } else {
        rightPages_->setMinimumWidth(0);
        rightPages_->setMaximumWidth(QWIDGETSIZE_MAX);
    }

    rightPages_->setCurrentWidget(page);
}

void ChatPage::showSearch(bool shown) {
    showRight(shown ? static_cast<QWidget*>(searchPanel_)
                    : threadShown_ && !threadInMiddle_ ? static_cast<QWidget*>(threadPanel_)
                    : sidePanel_ ? sidePanel_ : ui_->usrTreeView);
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

    // Opened, it comes over the search; closed, the search stays if it is up.
    if (shown) showRight(threadPanel_);
    else if (!isSearchShown()) showRight(sidePanel_ ? sidePanel_ : ui_->usrTreeView);
}

void ChatPage::setThreadInMiddle(bool middle) {
    if (middle == threadInMiddle_) return;
    threadInMiddle_ = middle;

    // The same panel, moved: its list, its composer and all that is bound to them go with it.
    if (middle) {
        if (rightPages_->currentWidget() == threadPanel_) showRight(sidePanel_ ? sidePanel_ : ui_->usrTreeView);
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
    // Under the search and a thread beside the channel, when either is up.
    if (!isSearchShown() && !(threadShown_ && !threadInMiddle_)) showRight(sidePanel_ ? sidePanel_ : ui_->usrTreeView);
}

bool ChatPage::isSearchShown() const {
    return rightPages_->currentWidget() == searchPanel_;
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
    controlsRow_->setSpacing(4);

    // Aligned, not pushed by a stretch: a stretch makes the card expand, and
    // the members column with it.
    controlsRow_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    controls_ = card;

    searchButton_ = addControl(QStringLiteral(":/icons/assets/search.svg"), QStringLiteral("searchButton"));
    pinsButton_ = addControl(QStringLiteral(":/icons/assets/pin.svg"), QStringLiteral("pinsButton"));
    pinsButton_->setEnabled(false);
    threadsButton_ = addControl(QStringLiteral(":/icons/assets/thread.svg"), QStringLiteral("threadsButton"));
    threadsButton_->setEnabled(false);

    retranslateControls();
    ui_->chatRightLayout->insertWidget(0, card);
}

QToolButton* ChatPage::addControl(const QString& svg, const QString& objectName) {
    auto* button = new PanelButton(svg, QStringLiteral("text-bright"), controlsRow_->parentWidget());
    button->setObjectName(objectName);
    // In the order they were added, from the left.
    controlsRow_->addWidget(button);
    return button;
}

void ChatPage::retranslateControls() {
    searchButton_->setToolTip(tr("tooltip.search"));
    searchButton_->setAccessibleName(tr("tooltip.search"));
    pinsButton_->setToolTip(tr("tooltip.pinnedMessages"));
    pinsButton_->setAccessibleName(tr("tooltip.pinnedMessages"));
    threadsButton_->setToolTip(tr("tooltip.threads"));
    threadsButton_->setAccessibleName(tr("tooltip.threads"));
}

ChatPage::~ChatPage() {
    delete ui_;
}

void ChatPage::buildSidebar() {
    QVBoxLayout* column = ui_->leftSideLayout;
    column->removeWidget(ui_->channelTree);
    column->removeWidget(ui_->dmConversationsView);

    serverHeader_ = new ServerHeader(this);
    sidebarSwitch_ = new SidebarSwitch(this);

    sidebarPages_ = new QStackedWidget(this);
    sidebarPages_->setObjectName("sidebarPages");
    sidebarPages_->addWidget(ui_->channelTree);
    sidebarPages_->addWidget(ui_->dmConversationsView);

    selfPanel_ = new SelfPanel(this);

    // As wide as the channel tree always was.
    const int width = ui_->channelTree->maximumWidth();
    for (QWidget* w : std::initializer_list<QWidget*>{ serverHeader_, sidebarSwitch_, sidebarPages_, selfPanel_ }) {
        w->setMaximumWidth(width);
        w->setSizePolicy(QSizePolicy::Fixed, w->sizePolicy().verticalPolicy());
    }

    sidebarPages_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    ui_->dmConversationsView->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);

    column->addWidget(serverHeader_);
    column->addWidget(sidebarSwitch_);
    column->addWidget(sidebarPages_, 1);
    column->addWidget(selfPanel_);

    connect(sidebarSwitch_, &SidebarSwitch::pageChanged, this, [this](SidebarSwitch::Page page) {
        sidebarPages_->setCurrentWidget(page == SidebarSwitch::Page::Messages
            ? static_cast<QWidget*>(ui_->dmConversationsView) : static_cast<QWidget*>(ui_->channelTree));
    });

    connect(ui_->dmConversationsView, &DmConversationsView::unreadTotalChanged, sidebarSwitch_, &SidebarSwitch::setUnreadCount);
}

void ChatPage::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        ui_->retranslateUi(this);
        sidebarSwitch_->retranslate();
        retranslateControls();
    }
    QWidget::changeEvent(event);
}
