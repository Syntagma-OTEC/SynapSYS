#include "DisplayOptions.h"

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
            small.setPointSizeF(small.pointSizeF() * 10.0 / 12.0);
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
                    // A picture, the name and time over the words.
                    p.setPen(Qt::NoPen);
                    p.setBrush(colour);
                    p.drawEllipse(QRect(kPad, y, kAvatar, kAvatar));
                    const int x = kPad + kAvatar + 10;
                    const int nameBase = y + bm.ascent();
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
        static constexpr int kAvatar = 32;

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
                v->addWidget(l);
            }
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
        scaleGroup_ = new QGroupBox(this);
        auto* scale = new QVBoxLayout(scaleGroup_);
        scale->setSpacing(8);
        const auto sliderRow = [this, scale](QLabel*& label, QSlider*& slider, QLabel*& value, QLabel*& range, int least, int most) {
            auto* row = new QHBoxLayout;
            row->setSpacing(12);
            label = new QLabel(scaleGroup_);
            label->setMinimumWidth(110);
            slider = percentSlider(least, most, scaleGroup_);
            value = new QLabel(scaleGroup_);
            value->setMinimumWidth(QFontMetrics(value->font()).horizontalAdvance(QStringLiteral("200 %")) + 8);
            range = new QLabel(QStringLiteral("%1 – %2 %").arg(least).arg(most), scaleGroup_);
            range->setObjectName(QStringLiteral("memberNote"));
            label->setBuddy(slider);
            row->addWidget(label);
            row->addWidget(slider, 1);
            row->addWidget(value);
            row->addWidget(range);
            scale->addLayout(row);
        };
        sliderRow(appLabel_, appSlider_, appValue_, appRange_, DisplayPrefs::kMinAppScale, DisplayPrefs::kMaxAppScale);
        sliderRow(textLabel_, textSlider_, textValue_, textRange_, DisplayPrefs::kMinTextScale, DisplayPrefs::kMaxTextScale);
        appSlider_->setValue(prefs.appScale());
        textSlider_->setValue(prefs.textScale());

        // A new app scale waits for the next start; the button gives it one now.
        restartRow_ = new QWidget(scaleGroup_);
        restartRow_->setObjectName(QStringLiteral("displayRestartRow"));
        auto* restart = new QHBoxLayout(restartRow_);
        restart->setContentsMargins(0, 0, 0, 0);
        restartNote_ = new QLabel(restartRow_);
        restartNote_->setObjectName(QStringLiteral("memberNote"));
        restart_ = new QPushButton(restartRow_);
        restart_->setProperty("class", "secondary");
        restart->addWidget(restartNote_);
        restart->addWidget(restart_);
        restart->addStretch(1);
        scale->addWidget(restartRow_);

        scaleNote_ = new QLabel(scaleGroup_);
        scaleNote_->setObjectName(QStringLiteral("memberNote"));
        scaleNote_->setWordWrap(true);
        scale->addWidget(scaleNote_);
        outer->addWidget(scaleGroup_);

        // Messages: cozy or compact, and how they will look.
        messagesGroup_ = new QGroupBox(this);
        auto* messages = new QVBoxLayout(messagesGroup_);
        messages->setSpacing(10);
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
        messages->addLayout(cards);
        previewHeading_ = new QLabel(messagesGroup_);
        previewHeading_->setObjectName(QStringLiteral("memberNote"));
        messages->addWidget(previewHeading_);
        preview_ = new DisplayPreview(messagesGroup_);
        messages->addWidget(preview_);
        outer->addWidget(messagesGroup_);

        // Motion: pictures hold still, fades are off.
        motionGroup_ = new QGroupBox(this);
        auto* motion = new QHBoxLayout(motionGroup_);
        motion->setSpacing(12);
        auto* words = new QVBoxLayout;
        words->setSpacing(3);
        motionTitle_ = new QLabel(motionGroup_);
        motionTitle_->setObjectName(QStringLiteral("densityTitle"));
        motionText_ = new QLabel(motionGroup_);
        motionText_->setObjectName(QStringLiteral("memberNote"));
        motionText_->setWordWrap(true);
        words->addWidget(motionTitle_);
        words->addWidget(motionText_);
        motion->addLayout(words, 1);
        motion_ = new ToggleSwitch(motionGroup_);
        motion_->setChecked(prefs.reduceMotion());
        motion->addWidget(motion_, 0, Qt::AlignVCenter);
        outer->addWidget(motionGroup_);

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
        restartNote_->setText(tr("label.appScaleRestart"));
        restart_->setText(tr("button.restartNow"));
        scaleNote_->setText(tr("label.scaleNote"));

        messagesGroup_->setTitle(tr("label.groupMessages"));
        cozyTitle_->setText(tr("label.densityCozy"));
        cozyText_->setText(tr("label.densityCozyText"));
        compactTitle_->setText(tr("label.densityCompact"));
        compactText_->setText(tr("label.densityCompactText"));
        previewHeading_->setText(tr("label.displayPreview"));
        preview_->update();

        motionGroup_->setTitle(tr("label.groupMotion"));
        motionTitle_->setText(tr("label.reduceMotion"));
        motionText_->setText(tr("label.reduceMotionText"));
        motion_->setAccessibleName(tr("label.reduceMotion"));
    }

}
