#include "OwnerSetupPage.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/pages/login/RecoveryStep.h"

#include <QPainter>
#include <QRadialGradient>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QVBoxLayout>

OwnerSetupPage::OwnerSetupPage(const QString& accountId, const QStringList& backupCodes, const QStringList& mnemonic,
                               QWidget* parent)
    : Page(pageKey(), synapsys::ui::Scope::App, parent) {
    // Closed only by Next, once everything is saved.
    setClosable(false);
    setTitleShown(false);
    setFullWidth(true);

    auto* bodyLayout = new QVBoxLayout(body());
    bodyLayout->setContentsMargins(0, 0, 0, 0);

    // The card in the middle, scrolling when the window is shorter than it, on the page's glow.
    scroll_ = new QScrollArea(body());
    scroll_->setObjectName("loginScroll");
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->viewport()->setAutoFillBackground(false);
    auto* stage = new QWidget;
    stage->setObjectName("loginStage");
    auto* stageLayout = new QVBoxLayout(stage);
    stageLayout->setContentsMargins(32, 32, 32, 32);
    step_ = new RecoveryStep(stage);
    step_->setDetails(accountId, backupCodes, mnemonic, 2, kSteps, true);
    stageLayout->addStretch(1);
    stageLayout->addWidget(step_, 0, Qt::AlignHCenter);
    stageLayout->addStretch(1);
    scroll_->setWidget(stage);
    bodyLayout->addWidget(scroll_);

    for (QScrollBar* bar : { scroll_->verticalScrollBar(), scroll_->horizontalScrollBar() })
        connect(bar, &QScrollBar::valueChanged, this, qOverload<>(&QWidget::update));

    connect(step_, &RecoveryStep::finished, this, [this] {
        step_->clearDetails();
        requestClose();
    });
}

void OwnerSetupPage::resizeEvent(QResizeEvent* event) {
    Page::resizeEvent(event);

    // Once the page's own layout has given the scroll area its new width, and its scrollbar's
    // width kept free, so a tall step never scrolls across as well.
    QMetaObject::invokeMethod(this, [this] {
        step_->fitTo(scroll_->width() - 64 - style()->pixelMetric(QStyle::PM_ScrollBarExtent));
    }, Qt::QueuedConnection);
}

void OwnerSetupPage::paintEvent(QPaintEvent*) {
    // The login page's light: the accent, soft behind the card, gone well before the edges.
    const auto& colors = synapsys::theme::ThemeColors::instance();
    QPainter p(this);
    p.fillRect(rect(), colors.color("bg-base"));

    const QRect card(step_->mapTo(this, QPoint(0, 0)), step_->size());
    QColor accent = colors.color("accent");
    QRadialGradient glow(card.center(), std::max(card.width(), card.height()) * 1.1);
    accent.setAlpha(64);
    glow.setColorAt(0.0, accent);
    accent.setAlpha(20);
    glow.setColorAt(0.55, accent);
    accent.setAlpha(0);
    glow.setColorAt(1.0, accent);
    p.fillRect(rect(), glow);
}
