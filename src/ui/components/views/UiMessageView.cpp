#include "UiMessageView.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/models/UiMessageModel.h"

#include <QEvent>
#include <QPainter>
#include <QRandomGenerator>
#include <QScrollBar>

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
        };
        return roles.isEmpty() || std::any_of(roles.cbegin(), roles.cend(), [](int role) { return sized.contains(role); });
    }
}

UiMessageView::UiMessageView(QWidget* parent) : QListView(parent) {
    // By the pixel: by the message, a tall last one could not be shown to its
    // end, and left a gap under it at the bottom of the list.
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    verticalScrollBar()->setSingleStep(kScrollStep);
    setViewportMargins(0, 0, 0, kBottomGap);

    QScrollBar* bar = verticalScrollBar();
    connect(bar, &QScrollBar::valueChanged, this, [this, bar](int value) {
        if (!pinning_) pinned_ = value >= bar->maximum();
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
}

void UiMessageView::setChannelName(const QString& channelName) {
    channelName_ = channelName;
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
    if (auto* delegate = qobject_cast<UiMessageDelegate*>(itemDelegate())) delegate->setWelcome(channelName_, welcomeLine_);
    // The first message is taller now, by the welcome above it.
    scheduleDelayedItemsLayout();
    viewport()->update();
}

bool UiMessageView::isWelcomeShown() const {
    return startReached_ && !channelName_.isEmpty();
}

void UiMessageView::resizeEvent(QResizeEvent* event) {
    QListView::resizeEvent(event);
    doItemsLayout();
}

void UiMessageView::updateGeometries() {
    QListView::updateGeometries();
    if (adjustingMargin_) return;

    // As much room above as the messages leave, so they sit against the bottom.
    int spare = 0;
    if (model() && model()->rowCount() > 0) {
        const int available = maximumViewportSize().height() + viewportMargins().top();
        spare = std::max(0, available - contentsSize().height());
    }
    if (spare == viewportMargins().top()) return;
    adjustingMargin_ = true;
    setViewportMargins(0, spare, 0, kBottomGap);
    adjustingMargin_ = false;
}

void UiMessageView::dataChanged(const QModelIndex& topLeft, const QModelIndex& bottomRight, const QList<int>& roles) {
    QListView::dataChanged(topLeft, bottomRight, roles);
    // A preview, an edit or a deletion changes the height; laid out again
    // once, however many of them came at the same time.
    if (changesHeight(roles)) scheduleDelayedItemsLayout();
}

void UiMessageView::paintEvent(QPaintEvent* event) {
    QListView::paintEvent(event);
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
    if (event->type() == QEvent::LanguageChange) viewport()->update();
}
