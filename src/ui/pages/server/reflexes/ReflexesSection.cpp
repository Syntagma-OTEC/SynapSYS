#include "ReflexesSection.h"
#include "src/ui/BoldSafe.h"

#include "NewReflexDialog.h"
#include "src/controllers/reflex/ReflexController.h"
#include "src/prefs/DateTimeFormat.h"
#include "ReflexEditor.h"
#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/FlowLayout/FlowRow.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/PlainText.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/CurrentPageStack.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include "src/ui/Icons.h"
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <memory>

namespace rx = synapsys::ui::reflexes;

namespace {
    /** @brief A row of the list; a click anywhere but its switch opens the reflex. */
    class ReflexRow : public QFrame {
    public:
        ReflexRow(std::function<void()> open, QWidget* parent) : QFrame(parent), open_(std::move(open)) {
            setObjectName(QStringLiteral("reflexRow"));
            setCursor(Qt::PointingHandCursor);
            setAttribute(Qt::WA_Hover);
        }

    protected:
        void mouseReleaseEvent(QMouseEvent* event) override {
            if (event->button() == Qt::LeftButton && rect().contains(event->pos()) && open_) open_();
            QFrame::mouseReleaseEvent(event);
        }

    private:
        std::function<void()> open_;
    };

    /** @brief A chip of the list, its tone setting its colours. */
    QLabel* chip(const QString& text, const QString& tone, QWidget* parent) {
        auto* l = new QLabel(text, parent);
        l->setObjectName(QStringLiteral("reflexChip"));
        l->setProperty("tone", tone);
        l->setTextFormat(Qt::PlainText);
        return l;
    }
}

ReflexesSection::ReflexesSection(QStandardItemModel* channels, synapsys::session::ClientSession* session, QWidget* parent)
    : QWidget(parent), channels_(channels), session_(session) {
    setObjectName(QStringLiteral("reflexesSection"));

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    // As large as the page it shows: the editor nobody has open keeps the list no wider, and no taller.
    auto* pages = new synapsys::ui::CurrentPageStack(this);
    pages->setHeightByWidth(true);
    pages_ = pages;
    pages_->setObjectName(QStringLiteral("reflexPages"));
    v->addWidget(pages_);

    // The tabs over what they show: the reflexes, the saved values, every reflex's history.
    browse_ = new QWidget(pages_);
    browse_->setObjectName(QStringLiteral("reflexListPage"));
    auto* bv = new QVBoxLayout(browse_);
    bv->setContentsMargins(0, 0, 0, 0);
    bv->setSpacing(10);

    // The two things done from here, in the tabs' row, left of the search. What reflexes
    // are is the page's intro line, under its title, as on every other page (introText()).
    auto* actions = new QWidget(browse_);
    actions->setObjectName(QStringLiteral("reflexTopActions"));
    auto* actionRow = new QHBoxLayout(actions);
    actionRow->setContentsMargins(0, 0, 0, 0);
    actionRow->setSpacing(12);

    const auto& theme = synapsys::theme::ThemeColors::instance();
    pauseAll_ = new QPushButton(browse_);
    pauseAll_->setObjectName(QStringLiteral("reflexPauseAll"));
    pauseAll_->setCursor(Qt::PointingHandCursor);
    pauseAll_->setIcon(QIcon(rx::glyph(rx::Glyph::Pause, 14, theme.color(QStringLiteral("danger")), devicePixelRatioF())));
    connect(pauseAll_, &QPushButton::clicked, this, [this] { emit requestPauseAll(!pausedAll_); });
    actionRow->addWidget(pauseAll_);

    auto* create = new QPushButton(rx::text("button.newReflex"), browse_);
    create->setProperty("class", "primary");
    create->setCursor(Qt::PointingHandCursor);
    create->setIcon(QIcon(rx::glyph(rx::Glyph::Plus, 14, theme.color(QStringLiteral("selected-text")), devicePixelRatioF())));
    connect(create, &QPushButton::clicked, this, [this] {
        auto* dialog = new NewReflexDialog;
        connect(dialog, &QDialog::accepted, this, [this, dialog] {
            // A template's saved values are made first, so its steps can name them.
            if (controller_)
                for (const QJsonValue& v : dialog->neededValues()) {
                    bool there = false;
                    for (const rx::SavedValueInfo& known : valuesPage_ ? valuesPage_->infos() : QVector<rx::SavedValueInfo>())
                        there |= known.key == v.toObject().value("key").toString();
                    if (!there) controller_->saveValue(v.toObject(), QStringLiteral("template"));
                }

            prepareEditor();

            // Values still on their way are offered already, so its steps can name them.
            QVector<rx::SavedValueInfo> values = valuesPage_ ? valuesPage_->infos() : QVector<rx::SavedValueInfo>();
            for (const QJsonValue& v : dialog->neededValues()) {
                const QJsonObject o = v.toObject();
                bool there = false;
                for (const rx::SavedValueInfo& known : values) there |= known.key == o.value("key").toString();
                if (!there) values.append({ QString(), o.value("key").toString(), o.value("kind").toString() == QLatin1String("number"),
                                            o.value("scope").toString() == QLatin1String("member") });
            }
            editor_->setSavedValues(values);
            editor_->openNew(dialog->chosen());
            pages_->setCurrentWidget(editor_);
        });
        synapsys::ui::Overlay::open(dialog, this);
    });
    actionRow->addWidget(create);

    pausedBanner_ = new QLabel(rx::text("label.pausedAllBanner"), browse_);
    pausedBanner_->setObjectName(QStringLiteral("reflexPausedBanner"));
    pausedBanner_->setWordWrap(true);
    pausedBanner_->hide();
    bv->addWidget(pausedBanner_);

    error_ = new QLabel(browse_);
    error_->setObjectName(QStringLiteral("reflexError"));
    error_->setTextFormat(Qt::PlainText);
    error_->setWordWrap(true);
    error_->hide();
    bv->addWidget(error_);

    auto* tabRow = new QHBoxLayout;
    tabRow->setSpacing(18);
    for (int i = 0; i < 3; ++i) {
        auto* b = new synapsys::ui::BoldSafe<QPushButton>(browse_);
        b->setObjectName(QStringLiteral("reflexTab"));
        b->setCheckable(true);
        b->setAutoExclusive(true);
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QPushButton::clicked, this, [this, i] { showTab(i); });
        tabRow->addWidget(b);
        tabButtons_.append(b);
    }
    tabButtons_[0]->setChecked(true);
    tabButtons_[2]->setText(rx::text("tab.history"));
    tabRow->addStretch(1);
    tabRow->addWidget(actions, 0, Qt::AlignVCenter);

    // Finding a reflex, at the row's far end; it searches the Reflexes tab, so it shows with it.
    search_ = new QLineEdit(browse_);
    search_->setObjectName(QStringLiteral("reflexSearch"));
    search_->setPlaceholderText(rx::text("placeholder.findReflex"));
    search_->setAccessibleName(rx::text("placeholder.findReflex"));
    search_->setClearButtonEnabled(true);
    // Up to 220 px wide, narrower before the row would scroll the page sideways.
    search_->setMinimumWidth(120);
    search_->setMaximumWidth(220);
    search_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    search_->addAction(synapsys::ui::themedIcon(u"search"), QLineEdit::LeadingPosition);
    connect(search_, &QLineEdit::textChanged, this, &ReflexesSection::filterRows);
    tabRow->addWidget(search_, 1, Qt::AlignVCenter);
    bv->addLayout(tabRow);

    // As large as the page it shows.
    auto* tabs = new synapsys::ui::CurrentPageStack(browse_);
    tabs->setHeightByWidth(true);
    tabs_ = tabs;
    tabs_->setObjectName(QStringLiteral("reflexPages"));
    bv->addWidget(tabs_, 1);
    pages_->addWidget(browse_);

    listPage_ = buildList();
    listPage_->setParent(tabs_);
    tabs_->addWidget(listPage_);

    editor_ = new ReflexEditor(session_, pages_);
    pages_->addWidget(editor_);

    connect(editor_, &ReflexEditor::backRequested, this, &ReflexesSection::showList);
    connect(editor_, &ReflexEditor::saveRequested, this, &ReflexesSection::requestSave);
    connect(editor_, &ReflexEditor::deleteRequested, this, &ReflexesSection::requestRemove);
}

void ReflexesSection::setController(synapsys::controller::ReflexController* controller) {
    if (controller_ || !controller) return;
    controller_ = controller;
    editor_->setController(controller);
    using synapsys::controller::ReflexController;

    valuesPage_ = new rx::ValuesPage(controller, tabs_);
    tabs_->addWidget(valuesPage_);
    connect(valuesPage_, &rx::ValuesPage::valuesChanged, this, [this] {
        editor_->setSavedValues(valuesPage_->infos());
        tabButtons_[1]->setText(rx::text("tab.values").arg(valuesPage_->infos().size()));
    });
    connect(controller, &ReflexController::valuesReceived, this, [this](const QJsonArray& values) {
        tabButtons_[1]->setText(rx::text("tab.values").arg(values.size()));
        editor_->setSavedValues(valuesPage_->infos());
    });

    // Every reflex's last runs, each named.
    auto* history = new QWidget(tabs_);
    history->setObjectName(QStringLiteral("reflexSubPage"));
    auto* hv = new QVBoxLayout(history);
    hv->setContentsMargins(0, 0, 0, 0);
    auto* intro = new QLabel(rx::text("label.allHistoryIntro"), history);
    intro->setObjectName(QStringLiteral("memberNote"));
    intro->setWordWrap(true);
    hv->addWidget(intro);

    allHistory_ = new rx::HistoryList(history);
    allHistory_->setReflexNames([this](const QString& id) {
        for (const QJsonValue& v : reflexes_)
            if (v.toObject().value("id").toString() == id) return v.toObject().value("name").toString();
        return rx::text("label.deletedReflex");
    });
    auto* scroll = new QScrollArea(history);
    scroll->setObjectName(QStringLiteral("reflexScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(allHistory_);
    hv->addWidget(scroll, 1);
    tabs_->addWidget(history);

    connect(controller, &ReflexController::historyReceived, this, [this](const QString& id, const QJsonArray& runs) {
        if (id.isEmpty()) allHistory_->setRuns(runs);
    });
    connect(allHistory_, &rx::HistoryList::stopRequested, controller, &ReflexController::stopRun);
    connect(allHistory_, &rx::HistoryList::againRequested, controller, &ReflexController::runAgain);
    connect(controller, &ReflexController::runAnswered, this, [this](const QString&, const QString& error) {
        if (!error.isEmpty()) {
            error_->setText(rx::saveErrorText(error, {}, names()));
            error_->show();
        }
        if (tabs_->currentIndex() == 2 && controller_) controller_->requestHistory(QString());
    });

    // Beside the editor: its test and history, its notes and versions.
    testPage_ = new rx::TestPage(controller, pages_);
    pages_->addWidget(testPage_);
    versionsPage_ = new rx::VersionsPage(controller, pages_);
    pages_->addWidget(versionsPage_);

    connect(testPage_, &rx::TestPage::backRequested, this, [this] { pages_->setCurrentWidget(editor_); });
    connect(versionsPage_, &rx::VersionsPage::backRequested, this, [this] { pages_->setCurrentWidget(editor_); });
    connect(versionsPage_, &rx::VersionsPage::notesChanged, editor_, &ReflexEditor::setNotes);
    connect(versionsPage_, &rx::VersionsPage::openVersion, this, [this](const QJsonObject& definition) {
        editor_->showDefinition(definition);
        pages_->setCurrentWidget(editor_);
    });
    connect(versionsPage_, &rx::VersionsPage::restored, this, [this] { openReflex(editor_->reflexId()); });
    connect(editor_, &ReflexEditor::testRequested, this, [this] {
        testPage_->open(editor_->reflexId(), editor_->currentName(), editor_->currentDefinition(), names(), members_);
        pages_->setCurrentWidget(testPage_);
    });
    connect(editor_, &ReflexEditor::versionsRequested, this, [this] {
        versionsPage_->open(editor_->reflexId(), editor_->currentName(), editor_->notes(), editor_->currentDefinition(), names());
        pages_->setCurrentWidget(versionsPage_);
    });
}

void ReflexesSection::showTab(int tab) {
    if (tab < 0 || tab >= tabButtons_.size()) return;
    tabButtons_[tab]->setChecked(true);
    if (tab == 1 && !valuesPage_) return;
    if (tab == 2 && !allHistory_) return;
    tabs_->setCurrentIndex(tab);
    search_->setVisible(tab == 0);
    if (tab == 1) {
        valuesPage_->setNames(names());
        valuesPage_->setMembers(members_);
        valuesPage_->refresh();
    }
    if (tab == 2) {
        allHistory_->setNames(names());
        if (controller_) controller_->requestHistory(QString());
    }
}

void ReflexesSection::prepareEditor() {
    editor_->setChannels(textChannels(), textChannels(true));
    editor_->setOtherChannels(channelsOf(synapsys::model::ChannelType::Calendar), channelsOf(synapsys::model::ChannelType::List),
                              channelsOf(synapsys::model::ChannelType::Forum), channelsOf(synapsys::model::ChannelType::Roles),
                              channelsOf(synapsys::model::ChannelType::Announcements));
    editor_->setCategories(categories());
    editor_->setNames(names());
    if (valuesPage_) editor_->setSavedValues(valuesPage_->infos());
}

void ReflexesSection::setMemberNames(std::function<QString(quint64)> nameOf) {
    memberName_ = std::move(nameOf);
}

void ReflexesSection::onConnectionEnded() {
    editor_->onConnectionEnded();
}

bool ReflexesSection::hasUnsavedChanges() const {
    // The editor stays open behind its test and versions pages: what it holds is unsaved there too.
    return pages_->currentWidget() != browse_ && editor_->dirty();
}

QString ReflexesSection::introText() {
    return rx::text("label.sectionIntro");
}

QWidget* ReflexesSection::buildList() {
    auto* page = new QWidget(pages_);
    page->setObjectName(QStringLiteral("reflexListPage"));
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 0, 0);

    // The list, and under it the notes on how reflexes act.
    v->setSpacing(8);

    // The chips, on as many lines as the width needs.
    auto* filters = new FlowRow(page, 6);
    filters->setObjectName(QStringLiteral("reflexFilters"));
    for (QPushButton** b : { &allChip_, &eventsChip_, &commandsChip_, &actionsChip_, &schedulesChip_ }) {
        *b = new QPushButton(page);
        (*b)->setProperty("class", "chip");
        (*b)->setCheckable(true);
        (*b)->setAutoExclusive(true);
        (*b)->setCursor(Qt::PointingHandCursor);
        connect(*b, &QPushButton::clicked, this, &ReflexesSection::filterRows);
        filters->addWidget(*b);
    }
    allChip_->setChecked(true);

    v->addWidget(filters);

    auto* table = new QFrame(page);
    table->setObjectName(QStringLiteral("reflexTable"));
    auto* tv = new QVBoxLayout(table);
    tv->setContentsMargins(0, 0, 0, 0);
    tv->setSpacing(0);

    auto* head = new QFrame(table);
    head->setObjectName(QStringLiteral("reflexTableHead"));
    auto* hh = new QHBoxLayout(head);
    hh->setContentsMargins(12, 6, 12, 6);
    hh->setSpacing(12);
    const auto column = [head, hh](const char* key, int width, Qt::Alignment align) {
        auto* l = new QLabel(rx::text(key), head);
        l->setObjectName(QStringLiteral("reflexColumnHead"));
        if (width > 0) l->setFixedWidth(width);
        l->setAlignment(align | Qt::AlignVCenter);
        hh->addWidget(l, width > 0 ? 0 : 1);
    };
    column("label.columnOn", 34, Qt::AlignLeft);
    column("label.columnReflex", 0, Qt::AlignLeft);
    column("label.columnLastRun", 90, Qt::AlignLeft);
    column("label.columnWeek", 56, Qt::AlignRight);
    tv->addWidget(head);

    rows_ = new QWidget(table);
    rows_->setObjectName(QStringLiteral("reflexRows"));
    auto* rl = new QVBoxLayout(rows_);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->setSpacing(0);
    tv->addWidget(rows_);

    empty_ = new QLabel(rx::text("label.noReflexes"), table);
    empty_->setObjectName(QStringLiteral("reflexEmpty"));
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setWordWrap(true);
    tv->addWidget(empty_);
    v->addWidget(table);

    count_ = new QLabel(page);
    count_->setObjectName(QStringLiteral("reflexHint"));
    v->addWidget(count_);

    // How they act: what anyone making one should know first, across the column under the table.
    auto* notes = new QFrame(page);
    notes->setObjectName(QStringLiteral("reflexNotes"));
    auto* nv = new QVBoxLayout(notes);
    nv->setContentsMargins(14, 12, 14, 14);
    nv->setSpacing(8);
    auto* heading = new QLabel(rx::text("label.howTheyAct"), notes);
    heading->setObjectName(QStringLiteral("reflexPanelHeading"));
    nv->addWidget(heading);
    const char* keys[] = { "note.permissions", "note.pauseAll", "note.badge", "note.noLoops", "note.rate", "note.noDms", "note.audit" };
    for (int i = 0; i < 7; ++i) {
        auto* row = new QHBoxLayout;
        row->setSpacing(8);
        auto* dot = new QLabel(notes);
        dot->setObjectName(QStringLiteral("reflexNoteDot"));
        dot->setProperty("tone", i < 3 ? QStringLiteral("strong") : QStringLiteral("quiet"));
        dot->setFixedSize(6, 6);

        // Level with the middle of the note's first line.
        auto* dotColumn = new QVBoxLayout;
        dotColumn->setContentsMargins(0, 0, 0, 0);
        dotColumn->addSpacing(std::max(0, (notes->fontMetrics().height() - 6) / 2));
        dotColumn->addWidget(dot);
        dotColumn->addStretch(1);
        row->addLayout(dotColumn);
        auto* text = new QLabel(rx::text(keys[i]), notes);
        text->setObjectName(QStringLiteral("reflexNoteText"));
        text->setWordWrap(true);
        row->addWidget(text, 1);
        nv->addLayout(row);
    }
    v->addSpacing(4);
    v->addWidget(notes);
    v->addStretch(1);

    onList({}, false, limit_);
    return page;
}

// --- The list ---

void ReflexesSection::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    emit requestList();
    if (controller_) controller_->requestValues();

    // Back from another page, where roles or channels may have been made: the editor offers them too.
    prepareEditor();
    editor_->refreshLists();
}

void ReflexesSection::onList(const QJsonArray& reflexes, bool pausedAll, int limit) {
    reflexes_ = rx::firstOf(reflexes);
    pausedAll_ = pausedAll;
    limit_ = limit > 0 ? std::min(limit, rx::kMaxRows) : 50;

    pauseAll_->setText(pausedAll_ ? rx::text("button.resumeAll") : rx::text("button.pauseAll"));
    pauseAll_->setProperty("tone", pausedAll_ ? QStringLiteral("on") : QStringLiteral("off"));
    pauseAll_->style()->unpolish(pauseAll_);
    pauseAll_->style()->polish(pauseAll_);
    pausedBanner_->setVisible(pausedAll_);

    // Counted by what sets them off, as the filters split them.
    int events = 0, commands = 0, actions = 0;
    for (const QJsonValue& v : reflexes_) {
        const QString kind = v.toObject().value("trigger").toObject().value("kind").toString();
        if (kind == QLatin1String("command")) ++commands;
        else if (rx::isUsed(kind)) ++actions;
        else ++events;
    }

    allChip_->setText(rx::text("filter.all").arg(reflexes_.size()));
    eventsChip_->setText(rx::text("filter.events").arg(events));
    commandsChip_->setText(rx::text("filter.commands").arg(commands));
    int schedules = 0;
    for (const QJsonValue& v : reflexes_) schedules += v.toObject().value("trigger").toObject().value("kind").toString() == QLatin1String("schedule");
    schedulesChip_->setText(rx::text("filter.schedules").arg(schedules));
    if (!tabButtons_.isEmpty()) tabButtons_[0]->setText(rx::text("tab.reflexes").arg(reflexes_.size()));
    actionsChip_->setText(rx::text("filter.actions").arg(actions));
    count_->setText(rx::text("label.reflexCount").arg(reflexes_.size()).arg(limit_) + QStringLiteral(" · ")
                    + rx::text("label.commandCount").arg(commands).arg(rx::kMaxCommands));
    showRows();
}

void ReflexesSection::showRows() {
    QLayout* list = rows_->layout();
    while (QLayoutItem* item = list->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    listed_.clear();

    // Every row built once per list; the search and the chips only show and hide them.
    const rx::Names named = names();
    const auto& theme = synapsys::theme::ThemeColors::instance();

    for (const QJsonValue& v : reflexes_) {
        const QJsonObject r = v.toObject();
        const QString id = r.value("id").toString();
        const QString name = r.value("name").toString().isEmpty() ? rx::text("label.unnamedReflex") : r.value("name").toString();
        const QString what = rx::summaryLine(r, named);
        const QString kind = r.value("trigger").toObject().value("kind").toString();
        const bool schedule = kind == QLatin1String("schedule");

        auto* row = new ReflexRow([this, id] { openReflex(id); }, rows_);
        const QString pause = rx::pauseText(r, named);
        row->setProperty("tone", !pause.isEmpty() && !rx::pauseEndsByItself(r) ? QStringLiteral("stopped") : QString());
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(12, 8, 12, 8);
        h->setSpacing(12);

        auto* toggle = new ToggleSwitch(row);
        toggle->setChecked(r.value("enabled").toBool());
        toggle->setAccessibleName(rx::text("tooltip.switchReflex").arg(name));
        toggle->setToolTip(synapsys::ui::plainToolTip(rx::text("tooltip.switchReflex").arg(name)));
        connect(toggle, &ToggleSwitch::clicked, this, [this, id](bool on) { emit requestEnable(id, on, false); });
        h->addWidget(toggle);

        auto* icon = new QLabel(row);
        icon->setObjectName(QStringLiteral("reflexIcon"));
        icon->setFixedSize(30, 30);
        icon->setAlignment(Qt::AlignCenter);
        icon->setPixmap(rx::glyph(rx::triggerGlyph(kind), 16,
                                  theme.color(QStringLiteral("text-primary")), devicePixelRatioF()));
        h->addWidget(icon);

        auto* middle = new QVBoxLayout;
        middle->setSpacing(2);

        // Its name and chips, wrapping under each other where the page is narrow.
        auto* line = new QWidget(row);
        line->setObjectName(QStringLiteral("reflexRowLine"));
        auto* flow = new FlowLayout(line, 8);
        auto* title = new QLabel(name, line);
        title->setObjectName(QStringLiteral("reflexRowName"));
        title->setTextFormat(Qt::PlainText);
        flow->addWidget(title);
        flow->addWidget(chip(rx::kindLabel(kind), QString(), line));
        if (!pause.isEmpty()) flow->addWidget(chip(pause, rx::pauseEndsByItself(r) ? QStringLiteral("warn") : QStringLiteral("stop"), line));
        middle->addWidget(line);

        auto* summary = new ElidedLabel(row);
        summary->setObjectName(QStringLiteral("reflexRowWhat"));
        summary->setFullText(what);
        summary->setToolTip(synapsys::ui::plainToolTip(what));
        middle->addWidget(summary);
        if (r.contains("notes")) {
            auto* notes = new ElidedLabel(row);
            notes->setObjectName(QStringLiteral("reflexRowNotes"));
            notes->setFullText(r.value("notes").toString());
            notes->setToolTip(synapsys::ui::plainToolTip(r.value("notes").toString()));
            middle->addWidget(notes);
        }
        h->addLayout(middle, 1);

        // A schedule runs now at a press, and says when it runs next.
        if (schedule && r.value("enabled").toBool()) {
            auto* now = new QPushButton(rx::text("button.runNow"), row);
            now->setObjectName(QStringLiteral("reflexSmallButton"));
            now->setCursor(Qt::PointingHandCursor);
            now->setIcon(QIcon(rx::glyph(rx::Glyph::Play, 12, theme.color(QStringLiteral("text-muted")), devicePixelRatioF())));
            if (r.contains("nextRun"))
                now->setToolTip(rx::text("tooltip.nextRun").arg(DateTimeFormat::instance().messageTimestamp(
                    QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(r.value("nextRun").toDouble())).toLocalTime())));
            connect(now, &QPushButton::clicked, this, [this, id] { if (controller_) controller_->runNow(id); });
            h->addWidget(now);
        }

        auto* last = new QLabel(rx::whenText(static_cast<qint64>(r.value("lastRun").toDouble())), row);
        last->setObjectName(QStringLiteral("reflexRowMeta"));
        last->setFixedWidth(90);
        h->addWidget(last);
        auto* runs = new QLabel(QString::number(r.value("runs7d").toInt()), row);
        runs->setObjectName(QStringLiteral("reflexRowRuns"));
        runs->setFixedWidth(56);
        runs->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        h->addWidget(runs);

        // Its labels let clicks through to the row; the switch keeps its own.
        for (QLabel* l : row->findChildren<QLabel*>()) l->setAttribute(Qt::WA_TransparentForMouseEvents);
        list->addWidget(row);
        listed_.append({ row, name, what, kind });
    }

    filterRows();
}

void ReflexesSection::filterRows() {
    const QString wanted = search_->text().trimmed();
    int shown = 0;

    for (const ListedRow& listed : std::as_const(listed_)) {
        if (!listed.row) continue;

        // By its name or what it does, and only those of the kind the filter shows.
        const bool command = listed.kind == QLatin1String("command"), action = !command && rx::isUsed(listed.kind);
        const bool schedule = listed.kind == QLatin1String("schedule");
        const bool found = wanted.isEmpty() || listed.name.contains(wanted, Qt::CaseInsensitive) || listed.what.contains(wanted, Qt::CaseInsensitive);
        const bool kindShown = !((eventsChip_->isChecked() && (command || action || schedule)) || (commandsChip_->isChecked() && !command)
                                 || (actionsChip_->isChecked() && !action) || (schedulesChip_->isChecked() && !schedule));
        const bool show = found && kindShown;
        if (listed.row->isHidden() == show) listed.row->setVisible(show);
        shown += show;
    }

    empty_->setText(reflexes_.isEmpty() ? rx::text("label.noReflexes") : rx::text("label.noReflexMatches"));
    empty_->setVisible(shown == 0);
}

// --- The editor ---

void ReflexesSection::openReflex(const QString& id) {
    opening_ = id;
    error_->hide();
    emit requestReflex(id);
}

void ReflexesSection::onReflex(const QString& id, const QJsonObject& definition, const QJsonObject& summary) {
    if (id != opening_) return;
    opening_.clear();
    prepareEditor();
    editor_->openReflex(id, definition, summary);
    pages_->setCurrentWidget(editor_);
}

void ReflexesSection::onReflexFailed(const QString& id, const QString& error) {
    if (id != opening_) return;
    opening_.clear();
    onActionFailed(error);
}

void ReflexesSection::onSaved(const QString& id, const QString& ref) {
    // Only the editor's own save: a template's reflexes are saved through the same controller.
    if (ref == QLatin1String("editor") && editor_->busy()) editor_->saved(id);
}

void ReflexesSection::onSaveFailed(const QString& error, const QJsonObject& details, const QString& ref) {
    if (ref == QLatin1String("editor") && editor_->busy()) editor_->saveFailed(rx::saveErrorText(error, details, names()));
}

void ReflexesSection::onEnableRefused(const QString& id, const QString& error, const QJsonObject& details) {
    // The switch back as the server has it; switched on, it would let anyone hand out roles: asked as a save asks.
    emit requestList();
    if (error == QLatin1String("NEEDS_CONFIRM")) {
        synapsys::ui::askToConfirm(this, rx::text("messageBox.everyone.title"), rx::text("messageBox.everyone.body"),
                                   [this, id] { emit requestEnable(id, true, true); });
        return;
    }
    error_->setText(rx::saveErrorText(error, details, names()));
    error_->show();
}

void ReflexesSection::onRemoved(const QString& id) {
    if (editor_->reflexId() == id) showList();
}

void ReflexesSection::onActionFailed(const QString& error) {
    // The switches as the server has them, not as they were clicked.
    error_->setText(rx::saveErrorText(error, {}, names()));
    error_->show();
    emit requestList();
}

void ReflexesSection::showList() {
    pages_->setCurrentWidget(browse_);
    showRows();
}

// --- What they name ---

QVector<QPair<QString, quint64>> ReflexesSection::textChannels(bool chat) const {
    QVector<QPair<QString, quint64>> out;
    if (!channels_) return out;

    // A category's channels shown as their messages, which the user sees.
    const auto take = [&](QStandardItem* item) {
        const auto type = static_cast<synapsys::model::ChannelType>(item->data(ChannelTypeRole).toInt());
        const quint64 id = item->data(PersistentIdRole).toULongLong();
        if (id == 0 || !(chat ? synapsys::model::takesChat(type) : synapsys::model::listsMessages(type))) return;
        if (session_ && !session_->canIn(id, synapsys::model::ViewChannel)) return;
        out.append({ item->text(), id });
    };
    for (int c = 0; c < channels_->rowCount(); ++c) {
        QStandardItem* category = channels_->item(c);
        for (int r = 0; r < category->rowCount(); ++r) take(category->child(r));
    }
    return out;
}

QVector<QPair<QString, quint64>> ReflexesSection::categories() const {
    QVector<QPair<QString, quint64>> out;
    if (!channels_) return out;
    for (int c = 0; c < channels_->rowCount(); ++c) {
        const quint64 id = channels_->item(c)->data(PersistentIdRole).toULongLong();
        if (id != 0) out.append({ channels_->item(c)->text(), id });
    }
    return out;
}

QVector<QPair<QString, quint64>> ReflexesSection::channelsOf(synapsys::model::ChannelType type) const {
    QVector<QPair<QString, quint64>> out;
    if (!channels_) return out;
    for (int c = 0; c < channels_->rowCount(); ++c) {
        QStandardItem* category = channels_->item(c);
        for (int r = 0; r < category->rowCount(); ++r) {
            QStandardItem* item = category->child(r);
            const quint64 id = item->data(PersistentIdRole).toULongLong();
            if (id == 0 || static_cast<synapsys::model::ChannelType>(item->data(ChannelTypeRole).toInt()) != type) continue;
            if (session_ && !session_->canIn(id, synapsys::model::ViewChannel)) continue;
            out.append({ item->text(), id });
        }
    }
    return out;
}

rx::Names ReflexesSection::names() const {
    rx::Names n;
    QPointer<QStandardItemModel> model = channels_;
    // Every channel by id, read from the tree the first time one is asked for:
    // a list of reflexes names hundreds, and the tree holds hundreds.
    auto byId = std::make_shared<QHash<quint64, QString>>();
    auto read = std::make_shared<bool>(false);
    n.channel = [model, byId, read](quint64 id) {
        if (!*read && model) {
            *read = true;
            for (int c = 0; c < model->rowCount(); ++c)
                for (int r = 0; r < model->item(c)->rowCount(); ++r) {
                    const QStandardItem* item = model->item(c)->child(r);
                    byId->insert(item->data(PersistentIdRole).toULongLong(), item->text());
                }
        }
        const auto it = byId->constFind(id);
        return it != byId->constEnd() ? QLatin1Char('#') + *it : rx::text("label.unknownChannel");
    };

    QPointer<synapsys::session::ClientSession> session = session_;
    n.role = [session](quint64 id) {
        if (session)
            if (const auto role = session->role(id)) return role->name;
        return rx::text("label.unknownRole");
    };

    const auto member = memberName_;
    n.member = [member](quint64 id) {
        const QString name = member ? member(id) : QString();
        return name.isEmpty() ? rx::text("label.someone") : name;
    };
    return n;
}
