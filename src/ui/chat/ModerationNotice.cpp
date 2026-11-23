#include "ModerationNotice.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/sidebar/ModerationGlyphs.h"

#include "src/ui/base/Icons.h"

#include <QPaintEvent>
#include <QResizeEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace synapsys::ui {

    namespace {
        constexpr int kChipHeight = 22;
        constexpr int kChipGlyph = 12;
        constexpr int kChipPad = 9;
        constexpr int kChipGap = 5;

        constexpr int kNoticeGlyph = 16;
        constexpr int kNoticePadX = 14;
        constexpr int kNoticePadY = 12;
        constexpr int kNoticeGap = 10;
        constexpr int kNoticeMinHeight = 46;

        bool warns(ModerationTone tone) {
            return tone == ModerationTone::Locked || tone == ModerationTone::TimedOut || tone == ModerationTone::BlockedBy;
        }

        /** @return The tone's own colour: the warning colours, or muted text for the quiet ones. */
        QColor toneColour(ModerationTone tone) {
            const auto& theme = theme::ThemeColors::instance();
            switch (tone) {
            case ModerationTone::Locked:
            case ModerationTone::BlockedBy: return theme.color(QStringLiteral("danger"));
            case ModerationTone::TimedOut: return theme.color(QStringLiteral("status-idle"));
            default: return theme.color(QStringLiteral("text-muted"));
            }
        }

        /** @return The text's colour: a warning tone softened toward the bright text, so a line of it reads easily. */
        QColor textColour(ModerationTone tone) {
            const QColor c = toneColour(tone);
            if (!warns(tone)) return c;
            const QColor bright = theme::ThemeColors::instance().color(QStringLiteral("text-bright"));
            const auto mix = [](int a, int b) { return (a * 7 + b * 3) / 10; };
            return QColor(mix(c.red(), bright.red()), mix(c.green(), bright.green()), mix(c.blue(), bright.blue()));
        }

        /** @return A colour at a fraction of its opacity, to tint what is under it. */
        QColor tint(QColor c, qreal alpha) {
            c.setAlphaF(alpha);
            return c;
        }

        /** @brief The rounded box: a faint wash of the tone, or the quiet surface, with its edge. */
        void paintBox(QPainter& p, const QRectF& box, qreal radius, ModerationTone tone) {
            const auto& theme = theme::ThemeColors::instance();
            const QColor fill = warns(tone) ? tint(toneColour(tone), 0.10) : theme.surface(QStringLiteral("hover-surface"));
            const QColor edge = warns(tone) ? tint(toneColour(tone), 0.38) : theme.color(QStringLiteral("border"));

            QPainterPath path;
            path.addRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
            p.fillPath(path, fill);
            p.setPen(QPen(edge, 1));
            p.drawPath(path);
        }

        QPixmap glyphFor(ModerationTone tone, int size, const QColor& colour, qreal ratio) {
            if (tone == ModerationTone::Blocking || tone == ModerationTone::BlockedBy) return iconPixmap(u"block", size, colour, ratio);
            const bool clock = tone == ModerationTone::Slow || tone == ModerationTone::TimedOut;
            return clock ? clockGlyph(size, colour, ratio) : writeOffGlyph(size, colour, ratio);
        }
    }

    ModerationChip::ModerationChip(ModerationTone tone, QWidget* parent) : QWidget(parent), tone_(tone) {
        setProperty("paintsItself", true);
        setAttribute(Qt::WA_TranslucentBackground);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

        QFont small = font();
        small = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, small);
        setFont(small);

        connect(&theme::ThemeColors::instance(), &theme::ThemeColors::changed, this, qOverload<>(&QWidget::update));
    }

    void ModerationChip::setText(const QString& text) {
        if (text == text_) return;
        text_ = text;
        setAccessibleName(text);
        updateGeometry();
        update();
    }

    void ModerationChip::setTone(ModerationTone tone) {
        if (tone == tone_) return;
        tone_ = tone;
        update();
    }

    QSize ModerationChip::sizeHint() const {
        return { kChipPad + kChipGlyph + kChipGap + fontMetrics().horizontalAdvance(text_) + kChipPad, synapsys::theme::DisplayPrefs::textPx(kChipHeight) };
    }

    void ModerationChip::paintEvent(QPaintEvent*) {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        paintBox(p, rect(), height() / 2.0, tone_);

        const QColor colour = textColour(tone_);
        p.drawPixmap(kChipPad, (height() - kChipGlyph) / 2, glyphFor(tone_, kChipGlyph, colour, devicePixelRatioF()));

        p.setPen(colour);
        const QRect text = rect().adjusted(kChipPad + kChipGlyph + kChipGap, 0, -kChipPad, 0);
        p.drawText(text, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, text_);
    }

    ComposerNotice::ComposerNotice(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("composerNotice"));
        setProperty("paintsItself", true);
        setAttribute(Qt::WA_TranslucentBackground);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

        connect(&theme::ThemeColors::instance(), &theme::ThemeColors::changed, this, qOverload<>(&QWidget::update));
    }

    void ComposerNotice::setNotice(ModerationTone tone, const QString& text, const QString& action) {
        // The button is made once, when a notice first has one, and only shown or hidden after.
        if (!action.isEmpty() && !action_) {
            action_ = new QPushButton(this);
            action_->setObjectName(QStringLiteral("composerNoticeAction"));
            action_->setProperty("class", "secondary");
            action_->setCursor(Qt::PointingHandCursor);
            connect(action_, &QPushButton::clicked, this, &ComposerNotice::actionClicked);
        }
        const bool buttonChanged = action_ && (action_->isVisibleTo(this) == action.isEmpty() || action_->text() != action);
        if (action_) {
            action_->setText(action);
            action_->setVisible(!action.isEmpty());
            placeAction();
        }

        if (tone == tone_ && text == text_ && !buttonChanged) return;
        const bool reflow = text != text_ || buttonChanged;
        tone_ = tone;
        text_ = text;
        setAccessibleName(text);
        if (reflow) updateGeometry();
        update();
    }

    QRect ComposerNotice::textRect(const QRect& all) const {
        // Clear of the button, when there is one.
        const int button = action_ && action_->isVisibleTo(this) ? action_->sizeHint().width() + kNoticeGap : 0;
        return all.adjusted(kNoticePadX + kNoticeGlyph + kNoticeGap, kNoticePadY, -kNoticePadX - button, -kNoticePadY);
    }

    void ComposerNotice::placeAction() {
        if (!action_) return;

        const QSize size = action_->sizeHint();
        action_->setGeometry(width() - kNoticePadX + 4 - size.width(), (height() - size.height()) / 2, size.width(), size.height());
    }

    void ComposerNotice::resizeEvent(QResizeEvent* event) {
        QWidget::resizeEvent(event);
        placeAction();
    }

    int ComposerNotice::heightForWidth(int width) const {
        const QRect room = textRect(QRect(0, 0, width, 10000));
        const int text = fontMetrics().boundingRect(room, Qt::TextWordWrap | Qt::AlignLeft, text_).height();
        return std::max(kNoticeMinHeight, text + 2 * kNoticePadY);
    }

    QSize ComposerNotice::sizeHint() const {
        const int width = std::max(this->width(), 300);
        return { width, heightForWidth(width) };
    }

    void ComposerNotice::paintEvent(QPaintEvent*) {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        // The composer's own surface first, so the notice sits where it was, then the wash.
        QPainterPath base;
        base.addRoundedRect(QRectF(rect()), 8, 8);
        p.fillPath(base, theme::ThemeColors::instance().surface(QStringLiteral("bg-panel")));
        paintBox(p, rect(), 8, tone_);

        // The glyph beside the first line, the text wrapped beside it.
        const QColor colour = textColour(tone_);
        const QRect text = textRect(rect());
        const int lines = fontMetrics().boundingRect(text, Qt::TextWordWrap | Qt::AlignLeft, text_).height();
        const int top = lines > fontMetrics().height() ? text.top() : (height() - fontMetrics().height()) / 2;
        const int glyphTop = top + (fontMetrics().height() - kNoticeGlyph) / 2;
        p.drawPixmap(kNoticePadX, glyphTop, glyphFor(tone_, kNoticeGlyph, toneColour(tone_), devicePixelRatioF()));

        p.setPen(colour);
        p.drawText(QRect(text.left(), top, text.width(), height() - top), Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop, text_);
    }

}
