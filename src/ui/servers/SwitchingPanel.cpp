#include "SwitchingPanel.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/PlainText.h"

#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

SwitchingPanel::SwitchingPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("switchingPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(40, 40, 40, 40);
    layout->setSpacing(10);
    layout->addStretch(1);

    // Server names are the servers' own words: shown as written, never as markup.
    title_ = synapsys::ui::plainLabel(new QLabel(this));
    title_->setObjectName(QStringLiteral("switchingTitle"));
    title_->setAlignment(Qt::AlignCenter);
    title_->setWordWrap(true);
    layout->addWidget(title_);

    line_ = synapsys::ui::plainLabel(new QLabel(this));
    line_->setObjectName(QStringLiteral("switchingLine"));
    line_->setAlignment(Qt::AlignCenter);
    line_->setWordWrap(true);
    layout->addWidget(line_);

    // As the board has it: 180 wide, 4 high; it moves without saying how far.
    auto* bar = new QProgressBar(this);
    bar->setObjectName(QStringLiteral("switchingBar"));
    bar->setRange(0, 0);
    bar->setTextVisible(false);
    bar->setFixedSize(180, 4);
    layout->addWidget(bar, 0, Qt::AlignHCenter);

    back_ = new QPushButton(this);
    back_->setProperty("class", "secondary");
    back_->setCursor(Qt::PointingHandCursor);
    connect(back_, &QPushButton::clicked, this, &SwitchingPanel::backRequested);
    layout->addWidget(back_, 0, Qt::AlignHCenter);

    layout->addStretch(1);
}

void SwitchingPanel::setStep(const QString& title, const QString& line, const QString& back) {
    title_->setText(title);
    line_->setText(line);
    back_->setText(synapsys::ui::literalMnemonic(back));
    back_->setVisible(!back.isEmpty());
}

SwitchingRows::SwitchingRows(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("switchingRows"));
    setAttribute(Qt::WA_TranslucentBackground, true);
}

void SwitchingRows::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);

    // As the board draws them: 12 high, 8 apart, 10 in from the card, 70, 55 and 80 % of the width.
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(synapsys::theme::ThemeColors::instance().color(QStringLiteral("hover-surface")));
    const int inner = width() - 20;
    int y = 10;
    for (const double share : { 0.70, 0.55, 0.80 }) {
        p.drawRoundedRect(QRectF(10, y, inner * share, 12), 4, 4);
        y += 12 + 8;
    }
}
