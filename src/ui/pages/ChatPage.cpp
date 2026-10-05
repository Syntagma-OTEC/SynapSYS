#include "ChatPage.h"
#include "ui_chatPage.h"

#include "src/ui/components/elements/Sidebar/PanelButton.h"
#include "src/ui/components/elements/Sidebar/SelfPanel.h"
#include "src/ui/components/elements/Sidebar/ServerHeader.h"
#include "src/ui/components/elements/Sidebar/SidebarSwitch.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/theme/WallpaperSurface.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QStackedWidget>

ChatPage::ChatPage(QWidget* parent) : QWidget(parent), ui_(new Ui::ChatPage) {
    setObjectName("chatPage");
    ui_->setupUi(this);
    buildSidebar();

    buildPinsCard();
}

void ChatPage::buildPinsCard() {
    // A card of its own over the members, as tall as the message of the day
    // across from it, so the two line up.
    auto* card = new QWidget(this);
    card->setObjectName(QStringLiteral("pinsCard"));
    card->setAttribute(Qt::WA_StyledBackground, true);
    card->setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    card->setFixedHeight(ui_->txtSrvBc->maximumHeight());
    // As wide as the members list under it, never wider.
    card->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    auto* row = new QHBoxLayout(card);
    row->setContentsMargins(4, 3, 4, 3);
    pinsButton_ = new PanelButton(QStringLiteral(":/icons/assets/pin.svg"), QStringLiteral("text-bright"), card);
    pinsButton_->setObjectName(QStringLiteral("pinsButton"));
    pinsButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    // The whole card's width, not the square a panel button keeps to.
    pinsButton_->setMinimumSize(0, 0);
    pinsButton_->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    pinsButton_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    pinsButton_->setCursor(Qt::PointingHandCursor);
    pinsButton_->setEnabled(false);
    row->addWidget(pinsButton_);
    retranslatePins();
    ui_->chatRightLayout->insertWidget(0, card);
}

void ChatPage::retranslatePins() {
    pinsButton_->setText(tr("button.pinnedMessages"));
    pinsButton_->setToolTip(tr("tooltip.pinnedMessages"));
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

    // The message of the day across from it is as tall, so the two line up.
    ui_->txtSrvBc->setFixedHeight(serverHeader_->sizeHint().height());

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
        retranslatePins();
    }
    QWidget::changeEvent(event);
}
