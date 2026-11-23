#include "NoticeBar.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/Icons.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/base/PlainText.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
    /** @brief Room on the left for the shield. */
    constexpr int kShieldSpace = 44;
}

NoticeBar::NoticeBar(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("noticeBar"));
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    setAttribute(Qt::WA_StyledBackground, true);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(kShieldSpace, 10, 14, 10);
    row->setSpacing(14);

    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    title_ = synapsys::ui::plainLabel(new QLabel(this));
    title_->setObjectName(QStringLiteral("noticeBarTitle"));
    title_->setWordWrap(true);
    body_ = synapsys::ui::plainLabel(new QLabel(this));
    body_->setObjectName(QStringLiteral("noticeBarBody"));
    body_->setWordWrap(true);
    words->addWidget(title_);
    words->addWidget(body_);
    row->addLayout(words, 1);

    later_ = new QPushButton(this);
    later_->setProperty("class", "secondary");
    action_ = new QPushButton(this);
    action_->setProperty("class", "primary");
    row->addWidget(later_, 0, Qt::AlignVCenter);
    row->addWidget(action_, 0, Qt::AlignVCenter);

    connect(later_, &QPushButton::clicked, this, &QWidget::hide);
    connect(action_, &QPushButton::clicked, this, [this] {
        hide();
        emit acted();
    });

    hide();
}

void NoticeBar::showNotice(const QString& title, const QString& body, const QString& action, const QString& later,
                           const QString& key) {
    key_ = key;
    title_->setText(title);
    body_->setText(body);
    action_->setText(action);
    later_->setText(later);
    show();
}

void NoticeBar::paintEvent(QPaintEvent* event) {
    QFrame::paintEvent(event);

    // A shield with an exclamation in it, in the colour of a warning.
    const QColor ink = synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-idle"));
    QPainter p(this);
    p.drawPixmap(QPointF(12, height() / 2.0 - 11), synapsys::ui::iconPixmap(u"shield-alert", 22, ink, devicePixelRatioF()));
}
