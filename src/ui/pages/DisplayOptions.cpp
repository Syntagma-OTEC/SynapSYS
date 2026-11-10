#include "DisplayOptions.h"
#include "src/ui/Avatars.h"
#include "src/theme/Typography.h"
#include "src/ui/pages/SettingsCard.h"

#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"

#include <QButtonGroup>
#include <QEvent>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

using synapsys::theme::DisplayPrefs;

namespace synapsys::ui {

    /**
     * @class DisplayPreview
     * @brief A few messages drawn the way the chat will draw them: in the text size and density set.
     */
    class DisplayPreview : public QWidget {
    public:
        explicit DisplayPreview(QWidget* parent) : QWidget(parent) {
            setObjectName(QStringLiteral("displayPreview"));
            setAttribute(Qt::WA_StyledBackground, true);
            setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        }

        QSize sizeHint() const override { return { 320, kPad * 2 + kLines * rowHeight() - rowGap() }; }
        QSize minimumSizeHint() const override { return { 160, sizeHint().height() }; }

    protected:
        void changeEvent(QEvent* event) override {
            QWidget::changeEvent(event);
            if (event->type() == QEvent::FontChange || event->type() == QEvent::LanguageChange) updateGeometry();
        }

        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            const auto& colors = synapsys::theme::ThemeColors::instance();

            QFont bold = font();
            bold.setBold(true);
            QFont small = font();
            small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
            const QFontMetrics fm(font());
            const QFontMetrics bm(bold);
            const QFontMetrics sm(small);

            const struct { const char* name; const char* colour; const char* time; const char* text; } lines[kLines] = {
                { "alex", "accent", "14:02", "label.previewFirst" },
                { "sam", "status-online", "14:03", "label.previewSecond" },
                { "alex", "accent", "14:05", "label.previewThird" },
            };

            int y = kPad;
            for (const auto& line : lines) {
                const QString name = QString::fromLatin1(line.name);
                const QString time = QString::fromLatin1(line.time);
                const QString text = DisplayOptions::tr(line.text);
                const QColor colour = colors.color(QString::fromLatin1(line.colour));

                if (compact()) {
                    // The time in its column, the name, and the words on the same line.
                    const int base = y + fm.ascent();
                    const int timeWidth = sm.horizontalAdvance(QStringLiteral("23:59"));
                    p.setFont(small);
                    p.setPen(colors.color(QStringLiteral("text-faint")));
                    p.drawText(kPad, base, time);
                    int x = kPad + timeWidth + 8;
                    p.setFont(bold);
                    p.setPen(colour);
                    p.drawText(x, base, name);
                    x += bm.horizontalAdvance(name) + 10;
                    p.setFont(font());
                    p.setPen(colors.color(QStringLiteral("text-primary")));
                    p.drawText(x, base, fm.elidedText(text, Qt::ElideRight, width() - x - kPad));
                } else {
                    // A picture, as the app makes one for whoever has none, the name and time over the words;
                    // the picture and the two lines centered on each other, as the chat draws them.
                    const int block = bm.height() + fm.height() + 2;
                    const int head = std::max(kAvatar, block);
                    p.drawPixmap(QRect(kPad, y + (head - kAvatar) / 2, kAvatar, kAvatar), synapsys::ui::avatar::initials(name, kAvatar));
                    const int x = kPad + kAvatar + 10;
                    const int nameBase = y + (head - block) / 2 + bm.ascent();
                    p.setFont(bold);
                    p.setPen(colour);
                    p.drawText(x, nameBase, name);
                    p.setFont(small);
                    p.setPen(colors.color(QStringLiteral("text-faint")));
                    p.drawText(x + bm.horizontalAdvance(name) + 8, nameBase, time);
                    p.setFont(font());
                    p.setPen(colors.color(QStringLiteral("text-primary")));
                    p.drawText(x, nameBase + bm.descent() + fm.ascent() + 2, fm.elidedText(text, Qt::ElideRight, width() - x - kPad));
                }
                y += rowHeight();
            }
        }

    private:
        static constexpr int kLines = 3;
        static constexpr int kPad = 12;
        static constexpr int kAvatar = 40;  // As the chat's.

        static bool compact() { return DisplayPrefs::instance().density() == DisplayPrefs::Density::Compact; }

        int rowGap() const { return compact() ? 6 : 12; }

        int rowHeight() const {
            QFont bold = font();
            bold.setBold(true);
            const int line = QFontMetrics(font()).height();
            const int cozy = std::max(kAvatar, QFontMetrics(bold).height() + line + 2);
            return (compact() ? std::max(line, QFontMetrics(bold).height()) : cozy) + rowGap();
        }
    };

    namespace {
        /** @brief A scale row's parts at its right end: the slider, the value, the range. */
        constexpr int kSliderWidth = 200;
        constexpr int kSliderLeast = 110;
        constexpr int kValueWidth = 48;
        constexpr int kRangeWidth = 76;

        /** @return A checkable card with a title over a line that says what it does. */
        QPushButton* densityCard(QLabel*& title, QLabel*& text, QWidget* parent) {
            auto* card = new QPushButton(parent);
            card->setObjectName(QStringLiteral("densityCard"));
            card->setCheckable(true);
            card->setCursor(Qt::PointingHandCursor);
            card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

            auto* v = new QVBoxLayout(card);
            v->setContentsMargins(12, 10, 12, 10);
            v->setSpacing(4);
            title = new QLabel(card);
            title->setObjectName(QStringLiteral("densityTitle"));
            text = new QLabel(card);
            text->setObjectName(QStringLiteral("memberNote"));
            text->setWordWrap(true);
            for (QLabel* l : { title, text }) {
                l->setTextFormat(Qt::PlainText);
                l->setAttribute(Qt::WA_TransparentForMouseEvents, true);
                l->setAlignment(Qt::AlignLeft | Qt::AlignTop);
                v->addWidget(l);
            }

            // Both cards are as tall as the taller one; the words stay at the top of each.
            v->addStretch(1);
            return card;
        }

        /** @return A slider for a percentage, in steps of 5. */
        QSlider* percentSlider(int least, int most, QWidget* parent) {
            auto* slider = new QSlider(Qt::Horizontal, parent);
            slider->setRange(least, most);
            slider->setSingleStep(5);
            slider->setPageStep(10);
            slider->setMaximumWidth(360);
            return slider;
        }
    }

    DisplayOptions::DisplayOptions(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("displayOptions"));
        auto& prefs = DisplayPrefs::instance();
        auto* outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(12);

        // Scale: the whole app, after a restart, and the text alone, at once.
        scaleGroup_ = new SettingsCard(this);
        const auto sliderRow = [this](SettingsRow*& row, QSlider*& slider, QLabel*& value, QLabel*& range, int least, int most) {
            // The slider, its value and its range as one control at the row's right end.
            auto* control = new QWidget(scaleGroup_);
            auto* h = new QHBoxLayout(control);
            h->setContentsMargins(0, 0, 0, 0);
            h->setSpacing(14);
            slider = percentSlider(least, most, control);
            slider->setMinimumWidth(kSliderLeast);
            slider->setMaximumWidth(kSliderWidth);
            value = new QLabel(control);
            value->setObjectName(QStringLiteral("settingsValue"));
            value->setFixedWidth(kValueWidth);
            value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            range = new QLabel(QStringLiteral("%1 – %2 %").arg(least).arg(most), control);
            range->setObjectName(QStringLiteral("settingsRowHint"));
            range->setFixedWidth(kRangeWidth);
            h->addWidget(slider);
            h->addWidget(value);
            h->addWidget(range);
            row = scaleGroup_->addRow(control);
        };
        sliderRow(appLabel_, appSlider_, appValue_, appRange_, DisplayPrefs::kMinAppScale, DisplayPrefs::kMaxAppScale);
        sliderRow(textLabel_, textSlider_, textValue_, textRange_, DisplayPrefs::kMinTextScale, DisplayPrefs::kMaxTextScale);
        appSlider_->setValue(prefs.appScale());
        textSlider_->setValue(prefs.textScale());

        // A new app scale waits for the next start; the button gives it one now.
        restart_ = new QPushButton(scaleGroup_);
        restart_->setProperty("class", "secondary");
        restartRow_ = scaleGroup_->addRow(restart_);
        scaleNote_ = scaleGroup_->addNote(QString());
        outer->addWidget(scaleGroup_);

        // Messages: cozy or compact, then reduce motion.
        messagesGroup_ = new SettingsCard(this);
        auto* cards = new QHBoxLayout;
        cards->setSpacing(10);
        cozy_ = densityCard(cozyTitle_, cozyText_, messagesGroup_);
        compact_ = densityCard(compactTitle_, compactText_, messagesGroup_);
        auto* density = new QButtonGroup(this);
        density->setExclusive(true);
        for (QPushButton* card : { cozy_, compact_ }) {
            density->addButton(card);
            cards->addWidget(card);
        }
        QWidget* cardsBlock = messagesGroup_->addBlock(cards);
        cardsBlock->layout()->setContentsMargins(16, 12, 16, 12);

        // How messages will look, right under the choice that changes it.
        preview_ = new DisplayPreview(messagesGroup_);
        auto* previewRow = new QVBoxLayout;
        previewRow->addWidget(preview_);
        messagesGroup_->addBlock(previewRow, false)->layout()->setContentsMargins(16, 0, 16, 14);

        motion_ = new ToggleSwitch(messagesGroup_);
        motion_->setChecked(prefs.reduceMotion());
        motionRow_ = messagesGroup_->addRow(motion_);
        outer->addWidget(messagesGroup_);

        // Each change is kept at once; the text size when the slider is let go, as resizing every font takes a moment.
        connect(appSlider_, &QSlider::valueChanged, this, [this](int value) {
            DisplayPrefs::instance().setAppScale(int(std::lround(value / 5.0)) * 5);
            refresh();
        });
        connect(textSlider_, &QSlider::valueChanged, this, [this] {
            refresh();
            if (!textSlider_->isSliderDown()) applyTextScale();
        });
        connect(textSlider_, &QSlider::sliderReleased, this, &DisplayOptions::applyTextScale);
        connect(restart_, &QPushButton::clicked, this, [] { DisplayPrefs::instance().requestRestart(); });
        connect(cozy_, &QPushButton::clicked, this, [] { DisplayPrefs::instance().setDensity(DisplayPrefs::Density::Cozy); });
        connect(compact_, &QPushButton::clicked, this, [] { DisplayPrefs::instance().setDensity(DisplayPrefs::Density::Compact); });
        connect(motion_, &QAbstractButton::toggled, this, [](bool on) { DisplayPrefs::instance().setReduceMotion(on); });

        // Changed elsewhere too: the keyboard sets the app scale.
        connect(&prefs, &DisplayPrefs::appScaleChanged, this, [this](int percent) {
            const QSignalBlocker hold(appSlider_);
            appSlider_->setValue(percent);
            refresh();
        });
        connect(&prefs, &DisplayPrefs::densityChanged, this, [this] {
            refresh();
            preview_->updateGeometry();
            preview_->update();
        });

        retranslate();
        refresh();
    }

    void DisplayOptions::applyTextScale() {
        DisplayPrefs::instance().setTextScale(int(std::lround(textSlider_->value() / 5.0)) * 5);
    }

    void DisplayOptions::refresh() {
        const auto& prefs = DisplayPrefs::instance();
        appValue_->setText(QStringLiteral("%1 %").arg(prefs.appScale()));
        textValue_->setText(QStringLiteral("%1 %").arg(int(std::lround(textSlider_->value() / 5.0)) * 5));
        restartRow_->setVisible(prefs.appScale() != prefs.runningAppScale());

        const bool compact = prefs.density() == DisplayPrefs::Density::Compact;
        cozy_->setChecked(!compact);
        compact_->setChecked(compact);
    }

    void DisplayOptions::changeEvent(QEvent* event) {
        QWidget::changeEvent(event);
        if (event->type() == QEvent::LanguageChange) retranslate();
    }

    void DisplayOptions::retranslate() {
        scaleGroup_->setTitle(tr("label.groupScale"));
        appLabel_->setText(tr("label.appScale"));
        textLabel_->setText(tr("label.textSize"));
        restartRow_->setText(tr("label.appScaleRestart"));
        restart_->setText(tr("button.restartNow"));
        scaleNote_->setText(tr("label.scaleNote"));

        messagesGroup_->setTitle(tr("label.groupMessages"));
        cozyTitle_->setText(tr("label.densityCozy"));
        cozyText_->setText(tr("label.densityCozyText"));
        compactTitle_->setText(tr("label.densityCompact"));
        compactText_->setText(tr("label.densityCompactText"));
        preview_->update();

        motionRow_->setText(tr("label.reduceMotion"), tr("label.reduceMotionText"));
    }

}
