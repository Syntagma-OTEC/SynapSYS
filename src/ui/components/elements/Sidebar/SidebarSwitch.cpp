#include "SidebarSwitch.h"
#include "src/ui/BoldSafe.h"
#include "src/theme/WallpaperSurface.h"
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

    protected:
        void paintEvent(QPaintEvent* event) override {
            QPushButton::paintEvent(event);
            if (count_ <= 0) return;

            QPainter p(this);
            UnreadBadge::paint(&p, rect().adjusted(0, 0, 2, 0), count_, font());
        }

    private:
        QString label() const { return count_ > 99 ? QStringLiteral("99+") : QString::number(count_); }
        int count_ = 0;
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
    messages_ = new TabButton(this);
    channels_->setChecked(true);
    row->addWidget(channels_, 1);
    row->addWidget(messages_, 1);

    auto* group = new QButtonGroup(this);
    group->setExclusive(true);
    group->addButton(channels_);
    group->addButton(messages_);
    connect(group, &QButtonGroup::buttonClicked, this, [this](QAbstractButton* button) {
        setPage(button == messages_ ? Page::Messages : Page::Channels);
    });

    retranslate();
}

void SidebarSwitch::setPage(Page page) {
    (page == Page::Messages ? messages_ : channels_)->setChecked(true);
    if (page_ == page) return;
    page_ = page;
    emit pageChanged(page_);
}

void SidebarSwitch::setUnreadCount(int count) {
    static_cast<TabButton*>(messages_)->setCount(count);
}

void SidebarSwitch::retranslate() {
    channels_->setText(tr("button.sidebarChannels"));
    messages_->setText(tr("button.sidebarMessages"));
    messages_->setToolTip(tr("tooltip.sidebarMessages"));
}
