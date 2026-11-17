#include "ChannelBar.h"
#include "src/ui/BoldSafe.h"
#include "src/theme/Typography.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/PlainText.h"
#include "src/ui/Icons.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"
#include "src/ui/components/elements/ModerationNotice/ModerationNotice.h"
#include "src/ui/components/elements/Plexus/PlexusBadge.h"
#include "src/ui/components/elements/Sidebar/PanelButton.h"

#include <QButtonGroup>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
#include <QToolButton>

#include <algorithm>

namespace {
    constexpr int kPad   = 14;
    constexpr int kGlyph = 18;

    /** @brief The name's widest while a navigator follows it, and the gap either side of the line between them. */
    constexpr int kNavigatedName = 200;
    constexpr int kSeparatorGap = 10;

    /** @brief The gap kept between the name and the first thing at the bar's right end. */
    constexpr int kRightGap = 12;

    /** @brief The gap after the chips, the views and the quieter button. */
    constexpr int kGroupGap = 8;

    /** @brief The room the row's margins take: the padding on the left, 8 on the right. */
    constexpr int kRowMargins = kPad + 8;

    /** @brief How much of a name a bar without a navigator keeps, at the least, before cutting it short. */
    constexpr int kShortestName = 60;

    /** @brief The widest the navigator's span is drawn while the bar is compact. */
    constexpr int kCompactSpan = 120;

    /** @brief The dot on the channels button. */
    constexpr int kMarkSize = 8;

    /**
     * @class FoldButton
     * @brief Opens a folded side column; the channels one carries a dot while something there is unread.
     */
    class FoldButton : public PanelButton {
    public:
        FoldButton(const QString& svg, QWidget* parent) : PanelButton(svg, QStringLiteral("text-bright"), parent) {}

        void setMarked(bool marked) {
            if (marked == marked_) return;
            marked_ = marked;
            update();
        }

    protected:
        void paintEvent(QPaintEvent* event) override {
            PanelButton::paintEvent(event);
            if (!marked_) return;

            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(Qt::NoPen);
            p.setBrush(synapsys::theme::ThemeColors::instance().color("danger"));
            p.drawEllipse(QRect(width() - kMarkSize - 2, 2, kMarkSize, kMarkSize));
        }

    private:
        bool marked_ = false;
    };
}

ChannelBar::ChannelBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("channelBar"));
    setAttribute(Qt::WA_StyledBackground, true);

    // Framed like the panels around it, so a wallpaper shows through it the same way.
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(kPad, 0, 8, 0);

    // First of all, while the window is too narrow for them beside the chat: the channels.
    channelsButton_ = new FoldButton(QStringLiteral(":/icons/assets/icons/menu.svg"), this);
    channelsButton_->setObjectName(QStringLiteral("channelBarChannels"));
    channelsButton_->setToolTip(QCoreApplication::translate("ChannelBar", "tooltip.showChannels"));
    channelsButton_->setAccessibleName(channelsButton_->toolTip());
    channelsButton_->hide();
    row->addWidget(channelsButton_, 0, Qt::AlignVCenter);

    // A navigator, after the name painted under where it is left room.
    nameRoom_ = new QSpacerItem(0, 0, QSizePolicy::Fixed, QSizePolicy::Minimum);
    row->addSpacerItem(nameRoom_);

    navigator_ = new QWidget(this);
    navigator_->setObjectName(QStringLiteral("channelBarNavigator"));
    auto* nav = new QHBoxLayout(navigator_);
    nav->setContentsMargins(0, 0, 0, 0);
    nav->setSpacing(4);

    auto navButton = [this](const QString& glyph, const char* tip) {
        auto* b = new QPushButton(glyph, navigator_);
        b->setObjectName(QStringLiteral("channelBarStep"));
        b->setCursor(Qt::PointingHandCursor);
        b->setToolTip(QCoreApplication::translate("ChannelBar", tip));
        b->setFocusPolicy(Qt::NoFocus);
        return b;
    };

    auto* previous = navButton(QStringLiteral("‹"), "tooltip.navigatePrevious");

    span_ = new QLabel(navigator_);
    span_->setObjectName(QStringLiteral("channelBarSpan"));
    span_->setTextFormat(Qt::PlainText);

    auto* next = navButton(QStringLiteral("›"), "tooltip.navigateNext");

    auto* today = new QPushButton(QCoreApplication::translate("ChannelBar", "button.navigateToday"), navigator_);
    today->setObjectName(QStringLiteral("channelBarToday"));
    today->setCursor(Qt::PointingHandCursor);
    today->setFocusPolicy(Qt::NoFocus);
    today_ = today;

    nav->addWidget(previous);
    nav->addWidget(span_);
    nav->addWidget(next);
    nav->addSpacing(4);
    nav->addWidget(today);

    connect(previous, &QPushButton::clicked, this, &ChannelBar::navigatePrevious);
    connect(next, &QPushButton::clicked, this, &ChannelBar::navigateNext);
    connect(today, &QPushButton::clicked, this, &ChannelBar::navigateToday);

    navigator_->hide();
    row->addWidget(navigator_, 0, Qt::AlignVCenter);

    // The Friends page's tabs (17h, board FriendsList): in the navigator's place, after the name and a line, 4 px apart.
    friendTabs_ = new QWidget(this);
    friendTabs_->setObjectName(QStringLiteral("channelBarFriendTabs"));
    auto* friendRow = new QHBoxLayout(friendTabs_);
    friendRow->setContentsMargins(0, 0, 0, 0);
    friendRow->setSpacing(4);
    friendTabGroup_ = new QButtonGroup(this);
    friendTabGroup_->setExclusive(true);
    connect(friendTabGroup_, &QButtonGroup::idClicked, this, &ChannelBar::friendTabClicked);
    friendTabs_->hide();
    row->addWidget(friendTabs_, 0, Qt::AlignVCenter);
    row->addStretch(1);

    // Slow mode and a lock, where everyone in the channel sees them.
    chips_ = new QWidget(this);
    chips_->setProperty("paintsItself", true);
    auto* chipRow = new QHBoxLayout(chips_);
    chipRow->setContentsMargins(0, 0, 0, 0);
    chipRow->setSpacing(6);
    slowChip_ = new synapsys::ui::ModerationChip(synapsys::ui::ModerationTone::Slow, chips_);
    lockChip_ = new synapsys::ui::ModerationChip(synapsys::ui::ModerationTone::Lock, chips_);
    for (QWidget* chip : { static_cast<QWidget*>(slowChip_), static_cast<QWidget*>(lockChip_) }) {
        chip->hide();
        chipRow->addWidget(chip, 0, Qt::AlignVCenter);
    }
    chips_->hide();
    row->addWidget(chips_, 0, Qt::AlignVCenter);
    row->addSpacing(8);

    // Views of the channel to switch between, as a row of tabs.
    tabs_ = new QWidget(this);
    tabs_->setObjectName(QStringLiteral("channelBarTabs"));
    tabs_->setAttribute(Qt::WA_StyledBackground, true);
    auto* tabRow = new QHBoxLayout(tabs_);
    tabRow->setContentsMargins(3, 3, 3, 3);
    tabRow->setSpacing(2);

    tabGroup_ = new QButtonGroup(this);
    tabGroup_->setExclusive(true);
    connect(tabGroup_, &QButtonGroup::idClicked, this, &ChannelBar::tabClicked);

    tabs_->hide();
    row->addWidget(tabs_, 0, Qt::AlignVCenter);
    row->addSpacing(kGroupGap);

    // In their place when the bar is too narrow: a menu holding the views and "Today".
    more_ = new PanelButton(QStringLiteral(":/icons/assets/icons/more.svg"), QStringLiteral("text-bright"), this);
    more_->setObjectName(QStringLiteral("channelBarMore"));
    more_->setToolTip(QCoreApplication::translate("ChannelBar", "tooltip.moreViews"));
    more_->setAccessibleName(more_->toolTip());
    more_->hide();
    row->addWidget(more_, 0, Qt::AlignVCenter);
    connect(more_, &QToolButton::clicked, this, &ChannelBar::showMoreMenu);

    // A quieter one before it, for what is offered beside the main thing.
    secondary_ = new QPushButton(this);
    secondary_->setObjectName(QStringLiteral("channelBarSecondary"));
    secondary_->setCursor(Qt::PointingHandCursor);
    secondary_->hide();
    row->addWidget(secondary_, 0, Qt::AlignVCenter);
    row->addSpacing(8);

    action_ = new QPushButton(this);
    action_->setObjectName(QStringLiteral("channelBarAction"));
    action_->setCursor(Qt::PointingHandCursor);
    action_->hide();
    row->addWidget(action_, 0, Qt::AlignVCenter);

    // A conversation's Call and Video call (board DMCallIncoming), shown by DmCallController.
    auto callButton = [&](QStringView icon, const char* tip) {
        auto* b = new QToolButton(this);
        b->setObjectName(QStringLiteral("channelBarCall"));
        b->setFixedSize(32, 32);
        b->setIconSize(QSize(18, 18));
        b->setIcon(synapsys::ui::themedIcon(icon));
        b->setToolTip(QCoreApplication::translate("ChannelBar", tip));
        b->setAccessibleName(b->toolTip());
        b->setCursor(Qt::PointingHandCursor);
        b->hide();
        row->addWidget(b, 0, Qt::AlignVCenter);
        return b;
    };
    call_ = callButton(u"phone", "tooltip.call");
    videoCall_ = callButton(u"camera", "tooltip.videoCall");

    // A linked server's person's profile panel (17g-2b, board PlexusDM), beside the call buttons.
    info_ = callButton(u"info", "tooltip.conversationInfo");
    info_->setObjectName(QStringLiteral("channelBarInfo"));
    info_->setCheckable(true);
    connect(info_, &QToolButton::clicked, this, &ChannelBar::infoClicked);

    // A hub channel's Search (17g-6b), as local channels lead with theirs: the hub's search beside it.
    hubSearch_ = callButton(u"search", "tooltip.hubSearch");
    hubSearch_->setObjectName(QStringLiteral("channelBarInfo"));
    hubSearch_->setCheckable(true);
    connect(hubSearch_, &QToolButton::clicked, this, &ChannelBar::hubSearchClicked);

    // A hub channel's Pinned and Threads (17g-6a): the pins and the threads beside it, the board's Pinned first.
    hubPins_ = callButton(u"pin", "tooltip.hubPinned");
    hubPins_->setObjectName(QStringLiteral("channelBarInfo"));
    hubPins_->setCheckable(true);
    connect(hubPins_, &QToolButton::clicked, this, &ChannelBar::hubPinsClicked);
    hubThreads_ = callButton(u"thread", "tooltip.hubThreads");
    hubThreads_->setObjectName(QStringLiteral("channelBarInfo"));
    hubThreads_->setCheckable(true);
    connect(hubThreads_, &QToolButton::clicked, this, &ChannelBar::hubThreadsClicked);

    // A hub channel's Hub info (17g-5, board HubChannel): the members panel beside it.
    hubInfo_ = callButton(u"info", "tooltip.hubInfo");
    hubInfo_->setObjectName(QStringLiteral("channelBarInfo"));
    hubInfo_->setCheckable(true);
    connect(hubInfo_, &QToolButton::clicked, this, &ChannelBar::hubInfoClicked);

    // Add friend, the Friends page's own (17h): a primary button with its plus at the right end, never keeping focus.
    addFriend_ = new QPushButton(this);
    addFriend_->setObjectName(QStringLiteral("channelBarAddFriend"));
    addFriend_->setCursor(Qt::PointingHandCursor);
    addFriend_->setFocusPolicy(Qt::NoFocus);
    addFriend_->setAutoDefault(false);
    addFriend_->setIcon(synapsys::ui::tintedIcon(u"plus", QStringLiteral("selected-text")));
    addFriend_->setIconSize(QSize(14, 14));
    addFriend_->setText(QCoreApplication::translate("ChannelBar", "button.addFriend"));
    addFriend_->hide();
    row->addWidget(addFriend_, 0, Qt::AlignVCenter);
    connect(addFriend_, &QPushButton::clicked, this, &ChannelBar::addFriendClicked);

    // New message, the Messages tab's own (17g-3b): a primary button at the right end that never keeps focus.
    newMessage_ = new QPushButton(this);
    newMessage_->setObjectName(QStringLiteral("channelBarNewMessage"));
    newMessage_->setCursor(Qt::PointingHandCursor);
    newMessage_->setFocusPolicy(Qt::NoFocus);
    newMessage_->setAutoDefault(false);
    newMessage_->setText(QCoreApplication::translate("ChannelBar", "button.newMessage"));
    newMessage_->hide();
    row->addWidget(newMessage_, 0, Qt::AlignVCenter);
    connect(newMessage_, &QPushButton::clicked, this, &ChannelBar::newMessageClicked);

    // How a conversation's keys stand, right after its name: placed by hand, out of the row (placeVerify()).
    verify_ = new QPushButton(this);
    verify_->setObjectName(QStringLiteral("channelBarVerify"));
    verify_->setFixedHeight(26);
    verify_->setIconSize(QSize(13, 13));
    verify_->setCursor(Qt::PointingHandCursor);
    verify_->setFocusPolicy(Qt::TabFocus);
    verify_->hide();
    connect(verify_, &QPushButton::clicked, this, &ChannelBar::verifyClicked);

    // Last of all, the members, folded away for the same reason.
    membersButton_ = new FoldButton(QStringLiteral(":/icons/assets/icons/members.svg"), this);
    membersButton_->setObjectName(QStringLiteral("channelBarMembers"));
    membersButton_->setToolTip(QCoreApplication::translate("ChannelBar", "tooltip.showMembers"));
    membersButton_->setAccessibleName(membersButton_->toolTip());
    membersButton_->hide();
    row->addWidget(membersButton_, 0, Qt::AlignVCenter);
}

void ChannelBar::setCallButtons(bool shown, bool enabled, const QString& unavailable) {
    // No way to call at all: off, and their tooltip says why (a server's alias in it stays text).
    const bool on = enabled && unavailable.isEmpty();
    const QString callTip = unavailable.isEmpty() ? QCoreApplication::translate("ChannelBar", "tooltip.call")
                                                  : synapsys::ui::plainToolTip(unavailable);
    const QString videoTip = unavailable.isEmpty() ? QCoreApplication::translate("ChannelBar", "tooltip.videoCall") : callTip;
    call_->setToolTip(callTip);
    videoCall_->setToolTip(videoTip);
    call_->setAccessibleDescription(unavailable);
    videoCall_->setAccessibleDescription(unavailable);

    if (shown == call_->isVisible() && on == call_->isEnabled()) return;
    call_->setVisible(shown);
    videoCall_->setVisible(shown);
    call_->setEnabled(on);
    videoCall_->setEnabled(on);
    refit();
}

void ChannelBar::setVerification(Verification state) {
    verification_ = state;
    const bool shown = state != Verification::Hidden && shows_ == Shows::Conversation;
    if (shown) {
        const bool verified = state == Verification::Verified;
        verify_->setText(QCoreApplication::translate("ChannelBar", verified ? "button.verified" : "button.notVerified"));
        verify_->setIcon(synapsys::ui::tintedIcon(verified ? u"shield-check" : u"shield",
                                                  verified ? QStringLiteral("success-text") : QStringLiteral("text-muted")));
        verify_->setToolTip(QCoreApplication::translate("ChannelBar", "tooltip.safetyWords"));
        verify_->setProperty("verified", verified);
        verify_->style()->unpolish(verify_);
        verify_->style()->polish(verify_);
        verify_->adjustSize();
    }
    verify_->setVisible(shown);
    placeVerify();
    updateGeometry();
    update();
}

int ChannelBar::verifyRoom() const {
    return verify_->isHidden() ? 0 : verify_->sizeHint().width() + 10;
}

void ChannelBar::placeVerify() {
    if (verify_->isHidden()) return;

    // Where the name ends as paintEvent() draws it, 10 px after it.
    QFont nameFont = font();
    nameFont.setWeight(QFont::DemiBold);
    const QFontMetrics fm(nameFont);
    const int x = nameLeft() + kGlyph + 9;
    const int room = std::max(0, nameRight() - x - verifyRoom());
    const int drawn = fm.horizontalAdvance(fm.elidedText(name_, Qt::ElideRight, room));
    verify_->resize(verify_->sizeHint().width(), 26);
    verify_->move(x + drawn + 10, (height() - verify_->height()) / 2);
}

void ChannelBar::setUnreadMark(bool unread) {
    static_cast<FoldButton*>(channelsButton_)->setMarked(unread);
}

QSize ChannelBar::minimumSizeHint() const {
    return QSize(widthFor(true), QWidget::minimumSizeHint().height());
}

void ChannelBar::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    refit();
    placeVerify();
}

bool ChannelBar::event(QEvent* event) {
    const bool handled = QWidget::event(event);

    if (event->type() == QEvent::LanguageChange) {
        newMessage_->setText(QCoreApplication::translate("ChannelBar", "button.newMessage"));
        addFriend_->setText(QCoreApplication::translate("ChannelBar", "button.addFriend"));
        hubInfo_->setToolTip(QCoreApplication::translate("ChannelBar", "tooltip.hubInfo"));
        hubInfo_->setAccessibleName(hubInfo_->toolTip());
        hubSearch_->setToolTip(QCoreApplication::translate("ChannelBar", "tooltip.hubSearch"));
        hubSearch_->setAccessibleName(hubSearch_->toolTip());
        hubPins_->setToolTip(QCoreApplication::translate("ChannelBar", "tooltip.hubPinned"));
        hubPins_->setAccessibleName(hubPins_->toolTip());
        hubThreads_->setToolTip(QCoreApplication::translate("ChannelBar", "tooltip.hubThreads"));
        hubThreads_->setAccessibleName(hubThreads_->toolTip());
    }

    // A button shown or hidden, by the bar or by a controller: what fits may have changed.
    if (event->type() == QEvent::LayoutRequest) {
        refit();
        placeVerify();
    }
    return handled;
}

void ChannelBar::refit() {
    const bool compact = width() < widthFor(false);
    if (compact == compact_) return;

    compact_ = compact;
    applyCompact();
}

void ChannelBar::applyCompact() {
    // Compact, a long span (a month across two) is cut short; whole on hover.
    span_->setText(compact_ ? span_->fontMetrics().elidedText(spanText_, Qt::ElideRight, kCompactSpan) : spanText_);
    span_->setToolTip(compact_ && span_->text() != spanText_ ? synapsys::ui::plainToolTip(spanText_) : QString());
    tabs_->setVisible(!tabNames_.isEmpty() && !compact_);
    today_->setVisible(!compact_);
    refreshMore();

    // Compact, a navigated channel keeps its glyph only: the room for its name goes.
    placeNavigator();
    updateGeometry();
    update();
}

void ChannelBar::refreshMore() {
    // A notebook's and My calendar's: always, their menus behind it. A channel's: only when its views are folded into it.
    const bool notebook = shows_ == Shows::Notebook;
    const bool mine = shows_ == Shows::MyCalendar;
    more_->setVisible(notebook || mine || (compact_ && (!tabNames_.isEmpty() || navigator_->isVisible())));
    more_->setToolTip(QCoreApplication::translate("ChannelBar", notebook ? "tooltip.notebookActions"
                                                              : mine ? "tooltip.calendarActions" : "tooltip.moreViews"));
    more_->setAccessibleName(more_->toolTip());
}

void ChannelBar::showMoreMenu() {
    if (shows_ == Shows::Notebook) {
        emit notebookMenuRequested(more_->mapToGlobal(QPoint(0, more_->height())));
        return;
    }

    // Made each time, and gone once closed: nothing in it outlives what it was made for.
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    // My calendar's views go in only while folded; its own actions always.
    const bool folded = shows_ != Shows::MyCalendar || compact_;
    for (int i = 0; folded && i < tabNames_.size(); ++i) {
        QAction* view = menu->addAction(synapsys::ui::literalMnemonic(tabNames_[i]));
        view->setCheckable(true);
        view->setChecked(tabGroup_->checkedId() == i);

        // As if its tab were clicked: the same signal, the tab ticked for when the bar is wide again.
        connect(view, &QAction::triggered, this, [this, i] {
            if (QAbstractButton* tab = tabGroup_->button(i)) tab->click();
        });
    }

    if (navigator_->isVisible() && folded) {
        if (!tabNames_.isEmpty()) menu->addSeparator();
        QAction* today = menu->addAction(today_->text());
        connect(today, &QAction::triggered, this, &ChannelBar::navigateToday);
    }

    if (shows_ == Shows::MyCalendar) {
        if (!menu->isEmpty()) menu->addSeparator();
        emit myCalendarMenuOpening(menu);
    }
    menu->popup(more_->mapToGlobal(QPoint(0, more_->height())));
}

int ChannelBar::widthFor(bool compact) const {
    const int gap = std::max(0, layout()->spacing());
    int need = kRowMargins;
    auto add = [&](const QWidget* w, int after) { need += w->sizeHint().width() + gap + after; };

    if (channelsButton_->isVisible()) add(channelsButton_, 0);

    if (!friendTabs_->isHidden()) {
        // The Friends page (17h): the glyph, the name (not when compact) and the line, then the tabs.
        need += kGlyph + 9 + (compact ? 0 : nameWidthFor(false)) + 2 * kSeparatorGap + 1 + gap + friendTabs_->sizeHint().width() + gap;
    } else if (navigator_->isVisible()) {
        // The glyph, the name (not when compact) and the line, then the navigator, "Today" in it unless compact.
        need += kGlyph + 9 + (compact ? 0 : nameWidthFor(false)) + 2 * kSeparatorGap + 1 + gap;

        // The span as it would be drawn, whole or cut short, not as it is drawn now.
        const QFontMetrics fm = span_->fontMetrics();
        const int span = fm.horizontalAdvance(compact ? fm.elidedText(spanText_, Qt::ElideRight, kCompactSpan) : spanText_);
        need += navigator_->sizeHint().width() - span_->sizeHint().width() + span;
        need -= today_->isVisible() ? today_->sizeHint().width() + 8 : 0;
        if (!compact) need += today_->sizeHint().width() + 8;
    } else {
        // Without one, the name is cut short to fit: a little of it, at least, and how its keys stand.
        need += kGlyph + 9 + kShortestName + verifyRoom();
    }

    if (chips_->isVisible()) add(chips_, kGroupGap);
    if (!tabNames_.isEmpty() && !compact) add(tabs_, kGroupGap);
    if (((!tabNames_.isEmpty() || navigator_->isVisible()) && compact) || shows_ == Shows::Notebook || shows_ == Shows::MyCalendar)
        add(more_, 0);
    if (secondary_->isVisible()) add(secondary_, kGroupGap);
    if (action_->isVisible()) add(action_, 0);
    if (call_->isVisible()) add(call_, 0);
    if (videoCall_->isVisible()) add(videoCall_, 0);
    if (info_->isVisible()) add(info_, 0);
    if (hubSearch_->isVisible()) add(hubSearch_, 0);
    if (hubPins_->isVisible()) add(hubPins_, 0);
    if (hubThreads_->isVisible()) add(hubThreads_, 0);
    if (hubInfo_->isVisible()) add(hubInfo_, 0);
    if (newMessage_->isVisible()) add(newMessage_, 0);
    if (addFriend_->isVisible()) add(addFriend_, 0);
    if (membersButton_->isVisible()) add(membersButton_, 0);
    return need;
}

int ChannelBar::nameLeft() const {
    // After the button and the row's gap, where the room kept for the name starts too.
    if (!channelsButton_->isVisible()) return kPad;
    return channelsButton_->geometry().right() + 1 + std::max(0, layout()->spacing());
}

int ChannelBar::nameRight() const {
    const QWidget* rightEnd[] = { chips_, tabs_, more_, secondary_, action_, call_, videoCall_, info_, hubSearch_, hubPins_, hubThreads_, hubInfo_,
                                  addFriend_, newMessage_, membersButton_ };
    for (const QWidget* w : rightEnd)
        if (w->isVisible()) return w->x() - kRightGap;

    return width() - kPad;
}

void ChannelBar::setChannel(synapsys::model::ChannelType type, const QString& name) {
    leaveFriends();
    shows_ = Shows::Channel;
    setHubButtons(false);
    verify_->hide();
    carriedAlias_.clear();
    setInfoButton(false);
    refreshMore();
    type_ = type;
    name_ = name;

    trail_.clear();
    note_.clear();
    path_.clear();
    pathBoxes_.clear();

    setTabs({}, -1);
    setNavigator(QString());
    setToolTip(synapsys::ui::plainToolTip(name_));
    update();
}

void ChannelBar::setModeration(const QString& slow, const QString& lock, bool lockedOut) {
    slowChip_->setText(slow);
    slowChip_->setVisible(!slow.isEmpty());
    lockChip_->setText(lock);
    lockChip_->setVisible(!lock.isEmpty());

    lockChip_->setTone(lockedOut ? synapsys::ui::ModerationTone::Locked : synapsys::ui::ModerationTone::Lock);

    chips_->setVisible(!slow.isEmpty() || !lock.isEmpty());
    update();
}

void ChannelBar::setConversation(const QString& peerName) {
    leaveFriends();
    shows_ = Shows::Conversation;
    setHubButtons(false);
    refreshMore();
    name_ = peerName;
    carriedAlias_.clear();
    verify_->setVisible(verification_ != Verification::Hidden);

    trail_.clear();
    note_.clear();
    path_.clear();
    pathBoxes_.clear();

    setTabs({}, -1);
    setNavigator(QString());
    setModeration(QString(), QString(), false);
    setToolTip(synapsys::ui::plainToolTip(name_));
    update();
}

void ChannelBar::setMyCalendar(const QString& name) {
    setConversation(name);
    shows_ = Shows::MyCalendar;
    verify_->hide();
    refreshMore();
    update();
}

void ChannelBar::setRequests(const QString& title, const QString& note) {
    setConversation(title);
    shows_ = Shows::Requests;
    verify_->hide();
    setInfoButton(false);
    refreshMore();
    note_ = note;
    setToolTip(synapsys::ui::plainToolTip(note_.isEmpty() ? name_ : name_ + QLatin1Char('\n') + note_));
    update();
}

void ChannelBar::setFriends(const QString& title, const QStringList& tabs, int current) {
    setConversation(title);
    shows_ = Shows::Friends;
    verify_->hide();
    setInfoButton(false);
    refreshMore();

    // The tabs made again only when their number changes; new counts are new words on the same buttons, so a tab that
    // has the keyboard's focus keeps it. The current one marked.
    QList<QAbstractButton*> made = friendTabGroup_->buttons();
    bool same = made.size() == tabs.size();
    for (int i = 0; same && i < tabs.size(); ++i) same = friendTabGroup_->button(i) != nullptr;
    if (same) {
        for (int i = 0; i < tabs.size(); ++i)
            if (friendTabGroup_->button(i)->text() != tabs[i]) friendTabGroup_->button(i)->setText(tabs[i]);
    } else {
        // Out of the row at once, not when deleted: until then the row would be measured with them.
        for (QAbstractButton* b : made) {
            friendTabGroup_->removeButton(b);
            friendTabs_->layout()->removeWidget(b);
            b->hide();
            b->deleteLater();
        }
        for (int i = 0; i < tabs.size(); ++i) {
            auto* tab = new synapsys::ui::BoldSafe<QPushButton>(tabs[i], friendTabs_);
            tab->setObjectName(QStringLiteral("channelBarFriendTab"));
            tab->setCheckable(true);
            tab->setCursor(Qt::PointingHandCursor);
            tab->setFocusPolicy(Qt::TabFocus);
            tab->setAutoDefault(false);
            friendTabGroup_->addButton(tab, i);
            friendTabs_->layout()->addWidget(tab);
        }
    }
    if (QAbstractButton* tab = friendTabGroup_->button(current)) tab->setChecked(true);

    friendTabs_->show();
    addFriend_->show();
    refreshNewMessage();
    placeNavigator();
    setToolTip(synapsys::ui::plainToolTip(name_));
    updateGeometry();
    update();
}

QList<QPushButton*> ChannelBar::friendTabs() const {
    QList<QPushButton*> out;
    for (QAbstractButton* b : friendTabGroup_->buttons()) out << static_cast<QPushButton*>(b);
    std::sort(out.begin(), out.end(), [this](QPushButton* a, QPushButton* b) { return friendTabGroup_->id(a) < friendTabGroup_->id(b); });
    return out;
}

void ChannelBar::leaveFriends() {
    if (shows_ != Shows::Friends && friendTabs_->isHidden() && addFriend_->isHidden()) return;
    friendTabs_->hide();
    addFriend_->hide();
    if (shows_ == Shows::Friends) shows_ = Shows::Nothing;
    refreshNewMessage();
    placeNavigator();
}

void ChannelBar::refreshNewMessage() {
    const bool shown = newMessageWanted_ && shows_ != Shows::Friends;
    if (shown == newMessage_->isVisible()) return;
    newMessage_->setVisible(shown);
    refit();
}

void ChannelBar::setHub(bool announcement, const QString& channel, const QString& hub, const QString& host, const QByteArray& hostKey,
                        const QString& hostIcon) {
    setConversation(channel);
    shows_ = Shows::Hub;
    verify_->hide();
    setInfoButton(false);
    refreshMore();
    hubAnnouncement_ = announcement;
    hubCall_ = synapsys::model::ChannelType::Text;
    hubName_ = hub;
    hubHost_ = host;
    hubHostKey_ = hostKey;
    hubHostIcon_ = hostIcon;
    setHubButtons(true);

    // A text channel after a call channel (17g-6c): the posts' buttons again.
    if (hubSearch_->isHidden() || hubPins_->isHidden() || hubThreads_->isHidden()) {
        for (QToolButton* b : { hubSearch_, hubPins_, hubThreads_ }) b->setVisible(true);
        refit();
    }
    setToolTip(synapsys::ui::plainToolTip(name_ + QLatin1Char('\n') + hubChipText()));
    update();
}

void ChannelBar::setHubCall(synapsys::model::ChannelType type) {
    if (shows_ != Shows::Hub) return;
    hubCall_ = type;
    const bool call = type == synapsys::model::ChannelType::Voice || type == synapsys::model::ChannelType::Streaming;
    for (QToolButton* b : { hubSearch_, hubPins_, hubThreads_ }) {
        if (call) b->setChecked(false);
        b->setVisible(!call);
    }
    refit();
    update();
}

void ChannelBar::setHubButtons(bool shown) {
    if (hubInfo_->isHidden() != shown) return;
    for (QToolButton* b : { hubSearch_, hubPins_, hubThreads_, hubInfo_ }) {
        if (!shown) b->setChecked(false);
        b->setVisible(shown);
    }
    refit();
}

QString ChannelBar::hubChipText() const {
    if (shows_ != Shows::Hub) return {};
    // One call: a name holding "%2" stays a name.
    return QCoreApplication::translate("ChannelBar", "label.hubHostedOn").arg(hubName_, hubHost_);
}

void ChannelBar::paintHubChip(QPainter& p, int x, int right) const {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QFont meta = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
    const QFontMetrics fm(meta);
    const int mid = height() / 2;
    constexpr int kIcon = 14, kBadge = 16, kGap = 6;

    // The triquetra, then "<hub> · hosted on", the host's badge and its name, cut short where the room ends.
    if (x + kIcon > right) return;
    p.drawPixmap(QPoint(x, mid - kIcon / 2), synapsys::ui::iconPixmap(u"plexus", kIcon, colors.color(QStringLiteral("chip-on-text")),
                                                                     devicePixelRatioF()));
    x += kIcon + kGap;

    // The words around the two names as the language puts them: %1 the hub, %2 the host with its badge.
    const QString pattern = QCoreApplication::translate("ChannelBar", "label.hubHostedOn");
    struct Piece { QString text; bool host = false; };
    QList<Piece> pieces;
    int from = 0;
    for (int i = 0; i + 1 < pattern.size(); ++i) {
        if (pattern.at(i) != QLatin1Char('%') || (pattern.at(i + 1) != QLatin1Char('1') && pattern.at(i + 1) != QLatin1Char('2'))) continue;
        if (i > from) pieces.append({ pattern.mid(from, i - from), false });
        pieces.append({ pattern.at(i + 1) == QLatin1Char('1') ? hubName_ : hubHost_, pattern.at(i + 1) == QLatin1Char('2') });
        from = i + 2;
        ++i;
    }
    if (from < pattern.size()) pieces.append({ pattern.mid(from), false });

    const QString ellipsis(QChar(0x2026));
    const int ellipsisWidth = fm.horizontalAdvance(ellipsis);
    p.setFont(meta);
    p.setPen(colors.color(QStringLiteral("text-muted")));
    const auto drawWords = [&](const QString& words) {
        p.drawText(QRect(x, 0, fm.horizontalAdvance(words) + 1, height()), Qt::AlignLeft | Qt::AlignVCenter, words);
        x += fm.horizontalAdvance(words);
    };
    for (const Piece& piece : std::as_const(pieces)) {
        if (piece.host) {
            if (x + kBadge + 4 + ellipsisWidth > right) {
                if (x + ellipsisWidth <= right) drawWords(ellipsis);
                return;
            }
            synapsys::ui::plexus::paintHubBadge(&p, QRectF(x, mid - kBadge / 2, kBadge, kBadge), hubHost_, hubHostKey_, hubHostIcon_, 4);
            x += kBadge + kGap;
            p.setFont(meta);
            p.setPen(colors.color(QStringLiteral("text-muted")));
        }
        if (x + fm.horizontalAdvance(piece.text) <= right) {
            drawWords(piece.text);
            continue;
        }
        const QString cut = fm.elidedText(piece.text, Qt::ElideRight, right - x);
        drawWords(cut.isEmpty() || cut == ellipsis ? (x + ellipsisWidth <= right ? ellipsis : QString()) : cut);
        return;
    }
}

void ChannelBar::setCarriedBy(const QString& home, const QString& alias) {
    if (home == carriedHome_ && alias == carriedAlias_) return;
    carriedHome_ = home;
    carriedAlias_ = shows_ == Shows::Conversation ? alias : QString();
    setToolTip(synapsys::ui::plainToolTip(carriedAlias_.isEmpty() ? name_ : name_ + QLatin1Char('\n') + carriedByText()));
    update();
}

QString ChannelBar::carriedByText() const {
    if (carriedAlias_.isEmpty()) return {};
    // One call: a name holding "%2" stays a name.
    return QCoreApplication::translate("ChannelBar", "label.carriedBy").arg(carriedHome_, carriedAlias_);
}

void ChannelBar::setNewMessageButton(bool shown) {
    newMessageWanted_ = shown;
    refreshNewMessage();
}

void ChannelBar::setInfoButton(bool shown) {
    if (!shown) info_->setChecked(false);
    if (shown == info_->isVisible()) return;
    info_->setVisible(shown);
    refit();
}

void ChannelBar::paintCarriedBy(QPainter& p, int x, int right) const {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QFont meta = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
    const QFontMetrics fm(meta);
    const int mid = height() / 2;
    constexpr int kIcon = 14, kBadge = 16, kGap = 6;

    // The triquetra, then the words with each server's badge before its name, cut short where the room ends.
    if (x + kIcon > right) return;
    p.drawPixmap(QPoint(x, mid - kIcon / 2), synapsys::ui::iconPixmap(u"plexus", kIcon, colors.color(QStringLiteral("chip-on-text")),
                                                                     devicePixelRatioF()));
    x += kIcon + kGap;

    // The words around the two names, as the language puts them: "%1" and "%2" where the badges and names go.
    const QString pattern = QCoreApplication::translate("ChannelBar", "label.carriedBy");
    struct Piece { QString text; QString server; };
    QList<Piece> pieces;
    int from = 0;
    for (int i = 0; i + 1 < pattern.size(); ++i) {
        if (pattern.at(i) != QLatin1Char('%') || (pattern.at(i + 1) != QLatin1Char('1') && pattern.at(i + 1) != QLatin1Char('2'))) continue;
        if (i > from) pieces.append({ pattern.mid(from, i - from), QString() });
        pieces.append({ QString(), pattern.at(i + 1) == QLatin1Char('1') ? carriedHome_ : carriedAlias_ });
        from = i + 2;
        ++i;
    }
    if (from < pattern.size()) pieces.append({ pattern.mid(from), QString() });

    // Too long for the room: the words after the last name go first (" · end-to-end encrypted"), then what still does
    // not fit is cut with an ellipsis; never cut off without one.
    const auto runWidth = [&](const QList<Piece>& run) {
        int w = 0;
        for (const Piece& piece : run) w += piece.server.isNull() ? fm.horizontalAdvance(piece.text) : kBadge + 4 + fm.horizontalAdvance(piece.server);
        return w;
    };
    if (x + runWidth(pieces) > right && pieces.size() > 1 && pieces.last().server.isNull()) pieces.removeLast();
    const QString ellipsis(QChar(0x2026));
    const int ellipsisWidth = fm.horizontalAdvance(ellipsis);

    p.setFont(meta);
    p.setPen(colors.color(QStringLiteral("text-muted")));
    const auto drawWords = [&](const QString& words) {
        p.drawText(QRect(x, 0, fm.horizontalAdvance(words) + 1, height()), Qt::AlignLeft | Qt::AlignVCenter, words);
        x += fm.horizontalAdvance(words);
    };
    for (const Piece& piece : std::as_const(pieces)) {
        if (!piece.server.isNull()) {
            // A badge only with room for it and at least an ellipsis after it.
            if (x + kBadge + 4 + ellipsisWidth > right) {
                if (x + ellipsisWidth <= right) drawWords(ellipsis);
                return;
            }
            synapsys::ui::plexus::paintBadge(&p, QRectF(x, mid - kBadge / 2, kBadge, kBadge), piece.server, 4);
            x += kBadge + 4;
            p.setPen(colors.color(QStringLiteral("text-muted")));
        }
        const QString words = piece.server.isNull() ? piece.text : piece.server;
        if (x + fm.horizontalAdvance(words) <= right) {
            drawWords(words);
            continue;
        }
        const QString cut = fm.elidedText(words, Qt::ElideRight, right - x);
        drawWords(cut.isEmpty() || cut == ellipsis ? (x + ellipsisWidth <= right ? ellipsis : QString()) : cut);
        return;
    }
}

void ChannelBar::setNotebook(const QString& name, const QString& note) {
    setConversation(name);
    shows_ = Shows::Notebook;
    verify_->hide();
    refreshMore();
    note_ = note;
    update();
}

void ChannelBar::clear() {
    leaveFriends();
    shows_ = Shows::Nothing;
    setHubButtons(false);
    verify_->hide();
    carriedAlias_.clear();
    setInfoButton(false);
    refreshMore();

    name_.clear();
    trail_.clear();
    note_.clear();
    path_.clear();
    pathBoxes_.clear();

    setTabs({}, -1);
    setNavigator(QString());
    setModeration(QString(), QString(), false);
    setToolTip(QString());
    update();
}

void ChannelBar::setTrail(const QString& place) {
    if (place == trail_) return;

    trail_ = place;
    setToolTip(synapsys::ui::plainToolTip(trail_.isEmpty() ? name_ : trail_));
    setMouseTracking(!trail_.isEmpty());
    if (trail_.isEmpty()) unsetCursor();
    back_ = QRect();
    update();
}

void ChannelBar::setTabs(const QStringList& names, int current, const QStringList& icons) {
    if (names != tabNames_ || icons != tabIcons_) {
        tabNames_ = names;
        tabIcons_ = icons;
        // Out of the row at once, not when deleted: until then the row would be measured with them.
        for (QAbstractButton* b : tabGroup_->buttons()) {
            tabGroup_->removeButton(b);
            tabs_->layout()->removeWidget(b);
            b->hide();
            b->deleteLater();
        }

        for (int i = 0; i < names.size(); ++i) {
            auto* tab = new synapsys::ui::BoldSafe<QPushButton>(names[i], tabs_);
            tab->setObjectName(QStringLiteral("channelBarTab"));
            if (i < icons.size()) {
                tab->setText(QString());
                tab->setIcon(synapsys::ui::themedIcon(icons[i]));
                tab->setIconSize(QSize(15, 15));
                tab->setToolTip(names[i]);
                tab->setAccessibleName(names[i]);
                tab->setProperty("iconOnly", true);
            }
            tab->setCheckable(true);
            tab->setCursor(Qt::PointingHandCursor);
            tab->setFocusPolicy(Qt::NoFocus);
            tabGroup_->addButton(tab, i);
            tabs_->layout()->addWidget(tab);
        }
    }

    if (QAbstractButton* picked = tabGroup_->button(current)) picked->setChecked(true);
    applyCompact();
    refit();
}

void ChannelBar::setNavigator(const QString& span) {
    spanText_ = span;
    span_->setText(span);
    navigator_->setVisible(!span.isEmpty() && (shows_ == Shows::Channel || shows_ == Shows::MyCalendar));
    applyCompact();
    refit();
}

void ChannelBar::setNote(const QString& note) {
    if (note == note_) return;
    note_ = note;

    // Cut short where it does not fit: whole on hover.
    setToolTip(synapsys::ui::plainToolTip(note_.isEmpty() ? name_ : name_ + QLatin1Char('\n') + note_));
    update();
}

int ChannelBar::nameWidth() const {
    return nameWidthFor(compact_);
}

int ChannelBar::nameWidthFor(bool compact) const {
    if (compact) return 0;

    QFont nameFont = font();
    nameFont.setWeight(QFont::DemiBold);
    const QFontMetrics fm(nameFont);
    return fm.horizontalAdvance(fm.elidedText(name_, Qt::ElideRight, kNavigatedName));
}

void ChannelBar::placeNavigator() {
    // The glyph, the name, and a line between gaps, before it.
    const int room = navigator_->isVisible() || !friendTabs_->isHidden() ? kGlyph + 9 + nameWidth() + 2 * kSeparatorGap + 1 : 0;
    nameRoom_->changeSize(room, 0, QSizePolicy::Fixed, QSizePolicy::Minimum);
    if (layout()) layout()->invalidate();
}

int ChannelBar::currentTab() const {
    return tabNames_.isEmpty() ? -1 : tabGroup_->checkedId();
}

void ChannelBar::setPath(const QStringList& places) {
    if (places == path_) return;

    path_ = places;
    pathBoxes_.clear();
    setToolTip(synapsys::ui::plainToolTip(path_.isEmpty() ? name_ : name_ + QStringLiteral(" / ") + path_.join(QStringLiteral(" / "))));
    setMouseTracking(!path_.isEmpty() || !trail_.isEmpty());
    if (path_.isEmpty()) unsetCursor();
    update();
}

void ChannelBar::contextMenuEvent(QContextMenuEvent* event) {
    // A conversation's header stands for the person in it (17h): their menu.
    if (shows_ == Shows::Conversation) {
        emit conversationMenuRequested(event->globalPos());
        event->accept();
        return;
    }
    QWidget::contextMenuEvent(event);
}

void ChannelBar::mousePressEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    if (!trail_.isEmpty() && event->button() == Qt::LeftButton && back_.contains(pos)) {
        emit backRequested();
        event->accept();
        return;
    }

    for (int i = 0; i < pathBoxes_.size(); ++i) {
        if (event->button() != Qt::LeftButton || !pathBoxes_[i].contains(pos)) continue;
        emit pathClicked(i);
        event->accept();
        return;
    }

    QWidget::mousePressEvent(event);
}

void ChannelBar::mouseMoveEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    bool leads = !trail_.isEmpty() && back_.contains(pos);
    for (const QRect& box : std::as_const(pathBoxes_)) leads = leads || box.contains(pos);

    if (!trail_.isEmpty() || !path_.isEmpty()) setCursor(leads ? Qt::PointingHandCursor : Qt::ArrowCursor);
    QWidget::mouseMoveEvent(event);
}

void ChannelBar::paintEvent(QPaintEvent* event) {
    QWidget::paintEvent(event);
    if (shows_ == Shows::Nothing) return;

    // Inside a channel: the way back to it, by its name, then where.
    if (!trail_.isEmpty() && shows_ == Shows::Channel) {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        QColor muted = palette().text().color();
        muted.setAlpha(160);
        const int mid = height() / 2;
        const int left = nameLeft();
        int x = left;

        p.setPen(QPen(muted, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(QPolygon({ QPoint(x + 9, mid - 6), QPoint(x + 3, mid), QPoint(x + 9, mid + 6) }));
        x += 16;

        QFont small = font();
        small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
        const QFontMetrics sm(small);
        const QString name = sm.elidedText(name_, Qt::ElideRight, 160);
        p.setFont(small);
        p.drawText(QRect(x, 0, sm.horizontalAdvance(name), height()), Qt::AlignLeft | Qt::AlignVCenter, name);
        back_ = QRect(left - 4, 0, x + sm.horizontalAdvance(name) - left + 8, height());
        x += sm.horizontalAdvance(name) + 8;

        QColor faint = muted;
        faint.setAlpha(100);
        p.setPen(faint);
        p.drawText(QRect(x, 0, sm.horizontalAdvance(QStringLiteral("/")), height()), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("/"));
        x += sm.horizontalAdvance(QStringLiteral("/")) + 8;

        QFont placeFont = font();
        placeFont.setWeight(QFont::DemiBold);
        const QFontMetrics fm(placeFont);
        const int right = nameRight();
        const int width = std::max(0, right - x);

        p.setFont(placeFont);
        p.setPen(palette().text().color());
        p.drawText(QRect(x, 0, width, height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(trail_, Qt::ElideRight, width));
        return;
    }

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    QColor muted = palette().text().color();
    muted.setAlpha(150);

    int x = nameLeft();
    const QRect glyph(x, (height() - kGlyph) / 2, kGlyph, kGlyph);
    if (shows_ == Shows::Channel) {
        p.drawPixmap(glyph, ChannelItemDelegate::typeGlyph(type_, kGlyph, muted, devicePixelRatioF()));
    } else if (shows_ == Shows::Notebook) {
        p.drawPixmap(glyph, synapsys::ui::iconPixmap(u"notebook", kGlyph, muted, devicePixelRatioF()));
    } else if (shows_ == Shows::MyCalendar) {
        p.drawPixmap(glyph, synapsys::ui::iconPixmap(u"calendar", kGlyph, muted, devicePixelRatioF()));
    } else if (shows_ == Shows::Requests) {
        p.drawPixmap(glyph, synapsys::ui::iconPixmap(u"mail", kGlyph, muted, devicePixelRatioF()));
    } else if (shows_ == Shows::Friends) {
        p.drawPixmap(glyph, synapsys::ui::iconPixmap(u"friends", kGlyph, muted, devicePixelRatioF()));
    } else if (shows_ == Shows::Hub) {
        const auto type = hubCall_ != synapsys::model::ChannelType::Text ? hubCall_
                        : hubAnnouncement_ ? synapsys::model::ChannelType::Announcements : synapsys::model::ChannelType::Text;
        p.drawPixmap(glyph, ChannelItemDelegate::typeGlyph(type, kGlyph, muted, devicePixelRatioF()));
    } else {
        // A conversation is with someone: '@' and their name.
        QFont at = font();
        at.setPixelSize(kGlyph);
        at.setWeight(QFont::DemiBold);
        p.setFont(at);
        p.setPen(muted);
        p.drawText(glyph, Qt::AlignCenter, QStringLiteral("@"));
    }
    x = glyph.right() + 9;

    QFont nameFont = font();
    nameFont.setWeight(QFont::DemiBold);
    const QFontMetrics fm(nameFont);
    p.setFont(nameFont);
    p.setPen(palette().text().color());

    // Clear of the buttons at the right end, and of how a conversation's keys stand after the name.
    const int right = nameRight();
    const int width = std::max(0, right - x - (shows_ == Shows::Conversation ? verifyRoom() : 0));
    const bool navigated = navigator_->isVisible() || shows_ == Shows::Friends;
    const bool carried = (shows_ == Shows::Conversation && !carriedAlias_.isEmpty()) || shows_ == Shows::Hub;
    const bool noted = (!note_.isEmpty() && !navigated && path_.isEmpty()
                        && (shows_ == Shows::Channel || shows_ == Shows::Notebook || shows_ == Shows::Requests))
                    || carried;
    const QString name = compact_ && navigated ? QString()
                       : fm.elidedText(name_, Qt::ElideRight, path_.isEmpty() && !navigated && !noted ? width : std::min(width, kNavigatedName));
    p.drawText(QRect(x, 0, width, height()), Qt::AlignLeft | Qt::AlignVCenter, name);

    // A line between the name and the navigator or the note.
    if (navigated || noted) {
        const int line = x + fm.horizontalAdvance(name) + kSeparatorGap;
        QColor faint = muted;
        faint.setAlpha(70);
        p.fillRect(QRect(line, (height() - 20) / 2, 1, 20), faint);

        // A linked server's person: the servers that carry the conversation, in what is left.
        if (shows_ == Shows::Hub) {
            paintHubChip(p, line + 1 + kSeparatorGap, right);
        } else if (carried) {
            paintCarriedBy(p, line + 1 + kSeparatorGap, right);
        } else if (noted) {
            // The note in what is left, muted.
            const int from = line + 1 + kSeparatorGap;
            const int room = std::max(0, right - from);
            p.setFont(font());
            p.setPen(muted);
            p.drawText(QRect(from, 0, room, height()), Qt::AlignLeft | Qt::AlignVCenter,
                       QFontMetrics(font()).elidedText(note_, Qt::ElideRight, room));
        }
    }

    if (path_.isEmpty() || shows_ != Shows::Channel) return;

    // Where in the channel: each place smaller, the ones before the last leading back to them.
    x += fm.horizontalAdvance(name) + 10;
    QFont small = font();
    small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
    const QFontMetrics sm(small);
    p.setFont(small);
    QColor faint = muted;
    faint.setAlpha(100);

    pathBoxes_.clear();

    for (int i = 0; i < path_.size() && x < right; ++i) {
        const bool last = i == path_.size() - 1;
        p.setPen(faint);
        p.drawText(QRect(x, 0, sm.horizontalAdvance(QStringLiteral("/")), height()), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("/"));
        x += sm.horizontalAdvance(QStringLiteral("/")) + 10;

        // The last takes what is left; the others a fair share.
        const int room = std::max(0, right - x);
        const QString place = sm.elidedText(path_[i], Qt::ElideRight, last ? room : std::min(room, 180));
        p.setPen(last ? palette().text().color() : muted);
        p.drawText(QRect(x, 0, room, height()), Qt::AlignLeft | Qt::AlignVCenter, place);

        if (!last) pathBoxes_.append(QRect(x - 4, 0, sm.horizontalAdvance(place) + 8, height()));
        x += sm.horizontalAdvance(place) + 10;
    }
}
