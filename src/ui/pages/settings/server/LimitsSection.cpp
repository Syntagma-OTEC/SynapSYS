#include "LimitsSection.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/widgets/ToggleSwitch.h"
#include "src/ui/pages/settings/SettingsCard.h"

#include <optional>
#include <utility>
#include <QLabel>
#include <QSet>
#include <QIntValidator>
#include <QLineEdit>
#include <QVBoxLayout>

using synapsys::ui::SettingsCard;
using synapsys::ui::SettingsRow;

namespace {
    /** @brief How wide a limit's field is: room for four digits. */
    constexpr int kNumberWidth = 88;

    /** @return The whole number in a field, or nothing while it is empty or outside its range. */
    std::optional<int> valueOf(const QLineEdit* box) {
        if (!box->hasAcceptableInput()) return std::nullopt;
        return box->text().toInt();
    }

    /** @brief The range a field takes, from the server's own bounds. */
    void setRange(QLineEdit* box, const QJsonObject& s) {
        auto* validator = static_cast<QIntValidator*>(const_cast<QValidator*>(box->validator()));
        validator->setRange(s["min"].toInt(1), s["max"].toInt(1));
    }

    /** @return A setting's name as the reader sees it; empty for one this client does not know. */
    QString titleOf(const QString& name) {
        if (name == QLatin1String("maxEmoji")) return LimitsSection::tr("label.limitMaxEmoji");
        if (name == QLatin1String("maxAnimatedEmoji")) return LimitsSection::tr("label.limitMaxAnimatedEmoji");
        if (name == QLatin1String("maxStickers")) return LimitsSection::tr("label.limitMaxStickers");
        if (name == QLatin1String("reflexChannels")) return LimitsSection::tr("label.limitReflexChannels");
        if (name == QLatin1String("reflexChannelsServer")) return LimitsSection::tr("label.limitReflexChannelsServer");
        if (name == QLatin1String("reflexChannelsPerReflex")) return LimitsSection::tr("label.limitReflexChannelsPerReflex");
        if (name == QLatin1String("reflexChannelWait")) return LimitsSection::tr("label.limitReflexChannelWait");
        return {};
    }

    /** @brief The settings this client knows, in the order they are listed. */
    constexpr const char* kKnown[] = { "maxEmoji", "maxAnimatedEmoji", "maxStickers", "reflexChannels", "reflexChannelsServer",
                                       "reflexChannelsPerReflex", "reflexChannelWait" };

    /** @return Whether a setting belongs to the card of channels reflexes make. */
    bool isReflexSetting(const QString& name) { return name.startsWith(QLatin1String("reflexChannel")); }

    /** @return The known settings the server sent, in the order they are listed. */
    QStringList knownNames(const QJsonObject& settings) {
        QStringList names;
        for (const char* name : kKnown)
            if (settings.contains(QLatin1String(name))) names.append(QLatin1String(name));
        return names;
    }
}

LimitsSection::LimitsSection(QWidget* parent) : SettingsSection(parent) {
    setObjectName("limitsSection");
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    auto* column = new synapsys::ui::SettingsColumn(this);
    v->addWidget(column);

    // One card of rows, built when the server says which settings there are.
    card_ = new SettingsCard(column);
    card_->setTitle(tr("label.limitsEmojiHeading"), tr("label.limitsEmojiNote"));
    rows_ = new QWidget(card_);
    rowsLayout_ = new QVBoxLayout(rows_);
    rowsLayout_->setContentsMargins(0, 0, 0, 0);
    rowsLayout_->setSpacing(0);
    card_->addBlock(rows_, false);

    // What a refusal says comes from the server: shown as text, never as markup.
    status_ = synapsys::ui::plainLabel(card_->addNote(QString()));
    status_->hide();
    column->addCard(card_);

    // Channels reflexes make: off until the owner turns it on.
    reflexCard_ = new SettingsCard(column);
    reflexCard_->setTitle(tr("label.limitsReflexHeading"), tr("label.limitsReflexNote"));
    reflexRows_ = new QWidget(reflexCard_);
    reflexRowsLayout_ = new QVBoxLayout(reflexRows_);
    reflexRowsLayout_->setContentsMargins(0, 0, 0, 0);
    reflexRowsLayout_->setSpacing(0);
    reflexCard_->addBlock(reflexRows_, false);
    column->addCard(reflexCard_);
    reflexCard_->hide();

    // One save for all of them, shown while something differs.
    bar_ = new synapsys::ui::SaveBar(column);
    connect(bar_, &synapsys::ui::SaveBar::saveRequested, this, &LimitsSection::save);
    connect(bar_, &synapsys::ui::SaveBar::discardRequested, this, &LimitsSection::discard);
    column->addCard(bar_);
}

void LimitsSection::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    setStatus(QString());
    emit requestSettings();
}

void LimitsSection::onSettings(const QJsonObject& settings) {
    // Only the settings this client knows how to explain. One it does not
    // would show the server's own words for it, and could not be told apart
    // from a real setting by anyone reading.
    const QStringList names = knownNames(settings);
    QSet<QString> shown(boxes_.keyBegin(), boxes_.keyEnd());
    if (reflexSwitch_) shown.insert(QStringLiteral("reflexChannels"));
    if (QSet<QString>(names.cbegin(), names.cend()) != shown) {
        rebuild(settings);
        refreshDirty();
        return;
    }

    // The same settings: the new values become the saved ones, and what the user is changing stays.
    for (const QString& name : names) {
        const QJsonObject s = settings.value(name).toObject();
        const int value = s["value"].toInt();
        if (name == QLatin1String("reflexChannels")) {
            const bool untouchedSwitch = reflexSwitch_->isChecked() == (saved_.value(name) != 0);
            if (pending_.contains(name) && pending_.value(name) == value) pending_.remove(name);
            saved_.insert(name, value);
            if (untouchedSwitch && !pending_.contains(name)) reflexSwitch_->setChecked(value != 0);
            continue;
        }
        QLineEdit* box = boxes_.value(name);
        const bool untouched = valueOf(box) == saved_.value(name);

        // A value sent is confirmed once the server says it; a field nobody touched follows the server.
        if (pending_.contains(name) && pending_.value(name) == value) pending_.remove(name);
        setRange(box, s);
        saved_.insert(name, value);
        if (untouched && !pending_.contains(name)) box->setText(QString::number(value));
    }
    if (std::exchange(settleOnNextAnswer_, false)) pending_.clear();
    refreshDirty();
}

void LimitsSection::rebuild(const QJsonObject& settings) {
    while (QLayoutItem* item = rowsLayout_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    while (QLayoutItem* item = reflexRowsLayout_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    boxes_.clear();
    reflexSwitch_ = nullptr;
    saved_.clear();
    pending_.clear();
    settleOnNextAnswer_ = false;

    for (const QString& name : knownNames(settings)) {
        const QJsonObject s = settings.value(name).toObject();

        // The switch: on or off, the owner's.
        if (name == QLatin1String("reflexChannels")) {
            reflexSwitch_ = new ToggleSwitch(reflexRows_);
            reflexSwitch_->setObjectName(QStringLiteral("limit_") + name);
            reflexSwitch_->setAccessibleName(titleOf(name));
            reflexSwitch_->setChecked(s["value"].toInt() != 0);
            reflexSwitch_->setEnabled(owner_);
            auto* row = new SettingsRow(reflexSwitch_, reflexRows_);
            row->setText(titleOf(name), tr("label.limitReflexChannelsHint"));
            row->setProperty("first", reflexRowsLayout_->isEmpty());
            reflexRowsLayout_->insertWidget(0, row);
            saved_.insert(name, s["value"].toInt());
            connect(reflexSwitch_, &QAbstractButton::toggled, this, &LimitsSection::refreshDirty);
            continue;
        }

        // A plain field that takes only a whole number in the server's range.
        auto* box = new QLineEdit(rows_);
        box->setValidator(new QIntValidator(box));
        setRange(box, s);
        box->setText(QString::number(s["value"].toInt()));
        box->setObjectName(QStringLiteral("limit_") + name);
        box->setAccessibleName(titleOf(name));
        box->setProperty("number", true);
        box->setFixedWidth(kNumberWidth);

        // Name and default on the left, the number at the right end.
        const bool reflex = isReflexSetting(name);
        box->setEnabled(!reflex || owner_);
        auto* row = new SettingsRow(box, reflex ? reflexRows_ : rows_);
        row->setText(titleOf(name), tr("label.limitDefault").arg(s["default"].toInt()));
        row->nameLabel()->setBuddy(box);
        QVBoxLayout* into = reflex ? reflexRowsLayout_ : rowsLayout_;
        row->setProperty("first", into->isEmpty());
        into->addWidget(row);

        boxes_.insert(name, box);
        saved_.insert(name, s["value"].toInt());
        connect(box, &QLineEdit::textChanged, this, &LimitsSection::refreshDirty);
    }
    reflexCard_->setVisible(reflexSwitch_ != nullptr);
}

void LimitsSection::save() {
    setStatus(QString());
    for (auto it = boxes_.cbegin(); it != boxes_.cend(); ++it) {
        // Save is held back while any field is outside its range; this is only a guard.
        const std::optional<int> typed = valueOf(it.value());
        if (!typed) return;
    }

    for (auto it = boxes_.cbegin(); it != boxes_.cend(); ++it) {
        const int value = *valueOf(it.value());
        if (value == saved_.value(it.key())) continue;

        pending_.insert(it.key(), value);
        emit requestSettingUpdate(it.key(), value);
    }
    if (reflexSwitch_) {
        const int value = reflexSwitch_->isChecked() ? 1 : 0;
        if (value != saved_.value(QStringLiteral("reflexChannels"))) {
            pending_.insert(QStringLiteral("reflexChannels"), value);
            emit requestSettingUpdate(QStringLiteral("reflexChannels"), value);
        }
    }
    refreshDirty();
}

void LimitsSection::discard() {
    for (auto it = boxes_.cbegin(); it != boxes_.cend(); ++it) it.value()->setText(QString::number(saved_.value(it.key())));
    if (reflexSwitch_) reflexSwitch_->setChecked(saved_.value(QStringLiteral("reflexChannels")) != 0);
    setStatus(QString());
    refreshDirty();
}

void LimitsSection::refreshDirty() {
    bool dirty = false;
    bool allValid = true;
    for (auto it = boxes_.cbegin(); it != boxes_.cend(); ++it) {
        const std::optional<int> typed = valueOf(it.value());
        allValid = allValid && typed.has_value();
        dirty = dirty || typed != saved_.value(it.key());
    }
    if (reflexSwitch_) dirty = dirty || (reflexSwitch_->isChecked() ? 1 : 0) != saved_.value(QStringLiteral("reflexChannels"));

    // Not again while a save is on its way, nor while a field is empty or outside its range.
    bar_->setDirty(dirty);
    bar_->setSaveEnabled(pending_.isEmpty() && allValid);
}

bool LimitsSection::hasUnsavedChanges() const {
    return bar_->isDirty();
}

void LimitsSection::setOwner(bool owner) {
    owner_ = owner;
    if (reflexSwitch_) reflexSwitch_->setEnabled(owner_);
    for (auto it = boxes_.cbegin(); it != boxes_.cend(); ++it)
        if (isReflexSetting(it.key())) it.value()->setEnabled(owner_);
}

void LimitsSection::onRefused(const QString& error) {
    // A refusal does not say which setting it was for, and others of the same save may still be on their way: the
    // settings are asked for again, answered after all of them, and what was sent is settled by that answer.
    // What was refused stays in its field, to change or discard.
    settleOnNextAnswer_ = true;
    emit requestSettings();
    setStatus(error);
    refreshDirty();
}

void LimitsSection::onConnectionEnded() {
    if (pending_.isEmpty() && !settleOnNextAnswer_) return;

    // What was sent got no answer, and a settings answer waited for will not come.
    pending_.clear();
    settleOnNextAnswer_ = false;
    setStatus(tr("label.connectionEnded"));
    refreshDirty();
}

void LimitsSection::setStatus(const QString& text) {
    status_->setText(text);
    status_->setVisible(!text.isEmpty());
}
