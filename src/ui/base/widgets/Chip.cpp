/**
 * @file Chip.cpp
 * @brief Implementation of Chip.h.
 * @author SashexSRB
 */

#include "Chip.h"

#include "src/ui/base/PlainText.h"
#include "src/ui/base/Style.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/widgets/ElidedLabel.h"

#include <QHBoxLayout>
#include <QPainter>
#include <QToolButton>

namespace synapsys::ui {

namespace {
    /** @brief An X drawn as two whole strokes in a 16 px square, @p ink colored. */
    QPixmap cross(const QString& ink, qreal ratio) {
        QPixmap pm((QSizeF(16, 16) * ratio).toSize());
        pm.setDevicePixelRatio(ratio);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(synapsys::theme::ThemeColors::instance().color(ink), 1.4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(5, 5), QPointF(11, 11));
        p.drawLine(QPointF(11, 5), QPointF(5, 11));
        return pm;
    }
}

Chip::Chip(const QString& text, QWidget* picture, bool clickable, QWidget* parent) : QPushButton(parent) {
    setObjectName(QStringLiteral("chip"));
    setFixedHeight(kHeight);
    setAutoDefault(false);
    setAccessibleName(text);
    setStyleProperty(this, "clickable", clickable);
    if (clickable) {
        setCursor(Qt::PointingHandCursor);
    } else {
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
    }
    if (!picture) {
        setText(literalMnemonic(text));
        return;
    }

    setStyleProperty(this, "picture", true);
    auto* row = new QHBoxLayout(this);
    // 6 px from the picture to the words and from the words to an X, all on the chip's middle line.
    row->setContentsMargins(4, 0, 10, 0);
    row->setSpacing(2);
    picture->setParent(this);
    row->addWidget(picture, 0, Qt::AlignVCenter);
    words_ = new ElidedLabel(this);
    words_->setFullText(text);
    words_->setObjectName(QStringLiteral("chipText"));
    words_->setContentsMargins(4, 1, 0, 0);
    words_->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    words_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    row->addWidget(words_, 0, Qt::AlignVCenter);
}

Chip* Chip::choice(const QString& text, QWidget* parent) {
    auto* chip = new Chip(text, nullptr, true, parent);
    chip->setCheckable(true);
    return chip;
}

Chip* Chip::status(const QString& text, Tone tone, QWidget* parent) {
    auto* chip = new Chip(text, nullptr, false, parent);
    chip->setTone(tone);
    return chip;
}

QString Chip::words() const {
    return words_ ? words_->fullText() : text();
}

QSize Chip::sizeHint() const {
    return QSize(words_ ? layout()->sizeHint().width() : QPushButton::sizeHint().width(), maximumHeight());
}

void Chip::setOn(bool on) {
    setStyleProperty(this, "on", on);
}

void Chip::setTone(Tone tone) {
    setStyleProperty(this, "tone", toneName(tone));
}

void Chip::addRemove(const QString& tip, QObject* context, std::function<void()> onRemove) {
    auto* row = qobject_cast<QHBoxLayout*>(layout());
    if (!row) return;
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    auto* remove = new QToolButton(this);
    remove->setObjectName(QStringLiteral("chipRemove"));
    QIcon icon(cross(QStringLiteral("text-muted"), devicePixelRatioF()));
    icon.addPixmap(cross(QStringLiteral("text-primary"), devicePixelRatioF()), QIcon::Active);
    remove->setIcon(icon);
    remove->setIconSize(QSize(16, 16));
    remove->setFixedSize(16, 16);
    remove->setCursor(Qt::PointingHandCursor);
    remove->setToolTip(plainToolTip(tip));
    remove->setAccessibleName(tip);
    row->setContentsMargins(row->contentsMargins().left(), 0, 3, 0);
    row->addWidget(remove, 0, Qt::AlignVCenter);
    connect(remove, &QToolButton::clicked, this, [this] { QMetaObject::invokeMethod(this, &Chip::removeRequested, Qt::QueuedConnection); });
    connect(this, &Chip::removeRequested, context, std::move(onRemove));
}

}
