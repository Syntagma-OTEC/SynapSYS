#include "ListDialogs.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRandomGenerator>
#include <QToolButton>
#include <QVBoxLayout>

namespace lists = synapsys::model::lists;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("ListDialogs", key); }

    QLabel* sectionLabel(const QString& words, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QStringLiteral("createChannelSection"));
        l->setTextFormat(Qt::PlainText);
        return l;
    }

    QToolButton* rowButton(const QString& glyph, const QString& tip, QWidget* parent) {
        auto* b = new QToolButton(parent);
        b->setObjectName(QStringLiteral("formRowButton"));
        b->setText(glyph);
        b->setToolTip(tip);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    }

    /** @return A fresh id for a column or a label, none of @p taken. */
    QString freshId(const QStringList& taken) {
        static const char kAlphabet[] = "abcdefghijklmnopqrstuvwxyz0123456789";
        for (;;) {
            QString id;
            for (int i = 0; i < 8; ++i) id += QLatin1Char(kAlphabet[QRandomGenerator::system()->bounded(36)]);
            if (!taken.contains(id)) return id;
        }
    }

    /** @return A swatch of colour @p index, for the colour pickers. */
    QIcon swatch(int index) {
        QPixmap pm(14, 14);
        pm.fill(Qt::transparent);

        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(lists::colourOf(index)));
        p.drawEllipse(QRectF(1, 1, 12, 12));
        return QIcon(pm);
    }

    QComboBox* colourPicker(int current, QWidget* parent) {
        static const char* names[lists::kColours] = { "label.colourGrey", "label.colourBlue", "label.colourAmber", "label.colourGreen",
                                                      "label.colourRed", "label.colourViolet", "label.colourTeal", "label.colourOrange" };

        auto* combo = new QComboBox(parent);
        for (int i = 0; i < lists::kColours; ++i) combo->addItem(swatch(i), text(names[i]), i);
        combo->setCurrentIndex(std::clamp(current, 0, lists::kColours - 1));
        return combo;
    }
}

// --- An item ---

ListItemDialog::ListItemDialog(const Choices& choices, const Values& start, bool editing, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("listItemDialog"));
    setWindowTitle(editing ? text("dialog.editListItem.title") : text("dialog.newListItem.title"));
    // As tall as what it holds: the pop-up scrolls it whole when the window is shorter.
    setMinimumWidth(520);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    root->addWidget(sectionLabel(text("label.listItemTitle"), this));
    title_ = new QLineEdit(start.title, this);
    title_->setMaxLength(lists::kMaxTitleChars);
    title_->setPlaceholderText(text("placeholder.listItemTitle"));
    root->addWidget(title_);

    root->addWidget(sectionLabel(text("label.listItemBody"), this));
    body_ = new QPlainTextEdit(start.body, this);
    body_->setPlaceholderText(text("placeholder.listItemBody"));
    body_->setMaximumHeight(110);
    root->addWidget(body_);

    // Its fields: where it goes, and what it carries.
    auto* form = new QFormLayout;
    form->setHorizontalSpacing(12);

    column_ = new QComboBox(this);
    for (const auto& [id, name] : choices.columns) column_->addItem(name, id);
    column_->setCurrentIndex(std::max(0, column_->findData(start.column)));
    if (!editing) form->addRow(text("label.listStatus"), column_);
    else column_->hide();

    label_ = new QComboBox(this);
    label_->addItem(text("label.listNoLabel"), QString());
    for (const auto& [id, name] : choices.labels) label_->addItem(name, id);
    label_->setCurrentIndex(std::max(0, label_->findData(start.label)));
    label_->setEnabled(!choices.labels.isEmpty());
    form->addRow(text("label.listLabel"), label_);

    assignee_ = new QComboBox(this);
    assignee_->addItem(text("label.listNobody"), QVariant::fromValue<quint64>(0));
    for (const auto& [id, name] : choices.members) assignee_->addItem(name, QVariant::fromValue<quint64>(id));
    assignee_->setCurrentIndex(std::max(0, assignee_->findData(QVariant::fromValue<quint64>(start.assignee))));
    form->addRow(text("label.listAssignee"), assignee_);

    auto* dueRow = new QHBoxLayout;
    hasDue_ = new QCheckBox(text("label.listHasDue"), this);
    due_ = new QDateEdit(this);
    due_->setCalendarPopup(true);
    due_->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));

    const QDate startDue = QDate::fromString(start.due, Qt::ISODate);
    hasDue_->setChecked(startDue.isValid());
    due_->setDate(startDue.isValid() ? startDue : QDate::currentDate().addDays(7));
    due_->setEnabled(startDue.isValid());

    dueRow->addWidget(hasDue_);
    dueRow->addWidget(due_, 1);
    form->addRow(text("label.listDue"), dueRow);
    root->addLayout(form);

    // Its checklist: each entry, done or not.
    root->addWidget(sectionLabel(text("label.listItemChecklist"), this));
    auto* inner = new QWidget(this);
    inner->setObjectName(QStringLiteral("formBuilderInner"));
    rows_ = new QVBoxLayout(inner);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(6);
    rows_->addStretch(1);
    root->addWidget(inner);

    addRow_ = new QPushButton(text("button.listAddEntry"), this);
    addRow_->setProperty("class", QStringLiteral("link"));
    addRow_->setCursor(Qt::PointingHandCursor);
    // On a line that holds its height: a link's style lets it be squeezed, and a short window scrolls the pop-up instead.
    auto* addHolder = new QWidget(this);
    addHolder->setObjectName(QStringLiteral("formBuilderInner"));
    auto* addLine = new QHBoxLayout(addHolder);
    addLine->setContentsMargins(0, 0, 0, 0);
    addLine->addWidget(addRow_);
    addLine->addStretch(1);
    addRow_->ensurePolished();
    addHolder->setMinimumHeight(addRow_->sizeHint().height());
    root->addWidget(addHolder);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    save_ = buttons->addButton(editing ? text("button.listSaveItem") : text("button.listAddItem"), QDialogButtonBox::AcceptRole);
    save_->setDefault(true);
    root->addWidget(buttons);

    // The entries it has, once the buttons their rows look at are there.
    for (int i = 0; i < start.checklist.size(); ++i) addRow(start.checklist[i], i < start.checks.size() && start.checks[i]);

    connect(addRow_, &QPushButton::clicked, this, [this] {
        addRow(QString(), false);
        checklist_.last()->words->setFocus();
    });

    connect(hasDue_, &QCheckBox::toggled, due_, &QDateEdit::setEnabled);
    connect(title_, &QLineEdit::textChanged, this, &ListItemDialog::refresh);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    refresh();
    title_->setFocus();
}

ListItemDialog::~ListItemDialog() {
    qDeleteAll(checklist_);
}

void ListItemDialog::addRow(const QString& words, bool done) {
    if (checklist_.size() >= lists::kMaxChecklist) return;

    auto* row = new Row;
    row->box = new QWidget(this);
    row->box->setObjectName(QStringLiteral("formChoiceRow"));
    auto* line = new QHBoxLayout(row->box);
    line->setContentsMargins(0, 0, 0, 0);

    row->done = new QCheckBox(row->box);
    row->done->setChecked(done);
    row->words = new QLineEdit(words, row->box);
    row->words->setMaxLength(lists::kMaxChecklistChars);
    row->words->setPlaceholderText(text("placeholder.listEntry"));
    QToolButton* remove = rowButton(QStringLiteral("✕"), text("button.listRemoveEntry"), row->box);

    line->addWidget(row->done);
    line->addWidget(row->words, 1);
    line->addWidget(remove);
    rows_->insertWidget(rows_->count() - 1, row->box);
    checklist_.append(row);

    connect(remove, &QToolButton::clicked, this, [this, row] {
        checklist_.removeAll(row);
        row->box->hide();
        row->box->deleteLater();
        delete row;
        refresh();
    });
    connect(row->words, &QLineEdit::textChanged, this, &ListItemDialog::refresh);
    refresh();
}

void ListItemDialog::refresh() {
    if (!save_ || !addRow_) return;

    addRow_->setEnabled(checklist_.size() < lists::kMaxChecklist);
    save_->setEnabled(!title_->text().simplified().isEmpty());
}

ListItemDialog::Values ListItemDialog::values() const {
    Values v;
    v.title = title_->text().simplified().left(lists::kMaxTitleChars);
    v.body = body_->toPlainText().trimmed().left(lists::kMaxBodyChars);

    for (const Row* r : checklist_) {
        const QString words = r->words->text().simplified();
        if (words.isEmpty()) continue;
        v.checklist << words.left(lists::kMaxChecklistChars);
        v.checks << r->done->isChecked();
    }

    v.column = column_->currentData().toString();
    v.label = label_->currentData().toString();
    v.assignee = assignee_->currentData().toULongLong();
    v.due = hasDue_->isChecked() ? due_->date().toString(Qt::ISODate) : QString();
    return v;
}

// --- Columns and labels ---

ListSettingsDialog::ListSettingsDialog(const lists::SettingsText& current, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("listSettingsDialog"));
    setWindowTitle(text("dialog.listSettings.title"));
    // As tall as what it holds: the pop-up scrolls it whole when the window is shorter.
    setMinimumWidth(520);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    auto section = [&](const QString& heading, const QString& note, QVBoxLayout** rows) {
        root->addWidget(sectionLabel(heading, this));
        auto* hint = new QLabel(note, this);
        hint->setObjectName(QStringLiteral("createChannelWhere"));
        hint->setWordWrap(true);
        root->addWidget(hint);

        auto* inner = new QWidget(this);
        inner->setObjectName(QStringLiteral("formBuilderInner"));
        *rows = new QVBoxLayout(inner);
        (*rows)->setContentsMargins(0, 0, 0, 0);
        (*rows)->setSpacing(6);
        (*rows)->addStretch(1);
        root->addWidget(inner);
    };

    auto addButton = [&](const QString& words) {
        auto* b = new QPushButton(words, this);
        b->setProperty("class", QStringLiteral("link"));
        b->setCursor(Qt::PointingHandCursor);
        // On a line that holds its height: a link's style lets it be squeezed, and a short window scrolls the pop-up instead.
        auto* holder = new QWidget(this);
        holder->setObjectName(QStringLiteral("formBuilderInner"));
        auto* line = new QHBoxLayout(holder);
        line->setContentsMargins(0, 0, 0, 0);
        line->addWidget(b);
        line->addStretch(1);
        b->ensurePolished();
        holder->setMinimumHeight(b->sizeHint().height());
        root->addWidget(holder);
        return b;
    };

    section(text("label.listColumns"), text("label.listColumnsNote"), &columnRows_);
    addColumn_ = addButton(text("button.listAddColumn"));
    section(text("label.listLabels"), text("label.listLabelsNote"), &labelRows_);
    addLabel_ = addButton(text("button.listAddLabel"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    save_ = buttons->addButton(text("button.listSaveSettings"), QDialogButtonBox::AcceptRole);
    save_->setDefault(true);
    root->addWidget(buttons);

    // What it has, once the buttons each row looks at are there.
    for (const auto& c : current.columns) addRow(columns_, columnRows_, c, true);
    for (const auto& l : current.labels) addRow(labels_, labelRows_, l, false);

    auto takenIds = [this] {
        QStringList taken;
        for (const Row* r : std::as_const(columns_)) taken << r->id;
        for (const Row* r : std::as_const(labels_)) taken << r->id;
        return taken;
    };

    connect(addColumn_, &QPushButton::clicked, this, [this, takenIds] {
        addRow(columns_, columnRows_, { freshId(takenIds()), QString(), int(columns_.size()) % lists::kColours }, true);
        columns_.last()->name->setFocus();
    });
    connect(addLabel_, &QPushButton::clicked, this, [this, takenIds] {
        addRow(labels_, labelRows_, { freshId(takenIds()), QString(), int(labels_.size() + 1) % lists::kColours }, false);
        labels_.last()->name->setFocus();
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    refresh();
}

ListSettingsDialog::~ListSettingsDialog() {
    qDeleteAll(columns_);
    qDeleteAll(labels_);
}

ListSettingsDialog::Row* ListSettingsDialog::addRow(QVector<Row*>& rows, QVBoxLayout* into, const lists::SettingsText::Entry& entry,
                                                    bool movable) {
    auto* row = new Row;
    row->id = entry.id;
    row->box = new QWidget(this);
    row->box->setObjectName(QStringLiteral("formChoiceRow"));
    auto* line = new QHBoxLayout(row->box);
    line->setContentsMargins(0, 0, 0, 0);

    row->name = new QLineEdit(entry.name, row->box);
    row->name->setMaxLength(lists::kMaxNameChars);
    row->name->setPlaceholderText(movable ? text("placeholder.listColumnName") : text("placeholder.listLabelName"));
    row->colour = colourPicker(entry.colour, row->box);

    line->addWidget(row->name, 1);
    line->addWidget(row->colour);
    if (movable) {
        QToolButton* up = rowButton(QStringLiteral("↑"), text("button.listMoveUp"), row->box);
        QToolButton* down = rowButton(QStringLiteral("↓"), text("button.listMoveDown"), row->box);
        line->addWidget(up);
        line->addWidget(down);
        connect(up, &QToolButton::clicked, this, [this, row] { move(row, -1); });
        connect(down, &QToolButton::clicked, this, [this, row] { move(row, 1); });
    }

    QToolButton* remove = rowButton(QStringLiteral("✕"), text("button.listRemove"), row->box);
    line->addWidget(remove);
    into->insertWidget(into->count() - 1, row->box);
    rows.append(row);

    connect(remove, &QToolButton::clicked, this, [this, row, &rows] {
        rows.removeAll(row);
        row->box->hide();
        row->box->deleteLater();
        delete row;
        refresh();
    });
    connect(row->name, &QLineEdit::textChanged, this, &ListSettingsDialog::refresh);
    refresh();
    return row;
}

void ListSettingsDialog::move(Row* row, int by) {
    const int from = int(columns_.indexOf(row));
    const int to = from + by;
    if (from < 0 || to < 0 || to >= columns_.size()) return;

    columns_.move(from, to);
    columnRows_->removeWidget(row->box);
    columnRows_->insertWidget(to, row->box);
}

void ListSettingsDialog::refresh() {
    if (!save_ || !addColumn_ || !addLabel_) return;

    addColumn_->setEnabled(columns_.size() < lists::kMaxColumns);
    addLabel_->setEnabled(labels_.size() < lists::kMaxLabels);

    // A column at least, and each named, every name once in its kind.
    auto named = [](const QVector<Row*>& rows) {
        QSet<QString> seen;
        for (const Row* r : rows) {
            const QString name = r->name->text().simplified().toCaseFolded();
            if (name.isEmpty() || seen.contains(name)) return false;
            seen.insert(name);
        }
        return true;
    };

    save_->setEnabled(!columns_.isEmpty() && named(columns_) && named(labels_));
}

lists::SettingsText ListSettingsDialog::settings() const {
    lists::SettingsText s;
    for (const Row* r : columns_)
        s.columns.append({ r->id, r->name->text().simplified().left(lists::kMaxNameChars), r->colour->currentData().toInt() });
    for (const Row* r : labels_)
        s.labels.append({ r->id, r->name->text().simplified().left(lists::kMaxNameChars), r->colour->currentData().toInt() });
    return s;
}
