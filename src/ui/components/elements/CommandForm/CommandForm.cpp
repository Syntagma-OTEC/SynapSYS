#include "CommandForm.h"
#include "src/theme/WallpaperSurface.h"
#include "src/theme/DisplayPrefs.h"

#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/PlainText.h"
#include "src/content/TextSanitize.h"

#include <algorithm>

#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

namespace {
    /** @brief A chip's height, and the name's before them: one line, its words in the middle. */
    constexpr int kChipHeight = 26;
    constexpr int kMostOptions = 10;   ///< As many as the server lets a command have.
    constexpr int kMostChoices = 25;   ///< As many as the server lets one option offer.

    void repolish(QWidget* w) {
        w->style()->unpolish(w);
        w->style()->polish(w);
    }
}

CommandForm::CommandForm(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("commandForm"));
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(10, 5, 6, 5);
    v->setSpacing(4);

    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    flow_ = new QWidget(this);
    flow_->setObjectName(QStringLiteral("commandFormFields"));
    new FlowLayout(flow_, 6);
    title_ = new QLabel(flow_);
    title_->setObjectName(QStringLiteral("commandFormName"));
    title_->setTextFormat(Qt::PlainText);
    title_->setFixedHeight(kChipHeight);
    title_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    flow_->layout()->addWidget(title_);
    row->addWidget(flow_, 1, Qt::AlignVCenter);

    send_ = new QPushButton(tr("button.sendCommand"), this);
    send_->setProperty("class", "primary");
    send_->setCursor(Qt::PointingHandCursor);
    send_->setFixedHeight(28);
    row->addWidget(send_, 0, Qt::AlignVCenter);
    auto* close = new QToolButton(this);
    close->setObjectName(QStringLiteral("commandFormClose"));
    close->setText(QStringLiteral("✕"));
    close->setToolTip(tr("tooltip.closeCommand"));
    close->setAccessibleName(tr("tooltip.closeCommand"));
    close->setCursor(Qt::PointingHandCursor);
    row->addWidget(close, 0, Qt::AlignVCenter);
    v->addLayout(row);

    error_ = new QLabel(this);
    error_->setObjectName(QStringLiteral("commandFormError"));
    error_->setTextFormat(Qt::PlainText);
    error_->setWordWrap(true);
    error_->hide();
    v->addWidget(error_);

    connect(send_, &QPushButton::clicked, this, &CommandForm::submit);
    connect(close, &QToolButton::clicked, this, &CommandForm::cancelled);
}

void CommandForm::setSources(std::function<Choices()> members, std::function<Choices()> roles, std::function<Choices()> channels) {
    members_ = std::move(members);
    roles_ = std::move(roles);
    channels_ = std::move(channels);
}

void CommandForm::open(const QJsonObject& command) {
    for (const Field& f : fields_) {
        f.chip->hide();
        f.chip->deleteLater();
    }
    fields_.clear();
    error_->hide();

    name_ = command.value("name").toString();
    sending_ = false;
    title_->setText(QLatin1Char('/') + name_);
    title_->setToolTip(synapsys::ui::plainToolTip(command.value("description").toString()));
    // No more than the server would ever send: a list past that is not one to build a field for each of.
    const QJsonArray options = command.value("options").toArray();
    for (int i = 0; i < std::min<int>(kMostOptions, int(options.size())); ++i) addField(options.at(i).toObject());
    refresh();

    // Straight into the first field, or the send button for a command that asks nothing.
    if (!fields_.isEmpty()) {
        if (QWidget* first = fields_.first().chip->findChild<QWidget*>(QStringLiteral("commandFieldInput"))) first->setFocus();
    } else {
        send_->setFocus();
    }
}

void CommandForm::addField(const QJsonObject& option) {
    Field f;
    f.name = option.value("name").toString();
    f.type = option.value("type").toString();
    f.required = option.value("required").toBool();

    auto* chip = new QFrame(flow_);
    chip->setObjectName(QStringLiteral("commandField"));
    chip->setProperty("required", f.required);
    chip->setFixedHeight(kChipHeight);
    auto* h = new QHBoxLayout(chip);
    h->setContentsMargins(8, 0, 4, 0);
    h->setSpacing(4);
    auto* label = new QLabel(f.name, chip);
    label->setObjectName(QStringLiteral("commandFieldName"));
    label->setTextFormat(Qt::PlainText);
    label->setAlignment(Qt::AlignVCenter);
    label->setFixedHeight(kChipHeight - 2);
    h->addWidget(label, 0, Qt::AlignVCenter);
    f.chip = chip;

    // A list to pick from: an empty first row for an option that may be left out.
    const auto list = [&](const Choices& choices) {
        auto* combo = new QComboBox(chip);
        combo->setObjectName(QStringLiteral("commandFieldInput"));
        combo->setAccessibleName(f.name);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        combo->addItem(f.required ? tr("placeholder.pick") : tr("placeholder.leaveOut"), QString());
        for (const auto& [shown, id] : choices) combo->addItem(shown, id);
        combo->setFixedHeight(kChipHeight - 2);
        connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, &CommandForm::refresh);
        h->addWidget(combo, 0, Qt::AlignVCenter);
        return combo;
    };

    if (f.type == QLatin1String("text") || f.type == QLatin1String("number")) {
        auto* edit = new QLineEdit(chip);
        edit->setObjectName(QStringLiteral("commandFieldInput"));
        edit->setAccessibleName(f.name);
        edit->setMinimumWidth(80);
        if (f.type == QLatin1String("number")) {
            edit->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("-?[0-9]{0,10}")), edit));
            edit->setFixedWidth(90);
        } else {
            edit->setMaxLength(option.value("maxLength").toInt(200));
            edit->setMinimumWidth(160);
        }
        edit->setFixedHeight(kChipHeight - 2);
        // Return goes on up to the form, which sends it: once.
        connect(edit, &QLineEdit::textChanged, this, &CommandForm::refresh);
        h->addWidget(edit, 0, Qt::AlignVCenter);
        const bool number = f.type == QLatin1String("number");
        f.value = [edit, number]() -> QJsonValue {
            const QString t = edit->text().trimmed();
            if (t.isEmpty() || t == QLatin1String("-")) return QJsonValue(QJsonValue::Undefined);
            if (number) return QJsonValue(static_cast<double>(t.toLongLong()));
            return t;
        };
    } else if (f.type == QLatin1String("yesno")) {
        auto* toggle = new QPushButton(chip);
        toggle->setObjectName(QStringLiteral("commandFieldInput"));
        toggle->setProperty("class", "commandToggle");
        toggle->setCheckable(true);
        toggle->setCursor(Qt::PointingHandCursor);
        toggle->setAccessibleName(f.name);
        const auto label = [toggle] { toggle->setText(toggle->isChecked() ? tr("label.yes") : tr("label.no")); };
        label();
        connect(toggle, &QPushButton::toggled, this, [this, label] {
            label();
            refresh();
        });
        toggle->setFixedHeight(kChipHeight - 2);
        h->addWidget(toggle, 0, Qt::AlignVCenter);
        f.value = [toggle]() -> QJsonValue { return toggle->isChecked(); };
    } else {
        Choices choices;
        if (f.type == QLatin1String("member") && members_) choices = members_();
        else if (f.type == QLatin1String("role") && roles_) choices = roles_();
        else if (f.type == QLatin1String("channel") && channels_) choices = channels_();
        else
            // Shown on one line, nothing invisible; the value sent is as it came.
            for (const QJsonValue& c : option.value("choices").toArray()) {
                if (choices.size() >= kMostChoices) break;
                choices.append({ synapsys::text::withoutControls(c.toString()), c.toString() });
            }
        QComboBox* combo = list(choices);
        f.value = [combo]() -> QJsonValue {
            const QString id = combo->currentData().toString();
            return id.isEmpty() ? QJsonValue(QJsonValue::Undefined) : QJsonValue(id);
        };
    }

    flow_->layout()->addWidget(chip);
    fields_.append(f);
}

void CommandForm::refresh() {
    // Sent only once every required option has something in it.
    bool ready = true;
    for (const Field& f : fields_) {
        const bool filled = !f.value().isUndefined();
        ready &= filled || !f.required;

        // Restyled only when it fills or empties, not on every key typed into it.
        const QVariant was = f.chip->property("filled");
        if (!was.isValid() || was.toBool() != filled) {
            f.chip->setProperty("filled", filled);
            repolish(f.chip);
        }
    }
    send_->setEnabled(ready && !name_.isEmpty() && !sending_);
    error_->hide();
}

void CommandForm::submit() {
    if (!send_->isEnabled() || sending_) return;
    QJsonObject options;
    for (const Field& f : fields_)
        if (const QJsonValue v = f.value(); !v.isUndefined()) options.insert(f.name, v);
    sending_ = true;
    send_->setEnabled(false);
    emit submitted(name_, options);
}

void CommandForm::answered() {
    sending_ = false;
    refresh();
}

void CommandForm::showError(const QString& text) {
    error_->setText(text);
    error_->setVisible(!text.isEmpty());
}

void CommandForm::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        emit cancelled();
        return;
    }
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        submit();
        return;
    }
    QFrame::keyPressEvent(event);
}
