/**
 * @file MessagesList.cpp
 * @brief Implementation of MessagesList.h.
 * @author SashexSRB
 */

#include "MessagesList.h"

#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/ChosenRow.h"
#include "src/ui/Icons.h"
#include "src/ui/components/views/DmConversationsView.h"

#include <QCoreApplication>
#include <QEnterEvent>
#include <QEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    /** @brief The board's Requests row: 36 px, 8 px in, the envelope 16 px, 8 px gaps, the pill 18 px high. */
    constexpr int kRowHeight = 36;
    constexpr int kRowInset = 8;
    constexpr int kGlyph = 16;
    constexpr int kGap = 8;
    constexpr int kPill = 18;
}

// --- RequestsRow -------------------------------------------------------------------------------

RequestsRow::RequestsRow(QWidget* parent) : QAbstractButton(parent) {
    setObjectName(QStringLiteral("messagesRequests"));
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    setAttribute(Qt::WA_Hover, true);
}

void RequestsRow::setCount(int count) {
    count = std::max(0, count);
    if (count == count_) return;
    count_ = count;
    setAccessibleDescription(count_ > 0 ? QString::number(count_) : QString());
    update();
}

void RequestsRow::setChosen(bool chosen) {
    if (chosen == chosen_) return;
    chosen_ = chosen;
    update();
}

QSize RequestsRow::sizeHint() const {
    return QSize(160, synapsys::theme::DisplayPrefs::textPx(kRowHeight));
}

QSize RequestsRow::minimumSizeHint() const {
    return QSize(0, synapsys::theme::DisplayPrefs::textPx(kRowHeight));
}

void RequestsRow::enterEvent(QEnterEvent* event) {
    hovered_ = true;
    update();
    QAbstractButton::enterEvent(event);
}

void RequestsRow::leaveEvent(QEvent* event) {
    hovered_ = false;
    update();
    QAbstractButton::leaveEvent(event);
}

void RequestsRow::paintEvent(QPaintEvent*) {
    const auto& theme = synapsys::theme::ThemeColors::instance();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRect r = rect();

    // Open: marked as the open channel is; pointed at: the hover surface, 6 px corners.
    if (chosen_) {
        synapsys::ui::paintChosenRow(&p, QRectF(r));
    } else if (hovered_ || hasFocus()) {
        p.setPen(Qt::NoPen);
        p.setBrush(theme.surface(QStringLiteral("hover-surface")));
        p.drawRoundedRect(QRectF(r), 6, 6);
    }

    const QColor ink = theme.color(chosen_ ? QStringLiteral("text-bright") : hovered_ ? QStringLiteral("text-primary")
                                                                                      : QStringLiteral("text-muted"));
    const QRect glyph(r.left() + kRowInset, r.center().y() - kGlyph / 2 + 1, kGlyph, kGlyph);
    p.drawPixmap(glyph, synapsys::ui::iconPixmap(u"mail", kGlyph, ink, devicePixelRatioF()));

    // The pill first, so the word gives way to it: the count on the accent, 18 px high, 5 px in.
    int right = r.right() - kRowInset;
    if (count_ > 0) {
        QFont badge = synapsys::theme::textFont(synapsys::theme::Text::Badge, font());
        const QFontMetrics bm(badge);
        const QString label = count_ > 99 ? QStringLiteral("99+") : QString::number(count_);
        const int w = std::max(kPill, bm.horizontalAdvance(label) + 10);
        const QRect pill(right - w + 1, r.center().y() - kPill / 2 + 1, w, kPill);
        p.setPen(Qt::NoPen);
        p.setBrush(theme.color(QStringLiteral("accent")));
        p.drawRoundedRect(QRectF(pill), kPill / 2.0, kPill / 2.0);
        p.setFont(badge);
        p.setPen(theme.color(QStringLiteral("selected-text")));
        p.drawText(pill, Qt::AlignCenter, label);
        right = pill.left() - kGap;
    }

    const QFont words = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
    const QFontMetrics fm(words);
    const QRect text(glyph.right() + 1 + kGap, r.top(), std::max(0, right - glyph.right() - kGap), r.height());
    p.setFont(words);
    p.setPen(ink);
    p.drawText(text, Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(this->text(), Qt::ElideRight, text.width()));
}

// --- MessagesList ------------------------------------------------------------------------------

MessagesList::MessagesList(DmConversationsView* conversations, QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("messagesList"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    // The board's nav: 8 px in, rows 2 px apart; "New message" 6 px over the rest.
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 8, 8, 8);
    v->setSpacing(2);

    newMessage_ = new QPushButton(this);
    newMessage_->setObjectName(QStringLiteral("messagesNew"));
    newMessage_->setIcon(synapsys::ui::tintedIcon(u"plus", QStringLiteral("text-bright")));
    newMessage_->setIconSize(QSize(14, 14));
    newMessage_->setCursor(Qt::PointingHandCursor);
    newMessage_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    v->addWidget(newMessage_);
    v->addSpacing(6);

    requests_ = new RequestsRow(this);
    v->addWidget(requests_);

    // DIRECT MESSAGES, 12 px over it and 4 px under, 4 px in.
    heading_ = new QLabel(this);
    heading_->setObjectName(QStringLiteral("messagesHeading"));
    heading_->setContentsMargins(4, 12, 4, 4);
    heading_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    v->addWidget(heading_);

    conversations->setParent(this);
    conversations->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    conversations->setMaximumWidth(QWIDGETSIZE_MAX);
    conversations->show();
    v->addWidget(conversations, 1);

    connect(newMessage_, &QPushButton::clicked, this, &MessagesList::newMessageClicked);
    connect(requests_, &QAbstractButton::clicked, this, &MessagesList::requestsClicked);
    retranslate();
}

void MessagesList::setRequestCount(int count) {
    requests_->setCount(count);
}

void MessagesList::setRequestsChosen(bool chosen) {
    requests_->setChosen(chosen);
}

void MessagesList::retranslate() {
    newMessage_->setText(QCoreApplication::translate("MessagesList", "button.newMessage"));
    requests_->setText(QCoreApplication::translate("MessagesList", "label.requests"));
    requests_->setAccessibleName(requests_->text());
    heading_->setText(QCoreApplication::translate("MessagesList", "label.directMessages"));
}

void MessagesList::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QFrame::changeEvent(event);
}
