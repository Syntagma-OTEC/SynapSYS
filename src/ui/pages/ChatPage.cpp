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

    buildControls();
}

void ChatPage::buildControls() {
    // A card of its own over the members, as tall as the message of the day
    // across from it, so the two line up.
    auto* card = new QWidget(this);
    card->setObjectName(QStringLiteral("chatControls"));
    card->setAttribute(Qt::WA_StyledBackground, true);
    card->setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    card->setFixedHeight(ui_->txtSrvBc->maximumHeight());
    // As wide as the members list under it, never wider.
    card->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    controlsRow_ = new QHBoxLayout(card);
    controlsRow_->setContentsMargins(8, 0, 8, 0);
    controlsRow_->setSpacing(4);
    // Aligned, not pushed by a stretch: a stretch makes the card expand, and
    // the members column with it.
    controlsRow_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    controls_ = card;

    pinsButton_ = addControl(QStringLiteral(":/icons/assets/pin.svg"), QStringLiteral("pinsButton"));
    pinsButton_->setEnabled(false);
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
    pinsButton_->setToolTip(tr("tooltip.pinnedMessages"));
    pinsButton_->setAccessibleName(tr("tooltip.pinnedMessages"));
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
        retranslateControls();
    }
    QWidget::changeEvent(event);
}
