#include "ReflexesSection.h"

#include "NewReflexDialog.h"
#include "ReflexEditor.h"
#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/pages/Overlay.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QStyle>
#include <QVBoxLayout>

#include <functional>

namespace rx = synapsys::ui::reflexes;

namespace {
    /** @brief One line of text, cut short with an ellipsis where it does not fit. */
    class ElidedLabel : public QLabel {
    public:
        using QLabel::QLabel;

        void setFullText(const QString& text) {
            full_ = text;
            setToolTip(QString());
            update();
        }

        QSize minimumSizeHint() const override { return { 0, QLabel::minimumSizeHint().height() }; }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            const QString shown = fontMetrics().elidedText(full_, Qt::ElideRight, contentsRect().width());
            style()->drawItemText(&p, contentsRect(), Qt::AlignLeft | Qt::AlignVCenter, palette(), isEnabled(), shown, foregroundRole());
        }

    private:
        QString full_;
    };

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

    QLabel* note(const QString& text, QWidget* parent) {
        auto* l = new QLabel(text, parent);
        l->setObjectName(QStringLiteral("memberNote"));
        l->setWordWrap(true);
        return l;
    }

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
    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("reflexPages"));
    v->addWidget(pages_);

    listPage_ = buildList();
    pages_->addWidget(listPage_);

    editor_ = new ReflexEditor(session_, pages_);
    pages_->addWidget(editor_);

    connect(editor_, &ReflexEditor::backRequested, this, &ReflexesSection::showList);
    connect(editor_, &ReflexEditor::saveRequested, this, &ReflexesSection::requestSave);
    connect(editor_, &ReflexEditor::deleteRequested, this, &ReflexesSection::requestRemove);
}

void ReflexesSection::setMemberNames(std::function<QString(quint64)> nameOf) {
    memberName_ = std::move(nameOf);
}

bool ReflexesSection::hasUnsavedChanges() const {
    return pages_->currentWidget() == editor_ && editor_->dirty();
}

QWidget* ReflexesSection::buildList() {
    auto* page = new QWidget(pages_);
    page->setObjectName(QStringLiteral("reflexListPage"));
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(12);

    // What they are, and the two things done from here.
    auto* top = new QHBoxLayout;
    top->setSpacing(12);
    top->addWidget(note(rx::text("label.sectionIntro"), page), 1);

    const auto& theme = synapsys::theme::ThemeColors::instance();
    pauseAll_ = new QPushButton(page);
    pauseAll_->setObjectName(QStringLiteral("reflexPauseAll"));
    pauseAll_->setCursor(Qt::PointingHandCursor);
    pauseAll_->setIcon(QIcon(rx::glyph(rx::Glyph::Pause, 14, theme.color(QStringLiteral("danger")), devicePixelRatioF())));
    connect(pauseAll_, &QPushButton::clicked, this, [this] { emit requestPauseAll(!pausedAll_); });
    top->addWidget(pauseAll_, 0, Qt::AlignTop);

    auto* create = new QPushButton(rx::text("button.newReflex"), page);
    create->setProperty("class", "primary");
    create->setCursor(Qt::PointingHandCursor);
    create->setIcon(QIcon(rx::glyph(rx::Glyph::Plus, 14, theme.color(QStringLiteral("selected-text")), devicePixelRatioF())));
    connect(create, &QPushButton::clicked, this, [this] {
        auto* dialog = new NewReflexDialog;
        connect(dialog, &QDialog::accepted, this, [this, dialog] {
            editor_->setChannels(textChannels(), textChannels(true));
            editor_->setNames(names());
            editor_->openNew(dialog->chosen());
            pages_->setCurrentWidget(editor_);
        });
        synapsys::ui::Overlay::open(dialog, this);
    });
    top->addWidget(create, 0, Qt::AlignTop);
    v->addLayout(top);

    pausedBanner_ = new QLabel(rx::text("label.pausedAllBanner"), page);
    pausedBanner_->setObjectName(QStringLiteral("reflexPausedBanner"));
    pausedBanner_->setWordWrap(true);
    pausedBanner_->hide();
    v->addWidget(pausedBanner_);

    error_ = new QLabel(page);
    error_->setObjectName(QStringLiteral("reflexError"));
    error_->setTextFormat(Qt::PlainText);
    error_->setWordWrap(true);
    error_->hide();
    v->addWidget(error_);

    // The list beside the notes on how reflexes act.
    auto* body = new QHBoxLayout;
    body->setSpacing(12);
    auto* left = new QVBoxLayout;
    left->setSpacing(8);

    auto* filters = new QHBoxLayout;
    filters->setSpacing(6);
    for (QPushButton** b : { &allChip_, &eventsChip_, &commandsChip_, &actionsChip_ }) {
        *b = new QPushButton(page);
        (*b)->setProperty("class", "chip");
        (*b)->setCheckable(true);
        (*b)->setAutoExclusive(true);
        (*b)->setCursor(Qt::PointingHandCursor);
        connect(*b, &QPushButton::clicked, this, &ReflexesSection::showRows);
        filters->addWidget(*b);
    }
    allChip_->setChecked(true);
    filters->addStretch(1);
    search_ = new QLineEdit(page);
    search_->setObjectName(QStringLiteral("reflexSearch"));
    search_->setPlaceholderText(rx::text("placeholder.findReflex"));
    search_->setAccessibleName(rx::text("placeholder.findReflex"));
    search_->setClearButtonEnabled(true);
    search_->setFixedWidth(220);
    connect(search_, &QLineEdit::textChanged, this, &ReflexesSection::showRows);
    filters->addWidget(search_);
    left->addLayout(filters);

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
    left->addWidget(table);

    count_ = new QLabel(page);
    count_->setObjectName(QStringLiteral("reflexHint"));
    left->addWidget(count_);
    left->addStretch(1);
    body->addLayout(left, 1);

    // How they act: what anyone making one should know first.
    auto* notes = new QFrame(page);
    notes->setObjectName(QStringLiteral("reflexNotes"));
    notes->setFixedWidth(240);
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
    body->addWidget(notes, 0, Qt::AlignTop);
    v->addLayout(body, 1);

    onList({}, false, limit_);
    return page;
}

// --- The list ---

void ReflexesSection::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    emit requestList();
}

void ReflexesSection::onList(const QJsonArray& reflexes, bool pausedAll, int limit) {
    reflexes_ = reflexes;
    pausedAll_ = pausedAll;
    limit_ = limit > 0 ? limit : 50;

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

    const rx::Names named = names();
    const QString wanted = search_->text().trimmed();
    const auto& theme = synapsys::theme::ThemeColors::instance();
    int shown = 0;

    for (const QJsonValue& v : reflexes_) {
        const QJsonObject r = v.toObject();
        const QString id = r.value("id").toString();
        const QString name = r.value("name").toString().isEmpty() ? rx::text("label.unnamedReflex") : r.value("name").toString();
        const QString what = rx::summaryLine(r, named);
        if (!wanted.isEmpty() && !name.contains(wanted, Qt::CaseInsensitive) && !what.contains(wanted, Qt::CaseInsensitive)) continue;

        // Only those of the kind the filter shows.
        const QString kind = r.value("trigger").toObject().value("kind").toString();
        const bool command = kind == QLatin1String("command"), action = !command && rx::isUsed(kind);
        if ((eventsChip_->isChecked() && (command || action)) || (commandsChip_->isChecked() && !command)
            || (actionsChip_->isChecked() && !action))
            continue;
        ++shown;

        auto* row = new ReflexRow([this, id] { openReflex(id); }, rows_);
        const QString pause = rx::pauseText(r, named);
        row->setProperty("tone", !pause.isEmpty() && !rx::pauseEndsByItself(r) ? QStringLiteral("stopped") : QString());
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(12, 8, 12, 8);
        h->setSpacing(12);

        auto* toggle = new ToggleSwitch(row);
        toggle->setChecked(r.value("enabled").toBool());
        toggle->setAccessibleName(rx::text("tooltip.switchReflex").arg(name));
        toggle->setToolTip(rx::text("tooltip.switchReflex").arg(name));
        connect(toggle, &ToggleSwitch::clicked, this, [this, id](bool on) { emit requestEnable(id, on); });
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
        summary->setToolTip(what);
        middle->addWidget(summary);
        h->addLayout(middle, 1);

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
    editor_->setChannels(textChannels(), textChannels(true));
    editor_->setNames(names());
    editor_->openReflex(id, definition, summary);
    pages_->setCurrentWidget(editor_);
}

void ReflexesSection::onReflexFailed(const QString& id, const QString& error) {
    if (id != opening_) return;
    opening_.clear();
    onActionFailed(error);
}

void ReflexesSection::onSaved(const QString& id) {
    editor_->saved(id);
}

void ReflexesSection::onSaveFailed(const QString& error, const QJsonObject& details) {
    editor_->saveFailed(rx::saveErrorText(error, details, names()));
}

void ReflexesSection::onRemoved(const QString& id) {
    if (editor_->reflexId() == id) showList();
}

void ReflexesSection::onActionFailed(const QString& error) {
    error_->setText(rx::saveErrorText(error, {}, names()));
    error_->show();
}

void ReflexesSection::showList() {
    pages_->setCurrentWidget(listPage_);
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

rx::Names ReflexesSection::names() const {
    rx::Names n;
    QPointer<QStandardItemModel> model = channels_;
    n.channel = [model](quint64 id) {
        if (model)
            for (int c = 0; c < model->rowCount(); ++c)
                for (int r = 0; r < model->item(c)->rowCount(); ++r)
                    if (model->item(c)->child(r)->data(PersistentIdRole).toULongLong() == id)
                        return QLatin1Char('#') + model->item(c)->child(r)->text();
        return rx::text("label.unknownChannel");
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
