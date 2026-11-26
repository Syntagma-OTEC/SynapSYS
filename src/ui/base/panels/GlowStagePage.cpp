#include "GlowStagePage.h"

#include "src/theme/ThemeColors.h"

#include <QPainter>
#include <QRadialGradient>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QVBoxLayout>

namespace synapsys::ui {

GlowStagePage::GlowStagePage(const QString& key, Scope scope, QWidget* parent) : Page(key, scope, parent) {
    setClosable(false);
    setTitleShown(false);
    setFullWidth(true);
    // The page's column and body let its own paint through: the glow.
    setProperty("glowStage", true);

    auto* bodyLayout = new QVBoxLayout(body());
    bodyLayout->setContentsMargins(0, 0, 0, 0);

    // The card in the middle, scrolling when the window is shorter than it; the glow shows through.
    scroll_ = new QScrollArea(body());
    scroll_->setObjectName("loginScroll");
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->viewport()->setAutoFillBackground(false);
    auto* stage = new QWidget;
    stage->setObjectName("loginStage");
    stageLayout_ = new QVBoxLayout(stage);
    stageLayout_->setContentsMargins(32, 32, 32, 32);
    scroll_->setWidget(stage);
    bodyLayout->addWidget(scroll_);

    // The glow follows the card as it scrolls.
    for (QScrollBar* bar : { scroll_->verticalScrollBar(), scroll_->horizontalScrollBar() })
        connect(bar, &QScrollBar::valueChanged, this, qOverload<>(&QWidget::update));
}

QWidget* GlowStagePage::stage() const {
    return scroll_->widget();
}

void GlowStagePage::paintGlow(QWidget* page, const QRect& card) {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    QPainter p(page);
    p.fillRect(page->rect(), colors.color("bg-base"));

    QColor accent = colors.color("accent");
    QRadialGradient glow(card.center(), std::max(card.width(), card.height()) * 1.1);
    accent.setAlpha(64);
    glow.setColorAt(0.0, accent);
    accent.setAlpha(20);
    glow.setColorAt(0.55, accent);
    accent.setAlpha(0);
    glow.setColorAt(1.0, accent);
    p.fillRect(page->rect(), glow);
}

void GlowStagePage::paintEvent(QPaintEvent*) {
    const QWidget* card = glowCard();
    paintGlow(this, QRect(card->mapTo(this, QPoint(0, 0)), card->size()));
}

void GlowStagePage::resizeEvent(QResizeEvent* event) {
    Page::resizeEvent(event);

    // Once the page's own layout has given the scroll area its new width, so a tall card never scrolls across as well.
    QMetaObject::invokeMethod(this, [this] {
        const QMargins margins = stageLayout_->contentsMargins();
        fitCards(scroll_->width() - margins.left() - margins.right() - style()->pixelMetric(QStyle::PM_ScrollBarExtent));
    }, Qt::QueuedConnection);
}

}
