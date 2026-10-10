#include "ReflexEditor.h"

#include "ReflexPersonaDialog.h"
#include "ReflexValueEdit.h"
#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/utils/AvatarStore.h"

#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace rx = synapsys::ui::reflexes;
using synapsys::model::RoleDef;

namespace {
    /** @brief A picker's height: words and glyphs in a sentence take it too, so they line up with the pickers. */
    constexpr int kLineHeight = 28;

    /** @brief How long a cooldown or a given role may last, in seconds, as the menus offer them. */
    const QVector<int> kCooldowns = { 60, 300, 600, 1800, 3600, 6 * 3600, 86400, 7 * 86400 };
    const QVector<int> kRoleLengths = { 0, 600, 3600, 6 * 3600, 86400, 7 * 86400, 30 * 86400 };

    QLabel* word(const QString& text, QWidget* parent) {
        auto* l = new QLabel(text, parent);
        l->setObjectName(QStringLiteral("reflexWord"));
        l->setMinimumHeight(kLineHeight);
        l->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        return l;
    }

    QLabel* glyphLabel(rx::Glyph g, QWidget* parent) {
        auto* l = new QLabel(parent);
        l->setObjectName(QStringLiteral("reflexGlyph"));
        l->setMinimumHeight(kLineHeight);
        l->setAlignment(Qt::AlignCenter);
        l->setPixmap(rx::glyph(g, 16, synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")),
                               parent->devicePixelRatioF()));
        return l;
    }

    /** @brief A row of words and pickers that wraps like a sentence, on the card's own colour. */
    QWidget* sentence(QWidget* parent) {
        auto* w = new QWidget(parent);
        w->setObjectName(QStringLiteral("reflexSentence"));
        new FlowLayout(w, 6);
        return w;
    }

    QComboBox* picker(QWidget* parent) {
        auto* c = new QComboBox(parent);
        c->setObjectName(QStringLiteral("reflexPicker"));
        c->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        return c;
    }
}

ReflexEditor::ReflexEditor(synapsys::session::ClientSession* session, QWidget* parent) : QWidget(parent), session_(session) {
    setObjectName(QStringLiteral("reflexEditor"));

    auto* page = new QVBoxLayout(this);
    page->setContentsMargins(0, 0, 0, 0);
    page->setSpacing(10);
    buildHeader(page);

    // The steps on the left, scrolling; the values beside them.
    auto* body = new QHBoxLayout;
    body->setSpacing(12);

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("reflexScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* column = new QWidget(scroll);
    column->setObjectName(QStringLiteral("reflexColumn"));
    auto* columnLayout = new QVBoxLayout(column);
    columnLayout->setContentsMargins(0, 0, 4, 0);
    columnLayout->setSpacing(8);
    columnLayout->addWidget(buildWhen());

    auto* then = new QLabel(rx::text("label.thenInOrder"), column);
    then->setObjectName(QStringLiteral("reflexHeading"));
    columnLayout->addWidget(then);

    stepsLayout_ = new QVBoxLayout;
    stepsLayout_->setSpacing(8);
    columnLayout->addLayout(stepsLayout_);

    addStep_ = new QPushButton(rx::text("button.addStep"), column);
    addStep_->setObjectName(QStringLiteral("reflexAddStep"));
    addStep_->setCursor(Qt::PointingHandCursor);
    auto* kinds = new QMenu(addStep_);
    kinds->addAction(rx::text("menu.stepPost"), this, [this] { addStep(QStringLiteral("post")); });
    kinds->addAction(rx::text("menu.stepGiveRole"), this, [this] { addStep(QStringLiteral("give_role")); });
    kinds->addAction(rx::text("menu.stepTakeRole"), this, [this] { addStep(QStringLiteral("take_role")); });
    connect(addStep_, &QPushButton::clicked, this, [this, kinds] {
        kinds->popup(addStep_->mapToGlobal(QPoint(0, addStep_->height())));
    });
    columnLayout->addWidget(addStep_);
    columnLayout->addStretch(1);

    scroll->setWidget(column);
    body->addWidget(scroll, 1);
    body->addWidget(buildValues(), 0, Qt::AlignTop);
    page->addLayout(body, 1);

    buildFooter(page);
}

// --- Building ---

void ReflexEditor::buildHeader(QVBoxLayout* page) {
    auto* row = new QHBoxLayout;
    row->setSpacing(10);

    const QColor muted = synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted"));
    auto* back = new QPushButton(rx::text("button.backToReflexes"), this);
    back->setObjectName(QStringLiteral("reflexBack"));
    back->setIcon(QIcon(rx::glyph(rx::Glyph::Back, 14, muted, devicePixelRatioF())));
    back->setCursor(Qt::PointingHandCursor);
    connect(back, &QPushButton::clicked, this, [this] {
        if (!dirty()) {
            emit backRequested();
            return;
        }
        synapsys::ui::askToConfirm(this, rx::text("messageBox.leaveUnsaved.title"), rx::text("messageBox.leaveUnsaved.body"),
                                   [this] { emit backRequested(); });
    });
    row->addWidget(back);

    name_ = new QLineEdit(this);
    name_->setObjectName(QStringLiteral("reflexName"));
    name_->setMaxLength(rx::kMaxNameLength);
    name_->setPlaceholderText(rx::text("placeholder.reflexName"));
    name_->setAccessibleName(rx::text("placeholder.reflexName"));
    name_->setMinimumWidth(140);
    name_->setMaximumWidth(260);
    row->addWidget(name_, 1);

    enabled_ = new ToggleSwitch(this);
    enabled_->setAccessibleName(rx::text("label.on"));
    row->addWidget(enabled_);
    auto* on = new QLabel(rx::text("label.on"), this);
    on->setObjectName(QStringLiteral("reflexWord"));
    row->addWidget(on);
    row->addStretch(1);

    // The name and picture its posts carry, always with the badge.
    auto* postsAs = new QLabel(rx::text("label.postsAs"), this);
    postsAs->setObjectName(QStringLiteral("reflexHint"));
    row->addWidget(postsAs);
    personaPicture_ = new QLabel(this);
    personaPicture_->setFixedSize(26, 26);
    row->addWidget(personaPicture_);
    personaName_ = new QLabel(this);
    personaName_->setObjectName(QStringLiteral("reflexPersonaName"));
    personaName_->setTextFormat(Qt::PlainText);
    personaName_->setMaximumWidth(160);
    row->addWidget(personaName_);
    auto* badge = new QLabel(rx::text("label.reflexBadge"), this);
    badge->setObjectName(QStringLiteral("reflexBadge"));
    badge->setFixedHeight(16);
    row->addWidget(badge, 0, Qt::AlignVCenter);

    auto* persona = new QPushButton(rx::text("button.nameAndPicture"), this);
    persona->setObjectName(QStringLiteral("reflexSmallButton"));
    persona->setCursor(Qt::PointingHandCursor);
    connect(persona, &QPushButton::clicked, this, [this] {
        auto* dialog = new ReflexPersonaDialog(persona_, pictureShown_);
        connect(dialog, &QDialog::accepted, this, [this, dialog] {
            if (!dialog->name().isEmpty()) persona_ = dialog->name();
            if (dialog->picture() != pictureShown_) {
                pictureShown_ = dialog->picture();
                pictureToSave_ = dialog->picture().isNull() ? QStringLiteral("") : dialog->picture();
            }
            refreshPersona();
        });
        synapsys::ui::Overlay::open(dialog, this);
    });
    row->addWidget(persona);
    page->addLayout(row);

    connect(name_, &QLineEdit::textEdited, this, [this] { error_->clear(); });
}

QWidget* ReflexEditor::buildWhen() {
    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("reflexCard"));
    card->setProperty("tone", QStringLiteral("when"));
    auto* v = new QVBoxLayout(card);
    v->setContentsMargins(12, 9, 12, 10);
    v->setSpacing(6);

    auto* head = new QHBoxLayout;
    head->setSpacing(6);
    QLabel* bolt = glyphLabel(rx::Glyph::Bolt, card);
    bolt->setMinimumHeight(0);
    head->addWidget(bolt);
    auto* label = new QLabel(rx::text("label.when"), card);
    label->setObjectName(QStringLiteral("reflexCardLabel"));
    label->setProperty("tone", QStringLiteral("when"));
    head->addWidget(label);
    head->addStretch(1);
    auto* hint = new QLabel(rx::text("label.whenHint"), card);
    hint->setObjectName(QStringLiteral("reflexHint"));
    head->addWidget(hint);
    v->addLayout(head);

    QWidget* line = sentence(card);
    trigger_ = picker(line);
    trigger_->addItem(rx::text("trigger.memberJoins"), QStringLiteral("member_join"));
    trigger_->addItem(rx::text("trigger.memberLeaves"), QStringLiteral("member_leave"));
    trigger_->addItem(rx::text("trigger.roleGiven"), QStringLiteral("role_given"));
    trigger_->addItem(rx::text("trigger.roleTaken"), QStringLiteral("role_taken"));
    line->layout()->addWidget(trigger_);

    triggerRole_ = picker(line);
    triggerRoleRow_ = triggerRole_;
    line->layout()->addWidget(triggerRole_);

    cooldown_ = picker(line);
    cooldown_->addItem(rx::text("cooldown.none"), QStringLiteral("none"));
    cooldown_->addItem(rx::text("cooldown.member"), QStringLiteral("member"));
    cooldown_->addItem(rx::text("cooldown.all"), QStringLiteral("all"));
    line->layout()->addWidget(cooldown_);

    cooldownLength_ = picker(line);
    for (int seconds : kCooldowns) cooldownLength_->addItem(rx::lengthText(seconds), seconds);
    line->layout()->addWidget(cooldownLength_);
    v->addWidget(line);

    connect(trigger_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        refreshWhen();
        error_->clear();
    });
    connect(cooldown_, qOverload<int>(&QComboBox::currentIndexChanged), this, &ReflexEditor::refreshWhen);
    return card;
}

QWidget* ReflexEditor::buildValues() {
    auto* panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("reflexValues"));
    panel->setFixedWidth(262);
    auto* v = new QVBoxLayout(panel);
    v->setContentsMargins(12, 12, 12, 12);
    v->setSpacing(4);

    auto* heading = new QLabel(rx::text("label.values"), panel);
    heading->setObjectName(QStringLiteral("reflexPanelHeading"));
    v->addWidget(heading);
    auto* note = new QLabel(rx::text("label.valuesNote"), panel);
    note->setObjectName(QStringLiteral("reflexHint"));
    note->setWordWrap(true);
    v->addWidget(note);

    valuesHolder_ = new QWidget(panel);
    valuesHolder_->setObjectName(QStringLiteral("reflexValuesList"));
    new QVBoxLayout(valuesHolder_);
    valuesHolder_->layout()->setContentsMargins(0, 0, 0, 0);
    valuesHolder_->layout()->setSpacing(2);
    v->addWidget(valuesHolder_);
    return panel;
}

void ReflexEditor::buildFooter(QVBoxLayout* page) {
    auto* footer = new QFrame(this);
    footer->setObjectName(QStringLiteral("reflexFooter"));
    auto* row = new QHBoxLayout(footer);
    row->setContentsMargins(0, 8, 0, 0);
    row->setSpacing(10);

    auto* lines = new QVBoxLayout;
    lines->setSpacing(2);
    footerLine_ = new QLabel(footer);
    footerLine_->setObjectName(QStringLiteral("reflexHint"));
    footerLine_->setTextFormat(Qt::PlainText);
    lines->addWidget(footerLine_);
    error_ = new QLabel(footer);
    error_->setObjectName(QStringLiteral("reflexError"));
    error_->setTextFormat(Qt::PlainText);
    error_->setWordWrap(true);
    lines->addWidget(error_);
    row->addLayout(lines, 1);

    delete_ = new QPushButton(rx::text("button.deleteReflex"), footer);
    delete_->setProperty("class", "destructive");
    discard_ = new QPushButton(rx::text("button.discard"), footer);
    discard_->setProperty("class", "secondary");
    save_ = new QPushButton(rx::text("button.save"), footer);
    save_->setProperty("class", "primary");
    for (QPushButton* b : { delete_, discard_, save_ }) {
        b->setCursor(Qt::PointingHandCursor);
        row->addWidget(b);
    }
    page->addWidget(footer);

    connect(delete_, &QPushButton::clicked, this, [this] {
        if (id_.isEmpty()) return;
        synapsys::ui::askToConfirm(this, rx::text("messageBox.deleteReflex.title"),
                                   rx::text("messageBox.deleteReflex.body").arg(name_->text()),
                                   [this] { emit deleteRequested(id_); });
    });
    connect(discard_, &QPushButton::clicked, this, [this] {
        pictureToSave_ = QString();
        load(loadedDefinition_, loadedEnabled_, pictureShown_);
        loaded_ = snapshot();
    });
    connect(save_, &QPushButton::clicked, this, [this] {
        error_->clear();
        busy_ = true;
        save_->setEnabled(false);
        emit saveRequested(id_, definition(), enabled_->isChecked(), pictureToSave_);
    });
}

// --- Opening ---

void ReflexEditor::setChannels(const QVector<QPair<QString, quint64>>& channels) {
    channels_ = channels;
}

void ReflexEditor::openReflex(const QString& id, const QJsonObject& definition, const QJsonObject& summary) {
    id_ = id;
    saver_ = summary.value("saver").toString();
    const QString hash = summary.value("picture").toString();
    const QString picture = hash.isEmpty() ? QString() : synapsys::utils::AvatarStore::instance().get(hash);
    load(definition, summary.value("enabled").toBool(), picture);
    loaded_ = snapshot();
}

void ReflexEditor::openNew(const QJsonObject& definition) {
    id_.clear();
    saver_.clear();
    load(definition, false, QString());
    loaded_ = snapshot();
}

void ReflexEditor::load(const QJsonObject& definition, bool enabled, const QString& personaPicture) {
    loadedDefinition_ = definition;
    loadedEnabled_ = enabled;
    pictureShown_ = personaPicture;
    pictureToSave_ = QString();
    busy_ = false;
    error_->clear();

    name_->setText(definition.value("name").toString());
    persona_ = definition.value("persona").toString();
    enabled_->setChecked(enabled);

    // What sets it off, its role, and its cooldown.
    const QJsonObject trigger = definition.value("trigger").toObject();
    {
        const QSignalBlocker hold(trigger_);
        trigger_->setCurrentIndex(std::max(0, trigger_->findData(trigger.value("kind").toString(QStringLiteral("member_join")))));
    }
    fillRoles(triggerRole_, trigger.value("role").toString().toULongLong());
    const QJsonObject cooldown = trigger.value("cooldown").toObject();
    {
        const QSignalBlocker hold(cooldown_);
        cooldown_->setCurrentIndex(std::max(0, cooldown_->findData(cooldown.value("per").toString(QStringLiteral("none")))));
    }
    const int seconds = cooldown.value("seconds").toInt(3600);
    cooldownLength_->setCurrentIndex(std::max(0, cooldownLength_->findData(seconds)));

    showSteps(definition.value("steps").toArray());
    refreshWhen();
    refreshPersona();
    delete_->setVisible(!id_.isEmpty());
}

// --- Steps ---

void ReflexEditor::showSteps(const QJsonArray& steps) {
    for (const StepUi& s : steps_) {
        s.card->hide();
        s.card->deleteLater();
    }
    steps_.clear();
    lastText_.clear();
    for (const QJsonValue& v : steps) addStepCard(v.toObject());
    refreshFooter();
}

void ReflexEditor::addStepCard(const QJsonObject& step) {
    StepUi ui;
    ui.kind = step.value("kind").toString();

    ui.card = new QFrame(this);
    ui.card->setObjectName(QStringLiteral("reflexStep"));
    auto* row = new QHBoxLayout(ui.card);
    row->setContentsMargins(10, 9, 8, 9);
    row->setSpacing(10);

    ui.number = new QLabel(ui.card);
    ui.number->setObjectName(QStringLiteral("reflexStepNumber"));
    ui.number->setAlignment(Qt::AlignCenter);
    ui.number->setFixedSize(22, 22);
    row->addWidget(ui.number, 0, Qt::AlignTop);

    auto* middle = new QVBoxLayout;
    middle->setSpacing(8);
    QWidget* line = sentence(ui.card);
    auto* flow = line->layout();

    if (ui.kind == QLatin1String("post")) {
        flow->addWidget(glyphLabel(rx::Glyph::Message, line));
        flow->addWidget(word(rx::text("step.postIn"), line));
        ui.channel = picker(line);
        fillChannels(ui.channel, step.value("channel").toString().toULongLong());
        flow->addWidget(ui.channel);
        middle->addWidget(line);

        ui.text = new ReflexValueEdit(ui.card);
        ui.text->setNames(names_);
        ui.text->setTemplate(step.value("text").toString());
        ui.text->setAccessibleName(rx::text("label.message"));
        middle->addWidget(ui.text);

        QWidget* under = sentence(ui.card);
        ui.pings = picker(under);
        ui.pings->addItem(rx::text("pings.member"), QStringLiteral("member"));
        ui.pings->addItem(rx::text("pings.none"), QStringLiteral("none"));
        ui.pings->setCurrentIndex(std::max(0, ui.pings->findData(step.value("pings").toString(QStringLiteral("member")))));
        under->layout()->addWidget(ui.pings);
        ui.counter = new QLabel(under);
        ui.counter->setObjectName(QStringLiteral("reflexHint"));
        ui.counter->setMinimumHeight(kLineHeight);
        ui.counter->setAlignment(Qt::AlignVCenter);
        under->layout()->addWidget(ui.counter);
        middle->addWidget(under);

        // Counted as the server counts it: the message as written, values in braces.
        ReflexValueEdit* text = ui.text;
        QLabel* counter = ui.counter;
        const auto count = [text, counter] {
            const int n = text->templateLength();
            counter->setText(rx::text("label.counter").arg(n).arg(rx::kMaxTextLength));
            counter->setProperty("over", n > rx::kMaxTextLength);
            counter->style()->unpolish(counter);
            counter->style()->polish(counter);
        };
        connect(ui.text, &QTextEdit::textChanged, this, count);
        connect(ui.text, &QTextEdit::textChanged, this, [this] { error_->clear(); });
        connect(ui.text, &ReflexValueEdit::focused, this, [this, text] { lastText_ = text; });
        count();
        if (!lastText_) lastText_ = ui.text;
    } else {
        const bool give = ui.kind == QLatin1String("give_role");
        flow->addWidget(glyphLabel(rx::Glyph::Role, line));
        flow->addWidget(word(rx::text(give ? "step.give" : "step.take"), line));
        ui.role = picker(line);
        fillRoles(ui.role, step.value("role").toString().toULongLong());
        flow->addWidget(ui.role);
        flow->addWidget(word(rx::text(give ? "step.toTheMember" : "step.fromTheMember"), line));
        if (give) {
            ui.duration = picker(line);
            for (int seconds : kRoleLengths)
                ui.duration->addItem(seconds == 0 ? rx::text("duration.untilTaken") : rx::text("duration.for").arg(rx::lengthText(seconds)), seconds);
            ui.duration->setCurrentIndex(std::max(0, ui.duration->findData(step.value("seconds").toInt())));
            flow->addWidget(ui.duration);
        }
        middle->addWidget(line);
    }
    row->addLayout(middle, 1);

    // Moved, copied or taken out from its menu.
    auto* more = new QToolButton(ui.card);
    more->setObjectName(QStringLiteral("reflexStepMenu"));
    more->setIcon(QIcon(rx::glyph(rx::Glyph::More, 16, synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")),
                                  devicePixelRatioF())));
    more->setAccessibleName(rx::text("tooltip.stepMenu"));
    more->setToolTip(rx::text("tooltip.stepMenu"));
    more->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(more);
    QFrame* card = ui.card;
    const auto indexOf = [this, card] {
        for (int i = 0; i < steps_.size(); ++i)
            if (steps_[i].card == card) return i;
        return -1;
    };
    menu->addAction(rx::text("menu.moveUp"), this, [this, indexOf] { moveStep(indexOf(), -1); });
    menu->addAction(rx::text("menu.moveDown"), this, [this, indexOf] { moveStep(indexOf(), 1); });
    menu->addAction(rx::text("menu.duplicate"), this, [this, indexOf] { duplicateStep(indexOf()); });
    menu->addSeparator();
    menu->addAction(rx::text("menu.deleteStep"), this, [this, indexOf] { removeStep(indexOf()); });
    more->setMenu(menu);
    row->addWidget(more, 0, Qt::AlignTop);

    for (QComboBox* c : { ui.channel, ui.pings, ui.role, ui.duration })
        if (c) connect(c, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { error_->clear(); });

    stepsLayout_->addWidget(ui.card);
    steps_.append(ui);
}

QJsonArray ReflexEditor::steps() const {
    QJsonArray out;
    for (const StepUi& s : steps_) {
        QJsonObject o{ {"kind", s.kind} };
        if (s.kind == QLatin1String("post")) {
            o["channel"] = s.channel->currentData().toString();
            o["text"] = s.text->templateText();
            o["pings"] = s.pings->currentData().toString();
        } else {
            o["role"] = s.role->currentData().toString();
            if (s.duration) o["seconds"] = s.duration->currentData().toInt();
        }
        out.append(o);
    }
    return out;
}

void ReflexEditor::moveStep(int index, int by) {
    const int to = index + by;
    QJsonArray all = steps();
    if (index < 0 || to < 0 || to >= all.size()) return;
    const QJsonValue moved = all.at(index);
    all.removeAt(index);
    all.insert(to, moved);
    showSteps(all);
}

void ReflexEditor::duplicateStep(int index) {
    QJsonArray all = steps();
    if (index < 0 || index >= all.size() || all.size() >= rx::kMaxSteps) return;
    all.insert(index + 1, all.at(index));
    showSteps(all);
}

void ReflexEditor::removeStep(int index) {
    QJsonArray all = steps();
    if (index < 0 || index >= all.size()) return;
    all.removeAt(index);
    showSteps(all);
}

void ReflexEditor::addStep(const QString& kind) {
    if (steps_.size() >= rx::kMaxSteps) return;
    QJsonObject step{ {"kind", kind} };
    if (kind == QLatin1String("post")) step["pings"] = QStringLiteral("member");
    addStepCard(step);
    refreshFooter();
    error_->clear();
}

// --- Pickers ---

void ReflexEditor::fillRoles(QComboBox* combo, quint64 chosen) const {
    const QSignalBlocker hold(combo);
    combo->clear();
    combo->addItem(rx::text("placeholder.chooseRole"), QString());

    // The roles that can be held, highest first, as the roles list shows them.
    QVector<RoleDef> roles = session_ ? session_->roles() : QVector<RoleDef>();
    std::sort(roles.begin(), roles.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });
    for (const RoleDef& r : roles)
        if (synapsys::model::isAssignable(r)) combo->addItem(r.name, QString::number(r.id));
    combo->setCurrentIndex(std::max(0, combo->findData(chosen ? QString::number(chosen) : QString())));
}

void ReflexEditor::fillChannels(QComboBox* combo, quint64 chosen) const {
    const QSignalBlocker hold(combo);
    combo->clear();
    combo->addItem(rx::text("placeholder.chooseChannel"), QString());
    for (const auto& [name, id] : channels_) combo->addItem(QLatin1Char('#') + name, QString::number(id));
    combo->setCurrentIndex(std::max(0, combo->findData(chosen ? QString::number(chosen) : QString())));
}

// --- What shows ---

void ReflexEditor::refreshWhen() {
    const QString kind = trigger_->currentData().toString();
    triggerRoleRow_->setVisible(kind == QLatin1String("role_given") || kind == QLatin1String("role_taken"));
    cooldownLength_->setVisible(cooldown_->currentData().toString() != QLatin1String("none"));

    // The values it can use, named for what set it off.
    QLayout* list = valuesHolder_->layout();
    while (QLayoutItem* item = list->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    for (const auto& [heading, values] : rx::valueGroups(kind)) {
        auto* label = new QLabel(heading, valuesHolder_);
        label->setObjectName(QStringLiteral("reflexValuesGroup"));
        list->addWidget(label);

        // The panel's chips a size below the message's, as the board has them.
        QFont small = font();
        small.setPixelSize(12);
        for (const rx::ValueInfo& value : values) {
            const QPixmap chip = rx::valueChip(value.label, small, devicePixelRatioF());
            auto* button = new QPushButton(value.example, valuesHolder_);
            button->setObjectName(QStringLiteral("reflexValueButton"));
            button->setIcon(QIcon(chip));
            button->setIconSize(chip.size() / chip.devicePixelRatio());
            button->setCursor(Qt::PointingHandCursor);
            button->setToolTip(rx::text("tooltip.insertValue"));
            list->addWidget(button);

            // A channel is chosen from a menu; any other value goes in as it is.
            const QString key = value.key;
            connect(button, &QPushButton::clicked, this, [this, button, key] {
                if (key != QLatin1String("channel:")) {
                    insertValue(key);
                    return;
                }
                QMenu menu(button);
                for (const auto& [name, id] : channels_)
                    menu.addAction(QLatin1Char('#') + name, this, [this, id] { insertValue(QStringLiteral("channel:%1").arg(id)); });
                if (menu.isEmpty()) return;
                menu.exec(button->mapToGlobal(QPoint(0, button->height())));
            });
        }
    }
}

void ReflexEditor::insertValue(const QString& key) {
    ReflexValueEdit* target = lastText_;
    if (!target) {
        for (const StepUi& s : steps_)
            if (s.text) {
                target = s.text;
                break;
            }
    }
    if (!target) return;
    target->insertValue(key);
    target->setFocus();
}

void ReflexEditor::refreshPersona() {
    personaPicture_->setPixmap(rx::personaPixmap(pictureShown_, 26, devicePixelRatioF()));

    // A long name is cut short here; the dialog shows it whole.
    personaName_->setText(personaName_->fontMetrics().elidedText(persona_, Qt::ElideRight, personaName_->maximumWidth()));
    personaName_->setToolTip(persona_ == personaName_->text() ? QString() : persona_);
}

void ReflexEditor::refreshFooter() {
    for (int i = 0; i < steps_.size(); ++i) steps_[i].number->setText(QString::number(i + 1));
    addStep_->setEnabled(steps_.size() < rx::kMaxSteps);

    const QString count = rx::text("label.stepCount").arg(steps_.size()).arg(rx::kMaxSteps);
    if (saver_.isEmpty()) {
        footerLine_->setText(rx::text("label.notSavedYet") + QStringLiteral(" · ") + count);
        return;
    }
    const QString who = names_.member ? names_.member(saver_.toULongLong()) : QString();
    footerLine_->setText(rx::text("label.savedBy").arg(who) + QStringLiteral(" · ") + count);
}

QJsonObject ReflexEditor::definition() const {
    const QString kind = trigger_->currentData().toString();
    QJsonObject trigger{ {"kind", kind} };
    if (kind == QLatin1String("role_given") || kind == QLatin1String("role_taken")) trigger["role"] = triggerRole_->currentData().toString();
    if (cooldown_->currentData().toString() != QLatin1String("none"))
        trigger["cooldown"] = QJsonObject{ {"per", cooldown_->currentData().toString()}, {"seconds", cooldownLength_->currentData().toInt()} };

    // Without a name it posts under its own name.
    const QString name = name_->text().trimmed();
    return QJsonObject{ {"name", name}, {"persona", persona_.isEmpty() ? name.left(rx::kMaxPersonaLength) : persona_},
                        {"trigger", trigger}, {"steps", steps()} };
}

QByteArray ReflexEditor::snapshot() const {
    return QJsonDocument(QJsonObject{ {"definition", definition()}, {"enabled", enabled_->isChecked()},
                                      {"picture", pictureToSave_.isNull() ? QStringLiteral("keep") : pictureToSave_} })
        .toJson(QJsonDocument::Compact);
}

bool ReflexEditor::dirty() const {
    return snapshot() != loaded_;
}

// --- Answers ---

void ReflexEditor::saved(const QString& id) {
    id_ = id;
    busy_ = false;
    save_->setEnabled(true);
    if (session_) saver_ = QString::number(session_->user().userId());
    loadedDefinition_ = definition();
    loadedEnabled_ = enabled_->isChecked();
    pictureToSave_ = QString();
    loaded_ = snapshot();
    delete_->setVisible(true);
    refreshFooter();
}

void ReflexEditor::saveFailed(const QString& reason) {
    busy_ = false;
    save_->setEnabled(true);
    error_->setText(reason);
}
