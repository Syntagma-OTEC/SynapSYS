#include "UiMessageView.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/models/UiMessageModel.h"

#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QRandomGenerator>
#include <QScrollBar>
#include <QTimer>
#include <QToolButton>

#include <functional>

#include <algorithm>

namespace {
    /** @brief Space kept under the newest message, so it does not touch the list's edge. */
    constexpr int kBottomGap = 10;

    /** @brief How far a step of the wheel or an arrow key scrolls. */
    constexpr int kScrollStep = 24;

    /** @return Whether a change to any of these can change a message's height. */
    bool changesHeight(const QList<int>& roles) {
        static const QList<int> sized = {
            UiMessageModel::ContentRole, UiMessageModel::EditedRole, UiMessageModel::DeletedRole,
            UiMessageModel::LinkPreviewRole, UiMessageModel::LinkPreviewImageRole, UiMessageModel::BodyRole,
            UiMessageModel::ReplyRefRole, UiMessageModel::DaySeparatorRole, UiMessageModel::AttachmentsRole,
            UiMessageModel::FilesRole, UiMessageModel::PostersRole, UiMessageModel::ContinuationRole,
            UiMessageModel::NewMessagesRole, UiMessageModel::ThreadIdRole, UiMessageModel::CardRole,
            UiMessageModel::ForumStateRole, UiMessageModel::ReflexCardRole, UiMessageModel::BlockedRole,
            UiMessageModel::SendStateRole,
        };
        return roles.isEmpty() || std::any_of(roles.cbegin(), roles.cend(), [](int role) { return sized.contains(role); });
    }
}

/**
 * @class NewMessagesBar
 * @brief "New messages", across the top of the list: a click jumps to them, the cross puts the line away.
 */
class NewMessagesBar : public QWidget {
public:
    NewMessagesBar(QWidget* parent, std::function<void()> onJump, std::function<void()> onDismiss)
        : QWidget(parent), onJump_(std::move(onJump)) {
        setObjectName(QStringLiteral("newMessagesBar"));
        setCursor(Qt::PointingHandCursor);

        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(12, 0, 4, 0);
        row->setSpacing(6);

        label_ = new QLabel(this);
        jump_ = new QLabel(this);
        dismiss_ = new QToolButton(this);
        dismiss_->setText(QStringLiteral("\u2715"));
        dismiss_->setAutoRaise(true);
        dismiss_->setCursor(Qt::ArrowCursor);
        for (QWidget* w : std::initializer_list<QWidget*>{ label_, jump_, dismiss_ })
            w->setStyleSheet(QStringLiteral("color: white; background: transparent; border: none; font-weight: bold;"));

        row->addWidget(label_);
        row->addStretch(1);
        row->addWidget(jump_);
        row->addWidget(dismiss_);

        QObject::connect(dismiss_, &QToolButton::clicked, this, [onDismiss = std::move(onDismiss)] { onDismiss(); });
        retranslate();
        hide();
    }

    void retranslate() {
        label_->setText(QCoreApplication::translate("UiMessageView", "label.newMessagesBar"));
        jump_->setText(QCoreApplication::translate("UiMessageView", "button.jumpToNewMessages"));
        dismiss_->setToolTip(QCoreApplication::translate("UiMessageView", "tooltip.markNewMessagesRead"));
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(synapsys::theme::ThemeColors::instance().color(QStringLiteral("danger")));

        // Square along the top edge of the list, round below.
        const QRectF r = rect();
        p.drawRoundedRect(r.adjusted(0, -6, 0, 0), 6, 6);
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) { onJump_(); event->accept(); return; }
        QWidget::mousePressEvent(event);
    }

private:
    std::function<void()> onJump_;
    QLabel* label_ = nullptr;
    QLabel* jump_ = nullptr;
    QToolButton* dismiss_ = nullptr;
};

/**
 * @class PresentBar
 * @brief "You are viewing older messages", along the bottom of the list: a click goes back to the present.
 */
class PresentBar : public QWidget {
public:
    static constexpr int kHeight = 30;

    PresentBar(QWidget* parent, std::function<void()> onClick) : QWidget(parent), onClick_(std::move(onClick)) {
        setObjectName(QStringLiteral("presentBar"));
        setCursor(Qt::PointingHandCursor);

        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(12, 0, 12, 0);
        row->setSpacing(6);

        label_ = new QLabel(this);
        jump_ = new QLabel(this);

        row->addWidget(label_);
        row->addStretch(1);
        row->addWidget(jump_);
        retranslate();
        restyle();
        hide();
    }

    void retranslate() {
        label_->setText(QCoreApplication::translate("UiMessageView", "label.viewingOlderMessages"));
        jump_->setText(QCoreApplication::translate("UiMessageView", "button.jumpToPresent"));
    }

    void restyle() {
        const auto& colors = synapsys::theme::ThemeColors::instance();
        label_->setStyleSheet(QStringLiteral("color: %1; background: transparent; border: none;")
                                  .arg(colors.color(QStringLiteral("text-muted")).name()));
        jump_->setStyleSheet(QStringLiteral("color: %1; background: transparent; border: none; font-weight: bold;")
                                 .arg(colors.color(QStringLiteral("text-bright")).name()));
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        const auto& colors = synapsys::theme::ThemeColors::instance();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        // Solid over a wallpaper: it floats over the rows, as the hover bar does.
        p.setPen(QPen(colors.color(QStringLiteral("border")), 1));
        p.setBrush(colors.color(QStringLiteral("bg-elevated")));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) { onClick_(); event->accept(); return; }
        QWidget::mousePressEvent(event);
    }

private:
    std::function<void()> onClick_;
    QLabel* label_ = nullptr;
    QLabel* jump_ = nullptr;
};

UiMessageView::UiMessageView(QWidget* parent) : QListView(parent) {
    // By the pixel: by the message, a tall last one could not be shown to its
    // end, and left a gap under it at the bottom of the list.
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    verticalScrollBar()->setSingleStep(kScrollStep);

    // Everything in it wraps to its width: it never scrolls sideways. Left to come as needed, a row
    // a pixel too wide in a narrow window brought a bar that took height, and with it the other bar.
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setViewportMargins(0, 0, scrollGutter(), kBottomGap);

    QScrollBar* bar = verticalScrollBar();
    connect(bar, &QScrollBar::valueChanged, this, [this, bar](int value) {
        // Detached, the bottom is only the end of what is loaded: nothing to follow.
        if (!pinning_) pinned_ = !detached_ && value >= bar->maximum();
        if (detached_ && !pinning_ && value >= bar->maximum() && bar->maximum() > 0) emit newerWanted();
        updateNewMessagesBar();
    });

    // Something above grew or shrank, or a message came: still at the bottom.
    connect(bar, &QScrollBar::rangeChanged, this, [this, bar](int, int maximum) {
        if (!pinned_) return;
        pinning_ = true;
        bar->setValue(maximum);
        pinning_ = false;
    });

    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed,
            viewport(), qOverload<>(&QWidget::update));

    newBar_ = new NewMessagesBar(this, [this] { jumpToNewMessages(); }, [this] {
        if (auto* m = qobject_cast<UiMessageModel*>(model())) m->clearNewMessagesLine();
    });
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed,
            newBar_, qOverload<>(&QWidget::update));

    presentBar_ = new PresentBar(this, [this] { emit presentWanted(); });
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed,
            presentBar_, [this] { presentBar_->restyle(); });
}

void UiMessageView::setDetached(bool detached) {
    if (detached == detached_) return;

    detached_ = detached;
    pinned_ = !detached;

    presentBar_->setVisible(detached);
    // Room under the last message for the bar, so it never covers it.
    setViewportMargins(0, viewportMargins().top(), viewportMargins().right(), bottomGap());
    placePresentBar();
}

void UiMessageView::setTopAligned(bool top) {
    if (top == topAligned_) return;
    topAligned_ = top;
    scheduleDelayedItemsLayout();
}

int UiMessageView::bottomGap() const {
    return kBottomGap + (detached_ ? PresentBar::kHeight + 8 : 0);
}

int UiMessageView::scrollGutter() const {
    // Narrower with the bar than without, a list just as tall as the view can
    // need the bar only while it is hidden: a picture grows with the width, the
    // bar comes, the picture shrinks and the bar goes, without end. Kept as wide
    // either way, it is never in two minds. The bar's track is see-through, so
    // the room it keeps shows as nothing.
    const QScrollBar* bar = verticalScrollBar();
    return bar->isVisibleTo(this) ? 0 : bar->sizeHint().width();
}

void UiMessageView::placePresentBar() {
    if (!detached_) return;

    const QRect area = viewport()->geometry();
    presentBar_->setGeometry(area.left() + 8, area.bottom() + 1 + bottomGap() - PresentBar::kHeight - 4,
                             area.width() - 16, PresentBar::kHeight);
    presentBar_->raise();
}

void UiMessageView::setModel(QAbstractItemModel* model) {
    if (this->model()) disconnect(this->model(), nullptr, this, nullptr);
    QListView::setModel(model);
    if (!model) return;

    // After the view has laid the change out, so the line's row is where it will be drawn.
    auto later = [this] { QMetaObject::invokeMethod(this, &UiMessageView::updateNewMessagesBar, Qt::QueuedConnection); };
    connect(model, &QAbstractItemModel::modelReset, this, later);
    connect(model, &QAbstractItemModel::rowsInserted, this, later);
    connect(model, &QAbstractItemModel::rowsRemoved, this, later);
    if (auto* m = qobject_cast<UiMessageModel*>(model))
        connect(m, &UiMessageModel::newMessagesLineChanged, this, later);
}

void UiMessageView::jumpToNewMessages() {
    auto* m = qobject_cast<UiMessageModel*>(model());
    if (!m || !m->hasNewMessages()) return;

    const int row = m->newMessagesRow();
    if (row < 0) {
        if (m->newMessagesAbove()) emit newMessagesAboveWanted();
        return;
    }

    scrollTo(m->index(row), QAbstractItemView::PositionAtTop);
    updateNewMessagesBar();
}

void UiMessageView::updateNewMessagesBar() {
    auto* m = qobject_cast<UiMessageModel*>(model());
    bool show = false;
    if (m && m->hasNewMessages() && m->rowCount() > 0) {
        const int row = m->newMessagesRow();
        // The line runs along the top of its row: out of view once that is above the list.
        show = row < 0 ? m->newMessagesAbove() : visualRect(m->index(row)).top() < 0;
    }

    if (show) {
        const QRect area = viewport()->geometry();
        newBar_->setGeometry(area.left(), area.top(), area.width(), 26);
        newBar_->raise();
    }

    newBar_->setVisible(show);
}

void UiMessageView::setChannelName(const QString& channelName, synapsys::model::ChannelType type) {
    channelName_ = channelName;
    channelType_ = type;
    startReached_ = false;
    welcomeLine_ = int(QRandomGenerator::global()->bounded(UiMessageDelegate::kWelcomeLines));
    pinned_ = true;

    if (auto* delegate = qobject_cast<UiMessageDelegate*>(itemDelegate())) delegate->setWelcome(QString(), 0);
    scheduleDelayedItemsLayout();
    viewport()->update();
}

void UiMessageView::historyStartReached() {
    if (startReached_ || channelName_.isEmpty()) return;

    startReached_ = true;
    // A streaming channel's chat sits beside its streams, too narrow for a welcome: none there.
    if (!isWelcomeShown()) return;
    if (auto* delegate = qobject_cast<UiMessageDelegate*>(itemDelegate())) delegate->setWelcome(channelName_, welcomeLine_, channelType_);
    // The first message is taller now, by the welcome above it.
    scheduleDelayedItemsLayout();
    viewport()->update();
}

void UiMessageView::historyStartUnknown() {
    if (!startReached_) return;

    startReached_ = false;
    if (auto* delegate = qobject_cast<UiMessageDelegate*>(itemDelegate())) delegate->setWelcome(QString(), 0);
    scheduleDelayedItemsLayout();
    viewport()->update();
}

bool UiMessageView::isWelcomeShown() const {
    return startReached_ && !channelName_.isEmpty() && channelType_ != synapsys::model::ChannelType::Streaming;
}

void UiMessageView::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && event->modifiers() == Qt::AltModifier) {
        const QModelIndex index = indexAt(event->position().toPoint());
        if (index.isValid()) {
            emit markUnreadClicked(index);
            event->accept();
            return;
        }
    }

    QListView::mousePressEvent(event);
}

void UiMessageView::resizeEvent(QResizeEvent* event) {
    QListView::resizeEvent(event);

    // Laying the list out moves the scroll bar and the margins, which resizes
    // the view again; done there and then, that comes straight back here, as
    // deep as the stack goes. Once the layout under way is over, then.
    if (layingOut_) {
        scheduleDelayedItemsLayout();
    } else {
        layingOut_ = true;
        doItemsLayout();
        layingOut_ = false;
    }

    updateNewMessagesBar();
    placePresentBar();
}

void UiMessageView::updateGeometries() {
    const bool outer = !layingOut_;
    layingOut_ = true;
    QListView::updateGeometries();

    if (adjustingMargin_) {
        layingOut_ = !outer;
        return;
    }

    // As much room above as the messages leave, so they sit against the bottom,
    // and the scroll bar's room on the right whether it shows or not.
    int spare = 0;
    if (!topAligned_ && model() && model()->rowCount() > 0) {
        const int available = maximumViewportSize().height() + viewportMargins().top();
        spare = std::max(0, available - contentsSize().height());
    }

    const int gutter = scrollGutter();
    if (spare != viewportMargins().top() || gutter != viewportMargins().right()) {
        adjustingMargin_ = true;
        setViewportMargins(0, spare, gutter, bottomGap());
        adjustingMargin_ = false;
        // Not while the view is still being built: the bars come last.
        if (newBar_) updateNewMessagesBar();
        if (presentBar_) placePresentBar();
    }

    layingOut_ = !outer;
}

void UiMessageView::dataChanged(const QModelIndex& topLeft, const QModelIndex& bottomRight, const QList<int>& roles) {
    QListView::dataChanged(topLeft, bottomRight, roles);

    // A preview, an edit or a deletion changes the height; laid out again
    // once, however many of them came at the same time.
    if (changesHeight(roles)) scheduleDelayedItemsLayout();
}

void UiMessageView::paintEvent(QPaintEvent* event) {
    // Only the rows the repaint reaches are drawn: a frame of one avatar is not a repaint of every row around it.
    auto* rows = qobject_cast<UiMessageDelegate*>(itemDelegate());
    if (rows) rows->setExposed(event->region());
    QListView::paintEvent(event);
    if (rows) rows->setExposed(QRegion());

    // The hovered message's bar last, over the row above it, which the rows were drawn without.
    if (rows && model()) {
        const QModelIndex hovered = rows->hoveredIndex();
        if (hovered.isValid() && hovered.model() == model()) {
            QStyleOptionViewItem option;
            initViewItemOption(&option);
            option.rect = visualRect(hovered);
            if (event->region().intersects(rows->hoverBarRect(option.rect, hovered))) {
                QPainter painter(viewport());
                rows->paintHoverBar(&painter, option, hovered);
            }
        }
    }

    // With messages, the first one carries it; without, it stands alone at the bottom.
    if (!isWelcomeShown() || !model() || model()->rowCount() > 0) return;
    auto* delegate = qobject_cast<UiMessageDelegate*>(itemDelegate());
    if (!delegate) return;

    QPainter p(viewport());
    const int height = UiMessageDelegate::welcomeHeight(font());
    delegate->paintWelcome(&p, QRect(0, viewport()->height() - height, viewport()->width(), height), font());
}

void UiMessageView::changeEvent(QEvent* event) {
    QListView::changeEvent(event);

    if (event->type() == QEvent::LanguageChange) {
        newBar_->retranslate();
        presentBar_->retranslate();

        // A card's buttons and a reflex's lines are as wide as their words are in the language.
        if (auto* delegate = qobject_cast<UiMessageDelegate*>(itemDelegate())) delegate->retranslate();
        scheduleDelayedItemsLayout();
        viewport()->update();
    }
}

void UiMessageView::flash(const QModelIndex& index) {
    if (!flashTimer_) {
        flashTimer_ = new QTimer(this);
        flashTimer_->setSingleShot(true);
        connect(flashTimer_, &QTimer::timeout, this, [this] {
            if (flashed_) flashed_->setFlashedMessageId(QString());
            viewport()->update();
        });
    }
    scrollTo(index, PositionAtCenter);
    flashed_ = static_cast<UiMessageDelegate*>(itemDelegate());
    flashed_->setFlashedMessageId(index.data(UiMessageModel::MessageIdRole).toString());
    viewport()->update();
    flashTimer_->start(1600);
}
