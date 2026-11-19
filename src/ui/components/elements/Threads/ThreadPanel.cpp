#include "ThreadPanel.h"
#include "src/theme/Typography.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/ui/components/elements/Sidebar/PanelButton.h"
#include "src/ui/components/elements/Sidebar/ServerHeader.h"
#include "src/ui/components/views/UiMessageView.h"

#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QPainter>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    constexpr int kPad   = 12;
    constexpr int kGlyph = 18;
}

/**
 * @class ThreadPanelHeader
 * @brief The thread's glyph and name, and under the name its channel and following, elided to fit.
 */
class ThreadPanelHeader : public QWidget {
public:
    explicit ThreadPanelHeader(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("threadPanelHeader"));
        setAttribute(Qt::WA_StyledBackground, true);
        setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
        // As tall as the bars across the top.
        setFixedHeight(ServerHeader::lineHeight());
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    }

    void set(const QString& name, const QString& channelName, int followers, const QString& state, bool archived, bool isPrivate) {
        archived_ = archived;
        private_ = isPrivate;
        name_ = name;
        channel_ = channelName;
        followers_ = followers;
        state_ = state;
        line_.clear();
        setToolTip(synapsys::ui::plainToolTip(name_));
        update();
    }

    /** @brief A hub thread's header: @p title over @p line, nothing else. */
    void setHub(const QString& title, const QString& line) {
        set(title, QString(), 0, QString(), false, false);
        line_ = line;
        update();
    }

    /** @brief The first of the buttons laid over its right end, where the text stops. */
    QWidget* buttons = nullptr;

protected:
    void paintEvent(QPaintEvent* event) override {
        QWidget::paintEvent(event);
        if (name_.isEmpty()) return;

        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const auto& colors = synapsys::theme::ThemeColors::instance();
        QColor muted = palette().text().color();
        muted.setAlpha(150);

        const QRect glyph(kPad, (height() - kGlyph) / 2, kGlyph, kGlyph);
        p.drawPixmap(glyph, ChannelItemDelegate::threadGlyph(kGlyph, muted, devicePixelRatioF()));

        const int x = glyph.right() + 9;
        const int width = std::max(0, (buttons ? buttons->x() : this->width()) - x - 6);

        QFont nameFont = font();
        nameFont.setWeight(QFont::DemiBold);
        const QFontMetrics nfm(nameFont);

        QFont small = font();
        small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
        const QFontMetrics sfm(small);
        const int top = (height() - nfm.height() - 1 - sfm.height()) / 2;

        // Locked or archived: said in a chip after the name, which gives up room for it.
        QRect chip;
        const QFont badge = synapsys::theme::textFont(synapsys::theme::Text::Badge, font());
        const QFontMetrics bfm(badge);
        if (!state_.isEmpty()) {
            const int chipW = kChipIcon + 4 + bfm.horizontalAdvance(state_) + 2 * 6;
            const int nameW = std::min(nfm.horizontalAdvance(name_), std::max(0, width - chipW - 8));
            chip = QRect(x + nameW + 8, top + (nfm.height() - kChipH) / 2, chipW, kChipH);
        }
        const int nameWidth = chip.isNull() ? width : std::max(0, chip.left() - 8 - x);

        p.setFont(nameFont);
        p.setPen(palette().text().color());
        p.drawText(QRect(x, top, nameWidth, nfm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                   nfm.elidedText(name_, Qt::ElideRight, nameWidth));

        if (!chip.isNull()) {
            p.setPen(QPen(colors.color(QStringLiteral("border-hover")), 1));
            p.setBrush(colors.color(QStringLiteral("hover-surface")));
            p.drawRoundedRect(QRectF(chip).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
            const QColor ink = colors.color(QStringLiteral("text-muted"));
            p.drawPixmap(chip.left() + 6, chip.top() + (kChipH - kChipIcon) / 2,
                         synapsys::ui::iconPixmap(archived_ ? u"inbox" : u"lock", kChipIcon, ink, devicePixelRatioF()));
            p.setFont(badge);
            p.setPen(ink);
            p.drawText(QRect(chip.left() + 6 + kChipIcon + 4, chip.top(), chip.width() - 12 - kChipIcon - 4, kChipH),
                       Qt::AlignLeft | Qt::AlignVCenter, state_);
        }

        const QString under = !line_.isEmpty() ? line_
            : QCoreApplication::translate("ThreadPanel", private_ ? "label.privateThreadIn" : "label.threadIn").arg(channel_)
                  + QStringLiteral(" · ")
                  + QCoreApplication::translate("ThreadPanel", "label.threadFollowers").arg(followers_);
        p.setFont(small);
        p.setPen(colors.color(QStringLiteral("text-muted")));
        p.drawText(QRect(x, top + nfm.height() + 1, width, sfm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                   sfm.elidedText(under, Qt::ElideRight, width));
    }

private:
    static constexpr int kChipH = 18;
    static constexpr int kChipIcon = 11;

    QString name_;
    QString channel_;
    int followers_ = 0;
    QString state_;
    QString line_;   ///< A hub thread's line instead of its channel and following.
    bool archived_ = false;
    bool private_ = false;
};

ThreadPanel::ThreadPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("threadPanel"));

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(6);

    header_ = new ThreadPanelHeader(this);
    auto* row = new QHBoxLayout(header_);
    row->setContentsMargins(kPad, 0, 8, 0);
    row->setSpacing(2);
    row->addStretch(1);

    menu_ = new PanelButton(QStringLiteral(":/icons/assets/icons/more.svg"), QStringLiteral("text-bright"), header_);
    menu_->setObjectName(QStringLiteral("threadPanelMenu"));
    close_ = new PanelButton(QStringLiteral(":/icons/assets/icons/close.svg"), QStringLiteral("text-bright"), header_);
    close_->setObjectName(QStringLiteral("threadPanelClose"));

    row->addWidget(menu_);
    row->addWidget(close_);
    header_->buttons = menu_;

    connect(menu_, &QToolButton::clicked, this, &ThreadPanel::menuRequested);
    connect(close_, &QToolButton::clicked, this, &ThreadPanel::closeRequested);
    column->addWidget(header_);

    view_ = new UiMessageView(this);
    view_->setObjectName(QStringLiteral("threadMessages"));
    // As wide as the column gives: the column, not the messages, says how wide.
    view_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    column->addWidget(view_, 1);

    input_ = new DynQTextEdit(this);
    input_->setObjectName(QStringLiteral("threadInput"));
    input_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    input_->setMinimumHeight(32);
    input_->setMaximumHeight(200);
    column->addWidget(input_);

    changeEvent(nullptr);
}

void ThreadPanel::setThread(const QString& name, const QString& channelName, int followers, const QString& state, bool archived,
                            bool isPrivate) {
    // A channel's thread again after a hub's (setHubThread()): its menu back.
    menu_->show();
    header_->buttons = menu_;
    header_->set(name, channelName, followers, state, archived, isPrivate);
}

void ThreadPanel::setHeaderVisible(bool visible) {
    header_->setVisible(visible);
}

void ThreadPanel::setHubThread(const QString& title, const QString& line) {
    menu_->hide();
    header_->buttons = close_;
    header_->setHub(title, line);
}

void ThreadPanel::changeEvent(QEvent* event) {
    if (!event || event->type() == QEvent::LanguageChange) {
        menu_->setToolTip(QCoreApplication::translate("ThreadPanel", "tooltip.threadMenu"));
        menu_->setAccessibleName(menu_->toolTip());
        close_->setToolTip(QCoreApplication::translate("ThreadPanel", "tooltip.closeThread"));
        close_->setAccessibleName(close_->toolTip());
        header_->update();
    }

    if (event) QWidget::changeEvent(event);
}
