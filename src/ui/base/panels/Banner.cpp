/**
 * @file Banner.cpp
 * @brief Implementation of Banner.h.
 * @author SashexSRB
 */

#include "Banner.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/Style.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace synapsys::ui {

namespace {
    constexpr const char* kToneNames[] = { "quiet", "info", "warning", "danger" };
    constexpr const char* kIconInks[] = { "text-muted", "chip-on-text", "warning-icon", "danger" };
}

Banner::Banner(const QString& objectName, QWidget* parent) : QFrame(parent) {
    setObjectName(objectName);
    setProperty("banner", true);

    row_ = new QHBoxLayout(this);
    row_->setContentsMargins(14, 10, 14, 10);
    row_->setSpacing(10);
    icon_ = new QLabel(this);
    icon_->setObjectName(QStringLiteral("bannerIcon"));

    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    title_ = plainLabel(new QLabel(this));
    title_->setObjectName(QStringLiteral("bannerTitle"));
    title_->setWordWrap(true);
    title_->hide();
    text_ = plainLabel(new QLabel(this));
    text_->setObjectName(QStringLiteral("bannerText"));
    text_->setWordWrap(true);
    words->addWidget(title_);
    words->addWidget(text_);

    row_->addWidget(icon_, 0, Qt::AlignVCenter);
    row_->addLayout(words, 1);
    connect(&theme::ThemeColors::instance(), &theme::ThemeColors::changed, this, &Banner::paintIcon);
    hide();
}

void Banner::setLook(Tone tone, QStringView icon, int iconSize) {
    tone_ = tone;
    iconName_ = icon.toString();
    iconSize_ = iconSize;
    icon_->setFixedSize(iconSize, iconSize);

    // The parts too, so each rule can name its part and tone.
    const char* name = kToneNames[static_cast<int>(tone)];
    setStyleProperty(this, "tone", name);
    for (QWidget* part : findChildren<QWidget*>()) setStyleProperty(part, "tone", name);
    paintIcon();
}

void Banner::setWords(const QString& title, const QString& text) {
    title_->setText(title);
    title_->setVisible(!title.isEmpty());
    text_->setText(text);
}

QPushButton* Banner::addButton(const char* kind) {
    auto* button = new QPushButton(this);
    button->setProperty("class", kind);
    button->setCursor(Qt::PointingHandCursor);
    button->setProperty("tone", property("tone"));
    row_->addWidget(button, 0, Qt::AlignVCenter);
    return button;
}

QPushButton* Banner::addDismiss(const QString& tip) {
    auto* cross = addButton("");
    cross->setObjectName(QStringLiteral("bannerDismiss"));
    cross->setFixedSize(32, 32);
    cross->setIconSize(QSize(14, 14));
    cross->setIcon(themedIcon(u"close"));
    cross->setToolTip(plainToolTip(tip));
    cross->setAccessibleName(tip);
    return cross;
}

QString Banner::text() const {
    return text_->text();
}

void Banner::paintIcon() {
    if (iconName_.isEmpty()) return;

    const QColor ink = theme::ThemeColors::instance().color(QLatin1String(kIconInks[static_cast<int>(tone_)]));
    icon_->setPixmap(iconPixmap(iconName_, iconSize_, ink, devicePixelRatioF()));
}

}
