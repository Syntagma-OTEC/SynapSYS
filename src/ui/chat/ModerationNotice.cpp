#include "ModerationNotice.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"

#include "src/theme/ThemeColors.h"

#include "src/ui/base/Icons.h"

#include <QPainter>
#include <QPainterPath>


namespace synapsys::ui {

    namespace {
        constexpr int kChipHeight = 22;
        constexpr int kChipGlyph = 12;
        constexpr int kChipPad = 9;
        constexpr int kChipGap = 5;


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

    }

    QStringView moderationIcon(ModerationTone tone) {
        if (tone == ModerationTone::Blocking || tone == ModerationTone::BlockedBy) return u"block";
        return tone == ModerationTone::Slow || tone == ModerationTone::TimedOut ? u"timeout" : u"write-off";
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
        p.drawPixmap(kChipPad, (height() - kChipGlyph) / 2, iconPixmap(moderationIcon(tone_), kChipGlyph, colour, devicePixelRatioF()));

        p.setPen(colour);
        const QRect text = rect().adjusted(kChipPad + kChipGlyph + kChipGap, 0, -kChipPad, 0);
        p.drawText(text, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, text_);
    }

}
