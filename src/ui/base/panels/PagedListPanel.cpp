/**
 * @file PagedListPanel.cpp
 * @brief Implementation of PagedListPanel.h.
 * @author SashexSRB
 */

#include "PagedListPanel.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/base/PlainText.h"

#include <QLabel>
#include <QListView>
#include <QScrollBar>
#include <QVBoxLayout>

namespace synapsys::ui {

PagedListPanel::PagedListPanel(const QString& objectName, const QString& title, const QString& closeTip, QWidget* parent)
    : SidePanel(parent) {
    setObjectName(objectName);
    setTitle(title);
    setClosable(true, closeTip);

    auto* body = new QWidget(this);
    body->setObjectName(objectName + QStringLiteral("Body"));
    column_ = new QVBoxLayout(body);
    column_->setContentsMargins(12, 0, 12, 4);
    column_->setSpacing(8);

    // Centred in the panel, as the inbox's words are: what is (not) here, and under it, muted, how to change that.
    empty_ = new QWidget(body);
    empty_->setObjectName(objectName + QStringLiteral("Empty"));
    auto* words = new QVBoxLayout(empty_);
    words->setContentsMargins(16, 24, 16, 24);
    words->setSpacing(3);
    emptyTitle_ = plainLabel(new QLabel(empty_));
    emptyHint_ = plainLabel(new QLabel(empty_));
    words->addStretch(1);
    for (QLabel* l : { emptyTitle_, emptyHint_ }) {
        l->setWordWrap(true);
        l->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
        words->addWidget(l);
    }
    words->addStretch(1);
    column_->addWidget(empty_, 1);

    auto restyle = [this] {
        const auto& colors = synapsys::theme::ThemeColors::instance();
        emptyTitle_->setStyleSheet(QStringLiteral("color: %1;").arg(colors.color(QStringLiteral("text-primary")).name()));
        emptyHint_->setStyleSheet(QStringLiteral("color: %1;").arg(colors.color(QStringLiteral("text-muted")).name()));
    };
    restyle();
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, restyle);

    list_ = new QListView(body);
    list_->setObjectName(objectName + QStringLiteral("List"));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMouseTracking(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    column_->addWidget(list_, 1);

    // On the panel, not in boxes of their own: the theme frames lists and some labels.
    body->setStyleSheet(QStringLiteral("QLabel, #%1, #%2, #%3 { background: transparent; border: none; }")
                            .arg(body->objectName(), empty_->objectName(), list_->objectName()));
    setBody(body);

    // The next page once the end is near, one at a time.
    connect(list_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (!more_ || asked_ || value < list_->verticalScrollBar()->maximum() - rowStep_) return;
        asked_ = true;
        emit moreWanted();
    });
}

void PagedListPanel::showEmpty(const QString& title, const QString& hint) {
    emptyTitle_->setText(title);
    emptyHint_->setText(hint);
    emptyHint_->setVisible(!hint.isEmpty());
    empty_->show();
    list_->hide();
}

void PagedListPanel::showRows() {
    empty_->hide();
    list_->show();
}

void PagedListPanel::hideRows() {
    empty_->hide();
    list_->hide();
}

void PagedListPanel::setMore(bool more) {
    more_ = more;
    asked_ = false;
}

}
