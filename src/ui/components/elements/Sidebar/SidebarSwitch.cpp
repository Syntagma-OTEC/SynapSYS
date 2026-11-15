#include "SidebarSwitch.h"
#include "src/ui/BoldSafe.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Icons.h"
#include "src/ui/components/views/UnreadBadge.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QPainter>
#include <QPushButton>

namespace {
    /**
     * @class TabButton
     * @brief A tab that can carry the red count pill at its end.
     */
    class TabButton : public synapsys::ui::BoldSafe<QPushButton> {
    public:
        explicit TabButton(QWidget* parent) : synapsys::ui::BoldSafe<QPushButton>(parent) {
            setProperty("class", "sidebarTab");
            setCheckable(true);
            setFocusPolicy(Qt::NoFocus);
            setCursor(Qt::PointingHandCursor);
        }

        /** @param count Unseen messages to show; 0 for none. */
        void setCount(int count) {
            if (count_ == count) return;
            count_ = count;

            // The text moves over to make room for the pill, rather than running under it.
            const int room = count_ > 0 ? fontMetrics().horizontalAdvance(label()) + 22 : 0;
            setStyleSheet(room > 0 ? QStringLiteral("padding-right: %1px;").arg(room) : QString());
            update();
        }

        /** @param on Whether the dot for unread hub posts shows (17g-5). */
        void setDot(bool on) {
            if (dot_ == on) return;
            dot_ = on;
            update();
        }

    protected:
        void paintEvent(QPaintEvent* event) override {
            QPushButton::paintEvent(event);

            // The board's dot: 7 px, 5 px from the top, 12 px from the right, in the unread color.
            if (dot_) {
                QPainter p(this);
                p.setRenderHint(QPainter::Antialiasing, true);
                p.setPen(Qt::NoPen);
                p.setBrush(synapsys::theme::ThemeColors::instance().color(QStringLiteral("danger")));
                p.drawEllipse(QRectF(width() - 12 - 7, 5, 7, 7));
            }
            if (count_ <= 0) return;

            QPainter p(this);
            UnreadBadge::paint(&p, rect().adjusted(0, 0, 2, 0), count_, font());
        }

    private:
        QString label() const { return count_ > 99 ? QStringLiteral("99+") : QString::number(count_); }
        int count_ = 0;
        bool dot_ = false;
    };
}

SidebarSwitch::SidebarSwitch(QWidget* parent) : QWidget(parent) {
    setObjectName("sidebarSwitch");
    setAttribute(Qt::WA_StyledBackground, true);

    // One card like the panels above and below it, so a wallpaper shows through it the same way.
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(3, 3, 3, 3);
    row->setSpacing(3);

    channels_ = new TabButton(this);
    hubs_ = new TabButton(this);
    messages_ = new TabButton(this);
    personal_ = new TabButton(this);
    channels_->setChecked(true);
    hubs_->hide();   // until the server hosts or takes part in a hub (D2)
    for (QPushButton* tab : { channels_, hubs_, messages_, personal_ }) {
        tab->setIconSize(QSize(18, 18));
        row->addWidget(tab, 1);
    }

    auto* group = new QButtonGroup(this);
    group->setExclusive(true);
    group->addButton(channels_);
    group->addButton(hubs_);
    group->addButton(messages_);
    group->addButton(personal_);
    connect(group, &QButtonGroup::buttonClicked, this, [this](QAbstractButton* button) {
        setPage(button == messages_ ? Page::Messages : button == personal_ ? Page::Personal
                : button == hubs_ ? Page::Hubs : Page::Channels);
    });
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, &SidebarSwitch::refreshIcons);

    retranslate();
    refreshIcons();
}

void SidebarSwitch::setPersonalShown(bool shown) {
    personal_->setVisible(shown);
}

void SidebarSwitch::setHubsShown(bool shown) {
    if (shown == !hubs_->isHidden()) return;
    hubs_->setVisible(shown);
    if (!shown && page_ == Page::Hubs) setPage(Page::Channels);
}

bool SidebarSwitch::hubsShown() const {
    return !hubs_->isHidden();
}

void SidebarSwitch::setHubsUnread(bool unread) {
    static_cast<TabButton*>(hubs_)->setDot(unread);
}

void SidebarSwitch::setPage(Page page) {
    if (page == Page::Hubs && hubs_->isHidden()) page = Page::Channels;
    (page == Page::Messages ? messages_ : page == Page::Personal ? personal_ : page == Page::Hubs ? hubs_ : channels_)->setChecked(true);
    if (page_ == page) return;
    page_ = page;
    emit pageChanged(page_);
}

void SidebarSwitch::setUnreadCount(int count) {
    static_cast<TabButton*>(messages_)->setCount(count);
}

void SidebarSwitch::retranslate() {
    // Icons only: the names are what the pointer and a screen reader are told.
    channels_->setToolTip(tr("button.sidebarChannels"));
    channels_->setAccessibleName(tr("button.sidebarChannels"));
    hubs_->setToolTip(tr("tooltip.sidebarHubs"));
    hubs_->setAccessibleName(tr("button.sidebarHubs"));
    messages_->setToolTip(tr("tooltip.sidebarMessages"));
    messages_->setAccessibleName(tr("button.sidebarMessages"));
    personal_->setToolTip(tr("button.sidebarPersonal"));
    personal_->setAccessibleName(tr("button.sidebarPersonal"));
}

void SidebarSwitch::refreshIcons() {
    using synapsys::theme::ThemeColors;
    const QColor muted = ThemeColors::instance().color("text-muted");
    const QColor bright = ThemeColors::instance().color("text-bright");
    const qreal ratio = devicePixelRatioF();
    const auto icon = [&](QStringView name) {
        QIcon both;
        both.addPixmap(synapsys::ui::iconPixmap(name, 18, muted, ratio), QIcon::Normal, QIcon::Off);
        both.addPixmap(synapsys::ui::iconPixmap(name, 18, bright, ratio), QIcon::Normal, QIcon::On);
        return both;
    };
    channels_->setIcon(icon(u"channel-types/text"));
    hubs_->setIcon(icon(u"plexus"));
    messages_->setIcon(icon(u"dm"));
    personal_->setIcon(icon(u"notebook"));
}
