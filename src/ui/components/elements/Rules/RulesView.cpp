#include "RulesView.h"
#include "src/theme/WallpaperSurface.h"

#include "src/utils/DateTimeFormat.h"

#include <QCoreApplication>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QVBoxLayout>

namespace {
    QString text(const char* key) { return QCoreApplication::translate("RulesView", key); }

    QLabel* plain(const QString& words, const char* objectName, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        return l;
    }
}

RulesView::RulesView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("rulesView"));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(8);

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("rulesScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // Nothing of its own over the rounded panel behind it.
    scroll->viewport()->setAutoFillBackground(false);

    auto* page = new QWidget(scroll);
    page->setObjectName(QStringLiteral("rulesPage"));
    auto* body = new QVBoxLayout(page);
    body->setContentsMargins(24, 20, 24, 20);
    body->setSpacing(10);

    title_ = plain(QString(), "rulesTitle", page);
    intro_ = plain(QString(), "rulesIntro", page);
    body->addWidget(title_);
    body->addWidget(intro_);
    body->addSpacing(6);

    cards_ = new QVBoxLayout;
    cards_->setSpacing(8);
    body->addLayout(cards_);

    version_ = plain(QString(), "rulesVersion", page);
    body->addSpacing(4);
    body->addWidget(version_);
    body->addStretch(1);

    scroll->setWidget(page);
    column->addWidget(scroll, 1);

    // The agreement, along the foot where the composer would be.
    bar_ = new QFrame(this);
    bar_->setObjectName(QStringLiteral("rulesAgreeBar"));
    bar_->setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    auto* row = new QHBoxLayout(bar_);
    row->setContentsMargins(16, 10, 10, 10);

    barText_ = plain(QString(), "rulesAgreeText", bar_);
    barText_->setTextInteractionFlags(Qt::NoTextInteraction);

    agree_ = new QPushButton(bar_);
    agree_->setObjectName(QStringLiteral("rulesAgreeButton"));
    agree_->setCursor(Qt::PointingHandCursor);
    connect(agree_, &QPushButton::clicked, this, &RulesView::agreeRequested);

    row->addWidget(barText_, 1);
    row->addWidget(agree_);
    column->addWidget(bar_);

    setLoading();
}

void RulesView::clearCards() {
    while (QLayoutItem* item = cards_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
}

void RulesView::setLoading() {
    clearCards();
    title_->setText(text("label.rulesLoading"));
    intro_->hide();
    version_->hide();
    bar_->hide();
}

void RulesView::setEmpty(bool mayEdit) {
    clearCards();
    title_->setText(text("label.noRulesTitle"));
    intro_->setText(mayEdit ? text("label.noRulesHintEditor") : text("label.noRulesHint"));
    intro_->show();
    version_->hide();
    bar_->hide();
}

void RulesView::setRules(const synapsys::model::rules::RulesText& words, int version, const QString& updatedBy,
                         const QDateTime& updatedAt) {
    clearCards();
    title_->setText(words.title.isEmpty() ? text("label.rulesUntitled") : words.title);
    intro_->setText(words.intro);
    intro_->setVisible(!words.intro.isEmpty());

    for (int i = 0; i < words.rules.size(); ++i) {
        const auto& rule = words.rules[i];
        auto* card = new QFrame;
        card->setObjectName(QStringLiteral("rulesCard"));
        card->setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

        auto* row = new QHBoxLayout(card);
        row->setContentsMargins(14, 12, 14, 12);
        row->setSpacing(12);

        auto* number = new QLabel(QString::number(i + 1), card);
        number->setObjectName(QStringLiteral("rulesNumber"));
        number->setAlignment(Qt::AlignCenter);
        number->setFixedSize(26, 26);

        auto* words2 = new QVBoxLayout;
        words2->setSpacing(2);
        words2->addWidget(plain(rule.title, "rulesRuleTitle", card));
        if (!rule.text.isEmpty()) words2->addWidget(plain(rule.text, "rulesRuleText", card));

        row->addWidget(number, 0, Qt::AlignTop);
        row->addLayout(words2, 1);
        cards_->addWidget(card);
    }

    version_->setText(text("label.rulesVersion").arg(version).arg(updatedBy,
                      DateTimeFormat::instance().messageTimestamp(updatedAt.toLocalTime())));
    version_->show();
    setAgreement(agreement_, agreedVersion_);
}

void RulesView::setAgreement(Agreement agreement, int version) {
    agreement_ = agreement;
    agreedVersion_ = version;

    bar_->setVisible(agreement != Agreement::None && version_->isVisible());
    bar_->setProperty("agreed", agreement == Agreement::Agreed);
    agree_->setVisible(agreement == Agreement::Needed);
    agree_->setText(text("button.agreeToRules"));
    barText_->setText(agreement == Agreement::Needed ? text("label.rulesAgreeNeeded")
                                                     : text("label.rulesAgreed").arg(version));

    // The property picks the bar's colours.
    bar_->style()->unpolish(bar_);
    bar_->style()->polish(bar_);
}

void RulesView::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) setAgreement(agreement_, agreedVersion_);
    QWidget::changeEvent(event);
}
