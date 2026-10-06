#include "ChatPage.h"
#include "ui_chatPage.h"

#include "src/ui/components/elements/Search/SearchPanel.h"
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
    buildSearch();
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
    rightPages_->addWidget(ui_->usrTreeView);
    rightPages_->addWidget(searchPanel_);
    ui_->chatRightLayout->insertWidget(at, rightPages_, 1);
}

void ChatPage::showSearch(bool shown) {
    rightPages_->setCurrentWidget(shown ? static_cast<QWidget*>(searchPanel_) : ui_->usrTreeView);
}

bool ChatPage::isSearchShown() const {
    return rightPages_->currentWidget() == searchPanel_;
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

    searchButton_ = addControl(QStringLiteral(":/icons/assets/search.svg"), QStringLiteral("searchButton"));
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
    searchButton_->setToolTip(tr("tooltip.search"));
    searchButton_->setAccessibleName(tr("tooltip.search"));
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
