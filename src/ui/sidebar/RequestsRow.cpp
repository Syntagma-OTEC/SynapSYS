/** @file RequestsRow.cpp @brief Implementation of RequestsRow.h. */

#include "RequestsRow.h"
#include "ChannelItemDelegate.h"

#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/ui/base/rows/ChosenRow.h"
#include "src/ui/base/Icons.h"

#include <QEnterEvent>
#include <QPainter>

#include <algorithm>

namespace {
    /** @brief The board's Requests row: 36 px, 8 px in, the envelope 16 px, 8 px gaps, the pill 18 px high. */
    constexpr int kRowInset = 8;
    constexpr int kGlyph = 16;
    constexpr int kGap = 8;
    constexpr int kPill = 18;
}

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

void RequestsRow::setGlyph(const QString& icon) {
    if (icon == glyph_) return;
    glyph_ = icon;
    update();
}

void RequestsRow::setNote(const QString& note) {
    if (note == note_) return;
    note_ = note;
    setAccessibleDescription(note_);
    update();
}

void RequestsRow::setChosen(bool chosen) {
    if (chosen == chosen_) return;
    chosen_ = chosen;
    update();
}

QSize RequestsRow::sizeHint() const {
    return QSize(160, synapsys::theme::DisplayPrefs::textPx(ChannelItemDelegate::kChannelRowHeight));
}

QSize RequestsRow::minimumSizeHint() const {
    return QSize(0, synapsys::theme::DisplayPrefs::textPx(ChannelItemDelegate::kChannelRowHeight));
}

QFont RequestsRow::wordsFont() const {
    // As large as a channel's name in the channel tree: Body, the app's size, regular.
    return synapsys::theme::textFont(synapsys::theme::Text::Body, font());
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
    p.drawPixmap(glyph, synapsys::ui::iconPixmap(glyph_, kGlyph, ink, devicePixelRatioF()));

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
    } else if (!note_.isEmpty()) {
        // The Friends row's "3 online": the smallest words, faint, never pushing the word out entirely.
        const QFont fine = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, font());
        const QFontMetrics sm(fine);
        const int room = std::max(0, (right - glyph.right() - kGap) / 2);
        const QString shown = sm.elidedText(note_, Qt::ElideRight, room);
        const int w = sm.horizontalAdvance(shown);
        p.setFont(fine);
        p.setPen(theme.color(QStringLiteral("text-faint")));
        p.drawText(QRect(right - w + 1, r.top(), w, r.height()), Qt::AlignVCenter | Qt::AlignRight, shown);
        right -= w + kGap;
    }

    const QFont words = wordsFont();
    const QFontMetrics fm(words);
    const QRect text(glyph.right() + 1 + kGap, r.top(), std::max(0, right - glyph.right() - kGap), r.height());
    p.setFont(words);
    p.setPen(ink);
    p.drawText(text, Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(this->text(), Qt::ElideRight, text.width()));
}
