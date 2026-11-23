#include "ReflexEditor.h"
#include "src/theme/Typography.h"
#include "FieldGrid.h"

#include "EventPicker.h"
#include "ReflexMedia.h"
#include "src/controllers/reflex/ReflexController.h"
#include "src/theme/DisplayPrefs.h"

#include "ReflexPersonaDialog.h"
#include "ReflexValueEdit.h"
#include "src/ui/base/PlainText.h"
#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/TimeText.h"
#include "src/ui/base/widgets/FlowRow.h"
#include "src/ui/base/widgets/ToggleSwitch.h"
#include "src/ui/shell/Overlay.h"
#include "src/ui/shell/OverlayMessages.h"
#include "src/store/AvatarStore.h"
#include "src/ui/base/Menu.h"
#include "src/prefs/DateTimeFormat.h"

#include <QBoxLayout>
#include <QComboBox>
#include <QPointer>
#include <QSignalBlocker>
#include <QResizeEvent>
#include <QDateEdit>
#include <QSpinBox>
#include <QTimeEdit>
#include <QTimer>
#include <QTimeZone>
#include <QFrame>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QScrollArea>
#include <QToolButton>
#include <QGridLayout>

#include <algorithm>

namespace rx = synapsys::ui::reflexes;
using synapsys::model::RoleDef;

namespace {
    /** @brief How long a cooldown may last, in seconds, as the menus offer them. */
    const QVector<int> kCooldowns = { 60, 300, 600, 1800, 3600, 6 * 3600, 86400, 7 * 86400 };

    /** @brief A cooldown for each person using it: shorter ones first, as a command wants. */
    const QVector<int> kUseCooldowns = { 0, 5, 10, 30, 60, 300, 600, 3600, 86400 };

    /** @brief The id @everyone always has. */
    constexpr quint64 kEveryoneRoleId = 1;

    QColor muted() {
        return synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted"));
    }

    void choose(QComboBox* combo, const QVariant& data) {
        combo->setCurrentIndex(std::max(0, combo->findData(data)));
    }

    /** @brief A field's label over it, as the boards have them. */
    QWidget* labelled(const QString& label, QWidget* field, QWidget* parent) {
        auto* box = new QWidget(parent);
        box->setObjectName(QStringLiteral("reflexSentence"));
        auto* v = new QVBoxLayout(box);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(4);
        auto* l = new QLabel(label, box);
        l->setObjectName(QStringLiteral("reflexHint"));
        v->addWidget(l);
        field->setParent(box);
        v->addWidget(field);
        return box;
    }

    QLineEdit* field(int maxLength, const QString& placeholder, QWidget* parent) {
        auto* f = new QLineEdit(parent);
        f->setObjectName(QStringLiteral("reflexField"));
        f->setMaxLength(maxLength);
        f->setPlaceholderText(placeholder);
        f->setAccessibleName(placeholder);
        return f;
    }

    /** @brief A card's head: a glyph, its label in capitals, and a hint at the far end. */
    QHBoxLayout* cardHead(rx::Glyph g, QLabel*& label, QLabel*& hint, const QString& tone, QWidget* card) {
        auto* head = new QHBoxLayout;
        head->setSpacing(6);
        QLabel* icon = rx::glyphLabel(g, card);
        icon->setMinimumHeight(0);
        head->addWidget(icon);
        label = new QLabel(card);
        label->setObjectName(QStringLiteral("reflexCardLabel"));
        label->setProperty("tone", tone);
        head->addWidget(label);
        head->addStretch(1);
        hint = new QLabel(card);
        hint->setObjectName(QStringLiteral("reflexHint"));
        head->addWidget(hint);
        return head;
    }

    /** @brief The least height of the scrolling steps, however short the window. */
    constexpr int kStepsLeast = 200;
}

ReflexEditor::ReflexEditor(synapsys::session::ClientSession* session, QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("reflexEditor"));
    ctx_.session = session;
    ctx_.stepCount = [this] { return steps_ ? steps_->count() : 0; };
    ctx_.saving = [this] { return busy_; };
    ctx_.mediaCount = [this] {
        int n = 0;
        for (const rx::MediaBox* box : findChildren<rx::MediaBox*>()) n += box->count();
        return n;
    };
    ctx_.textFocused = [this](ReflexValueEdit* box) { lastText_ = box; };
    ctx_.changed = [this] { edited(); };

    auto* page = new QVBoxLayout(this);
    page->setContentsMargins(0, 0, 0, 0);
    page->setSpacing(10);
    buildHeader(page);

    // The steps on the left, scrolling; the values beside them, or under them when narrow.
    auto* body = new QBoxLayout(QBoxLayout::LeftToRight);
    body->setSpacing(12);
    bodyRow_ = body;

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("reflexScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // As tall as the room left, never asking for more: what it holds scrolls, so the page around it does not.
    scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    scroll->setMinimumHeight(kStepsLeast);

    auto* column = new QWidget(scroll);
    column->setObjectName(QStringLiteral("reflexColumn"));
    auto* columnLayout = new QVBoxLayout(column);
    columnLayout->setContentsMargins(0, 0, 4, 0);
    columnLayout->setSpacing(8);
    stepsColumn_ = columnLayout;

    // WHEN and ONLY IF side by side for what happens; one over the other for what is used, which says more.
    topCards_ = new QBoxLayout(QBoxLayout::LeftToRight);
    topCards_->setSpacing(8);
    whenCard_ = buildWhen();
    onlyIfCard_ = buildOnlyIf();
    topCards_->addWidget(whenCard_, 3);
    topCards_->addWidget(onlyIfCard_, 2);
    columnLayout->addLayout(topCards_);

    auto* then = new QLabel(rx::text("label.thenInOrder"), column);
    then->setObjectName(QStringLiteral("reflexHeading"));
    columnLayout->addWidget(then);

    steps_ = new rx::StepList(&ctx_, 0, column);
    columnLayout->addWidget(steps_);

    addStep_ = new QPushButton(rx::text("button.addStep"), column);
    addStep_->setObjectName(QStringLiteral("reflexAddStep"));
    addStep_->setCursor(Qt::PointingHandCursor);
    auto* kinds = new QMenu(addStep_);
    connect(kinds, &QMenu::aboutToShow, this, [this, kinds] {
        kinds->clear();
        steps_->fillAddMenu(kinds);
    });
    connect(addStep_, &QPushButton::clicked, this, [this, kinds] {
        kinds->popup(addStep_->mapToGlobal(QPoint(0, addStep_->height())));
    });
    columnLayout->addWidget(addStep_);
    columnLayout->addStretch(1);

    scroll->setWidget(column);
    scroll->viewport()->installEventFilter(this);
    stepsScroll_ = scroll;
    body->addWidget(scroll, 1);
    valuesPanel_ = buildValues();
    body->addWidget(valuesPanel_, 0, Qt::AlignTop);
    page->addLayout(body, 1);

    buildFooter(page);
}

namespace {
    /** @brief Under this width the editor puts its parts one under another. */
    constexpr int kNarrowBelow = 640;

    /** @brief The values panel's width beside the steps. */
    constexpr int kValuesWidth = 262;
}

void ReflexEditor::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    fitToWidth();
}

void ReflexEditor::fitToWidth() {
    const bool narrow = width() < kNarrowBelow;
    if (narrow == narrow_) return;
    narrow_ = narrow;

    const auto direction = narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
    headerRow_->setDirection(direction);
    carried_->setLineAlignment((narrow ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter);
    footerRow_->setDirection(direction);
    bodyRow_->setDirection(direction);
    fitTopCards();

    // Narrow, the values follow the last step in the same scroll, as wide as the steps; otherwise they stand beside.
    if (narrow) {
        bodyRow_->removeWidget(valuesPanel_);
        valuesPanel_->setParent(stepsScroll_->widget());
        stepsColumn_->insertWidget(stepsColumn_->indexOf(addStep_) + 1, valuesPanel_);
        valuesPanel_->setMinimumWidth(0);
        valuesPanel_->setMaximumWidth(QWIDGETSIZE_MAX);
    } else {
        stepsColumn_->removeWidget(valuesPanel_);
        valuesPanel_->setParent(this);
        bodyRow_->addWidget(valuesPanel_, 0, Qt::AlignTop);
        valuesPanel_->setFixedWidth(kValuesWidth);
    }
    valuesPanel_->show();
}

bool ReflexEditor::eventFilter(QObject* watched, QEvent* event) {
    if (stepsScroll_ && watched == stepsScroll_->viewport() && event->type() == QEvent::Resize) fitTopCards();
    return QWidget::eventFilter(watched, event);
}

void ReflexEditor::fitTopCards() {
    // Asked while the cards are still being built, from what a trigger shows.
    if (!whenCard_ || !onlyIfCard_ || !stepsScroll_) return;

    // Beside the values panel the column is narrower than the editor: the cards go by the column.
    const QMargins margins = stepsScroll_->widget()->layout()->contentsMargins();
    const int both = margins.left() + whenCard_->minimumSizeHint().width() + topCards_->spacing()
                     + onlyIfCard_->minimumSizeHint().width() + margins.right();
    const bool stacked = narrow_ || cardsStacked_ || stepsScroll_->viewport()->width() < both;
    topCards_->setDirection(stacked ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
}

// --- Building ---

void ReflexEditor::buildHeader(QVBoxLayout* page) {
    // Who it is and whether it is on, then what its posts carry: one line, or two when narrow.
    auto* header = new QBoxLayout(QBoxLayout::LeftToRight);
    header->setSpacing(10);
    headerRow_ = header;

    auto* identity = new QWidget(this);
    identity->setObjectName(QStringLiteral("reflexHeaderPart"));
    auto* row = new QHBoxLayout(identity);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(10);

    auto* back = new QPushButton(rx::text("button.backToReflexes"), this);
    back->setObjectName(QStringLiteral("reflexBack"));
    back->setIcon(QIcon(rx::glyph(rx::Glyph::Back, 14, muted(), devicePixelRatioF())));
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
    header->addWidget(identity, 0, Qt::AlignVCenter);

    // What its posts carry, then the two buttons: on one line while they fit, on more when they do not,
    // against the right edge and centred on the name's line.
    auto* carried = new FlowRow(this, 10);
    carried->setObjectName(QStringLiteral("reflexHeaderPart"));
    carried->setLineAlignment(Qt::AlignRight | Qt::AlignVCenter);
    carried_ = carried;

    // The name and picture its posts carry, always with the badge, kept together.
    auto* personaBox = new QWidget(carried);
    personaBox->setObjectName(QStringLiteral("reflexHeaderPart"));
    row = new QHBoxLayout(personaBox);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(10);

    auto* postsAs = new QLabel(rx::text("label.postsAs"), personaBox);
    postsAs->setObjectName(QStringLiteral("reflexHint"));
    row->addWidget(postsAs);
    personaPicture_ = new QLabel(personaBox);
    personaPicture_->setFixedSize(26, 26);
    row->addWidget(personaPicture_);
    personaName_ = new QLabel(personaBox);
    personaName_->setObjectName(QStringLiteral("reflexPersonaName"));
    personaName_->setTextFormat(Qt::PlainText);
    personaName_->setMaximumWidth(160);
    row->addWidget(personaName_);
    auto* badge = new QLabel(rx::text("label.reflexBadge"), personaBox);
    badge->setObjectName(QStringLiteral("reflexBadge"));
    badge->setFixedHeight(synapsys::theme::DisplayPrefs::textPx(16));
    row->addWidget(badge, 0, Qt::AlignVCenter);
    carried->addWidget(personaBox);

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
    carried->addWidget(persona);

    versionsButton_ = new QPushButton(rx::text("button.notesAndVersions"), this);
    versionsButton_->setObjectName(QStringLiteral("reflexSmallButton"));
    versionsButton_->setCursor(Qt::PointingHandCursor);
    connect(versionsButton_, &QPushButton::clicked, this, &ReflexEditor::versionsRequested);
    carried->addWidget(versionsButton_);

    // Beside the name, it takes the rest of the line; under it, the whole width.
    header->addWidget(carried, 1, Qt::AlignVCenter);
    page->addLayout(header);

    connect(name_, &QLineEdit::textEdited, this, [this] {
        error_->clear();
        if (persona_.isEmpty()) refreshPersona();
    });
}

QWidget* ReflexEditor::buildWhen() {
    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("reflexCard"));
    card->setProperty("tone", QStringLiteral("when"));
    auto* v = new QVBoxLayout(card);
    v->setContentsMargins(12, 9, 12, 10);
    v->setSpacing(8);
    v->addLayout(cardHead(rx::Glyph::Bolt, whenLabel_, whenHint_, QStringLiteral("when"), card));

    auto* top = new rx::FieldGrid(card);
    trigger_ = rx::picker(card);
    trigger_->addItem(rx::text("trigger.memberJoins"), QStringLiteral("member_join"));
    trigger_->addItem(rx::text("trigger.memberLeaves"), QStringLiteral("member_leave"));
    trigger_->addItem(rx::text("trigger.roleGiven"), QStringLiteral("role_given"));
    trigger_->addItem(rx::text("trigger.roleTaken"), QStringLiteral("role_taken"));
    trigger_->addItem(rx::text("trigger.rolePicked"), QStringLiteral("role_picked"));
    trigger_->addItem(rx::text("trigger.roleDropped"), QStringLiteral("role_dropped"));
    trigger_->addItem(rx::text("trigger.command"), QStringLiteral("command"));
    trigger_->addItem(rx::text("trigger.action"), QStringLiteral("action"));
    trigger_->addItem(rx::text("trigger.schedule"), QStringLiteral("schedule"));
    trigger_->addItem(rx::text("trigger.message"), QStringLiteral("message"));
    trigger_->addItem(rx::text("trigger.reaction"), QStringLiteral("reaction"));
    trigger_->addItem(rx::text("trigger.flood"), QStringLiteral("flood"));
    trigger_->addItem(rx::text("trigger.mentions"), QStringLiteral("mentions"));
    trigger_->addItem(rx::text("trigger.newLinks"), QStringLiteral("new_links"));
    trigger_->addItem(rx::text("trigger.joinWave"), QStringLiteral("join_wave"));
    trigger_->addItem(rx::text("trigger.eventSoon"), QStringLiteral("event_soon"));
    trigger_->addItem(rx::text("trigger.itemAdded"), QStringLiteral("list_item_added"));
    trigger_->addItem(rx::text("trigger.itemMoved"), QStringLiteral("list_item_moved"));
    trigger_->addItem(rx::text("trigger.itemDone"), QStringLiteral("list_item_done"));
    trigger_->addItem(rx::text("trigger.postPublished"), QStringLiteral("post_published"));
    top->addField(rx::text("field.startsWhen"), trigger_, true);

    triggerRole_ = rx::picker(card);
    top->addField(rx::text("field.role"), triggerRole_);

    // A pick: in which Roles channels, or in any.
    pickIn_ = new rx::RoleSelect([this] { return ctx_.rolesPages; },
                                 [this](quint64 id) { return ctx_.names.channel ? ctx_.names.channel(id) : QString(); }, card);
    pickIn_->setNothingToPickText(rx::text("label.noRolesChannels"));
    pickIn_->setEmptyText(rx::text("label.everyRolesChannel"));
    top->addField(rx::text("field.inRolesChannels"), pickIn_);
    connect(pickIn_, &rx::RoleSelect::changed, this, &ReflexEditor::edited);

    // A list item: in which lists, or in any; one moved, into which column of its one list, or any.
    itemIn_ = new rx::RoleSelect([this] { return ctx_.lists; },
                                 [this](quint64 id) { return ctx_.names.channel ? ctx_.names.channel(id) : QString(); }, card);
    itemIn_->setNothingToPickText(rx::text("label.noLists"));
    itemIn_->setEmptyText(rx::text("label.everyList"));
    top->addField(rx::text("field.inLists"), itemIn_);
    // A post that waited going out: in which announcement channels, or in any.
    postIn_ = new rx::RoleSelect([this] { return ctx_.announcements; },
                                 [this](quint64 id) { return ctx_.names.channel ? ctx_.names.channel(id) : QString(); }, card);
    postIn_->setNothingToPickText(rx::text("label.noAnnouncements"));
    postIn_->setEmptyText(rx::text("label.everyAnnouncements"));
    top->addField(rx::text("field.inAnnouncements"), postIn_);
    connect(postIn_, &rx::RoleSelect::changed, this, &ReflexEditor::edited);

    itemColumn_ = rx::picker(card);
    itemColumn_->addItem(rx::text("label.anyColumn"), QString());
    top->addField(rx::text("field.intoColumn"), itemColumn_);
    connect(itemIn_, &rx::RoleSelect::changed, this, [this] {
        // Another list: the column was one of the old list's.
        wantedColumn_.clear();
        refreshItemColumns();
        refreshWhen();
        edited();
    });
    connect(itemColumn_, qOverload<int>(&QComboBox::activated), this, [this] {
        wantedColumn_ = itemColumn_->currentData().toString();
        edited();
    });

    cooldown_ = rx::picker(card);
    cooldown_->addItem(rx::text("cooldown.none"), QStringLiteral("none"));
    cooldown_->addItem(rx::text("cooldown.member"), QStringLiteral("member"));
    cooldown_->addItem(rx::text("cooldown.all"), QStringLiteral("all"));
    top->addField(rx::text("field.cooldown"), cooldown_);

    cooldownLength_ = rx::picker(card);
    for (int seconds : kCooldowns) cooldownLength_->addItem(synapsys::ui::TimeText::length(seconds), seconds);
    top->addField(rx::text("field.cooldownLength"), cooldownLength_);
    v->addWidget(top);

    commandBox_ = buildCommand(card);
    v->addWidget(commandBox_);
    actionBox_ = buildAction(card);
    v->addWidget(actionBox_);
    useBox_ = buildUse(card);
    v->addWidget(useBox_);
    scheduleBox_ = buildSchedule(card);
    v->addWidget(scheduleBox_);
    protectBox_ = buildProtect(card);
    v->addWidget(protectBox_);
    soonBox_ = buildSoon(card);
    v->addWidget(soonBox_);
    listenBox_ = buildListen(card);
    v->addWidget(listenBox_);

    // Whoever uses it acts with the saver's permissions: said where it is set up.
    warning_ = new QLabel(card);
    warning_->setObjectName(QStringLiteral("reflexWarning"));
    warning_->setWordWrap(true);
    warning_->setTextFormat(Qt::PlainText);
    v->addWidget(warning_);

    connect(trigger_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        // What is used needs someone to use it: @everyone until said otherwise.
        if (rx::isUsed(triggerKind()) && roles_->ids().isEmpty()) roles_->setIds({ kEveryoneRoleId });
        refreshWhen();
        edited();
    });
    connect(cooldown_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        refreshWhen();
        edited();
    });
    for (QComboBox* c : { triggerRole_, cooldownLength_ })
        connect(c, qOverload<int>(&QComboBox::currentIndexChanged), this, &ReflexEditor::edited);
    return card;
}

QWidget* ReflexEditor::buildCommand(QWidget* parent) {
    auto* box = new QWidget(parent);
    box->setObjectName(QStringLiteral("reflexSentence"));
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);

    // The name as it is typed after the slash, and what the list says it does, then its options.
    auto* grid = new rx::FieldGrid(box);
    auto* nameBox = new QFrame(box);
    nameBox->setObjectName(QStringLiteral("reflexCommandName"));
    auto* nameRow = new QHBoxLayout(nameBox);
    nameRow->setContentsMargins(10, 0, 4, 0);
    nameRow->setSpacing(2);
    auto* slash = new QLabel(QStringLiteral("/"), nameBox);
    slash->setObjectName(QStringLiteral("reflexHint"));
    nameRow->addWidget(slash);

    command_ = field(rx::kMaxCommandName, rx::text("placeholder.commandName"), nameBox);
    command_->setObjectName(QStringLiteral("reflexCommandField"));
    command_->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[a-z0-9_-]{0,32}")), command_));
    nameRow->addWidget(command_, 1);
    grid->addField(rx::text("label.commandName"), nameBox);

    description_ = field(rx::kMaxDescription, rx::text("placeholder.description"), box);
    grid->addField(rx::text("label.shownInList"), description_);

    options_ = new rx::OptionsTable(box);
    grid->addField(rx::text("label.options"), options_, true);
    v->addWidget(grid);

    connect(command_, &QLineEdit::textEdited, this, [this] {
        refreshFooter();
        edited();
    });
    connect(description_, &QLineEdit::textEdited, this, &ReflexEditor::edited);

    // The values and whom steps can be about follow the options' names and
    // types: once typing in a name pauses, not on every key, as every step and
    // condition is redone for it.
    auto* settle = new QTimer(this);
    settle->setSingleShot(true);
    settle->setInterval(250);
    connect(settle, &QTimer::timeout, this, [this] {
        const QVector<rx::OptionInfo> infos = options_->infos();
        const bool same = infos.size() == ctx_.options.size()
            && std::equal(infos.begin(), infos.end(), ctx_.options.begin(),
                          [](const rx::OptionInfo& a, const rx::OptionInfo& b) { return a.name == b.name && a.type == b.type; });
        if (same) return;
        ctx_.options = infos;
        steps_->refreshContext();
        for (const auto& [row, condition] : conditions_) condition->refreshContext();
        refreshValues();
    });
    connect(options_, &rx::OptionsTable::changed, this, [this, settle] {
        settle->start();
        edited();
    });
    return box;
}

QWidget* ReflexEditor::buildAction(QWidget* parent) {
    auto* box = new QWidget(parent);
    box->setObjectName(QStringLiteral("reflexSentence"));
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    auto* fields = new rx::FieldGrid(box);
    v->addWidget(fields);

    // Its icon in the menu: one of the client's own, by name, so nothing uploaded reaches anyone's menu.
    icon_ = new QToolButton(box);
    icon_->setObjectName(QStringLiteral("reflexIconButton"));
    icon_->setCheckable(true);
    icon_->setCursor(Qt::PointingHandCursor);
    icon_->setIconSize(QSize(16, 16));
    icon_->setFixedHeight(28);
    fields->addField(rx::text("label.icon"), icon_);

    label_ = field(rx::kMaxLabel, rx::text("placeholder.actionLabel"), box);
    fields->addField(rx::text("label.shownInMenu"), label_);

    // On messages or on members, as two halves of one switch.
    auto* on = new QFrame(box);
    on->setObjectName(QStringLiteral("reflexSegments"));
    auto* seg = new QHBoxLayout(on);
    seg->setContentsMargins(0, 0, 0, 0);
    seg->setSpacing(0);
    onMessages_ = new QPushButton(rx::text("label.onMessages"), on);
    onMembers_ = new QPushButton(rx::text("label.onMembers"), on);

    for (QPushButton* b : { onMessages_, onMembers_ }) {
        b->setObjectName(QStringLiteral("reflexSegment"));
        b->setCheckable(true);
        b->setAutoExclusive(true);
        b->setCursor(Qt::PointingHandCursor);
        seg->addWidget(b);
        connect(b, &QPushButton::toggled, this, [this](bool checked) {
            if (!checked || loading_) return;
            refreshWhen();
            edited();
        });
    }

    {
        const QSignalBlocker hold(onMessages_);
        onMessages_->setChecked(true);
    }
    fields->addField(rx::text("label.on"), on);

    // The icons to pick from, eight to a row, under the line while the button is down.
    icons_ = new QFrame(box);
    icons_->setObjectName(QStringLiteral("reflexIconGrid"));
    icons_->setAccessibleName(rx::text("label.pickIcon"));
    auto* grid = new QGridLayout(icons_);
    grid->setContentsMargins(8, 8, 8, 8);
    grid->setSpacing(4);
    const QStringList& names = synapsys::ui::reflexIcons();
    for (int i = 0; i < names.size(); ++i) {
        const QString name = names.at(i);
        auto* choice = new QToolButton(icons_);
        choice->setObjectName(QStringLiteral("reflexIconChoice"));
        choice->setCheckable(true);
        choice->setAutoExclusive(true);
        choice->setCursor(Qt::PointingHandCursor);
        choice->setIcon(synapsys::ui::menuIcon(name));
        choice->setIconSize(QSize(16, 16));
        choice->setMinimumHeight(34);
        choice->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        choice->setProperty("iconName", name);
        choice->setAccessibleName(rx::text(("icon." + name.toLatin1()).constData()));
        choice->setToolTip(choice->accessibleName());
        grid->addWidget(choice, i / 8, i % 8);
        connect(choice, &QToolButton::clicked, this, [this, name] {
            showIcon(name);
            icon_->setChecked(false);
            if (!loading_) edited();
        });
    }
    icons_->hide();
    v->addWidget(icons_);
    connect(icon_, &QToolButton::toggled, icons_, &QWidget::setVisible);
    showIcon(QStringLiteral("bolt"));

    connect(label_, &QLineEdit::textEdited, this, &ReflexEditor::edited);
    return box;
}

void ReflexEditor::showIcon(const QString& name) {
    iconName_ = synapsys::ui::reflexIcon(name);
    icon_->setIcon(synapsys::ui::menuIcon(iconName_));
    icon_->setAccessibleName(rx::text("label.iconNamed").arg(rx::text(("icon." + iconName_.toLatin1()).constData())));
    icon_->setToolTip(icon_->accessibleName());

    for (auto* choice : icons_->findChildren<QToolButton*>())
        if (choice->property("iconName").toString() == iconName_) choice->setChecked(true);
}

QWidget* ReflexEditor::buildUse(QWidget* parent) {
    auto* box = new QWidget(parent);
    box->setObjectName(QStringLiteral("reflexSentence"));
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);

    // Who may use it: roles, @everyone for anyone; the rest never see it. The owner always may.
    const auto roleName = [this](quint64 id) {
        if (id == kEveryoneRoleId) return QStringLiteral("@everyone");
        return ctx_.names.role ? ctx_.names.role(id) : QString();
    };
    auto* grid = new rx::FieldGrid(box);
    roles_ = new rx::RoleSelect([this] { return rx::whoRoles(ctx_); }, roleName, box);
    roles_->setEmptyText(rx::text("look.anyone"));
    grid->addField(rx::text("label.whoCanUse"), roles_, true);

    where_ = new rx::RoleSelect([this] { return ctx_.chatChannels; },
                                [this](quint64 id) { return ctx_.names.channel ? ctx_.names.channel(id) : QString(); }, box);
    where_->setNothingToPickText(rx::text("label.noChannels"));
    where_->setEmptyText(rx::text("label.everyChannel"));
    whereRow_ = grid->addField(rx::text("label.where"), where_);

    useCooldown_ = rx::picker(box);
    for (int seconds : kUseCooldowns) useCooldown_->addItem(seconds == 0 ? rx::text("cooldown.none") : synapsys::ui::TimeText::length(seconds), seconds);
    grid->addField(rx::text("label.cooldownPerPerson"), useCooldown_);
    v->addWidget(grid);

    // What others see, said under the fields.
    rolesHint_ = new QLabel(box);
    rolesHint_->setObjectName(QStringLiteral("reflexHint"));
    rolesHint_->setTextFormat(Qt::PlainText);
    rolesHint_->setWordWrap(true);
    v->addWidget(rolesHint_);

    connect(roles_, &rx::RoleSelect::changed, this, [this] {
        refreshFooter();
        edited();
    });
    connect(where_, &rx::RoleSelect::changed, this, &ReflexEditor::edited);
    connect(useCooldown_, qOverload<int>(&QComboBox::currentIndexChanged), this, &ReflexEditor::edited);
    return box;
}

QWidget* ReflexEditor::buildSchedule(QWidget* parent) {
    // When, in the time zone it keeps: how often, on which day, at what time.
    auto* box = new rx::FieldGrid(parent);
    every_ = rx::picker(box);
    every_->addItem(rx::text("every.day"), QStringLiteral("day"));
    every_->addItem(rx::text("every.weekdays"), QStringLiteral("weekdays"));
    every_->addItem(rx::text("every.month"), QStringLiteral("month"));
    every_->addItem(rx::text("every.once"), QStringLiteral("once"));
    box->addField(rx::text("field.every"), every_);

    date_ = new QDateEdit(QDate::currentDate().addDays(1), box);
    date_->setObjectName(QStringLiteral("reflexDate"));
    date_->setCalendarPopup(true);
    date_->setMinimumDate(QDate::currentDate());
    box->addField(rx::text("field.date"), date_);

    monthDay_ = new QSpinBox(box);
    monthDay_->setObjectName(QStringLiteral("reflexSpin"));
    monthDay_->setRange(1, 31);
    box->addField(rx::text("field.dayOfMonth"), monthDay_);

    weekdays_ = new QWidget(box);
    weekdays_->setObjectName(QStringLiteral("reflexSentence"));
    auto* days = new QHBoxLayout(weekdays_);
    days->setContentsMargins(0, 0, 0, 0);
    days->setSpacing(4);
    for (int d = 1; d <= 7; ++d) {
        auto* b = new QPushButton(QLocale().dayName(d, QLocale::ShortFormat), weekdays_);
        b->setObjectName(QStringLiteral("reflexDay"));
        b->setCheckable(true);
        b->setChecked(d <= 5);
        b->setCursor(Qt::PointingHandCursor);
        days->addWidget(b);
        dayButtons_.append(b);
        connect(b, &QPushButton::toggled, this, &ReflexEditor::edited);
    }
    box->addField(rx::text("field.days"), weekdays_, true);

    time_ = new QTimeEdit(QTime(9, 0), box);
    time_->setObjectName(QStringLiteral("reflexTime"));
    time_->setDisplayFormat(QStringLiteral("HH:mm"));
    box->addField(rx::text("label.at"), time_);

    zone_ = rx::picker(box);
    QList<QByteArray> zones = QTimeZone::availableTimeZoneIds();
    std::sort(zones.begin(), zones.end());
    for (const QByteArray& z : zones) zone_->addItem(QString::fromUtf8(z), QString::fromUtf8(z));
    zone_->setMaxVisibleItems(16);
    box->addField(rx::text("label.inZone"), zone_);

    const auto shown = [this] {
        const QString every = every_->currentData().toString();
        rx::FieldGrid::setFieldVisible(date_, every == QLatin1String("once"));
        rx::FieldGrid::setFieldVisible(monthDay_, every == QLatin1String("month"));
        rx::FieldGrid::setFieldVisible(weekdays_, every == QLatin1String("weekdays"));
    };
    shown();
    connect(every_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, shown] {
        shown();
        edited();
    });
    connect(time_, &QTimeEdit::timeChanged, this, &ReflexEditor::edited);
    connect(date_, &QDateEdit::dateChanged, this, &ReflexEditor::edited);
    connect(monthDay_, qOverload<int>(&QSpinBox::valueChanged), this, &ReflexEditor::edited);
    connect(zone_, qOverload<int>(&QComboBox::currentIndexChanged), this, &ReflexEditor::edited);
    return box;
}

QWidget* ReflexEditor::buildListen(QWidget* parent) {
    auto* box = new QWidget(parent);
    box->setObjectName(QStringLiteral("reflexSentence"));
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);

    // Where it listens: chosen channels, or every one.
    auto* grid = new rx::FieldGrid(box);
    listenIn_ = new rx::RoleSelect([this] { return ctx_.chatChannels; },
                                   [this](quint64 id) { return ctx_.names.channel ? ctx_.names.channel(id) : QString(); }, box);
    listenIn_->setNothingToPickText(rx::text("label.noChannels"));
    listenIn_->setEmptyText(rx::text("label.everyChannel"));
    grid->addField(rx::text("label.where"), listenIn_, true);

    // A message's words, plain: anywhere, or as words of their own. Never patterns.
    words_ = field(rx::kMaxWords * 102, rx::text("placeholder.words"), box);
    words_->setToolTip(rx::text("tooltip.words"));
    wordsRow_ = grid->addField(rx::text("label.words"), words_);
    match_ = rx::picker(box);
    match_->addItem(rx::text("match.contains"), QStringLiteral("contains"));
    match_->addItem(rx::text("match.word"), QStringLiteral("word"));
    matchRow_ = grid->addField(rx::text("field.matches"), match_);

    emoji_ = field(25 * 66, rx::text("placeholder.emoji"), box);
    emojiRow_ = grid->addField(rx::text("label.emoji"), emoji_, true);
    v->addWidget(grid);

    connect(listenIn_, &rx::RoleSelect::changed, this, &ReflexEditor::edited);
    connect(words_, &QLineEdit::textEdited, this, &ReflexEditor::edited);
    connect(match_, qOverload<int>(&QComboBox::currentIndexChanged), this, &ReflexEditor::edited);
    connect(emoji_, &QLineEdit::textEdited, this, &ReflexEditor::edited);
    return box;
}

QWidget* ReflexEditor::buildProtect(QWidget* parent) {
    // What it counts, over how long, and where: the names above the boxes follow the trigger.
    auto* box = new rx::FieldGrid(parent);
    protectCount_ = new QSpinBox(box);
    protectCount_->setObjectName(QStringLiteral("reflexSpin"));
    protectCount_->setRange(3, 100);
    protectCount_->setValue(5);
    protectCount_->setAccessibleName(rx::text("label.howMany"));
    box->addField(rx::text("label.howMany"), protectCount_);

    protectSeconds_ = new QSpinBox(box);
    protectSeconds_->setObjectName(QStringLiteral("reflexSpin"));
    protectSeconds_->setRange(2, 300);
    protectSeconds_->setValue(10);
    protectSeconds_->setAccessibleName(rx::text("unit.seconds"));
    box->addField(rx::text("protect.fieldWithin"), protectSeconds_);

    protectScope_ = rx::picker(box);
    protectScope_->addItem(rx::text("scope.oneChannel"), QStringLiteral("channel"));
    protectScope_->addItem(rx::text("scope.allChannels"), QStringLiteral("all"));
    box->addField(rx::text("protect.fieldScope"), protectScope_);

    protectAge_ = rx::picker(box);
    for (int seconds : { 3600, 86400, 3 * 86400, 7 * 86400, 30 * 86400 }) protectAge_->addItem(synapsys::ui::TimeText::length(seconds), seconds);
    choose(protectAge_, 86400);
    box->addField(rx::text("protect.fieldAge"), protectAge_);

    connect(protectCount_, qOverload<int>(&QSpinBox::valueChanged), this, &ReflexEditor::edited);
    connect(protectSeconds_, qOverload<int>(&QSpinBox::valueChanged), this, &ReflexEditor::edited);
    connect(protectScope_, qOverload<int>(&QComboBox::currentIndexChanged), this, &ReflexEditor::edited);
    connect(protectAge_, qOverload<int>(&QComboBox::currentIndexChanged), this, &ReflexEditor::edited);
    return box;
}

QWidget* ReflexEditor::buildSoon(QWidget* parent) {
    auto* box = new QWidget(parent);
    box->setObjectName(QStringLiteral("reflexSentence"));
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);

    auto* grid = new rx::FieldGrid(box);
    soonLead_ = rx::picker(box);
    for (int minutes : { 5, 15, 30, 60, 120, 360, 1440 }) soonLead_->addItem(synapsys::ui::TimeText::length(minutes * 60), minutes);
    choose(soonLead_, 60);
    grid->addField(rx::text("label.beforeItStarts"), soonLead_);

    soonIn_ = new rx::RoleSelect([this] { return ctx_.calendars; },
                                 [this](quint64 id) { return ctx_.names.channel ? ctx_.names.channel(id) : QString(); }, box);
    soonIn_->setNothingToPickText(rx::text("label.noChannels"));
    soonIn_->setEmptyText(rx::text("label.everyCalendar"));
    grid->addField(rx::text("label.inCalendars"), soonIn_);

    // Which events of those calendars: every one, or the ones picked from a list.
    soonEvents_ = new rx::IdPills([] { return QVector<QPair<QString, quint64>>(); }, [this](quint64 id) { return eventName(id); },
                                  rx::text("tooltip.addEvent"), box);
    soonEvents_->setEmptyText(rx::text("label.everyEvent"));
    soonEvents_->setCustomPicker([this](const QRect& anchor, const QVector<quint64>& already) { openEventPicker(anchor, already); });
    grid->addField(rx::text("label.whichEvents"), soonEvents_, true);
    v->addWidget(grid);
    eventPicker_ = new rx::EventPicker(this);
    connect(eventPicker_, &rx::EventPicker::picked, soonEvents_, &rx::IdPills::addId);

    connect(soonLead_, qOverload<int>(&QComboBox::currentIndexChanged), this, &ReflexEditor::edited);
    connect(soonIn_, &rx::RoleSelect::changed, this, &ReflexEditor::edited);
    connect(soonEvents_, &rx::IdPills::changed, this, &ReflexEditor::edited);
    return box;
}

QWidget* ReflexEditor::buildOnlyIf() {
    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("reflexCard"));
    card->setProperty("tone", QStringLiteral("onlyIf"));
    auto* v = new QVBoxLayout(card);
    v->setContentsMargins(12, 9, 12, 10);
    v->setSpacing(6);

    QLabel* label = nullptr;
    QLabel* hint = nullptr;
    v->addLayout(cardHead(rx::Glyph::Branch, label, hint, QStringLiteral("onlyIf"), card));
    label->setText(rx::text("label.onlyIf"));
    hint->setText(rx::text("label.onlyIfHint"));

    conditionsLayout_ = new QVBoxLayout;
    conditionsLayout_->setSpacing(4);
    v->addLayout(conditionsLayout_);

    addCondition_ = new QPushButton(rx::text("button.addCondition"), card);
    addCondition_->setObjectName(QStringLiteral("reflexLink"));
    addCondition_->setCursor(Qt::PointingHandCursor);
    addCondition_->setMinimumHeight(rx::kLineHeight);
    v->addWidget(addCondition_, 0, Qt::AlignLeft);
    v->addStretch(1);
    connect(addCondition_, &QPushButton::clicked, this, [this] {
        addCondition(QJsonObject{ {"kind", "has_role"}, {"subject", rx::isUsed(triggerKind()) ? "user" : "member"} });
        edited();
    });
    return card;
}

void ReflexEditor::addCondition(const QJsonObject& condition) {
    // A sub-card: its title and remove button, then its fields.
    auto* row = new QFrame(this);
    row->setObjectName(QStringLiteral("reflexSub"));
    auto* v = new QVBoxLayout(row);
    v->setContentsMargins(10, 6, 6, 8);
    v->setSpacing(6);
    auto* head = new QHBoxLayout;
    head->setSpacing(8);
    auto* title = new QLabel(rx::text("condition.title"), row);
    title->setObjectName(QStringLiteral("reflexStepTitle"));
    head->addWidget(title, 1);
    auto* remove = new QToolButton(row);
    remove->setObjectName(QStringLiteral("reflexStepMenu"));
    remove->setIcon(QIcon(rx::glyph(rx::Glyph::Close, 14, muted(), devicePixelRatioF())));
    remove->setToolTip(rx::text("tooltip.removeCondition"));
    remove->setAccessibleName(rx::text("tooltip.removeCondition"));
    head->addWidget(remove, 0, Qt::AlignTop);
    v->addLayout(head);
    auto* sentence = new rx::ConditionRow(&ctx_, condition, row);
    v->addWidget(sentence);
    connect(remove, &QToolButton::clicked, this, [this, row] {
        conditions_.erase(std::remove_if(conditions_.begin(), conditions_.end(), [row](const auto& c) { return c.first == row; }),
                          conditions_.end());
        row->hide();
        row->deleteLater();
        addCondition_->setEnabled(conditions_.size() < rx::kMaxConditions);
        edited();
    });
    connect(sentence, &rx::ConditionRow::changed, this, &ReflexEditor::edited);

    conditionsLayout_->addWidget(row);
    conditions_.append({ row, sentence });
    addCondition_->setEnabled(conditions_.size() < rx::kMaxConditions);
}

QJsonArray ReflexEditor::conditions() const {
    QJsonArray out;
    for (const auto& [row, condition] : conditions_) out.append(condition->condition());
    return out;
}

QWidget* ReflexEditor::buildValues() {
    auto* panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("reflexValues"));
    panel->setFixedWidth(kValuesWidth);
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
    // What it says, then the buttons: beside it, or under it when narrow.
    auto* footer = new QFrame(this);
    footer->setObjectName(QStringLiteral("reflexFooter"));
    auto* row = new QBoxLayout(QBoxLayout::LeftToRight, footer);
    row->setContentsMargins(0, 8, 0, 0);
    row->setSpacing(10);
    footerRow_ = row;

    auto* lines = new QVBoxLayout;
    lines->setSpacing(2);
    footerLine_ = new QLabel(footer);
    footerLine_->setObjectName(QStringLiteral("reflexHint"));
    footerLine_->setTextFormat(Qt::PlainText);
    footerLine_->setWordWrap(true);
    lines->addWidget(footerLine_);
    error_ = new QLabel(footer);
    error_->setObjectName(QStringLiteral("reflexError"));
    error_->setTextFormat(Qt::PlainText);
    error_->setWordWrap(true);
    lines->addWidget(error_);
    row->addLayout(lines, 1);

    auto* buttons = new QWidget(footer);
    buttons->setObjectName(QStringLiteral("reflexHeaderPart"));
    auto* buttonRow = new QHBoxLayout(buttons);
    buttonRow->setContentsMargins(0, 0, 0, 0);
    buttonRow->setSpacing(10);
    row->addWidget(buttons, 0, Qt::AlignRight);

    auto* test = new QPushButton(rx::text("button.test"), footer);
    test->setProperty("class", "secondary");
    test->setIcon(QIcon(rx::glyph(rx::Glyph::Play, 14, muted(), devicePixelRatioF())));
    test->setCursor(Qt::PointingHandCursor);
    buttonRow->addWidget(test);
    connect(test, &QPushButton::clicked, this, &ReflexEditor::testRequested);

    delete_ = new QPushButton(rx::text("button.deleteReflex"), footer);
    delete_->setProperty("class", "destructive");
    discard_ = new QPushButton(rx::text("button.discard"), footer);
    discard_->setProperty("class", "secondary");
    save_ = new QPushButton(rx::text("button.save"), footer);
    save_->setProperty("class", "primary");
    for (QPushButton* b : { delete_, discard_, save_ }) {
        b->setCursor(Qt::PointingHandCursor);
        buttonRow->addWidget(b);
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

        // Pictures still on their way, or one that could not go, would be left out of what is saved: said instead.
        const QList<rx::MediaBox*> media = findChildren<rx::MediaBox*>();
        if (std::any_of(media.cbegin(), media.cend(), [](const rx::MediaBox* box) { return box->busy(); })) {
            error_->setText(rx::text("error.mediaUploading"));
            return;
        }
        if (std::any_of(media.cbegin(), media.cend(), [](const rx::MediaBox* box) { return box->anyFailed(); })) {
            error_->setText(rx::text("error.mediaFailed"));
            return;
        }

        // What is sent is what counts as saved when the answer comes: typing on meanwhile is still to save.
        const auto send = [this](bool confirmEveryone) {
            busy_ = true;
            save_->setEnabled(false);
            sent_ = Sent{ definition(), enabled_->isChecked(), pictureToSave_, snapshot() };
            emit saveRequested(id_, sent_.definition, sent_.enabled, sent_.picture, confirmEveryone);
        };

        // Switched on, anyone may use it or press its button, and it gives or takes roles or moderates with the saver's
        // permissions: asked first. Saved off, it is asked when it is switched on.
        if (enabled_->isChecked()
            && ((rx::isUsed(triggerKind()) && roles_->ids().contains(kEveryoneRoleId) && steps_->handsOutRoles()) || anyonePresses())) {
            synapsys::ui::askToConfirm(this, rx::text("messageBox.everyone.title"), rx::text("messageBox.everyone.body"),
                                       [send] { send(true); });
            return;
        }
        send(false);
    });
}

// --- Opening ---

void ReflexEditor::setController(synapsys::controller::ReflexController* controller) {
    ctx_.reflexes = controller;
    if (!controller) return;

    connect(controller, &synapsys::controller::ReflexController::eventsReceived, this, &ReflexEditor::onEventsReceived);

    // A refused listing ends the wait: what was asked for stays unknown, and the picker has what came.
    connect(controller, &synapsys::controller::ReflexController::eventsFailed, this, [this](quint64 calendar, const QString&) {
        if (calendar == eventsPending_) onEventsReceived(calendar, eventsByIds_, QJsonArray(), false, {});
    });
}

QString ReflexEditor::eventName(quint64 id) const {
    const auto known = events_.constFind(id);
    if (known == events_.constEnd()) return eventsNamed_ ? rx::text("label.eventGone") : QStringLiteral("…");

    const QString title = known->title.isEmpty() ? rx::text("label.eventUntitled") : known->title;
    return known->shortWhen.isEmpty() ? title : title + QStringLiteral(" · ") + known->shortWhen;
}

void ReflexEditor::askEvents(bool byIds, const QVector<quint64>& ids) {
    // The calendars the trigger watches, or every one; only so many, a few at a time.
    QVector<quint64> calendars = soonIn_->ids();
    if (calendars.isEmpty())
        for (const auto& [name, id] : ctx_.calendars) calendars.append(id);
    if (calendars.size() > 8) calendars.resize(8);

    // What was awaited is let go: its answer, if it comes, is for nothing now.
    eventsQueue_ = calendars;
    eventsAsking_ = ids;
    eventsByIds_ = byIds;
    eventsPending_ = 0;
    askNextEvents();
}

void ReflexEditor::askNextEvents() {
    if (eventsQueue_.isEmpty() || !ctx_.reflexes) {
        // Done: the names asked after are known, or gone; a waiting picker opens.
        eventsPending_ = 0;
        eventsQueue_.clear();
        if (eventsByIds_) {
            eventsNamed_ = true;
            soonEvents_->refresh();
        }
        if (eventPickWanted_) {
            eventPickWanted_ = false;
            showEventPicker(eventPickAnchor_, soonEvents_->ids());
        }
        return;
    }

    eventsPending_ = eventsQueue_.takeFirst();
    ctx_.reflexes->requestEvents(eventsPending_, eventsAsking_, eventsByIds_);
}

void ReflexEditor::onEventsReceived(quint64 calendar, bool byIds, const QJsonArray& events, bool more, const QVector<quint64>&) {
    // Only the answer awaited: another is for something asked before.
    if (calendar == 0 || calendar != eventsPending_) return;

    QVector<quint64> order;
    for (const QJsonValue& v : events) {
        const QJsonObject e = v.toObject();
        const quint64 id = e.value("id").toString().toULongLong();
        if (id == 0) continue;

        const QDateTime start = QDateTime::fromMSecsSinceEpoch(e.value("start").toInteger()).toLocalTime();
        const QString day = DateTimeFormat::instance().formatDate(start.date());
        const QString repeat = e.value("repeat").toString();

        KnownEvent known;
        known.calendar = calendar;
        known.title = e.value("title").toString();
        known.when = e.value("allDay").toBool() ? day : day + QStringLiteral(", ") + DateTimeFormat::instance().formatTime(start.time());
        known.shortWhen = day;
        if (repeat != QLatin1String("none") && !repeat.isEmpty()) {
            const QString every = repeat == QLatin1String("daily")      ? rx::text("label.repeatDaily")
                                : repeat == QLatin1String("weekly")     ? rx::text("label.repeatWeekly")
                                : repeat == QLatin1String("biweekly")   ? rx::text("label.repeatBiweekly")
                                :                                         rx::text("label.repeatMonthly");
            known.when = rx::text("label.repeatFrom").arg(every, known.when);
            known.shortWhen = every;
        }

        events_.insert(id, known);
        order.append(id);
    }

    // A listing replaces the calendar's last; a look-up only names.
    if (!byIds) {
        listed_.insert(calendar, order);
        if (more) listedMore_.insert(calendar);
        else listedMore_.remove(calendar);
    }

    askNextEvents();
}

void ReflexEditor::openEventPicker(const QRect& anchor, const QVector<quint64>&) {
    // Listed afresh each time it opens: events come and go. It opens when the last calendar has answered.
    if (!ctx_.reflexes) return;

    eventPickWanted_ = true;
    eventPickAnchor_ = anchor;
    listed_.clear();
    listedMore_.clear();
    askEvents(false, {});
}

void ReflexEditor::showEventPicker(const QRect& anchor, const QVector<quint64>& already) {
    QVector<rx::EventPicker::Choice> choices;
    bool more = false;
    const bool several = listed_.size() > 1;
    QList<quint64> calendars = listed_.keys();
    std::sort(calendars.begin(), calendars.end());
    for (quint64 calendar : calendars) {
        more = more || listedMore_.contains(calendar);
        for (quint64 id : listed_.value(calendar)) {
            const auto known = events_.constFind(id);
            if (known == events_.constEnd() || already.contains(id)) continue;

            QString detail = known->when;
            if (several && ctx_.names.channel) detail = ctx_.names.channel(known->calendar) + QStringLiteral(" · ") + detail;
            choices.append({ id, known->title.isEmpty() ? rx::text("label.eventUntitled") : known->title, detail });
        }
    }

    eventPicker_->popUp(choices, more ? rx::text("label.eventsMore") : QString(), anchor);
}

void ReflexEditor::setChannels(const QVector<QPair<QString, quint64>>& post, const QVector<QPair<QString, quint64>>& chat) {
    ctx_.postChannels = post;
    ctx_.chatChannels = chat;
}

void ReflexEditor::refreshLists() {
    rx::fillRoles(triggerRole_, ctx_, triggerRole_->currentData().toString().toULongLong());

    steps_->refreshContext();
    for (const auto& [row, condition] : conditions_) condition->refreshContext();
}

void ReflexEditor::setOtherChannels(const QVector<QPair<QString, quint64>>& calendars, const QVector<QPair<QString, quint64>>& lists,
                                    const QVector<QPair<QString, quint64>>& forums, const QVector<QPair<QString, quint64>>& rolesPages,
                                    const QVector<QPair<QString, quint64>>& announcements) {
    ctx_.calendars = calendars;
    ctx_.lists = lists;
    ctx_.forums = forums;
    ctx_.rolesPages = rolesPages;
    ctx_.announcements = announcements;
}

void ReflexEditor::openReflex(const QString& id, const QJsonObject& definition, const QJsonObject& summary) {
    id_ = id;
    saver_ = summary.value("saver").toString();
    const QString hash = summary.value("picture").toString();
    const QString picture = hash.isEmpty() ? QString() : synapsys::utils::AvatarStore::instance().get(hash);
    load(definition, summary.value("enabled").toBool(), picture);
    loaded_ = snapshot();
}

void ReflexEditor::showDefinition(const QJsonObject& definition) {
    // What is kept stays what Discard goes back to: this is shown as a change.
    const QJsonObject kept = loadedDefinition_;
    const bool keptOn = loadedEnabled_;
    const QByteArray keptSnapshot = loaded_;
    const QString picture = pictureToSave_;
    load(definition, enabled_->isChecked(), pictureShown_);
    loadedDefinition_ = kept;
    loadedEnabled_ = keptOn;
    loaded_ = keptSnapshot;
    pictureToSave_ = picture;
}

void ReflexEditor::openNew(const QJsonObject& definition) {
    id_.clear();
    saver_.clear();
    load(definition, false, QString());
    loaded_ = snapshot();
}

void ReflexEditor::load(const QJsonObject& definition, bool enabled, const QString& personaPicture) {
    loading_ = true;
    loadedDefinition_ = definition;
    loadedEnabled_ = enabled;
    pictureShown_ = personaPicture;
    pictureToSave_ = QString();
    busy_ = false;
    save_->setEnabled(true);
    error_->clear();

    name_->setText(definition.value("name").toString());
    persona_ = definition.value("persona").toString();
    enabled_->setChecked(enabled);

    // What sets it off, as the pickers have it.
    const QJsonObject trigger = definition.value("trigger").toObject();
    const QString kind = trigger.value("kind").toString(QStringLiteral("member_join"));
    const bool action = kind == QLatin1String("message_action") || kind == QLatin1String("member_action");
    {
        const QSignalBlocker hold(trigger_);
        choose(trigger_, action ? QStringLiteral("action") : kind);
    }
    (kind == QLatin1String("member_action") ? onMembers_ : onMessages_)->setChecked(true);
    ctx_.trigger = kind;

    rx::fillRoles(triggerRole_, ctx_, trigger.value("role").toString().toULongLong());
    const QJsonObject cooldown = trigger.value("cooldown").toObject();
    const QString per = cooldown.value("per").toString(QStringLiteral("none"));
    {
        const QSignalBlocker hold(cooldown_);
        choose(cooldown_, per);
    }
    {
        const QSignalBlocker hold(cooldownLength_);
        choose(cooldownLength_, cooldown.value("seconds").toInt(3600));
    }
    {
        const QSignalBlocker hold(useCooldown_);
        choose(useCooldown_, per == QLatin1String("none") ? 0 : cooldown.value("seconds").toInt());
    }

    // A command's and an action's own.
    command_->setText(trigger.value("name").toString());
    description_->setText(trigger.value("description").toString());
    label_->setText(trigger.value("label").toString());
    showIcon(trigger.value("icon").toString());
    icon_->setChecked(false);

    // A schedule's when, in its time zone (the saver's own for a new one).
    {
        const QSignalBlocker a(every_), b(time_), c(monthDay_), d(date_), e(zone_);
        choose(every_, trigger.value("every").toString(QStringLiteral("day")));
        time_->setTime(QTime::fromString(trigger.value("time").toString(QStringLiteral("09:00")), QStringLiteral("HH:mm")));
        monthDay_->setValue(trigger.value("day").toInt(1));
        const QDate date = QDate::fromString(trigger.value("date").toString(), Qt::ISODate);
        date_->setDate(date.isValid() ? date : QDate::currentDate().addDays(1));
        choose(zone_, trigger.value("zone").toString(QString::fromUtf8(QTimeZone::systemTimeZoneId())));
        const QJsonArray days = trigger.value("days").toArray();
        for (int i = 0; i < dayButtons_.size(); ++i) {
            const QSignalBlocker hold(dayButtons_[i]);
            dayButtons_[i]->setChecked(days.isEmpty() ? i < 5 : days.contains(i + 1));
        }
    }
    emit every_->currentIndexChanged(every_->currentIndex());   // which of its fields show; loading, so nothing is edited

    // What a message or reaction trigger listens for.
    {
        QStringList words;
        for (const QJsonValue& w : trigger.value("words").toArray()) words << w.toString();
        words_->setText(words.join(QStringLiteral(", ")));
        const QSignalBlocker hold(match_);
        choose(match_, trigger.value("match").toString(QStringLiteral("contains")));
        QStringList emoji;
        for (const QJsonValue& e : trigger.value("emoji").toArray()) emoji << e.toString();
        emoji_->setText(emoji.join(QLatin1Char(' ')));
    }
    notes_ = definition.value("notes").toString();

    options_->setOptions(trigger.value("options").toArray());
    ctx_.options = options_->infos();
    QVector<quint64> roles, where;
    for (const QJsonValue& r : trigger.value("roles").toArray()) roles.append(r.toString().toULongLong());
    for (const QJsonValue& c : trigger.value("channels").toArray()) where.append(c.toString().toULongLong());
    roles_->setIds(roles);
    where_->setIds(where);
    const bool listening = kind == QLatin1String("message") || kind == QLatin1String("reaction") || rx::countsMessages(kind);
    listenIn_->setIds(listening ? where : QVector<quint64>());
    soonIn_->setIds(kind == QLatin1String("event_soon") ? where : QVector<quint64>());
    pickIn_->setIds(rx::isPick(kind) ? where : QVector<quint64>());
    itemIn_->setIds(rx::isListItem(kind) ? where : QVector<quint64>());
    postIn_->setIds(kind == QLatin1String("post_published") ? where : QVector<quint64>());
    wantedColumn_ = kind == QLatin1String("list_item_moved") ? trigger.value("column").toString() : QString();
    refreshItemColumns();

    // The events it names are looked up by id, for their names; those already known are not asked after again.
    QVector<quint64> picked;
    if (kind == QLatin1String("event_soon"))
        for (const QJsonValue& e : trigger.value("events").toArray())
            if (const quint64 id = e.toString().toULongLong(); id != 0 && picked.size() < rx::kMaxListed) picked.append(id);
    soonEvents_->setIds(picked);

    QVector<quint64> unknown;
    for (quint64 id : picked)
        if (!events_.contains(id)) unknown.append(id);
    eventsNamed_ = unknown.isEmpty();
    if (!unknown.isEmpty()) askEvents(true, unknown);

    // What a protection trigger counts, and how long before an event.
    {
        const QSignalBlocker a(protectCount_), b(protectSeconds_), c(protectScope_), d(protectAge_), e(soonLead_);
        protectCount_->setValue(trigger.value("count").toInt(5));
        if (kind == QLatin1String("new_links")) choose(protectAge_, trigger.value("seconds").toInt(86400));
        else protectSeconds_->setValue(trigger.value("seconds").toInt(10));
        choose(protectScope_, trigger.value("scope").toString(QStringLiteral("channel")));
        choose(soonLead_, trigger.value("minutes").toInt(60));
    }

    // Only if, then the steps.
    for (const auto& [row, condition] : conditions_) {
        row->hide();
        row->deleteLater();
    }
    conditions_.clear();
    for (const QJsonValue& c : definition.value("conditions").toArray()) addCondition(c.toObject());
    steps_->setSteps(definition.value("steps").toArray());
    lastText_ = steps_->firstBox();

    loading_ = false;
    refreshWhen();
    refreshPersona();
    delete_->setVisible(!id_.isEmpty());
}

// --- What shows ---

QString ReflexEditor::triggerKind() const {
    const QString kind = trigger_->currentData().toString();
    if (kind != QLatin1String("action")) return kind;
    return onMembers_->isChecked() ? QStringLiteral("member_action") : QStringLiteral("message_action");
}

void ReflexEditor::refreshItemColumns() {
    // The saved column shown by its id until the list's columns, and their names, are here.
    const QVector<quint64> lists = itemIn_->ids();
    const quint64 list = lists.size() == 1 ? lists.first() : 0;
    {
        const QSignalBlocker hold(itemColumn_);
        while (itemColumn_->count() > 1) itemColumn_->removeItem(1);
        if (!wantedColumn_.isEmpty()) itemColumn_->addItem(wantedColumn_, wantedColumn_);
        itemColumn_->setCurrentIndex(itemColumn_->count() - 1);
    }
    if (list == 0 || !ctx_.reflexes) return;

    ctx_.reflexes->listColumns(list, [self = QPointer<ReflexEditor>(this), list](const QVector<QPair<QString, QString>>& columns) {
        if (!self || self->itemIn_->ids() != QVector<quint64>{ list }) return;
        const QSignalBlocker hold(self->itemColumn_);
        while (self->itemColumn_->count() > 1) self->itemColumn_->removeItem(1);
        for (const auto& [id, name] : columns) self->itemColumn_->addItem(name, id);

        // A column this list does not have is not kept: the box shows "Any column", and so does what is saved.
        // No columns at all means they are not known (the answer failed), so the saved one stays.
        const int found = self->itemColumn_->findData(self->wantedColumn_);
        if (found < 0 && !columns.isEmpty()) self->wantedColumn_.clear();
        self->itemColumn_->setCurrentIndex(std::max(0, found));
    });
}

void ReflexEditor::refreshWhen() {
    const QString kind = triggerKind();
    const bool used = rx::isUsed(kind);
    const bool command = kind == QLatin1String("command");

    const bool schedule = kind == QLatin1String("schedule");
    const bool soon = kind == QLatin1String("event_soon");
    const bool listens = kind == QLatin1String("message") || kind == QLatin1String("reaction") || rx::countsMessages(kind);
    rx::FieldGrid::setFieldVisible(triggerRole_, kind == QLatin1String("role_given") || kind == QLatin1String("role_taken") || rx::isPick(kind));
    rx::FieldGrid::setFieldVisible(pickIn_, rx::isPick(kind));
    rx::FieldGrid::setFieldVisible(itemIn_, rx::isListItem(kind));
    rx::FieldGrid::setFieldVisible(postIn_, kind == QLatin1String("post_published"));
    rx::FieldGrid::setFieldVisible(itemColumn_, kind == QLatin1String("list_item_moved") && itemIn_->ids().size() == 1);
    ctx_.triggerList = rx::isListItem(kind) && itemIn_->ids().size() == 1 ? itemIn_->ids().first() : 0;
    // A pick may listen for any role; a role given or taken names one.
    triggerRole_->setItemText(0, rx::isPick(kind) ? rx::text("label.anyRole") : rx::text("placeholder.chooseRole"));
    rx::FieldGrid::setFieldVisible(cooldown_, !used && !schedule && !soon);
    rx::FieldGrid::setFieldVisible(cooldownLength_, !used && !schedule && !soon && cooldown_->currentData().toString() != QLatin1String("none"));
    scheduleBox_->setVisible(schedule);
    listenBox_->setVisible(listens);
    soonBox_->setVisible(soon);

    // A protection trigger's sentence, in its own words.
    const bool flood = kind == QLatin1String("flood"), mentions = kind == QLatin1String("mentions");
    const bool links = kind == QLatin1String("new_links"), wave = kind == QLatin1String("join_wave");
    protectBox_->setVisible(flood || mentions || links || wave);
    rx::FieldGrid::setFieldLabel(protectCount_, flood ? rx::text("protect.fieldMessages") : mentions ? rx::text("protect.fieldMentions")
                                                : wave ? rx::text("protect.fieldJoins") : rx::text("label.howMany"));
    rx::FieldGrid::setFieldVisible(protectCount_, !links);
    protectCount_->setMaximum(wave ? 100 : 50);
    rx::FieldGrid::setFieldVisible(protectSeconds_, flood || wave);
    protectSeconds_->setRange(flood ? 2 : 5, flood ? 120 : 300);
    rx::FieldGrid::setFieldVisible(protectScope_, flood);
    rx::FieldGrid::setFieldVisible(protectAge_, links);

    wordsRow_->setVisible(kind == QLatin1String("message"));
    matchRow_->setVisible(kind == QLatin1String("message"));
    emojiRow_->setVisible(kind == QLatin1String("reaction"));
    versionsButton_->setEnabled(!id_.isEmpty());
    commandBox_->setVisible(command);
    actionBox_->setVisible(used && !command);
    useBox_->setVisible(used);
    whereRow_->setVisible(command);

    whenLabel_->setText(command ? rx::text("label.whenCommand") : used ? rx::text("label.whenAction") : rx::text("label.when"));
    whenHint_->setText(used ? QString() : schedule ? rx::text("label.scheduleHint") : rx::text("label.whenHint"));

    // What is used says more: its card over ONLY IF, not beside it.
    cardsStacked_ = used;
    fitTopCards();

    // Every part names what this trigger has.
    if (ctx_.trigger != kind) {
        ctx_.trigger = kind;
        steps_->refreshContext();
        for (const auto& [row, condition] : conditions_) condition->refreshContext();
    }
    refreshValues();
    refreshFooter();
}

bool ReflexEditor::anyonePresses() const {
    // A button no role guards whose steps give or take roles, or moderate; a dropdown anyone may pick from.
    const QStringList powers{ QStringLiteral("give_role"), QStringLiteral("take_role"), QStringLiteral("timeout"), QStringLiteral("slow_mode"),
                              QStringLiteral("lock"), QStringLiteral("pause_invites"), QStringLiteral("delete"),
                              QStringLiteral("create_channel"), QStringLiteral("delete_channel") };
    std::function<bool(const QJsonArray&)> powerful = [&](const QJsonArray& steps) {
        for (const QJsonValue& v : steps) {
            const QJsonObject s = v.toObject();
            if (powers.contains(s.value("kind").toString()) || powerful(s.value("then").toArray()) || powerful(s.value("else").toArray()))
                return true;
        }
        return false;
    };

    std::function<bool(const QJsonArray&)> walk = [&](const QJsonArray& steps) {
        for (const QJsonValue& v : steps) {
            const QJsonObject s = v.toObject();

            // A dropdown hands out roles to whoever may pick from it.
            if (s.value("menu").isObject()) {
                const QJsonArray who = s.value("menu").toObject().value("who").toArray();
                if (who.isEmpty() || who.contains(QString::number(kEveryoneRoleId))) return true;
            }
            for (const QJsonValue& b : s.value("buttons").toArray()) {
                const QJsonArray roles = b.toObject().value("roles").toArray();
                if ((roles.isEmpty() || roles.contains(QString::number(kEveryoneRoleId))) && powerful(b.toObject().value("steps").toArray()))
                    return true;
            }
            if (walk(s.value("then").toArray()) || walk(s.value("else").toArray())) return true;
        }
        return false;
    };
    return walk(steps_->steps());
}

QPair<int, bool> ReflexEditor::stepsAsk() const {
    // The most questions a form asks, and whether there is a button: the values the panel then offers.
    int forms = -1;
    bool presser = false;
    std::function<void(const QJsonArray&)> walk = [&](const QJsonArray& steps) {
        for (const QJsonValue& v : steps) {
            const QJsonObject s = v.toObject();
            if (s.value("kind").toString() == QLatin1String("ask_form"))
                forms = std::max(forms, static_cast<int>(s.value("questions").toArray().size()));
            walk(s.value("then").toArray());
            walk(s.value("else").toArray());
            for (const QJsonValue& b : s.value("buttons").toArray()) {
                presser = true;
                walk(b.toObject().value("steps").toArray());
            }
        }
    };

    walk(steps_->steps());
    return { forms, presser };
}

bool ReflexEditor::stepsMake() const {
    std::function<bool(const QJsonArray&)> walk = [&](const QJsonArray& steps) {
        for (const QJsonValue& v : steps) {
            const QJsonObject s = v.toObject();
            if (s.value("kind").toString() == QLatin1String("create_channel") || walk(s.value("then").toArray()) || walk(s.value("else").toArray()))
                return true;
        }
        return false;
    };
    return walk(steps_->steps());
}

void ReflexEditor::refreshValues() {
    QLayout* list = valuesHolder_->layout();
    while (QLayoutItem* item = list->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    const auto [forms, presser] = stepsAsk();
    valuesShown_ = qMakePair(forms, presser);
    valuesMade_ = stepsMake();
    ctx_.madeChannel = valuesMade_;
    for (const auto& [heading, values] : rx::valueGroups(ctx_.trigger, ctx_.options, ctx_.saved, forms, presser, valuesMade_)) {
        auto* label = new QLabel(heading, valuesHolder_);
        label->setObjectName(QStringLiteral("reflexValuesGroup"));
        list->addWidget(label);

        // The panel's chips a size below the message's, as the board has them.
        QFont small = font();
        small = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, small);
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
                // On the heap and shown without waiting: closing the editor under it must not delete a stack menu.
                auto* menu = new QMenu(button);
                menu->setAttribute(Qt::WA_DeleteOnClose);
                for (const auto& [name, id] : ctx_.postChannels)
                    menu->addAction(synapsys::ui::literalMnemonic(QLatin1Char('#') + name), this,
                                    [this, id = id] { insertValue(QStringLiteral("channel:%1").arg(id)); });
                if (menu->isEmpty()) {
                    delete menu;
                    return;
                }
                menu->popup(button->mapToGlobal(QPoint(0, button->height())));
            });
        }
    }
}

void ReflexEditor::insertValue(const QString& key) {
    ReflexValueEdit* target = lastText_ ? lastText_.data() : steps_->firstBox();
    if (!target) return;
    target->insertValue(key);
    target->setFocus();
}

void ReflexEditor::refreshPersona() {
    personaPicture_->setPixmap(rx::personaPixmap(pictureShown_, 26, devicePixelRatioF()));

    // Without a name of its own it posts under the reflex's; a long one is cut short here, the dialog shows it whole.
    const QString shown = persona_.isEmpty() ? name_->text().trimmed().left(rx::kMaxPersonaLength) : persona_;
    personaName_->setText(personaName_->fontMetrics().elidedText(shown, Qt::ElideRight, personaName_->maximumWidth()));
    personaName_->setToolTip(shown == personaName_->text() ? QString() : synapsys::ui::plainToolTip(shown));
}

void ReflexEditor::refreshFooter() {
    const int count = steps_->count();
    addStep_->setEnabled(count < rx::kMaxSteps);

    const QString who = saver_.isEmpty() ? QString() : (ctx_.names.member ? ctx_.names.member(saver_.toULongLong()) : QString());
    const QString counted = rx::text("label.stepCount").arg(count).arg(rx::kMaxSteps);
    footerLine_->setText((saver_.isEmpty() ? rx::text("label.notSavedYet") : rx::text("label.savedBy").arg(who))
                         + QStringLiteral(" · ") + counted);

    // Who may use it, and whether they borrow the saver's permissions to hand out roles.
    const QString kind = triggerKind();
    const QString shownAs = kind == QLatin1String("command") ? QLatin1Char('/') + command_->text()
                                                             : QStringLiteral("“%1”").arg(label_->text());
    rolesHint_->setText(rx::text("label.othersDontSee").arg(shownAs));
    const bool borrowed = rx::isUsed(kind) && steps_->handsOutRoles();
    const bool everyone = roles_->ids().contains(kEveryoneRoleId);
    if (who.isEmpty())
        warning_->setText(rx::text(everyone ? "label.borrowedEveryoneYours" : "label.borrowedYours"));
    else
        warning_->setText(everyone ? rx::text("label.borrowedEveryone").arg(who) : rx::text("label.borrowed").arg(who));
    warning_->setVisible(borrowed);
}

void ReflexEditor::edited() {
    if (loading_) return;
    error_->clear();
    refreshFooter();

    // A form or a button added or taken out changes what the values panel
    // offers. Looked for once typing pauses: finding out reads every step.
    if (!valuesCheck_) {
        valuesCheck_ = new QTimer(this);
        valuesCheck_->setSingleShot(true);
        valuesCheck_->setInterval(150);
        connect(valuesCheck_, &QTimer::timeout, this, [this] {
            if (stepsAsk() != valuesShown_ || stepsMake() != valuesMade_) refreshValues();
        });
    }
    valuesCheck_->start();
}

QJsonObject ReflexEditor::definition() const {
    const QString kind = triggerKind();
    QJsonObject trigger{ {"kind", kind} };

    if (rx::isUsed(kind)) {
        if (kind == QLatin1String("command")) {
            trigger["name"] = command_->text().trimmed();
            trigger["description"] = description_->text().trimmed();
            const QJsonArray options = options_->options();
            if (!options.isEmpty()) trigger["options"] = options;
            QJsonArray where;
            for (quint64 id : where_->ids()) where.append(QString::number(id));
            if (!where.isEmpty()) trigger["channels"] = where;
        } else {
            trigger["label"] = label_->text().trimmed();
            // The bolt is what none means: only another one is said.
            if (iconName_ != QLatin1String("bolt")) trigger["icon"] = iconName_;
        }

        QJsonArray roles;
        for (quint64 id : roles_->ids()) roles.append(QString::number(id));
        trigger["roles"] = roles;
        const int seconds = useCooldown_->currentData().toInt();
        if (seconds > 0) trigger["cooldown"] = QJsonObject{ {"per", "member"}, {"seconds", seconds} };
    } else if (kind == QLatin1String("schedule")) {
        const QString every = every_->currentData().toString();
        trigger["every"] = every;
        trigger["time"] = time_->time().toString(QStringLiteral("HH:mm"));
        trigger["zone"] = zone_->currentData().toString();
        if (every == QLatin1String("weekdays")) {
            QJsonArray days;
            for (int i = 0; i < dayButtons_.size(); ++i)
                if (dayButtons_[i]->isChecked()) days.append(i + 1);
            trigger["days"] = days;
        }
        if (every == QLatin1String("month")) trigger["day"] = monthDay_->value();
        if (every == QLatin1String("once")) trigger["date"] = date_->date().toString(Qt::ISODate);
    } else {
        if (kind == QLatin1String("role_given") || kind == QLatin1String("role_taken")) trigger["role"] = triggerRole_->currentData().toString();
        if (kind == QLatin1String("post_published")) {
            QJsonArray in;
            for (quint64 id : postIn_->ids()) in.append(QString::number(id));
            if (!in.isEmpty()) trigger["channels"] = in;
        }
        if (rx::isListItem(kind)) {
            QJsonArray in;
            for (quint64 id : itemIn_->ids()) in.append(QString::number(id));
            if (!in.isEmpty()) trigger["channels"] = in;
            if (kind == QLatin1String("list_item_moved") && in.size() == 1 && !wantedColumn_.isEmpty()) trigger["column"] = wantedColumn_;
        }
        if (rx::isPick(kind)) {
            if (!triggerRole_->currentData().toString().isEmpty()) trigger["role"] = triggerRole_->currentData().toString();
            QJsonArray in;
            for (quint64 id : pickIn_->ids()) in.append(QString::number(id));
            if (!in.isEmpty()) trigger["channels"] = in;
        }

        if (kind == QLatin1String("message") || kind == QLatin1String("reaction") || rx::countsMessages(kind)) {
            QJsonArray in;
            for (quint64 id : listenIn_->ids()) in.append(QString::number(id));
            if (!in.isEmpty()) trigger["channels"] = in;
        }
        if (kind == QLatin1String("flood") || kind == QLatin1String("mentions") || kind == QLatin1String("join_wave"))
            trigger["count"] = protectCount_->value();
        if (kind == QLatin1String("flood") || kind == QLatin1String("join_wave")) trigger["seconds"] = protectSeconds_->value();
        if (kind == QLatin1String("flood")) trigger["scope"] = protectScope_->currentData().toString();
        if (kind == QLatin1String("new_links")) trigger["seconds"] = protectAge_->currentData().toInt();

        if (kind == QLatin1String("event_soon")) {
            QJsonArray in;
            for (quint64 id : soonIn_->ids()) in.append(QString::number(id));
            if (!in.isEmpty()) trigger["channels"] = in;
            QJsonArray picked;
            for (quint64 id : soonEvents_->ids()) picked.append(QString::number(id));
            if (!picked.isEmpty()) trigger["events"] = picked;
            trigger["minutes"] = soonLead_->currentData().toInt();
        }
        if (kind == QLatin1String("message")) {
            QJsonArray words;
            for (const QString& w : words_->text().split(QLatin1Char(','), Qt::SkipEmptyParts))
                if (!w.trimmed().isEmpty() && words.size() < rx::kMaxWords) words.append(w.trimmed());
            if (!words.isEmpty()) trigger["words"] = words;
            trigger["match"] = match_->currentData().toString();
        }
        if (kind == QLatin1String("reaction")) {
            QJsonArray emoji;
            for (const QString& e : emoji_->text().split(QLatin1Char(' '), Qt::SkipEmptyParts)) emoji.append(e);
            if (!emoji.isEmpty()) trigger["emoji"] = emoji;
        }
        if (kind != QLatin1String("event_soon") && cooldown_->currentData().toString() != QLatin1String("none"))
            trigger["cooldown"] = QJsonObject{ {"per", cooldown_->currentData().toString()}, {"seconds", cooldownLength_->currentData().toInt()} };
    }

    // Without a name it posts under its own name.
    const QString name = name_->text().trimmed();
    QJsonObject out{ {"name", name}, {"persona", persona_.isEmpty() ? name.left(rx::kMaxPersonaLength) : persona_},
                     {"trigger", trigger}, {"steps", steps_->steps()} };
    const QJsonArray onlyIf = conditions();
    if (!onlyIf.isEmpty()) out["conditions"] = onlyIf;
    if (!notes_.trimmed().isEmpty()) out["notes"] = notes_.trimmed();
    return out;
}

QString ReflexEditor::currentName() const {
    return name_->text().trimmed();
}

void ReflexEditor::setNotes(const QString& notes) {
    notes_ = notes.left(rx::kMaxNotes);
    edited();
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
    if (ctx_.session) saver_ = QString::number(ctx_.session->user().userId());
    loadedDefinition_ = sent_.definition;
    loadedEnabled_ = sent_.enabled;
    if (pictureToSave_ == sent_.picture) pictureToSave_ = QString();
    loaded_ = sent_.snapshot;
    delete_->setVisible(true);

    // What was uploaded is the reflex's now.
    for (rx::MediaBox* box : findChildren<rx::MediaBox*>()) box->keep();
    refreshFooter();
}

void ReflexEditor::saveFailed(const QString& reason) {
    busy_ = false;
    save_->setEnabled(true);
    error_->setText(reason);
}

void ReflexEditor::onConnectionEnded() {
    if (!busy_) return;

    // What was typed stays; saving it again sends it again.
    saveFailed(rx::text("label.connectionEnded"));
}
