#include "CardDialogs.h"
#include "src/theme/Typography.h"

#include "src/ui/PlainText.h"
#include "src/theme/ThemeColors.h"
#include "src/utils/AvatarCache.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QLocale>
#include <QSet>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QDoubleValidator>
#include <QFile>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QPainter>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>

namespace c = synapsys::model::cards;

namespace {
    /** @brief A section's heading, muted, as the channel dialog has them. */
    QLabel* sectionLabel(const QString& text, QWidget* parent) {
        auto* l = new QLabel(text, parent);
        l->setObjectName(QStringLiteral("createChannelSection"));
        l->setTextFormat(Qt::PlainText);
        return l;
    }

    /** @brief A small cross that takes a row away. */
    QToolButton* removeButton(QWidget* parent) {
        auto* b = new QToolButton(parent);
        b->setText(QStringLiteral("✕"));
        b->setAutoRaise(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setToolTip(QCoreApplication::translate("CardDialogs", "tooltip.remove"));
        return b;
    }

    /** @brief Keeps a plain text field to a number of characters, cutting what is pasted past it. */
    void limitPlainText(QPlainTextEdit* edit, int max) {
        QObject::connect(edit, &QPlainTextEdit::textChanged, edit, [edit, max] {
            const QString text = edit->toPlainText();
            if (text.size() <= max) return;

            const QSignalBlocker hold(edit);
            edit->setPlainText(text.left(max));
            edit->moveCursor(QTextCursor::End);
        });
    }

    QString text(const char* key) { return QCoreApplication::translate("CardDialogs", key); }

    /** @brief What a question type is called in the builder. */
    QString typeName(c::QuestionType t) {
        switch (t) {
            case c::QuestionType::Short:     return text("type.short");
            case c::QuestionType::Paragraph: return text("type.paragraph");
            case c::QuestionType::One:       return text("type.one");
            case c::QuestionType::Several:   return text("type.several");
            case c::QuestionType::Number:    return text("type.number");
            case c::QuestionType::Date:      return text("type.date");
            case c::QuestionType::Scale:     return text("type.scale");
        }
        return {};
    }

    const QVector<c::QuestionType>& allTypes() {
        static const QVector<c::QuestionType> all{ c::QuestionType::Short, c::QuestionType::Paragraph, c::QuestionType::One,
                                                   c::QuestionType::Several, c::QuestionType::Number, c::QuestionType::Date,
                                                   c::QuestionType::Scale };
        return all;
    }

    /** @brief The date field's value meaning "no answer". */
    const QDate kNoDate(1900, 1, 1);
}

QComboBox* makeClosingCombo(QWidget* parent) {
    auto* box = new QComboBox(parent);
    const QStringList names{ text("closes.never"), text("closes.hour"), text("closes.day"), text("closes.threeDays"), text("closes.week") };

    for (int i = 0; i < c::closingChoices().size() && i < names.size(); ++i)
        box->addItem(names[i], QVariant::fromValue<qlonglong>(c::closingChoices()[i]));

    box->setCurrentIndex(2);
    return box;
}

// --- PollDialog ---------------------------------------------------------------------

PollDialog::PollDialog(QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("pollDialog"));
    setWindowTitle(text("dialog.poll.title"));
    setMinimumWidth(480);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    root->addWidget(sectionLabel(text("label.pollQuestion"), this));
    question_ = new QLineEdit(this);
    question_->setMaxLength(c::kMaxQuestionChars);
    question_->setPlaceholderText(text("placeholder.pollQuestion"));
    root->addWidget(question_);

    root->addSpacing(4);
    root->addWidget(sectionLabel(text("label.pollOptions"), this));
    optionRows_ = new QVBoxLayout;
    optionRows_->setSpacing(6);
    root->addLayout(optionRows_);

    add_ = new QPushButton(text("button.addOption"), this);
    add_->setProperty("class", QStringLiteral("link"));
    add_->setCursor(Qt::PointingHandCursor);
    connect(add_, &QPushButton::clicked, this, [this] { addOption(); options_.last()->setFocus(); });
    root->addWidget(add_, 0, Qt::AlignLeft);

    addOption();
    addOption();

    root->addSpacing(4);
    multiple_ = new QCheckBox(text("label.pollMultiple"), this);
    showVoters_ = new QCheckBox(text("label.pollShowVoters"), this);
    root->addWidget(multiple_);
    root->addWidget(showVoters_);

    auto* closesRow = new QHBoxLayout;
    closesRow->addWidget(sectionLabel(text("label.closes"), this));
    closes_ = makeClosingCombo(this);
    closesRow->addWidget(closes_, 1);
    root->addLayout(closesRow);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    post_ = buttons->addButton(text("button.postPoll"), QDialogButtonBox::AcceptRole);
    post_->setDefault(true);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(question_, &QLineEdit::textChanged, this, &PollDialog::refresh);
    root->addSpacing(6);
    root->addWidget(buttons);

    refresh();
    question_->setFocus();
}

void PollDialog::addOption(const QString& value) {
    if (options_.size() >= c::kMaxPollOptions) return;

    auto* row = new QWidget(this);
    row->setObjectName(QStringLiteral("formChoiceRow"));
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);

    auto* field = new QLineEdit(value, row);
    field->setMaxLength(c::kMaxOptionChars);
    field->setPlaceholderText(text("placeholder.pollOption").arg(options_.size() + 1));

    auto* remove = removeButton(row);
    line->addWidget(field, 1);
    line->addWidget(remove);

    optionRows_->addWidget(row);
    options_.append(field);

    connect(field, &QLineEdit::textChanged, this, &PollDialog::refresh);
    connect(remove, &QToolButton::clicked, this, [this, row, field] {
        if (options_.size() <= c::kMinPollOptions) return;
        options_.removeAll(field);
        row->deleteLater();
        refresh();
    });

    refresh();
}

void PollDialog::refresh() {
    if (!post_) return;

    post_->setEnabled(!question_->text().trimmed().isEmpty() && words().options.size() >= c::kMinPollOptions);
    add_->setVisible(options_.size() < c::kMaxPollOptions);

    for (QLineEdit* f : std::as_const(options_))
        if (auto* cross = f->parentWidget()->findChild<QToolButton*>()) cross->setVisible(options_.size() > c::kMinPollOptions);
}

c::PollText PollDialog::words() const {
    c::PollText t;
    t.question = question_->text().simplified().left(c::kMaxQuestionChars);

    for (QLineEdit* f : options_) {
        const QString o = f->text().simplified().left(c::kMaxOptionChars);
        if (!o.isEmpty()) t.options.append(o);
    }
    return t;
}

c::PollSpec PollDialog::spec() const {
    c::PollSpec s;
    s.options = static_cast<int>(words().options.size());
    s.multiple = multiple_->isChecked();
    s.showVoters = showVoters_->isChecked();
    return s;
}

qint64 PollDialog::closesIn() const {
    return closes_->currentData().toLongLong();
}

// --- FormBuilderDialog --------------------------------------------------------------

c::QuestionType FormBuilderDialog::QuestionEditor::currentType() const {
    return static_cast<c::QuestionType>(type->currentData().toInt());
}

QStringList FormBuilderDialog::QuestionEditor::filledChoices() const {
    QStringList out;
    for (QLineEdit* f : choices) {
        const QString t = f->text().simplified().left(c::kMaxOptionChars);
        if (!t.isEmpty()) out.append(t);
    }
    return out;
}

FormBuilderDialog::FormBuilderDialog(QWidget* parent) : QDialog(parent) {
    build(false);
    addQuestion();
    refresh();
    title_->setFocus();
}

FormBuilderDialog::FormBuilderDialog(const c::FormText& words, const c::FormSpec& spec, QWidget* parent) : QDialog(parent) {
    build(true);

    // The questions as they were, or one to begin with.
    for (int i = 0; i < spec.questions.size() && i < words.questions.size(); ++i) {
        Preset p;
        p.label = words.questions[i].label;
        p.type = spec.questions[i].type;
        p.required = spec.questions[i].required;
        p.choices = words.questions[i].choices;
        addQuestion(&p);
    }

    if (questions_.isEmpty()) addQuestion();
    refresh();
    questions_.first()->label->setFocus();
}

void FormBuilderDialog::build(bool questionsOnly) {
    questionsOnly_ = questionsOnly;
    setObjectName(QStringLiteral("formBuilderDialog"));
    setWindowTitle(questionsOnly ? text("dialog.eventQuestions.title") : text("dialog.form.title"));
    setMinimumSize(560, 560);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    root->addWidget(sectionLabel(text("label.formTitle"), this));
    title_ = new QLineEdit(this);
    title_->setMaxLength(c::kMaxTitleChars);
    title_->setPlaceholderText(text("placeholder.formTitle"));
    root->addWidget(title_);

    root->addWidget(sectionLabel(text("label.formDescription"), this));
    description_ = new QPlainTextEdit(this);
    description_->setPlaceholderText(text("placeholder.formDescription"));
    description_->setFixedHeight(64);
    limitPlainText(description_, c::kMaxDescriptionChars);
    root->addWidget(description_);

    root->addWidget(sectionLabel(text("label.formQuestions"), this));
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("formBuilderQuestions"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("formBuilderInner"));

    questionRows_ = new QVBoxLayout(inner);
    questionRows_->setContentsMargins(0, 0, 4, 0);
    questionRows_->setSpacing(10);
    questionRows_->addStretch(1);

    scroll->setWidget(inner);
    root->addWidget(scroll, 1);

    add_ = new QPushButton(text("button.addQuestion"), this);
    add_->setProperty("class", QStringLiteral("link"));
    add_->setCursor(Qt::PointingHandCursor);

    connect(add_, &QPushButton::clicked, this, [this, scroll] {
        addQuestion();
        questions_.last()->label->setFocus();
        QMetaObject::invokeMethod(scroll, [scroll] { scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum()); },
                                  Qt::QueuedConnection);
    });
    root->addWidget(add_, 0, Qt::AlignLeft);

    auto* closesRow = new QHBoxLayout;
    closesRow->addWidget(sectionLabel(text("label.closes"), this));
    closes_ = makeClosingCombo(this);
    closes_->setCurrentIndex(0);
    closesRow->addWidget(closes_, 1);
    root->addLayout(closesRow);

    tooLong_ = new QLabel(text("label.formTooLong"), this);
    tooLong_->setObjectName(QStringLiteral("formBuilderTooLong"));
    tooLong_->setWordWrap(true);
    tooLong_->hide();
    root->addWidget(tooLong_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    post_ = buttons->addButton(text("button.postForm"), QDialogButtonBox::AcceptRole);
    post_->setDefault(true);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(title_, &QLineEdit::textChanged, this, &FormBuilderDialog::refresh);
    connect(description_, &QPlainTextEdit::textChanged, this, &FormBuilderDialog::refresh);

    root->addWidget(buttons);

    // Asked of whoever comes to an event: what the questions are, and nothing else.
    if (questionsOnly) {
        for (QWidget* w : std::initializer_list<QWidget*>{ title_, description_, closes_ }) w->hide();
        for (QLabel* l : findChildren<QLabel*>(QStringLiteral("createChannelSection")))
            if (l->text() != text("label.formQuestions")) l->hide();
        post_->setText(text("button.eventQuestionsDone"));
    }
}

FormBuilderDialog::~FormBuilderDialog() {
    qDeleteAll(questions_);
}

void FormBuilderDialog::addQuestion(const Preset* preset) {
    if (questions_.size() >= c::kMaxFormQuestions) return;

    auto* q = new QuestionEditor;
    q->box = new QFrame(this);
    q->box->setObjectName(QStringLiteral("formQuestionEditor"));

    auto* column = new QVBoxLayout(q->box);
    column->setContentsMargins(10, 8, 10, 8);
    column->setSpacing(6);

    auto* top = new QHBoxLayout;
    q->label = new QLineEdit(q->box);
    q->label->setMaxLength(c::kMaxQuestionChars);
    q->label->setPlaceholderText(text("placeholder.formQuestion"));

    q->type = new QComboBox(q->box);
    for (c::QuestionType t : allTypes()) q->type->addItem(typeName(t), static_cast<int>(t));

    auto* remove = removeButton(q->box);
    top->addWidget(q->label, 1);
    top->addWidget(q->type);
    top->addWidget(remove);
    column->addLayout(top);

    q->choicesBox = new QWidget(q->box);
    q->choicesBox->setObjectName(QStringLiteral("formChoices"));
    auto* choicesColumn = new QVBoxLayout(q->choicesBox);
    choicesColumn->setContentsMargins(12, 0, 0, 0);

    q->choiceRows = new QVBoxLayout;
    q->choiceRows->setSpacing(4);
    choicesColumn->addLayout(q->choiceRows);

    q->addChoice = new QPushButton(text("button.addChoice"), q->choicesBox);
    q->addChoice->setProperty("class", QStringLiteral("link"));
    q->addChoice->setCursor(Qt::PointingHandCursor);
    choicesColumn->addWidget(q->addChoice, 0, Qt::AlignLeft);
    column->addWidget(q->choicesBox);

    q->required = new QCheckBox(text("label.required"), q->box);
    column->addWidget(q->required);

    auto addChoice = [this, q](const QString& value) {
        if (q->choices.size() >= c::kMaxChoices) return;

        auto* row = new QWidget(q->choicesBox);
        row->setObjectName(QStringLiteral("formChoiceRow"));
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);

        auto* field = new QLineEdit(value, row);
        field->setMaxLength(c::kMaxOptionChars);
        field->setPlaceholderText(text("placeholder.formChoice").arg(q->choices.size() + 1));

        auto* cross = removeButton(row);
        line->addWidget(field, 1);
        line->addWidget(cross);

        q->choiceRows->addWidget(row);
        q->choices.append(field);

        connect(field, &QLineEdit::textChanged, this, &FormBuilderDialog::refresh);
        connect(cross, &QToolButton::clicked, this, [this, q, row, field] {
            if (q->choices.size() <= c::kMinChoices) return;
            q->choices.removeAll(field);
            row->deleteLater();
            refresh();
        });

        refresh();
    };

    connect(q->addChoice, &QPushButton::clicked, this, [addChoice] { addChoice(QString()); });
    addChoice(preset ? preset->choices.value(0) : QString());
    addChoice(preset ? preset->choices.value(1) : QString());

    if (preset) {
        q->label->setText(preset->label);
        q->type->setCurrentIndex(std::max(0, q->type->findData(static_cast<int>(preset->type))));
        q->required->setChecked(preset->required);
        for (int i = 2; i < preset->choices.size(); ++i) addChoice(preset->choices[i]);
    }

    connect(q->type, &QComboBox::currentIndexChanged, this, &FormBuilderDialog::refresh);
    connect(q->label, &QLineEdit::textChanged, this, &FormBuilderDialog::refresh);
    connect(remove, &QToolButton::clicked, this, [this, q] {
        if (questions_.size() <= 1) return;
        questions_.removeAll(q);
        q->box->deleteLater();
        delete q;
        refresh();
    });

    // Before the stretch that keeps them at the top.
    questionRows_->insertWidget(questionRows_->count() - 1, q->box);
    questions_.append(q);
    refresh();
}

void FormBuilderDialog::refresh() {
    if (!post_) return;

    bool complete = (questionsOnly_ || !title_->text().trimmed().isEmpty()) && !questions_.isEmpty();

    for (QuestionEditor* q : std::as_const(questions_)) {
        const bool choices = c::hasChoices(q->currentType());
        q->choicesBox->setVisible(choices);
        q->addChoice->setVisible(q->choices.size() < c::kMaxChoices);
        for (QLineEdit* f : std::as_const(q->choices))
            if (auto* cross = f->parentWidget()->findChild<QToolButton*>()) cross->setVisible(q->choices.size() > c::kMinChoices);

        if (auto* cross = q->box->findChild<QToolButton*>(QString(), Qt::FindDirectChildrenOnly))
            cross->setVisible(questions_.size() > 1);
        complete = complete && !q->label->text().trimmed().isEmpty() && (!choices || q->filledChoices().size() >= c::kMinChoices);
    }

    add_->setVisible(questions_.size() < c::kMaxFormQuestions);

    // Sealed, the words take as many characters as they have, and two more: a message's worth at most.
    const int size = static_cast<int>(QString::fromUtf8(QJsonDocument(words().toJson()).toJson(QJsonDocument::Compact)).size()) + 2;
    const bool fits = size <= 8192;
    tooLong_->setVisible(!fits);
    post_->setEnabled(complete && fits);
}

c::FormText FormBuilderDialog::words() const {
    c::FormText t;
    t.title = title_->text().simplified().left(c::kMaxTitleChars);
    t.description = description_->toPlainText().trimmed().left(c::kMaxDescriptionChars);

    for (const QuestionEditor* q : questions_) {
        c::FormText::Item item;
        item.label = q->label->text().simplified().left(c::kMaxQuestionChars);
        if (c::hasChoices(q->currentType())) item.choices = q->filledChoices();
        t.questions.append(item);
    }
    return t;
}

c::FormSpec FormBuilderDialog::spec() const {
    c::FormSpec s;
    for (const QuestionEditor* q : questions_) {
        c::Question question;
        question.type = q->currentType();
        question.required = q->required->isChecked();
        if (c::hasChoices(question.type)) question.choices = static_cast<int>(q->filledChoices().size());
        s.questions.append(question);
    }
    return s;
}

qint64 FormBuilderDialog::closesIn() const {
    return closes_->currentData().toLongLong();
}

// --- FormFillDialog -------------------------------------------------------------------

std::optional<QJsonObject> FormFillDialog::Field::answer(int q) const {
    switch (type) {
        case c::QuestionType::Short: {
            const QString t = line->text().trimmed();
            if (t.isEmpty()) return std::nullopt;
            return QJsonObject{ {"q", q}, {"text", t.left(c::kMaxShortAnswerChars)} };
        }

        case c::QuestionType::Paragraph: {
            const QString t = para->toPlainText().trimmed();
            if (t.isEmpty()) return std::nullopt;
            return QJsonObject{ {"q", q}, {"text", t.left(c::kMaxParagraphChars)} };
        }

        case c::QuestionType::One:
        case c::QuestionType::Several: {
            QJsonArray picks;
            for (QAbstractButton* b : group->buttons()) if (b->isChecked()) picks.append(group->id(b));
            if (picks.isEmpty()) return std::nullopt;
            return QJsonObject{ {"q", q}, {"picks", picks} };
        }

        case c::QuestionType::Number: {
            bool ok = false;
            const double n = QLocale().toDouble(line->text().trimmed(), &ok);
            if (!ok || !std::isfinite(n) || std::fabs(n) > c::kMaxNumber) return std::nullopt;
            return QJsonObject{ {"q", q}, {"number", n} };
        }

        case c::QuestionType::Date:
            if (date->date() == kNoDate) return std::nullopt;
            return QJsonObject{ {"q", q}, {"date", date->date().toString(Qt::ISODate)} };

        case c::QuestionType::Scale:
            if (group->checkedId() < c::kScaleMin) return std::nullopt;
            return QJsonObject{ {"q", q}, {"scale", group->checkedId()} };
    }
    return std::nullopt;
}

FormFillDialog::FormFillDialog(const c::FormText& words, const c::FormSpec& spec, const QJsonArray& given, QWidget* parent)
    : QDialog(parent), spec_(spec) {
    setObjectName(QStringLiteral("formFillDialog"));
    setWindowTitle(words.title.isEmpty() ? text("dialog.fill.title") : words.title);
    setMinimumSize(520, 420);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    if (!words.description.isEmpty()) {
        auto* about = new QLabel(words.description, this);
        about->setTextFormat(Qt::PlainText);
        about->setWordWrap(true);
        about->setObjectName(QStringLiteral("createChannelWhere"));
        root->addWidget(about);
    }

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("formBuilderInner"));

    auto* column = new QVBoxLayout(inner);
    column->setContentsMargins(0, 0, 4, 0);
    column->setSpacing(12);

    // What was given before, by question.
    QHash<int, QJsonObject> before;
    for (const QJsonValue& v : given) before.insert(v.toObject()["q"].toInt(-1), v.toObject());

    for (int i = 0; i < spec_.questions.size(); ++i) {
        const c::Question& q = spec_.questions[i];
        const c::FormText::Item item = i < words.questions.size() ? words.questions[i] : c::FormText::Item{};

        auto* f = new Field;
        f->type = q.type;

        const QString label = (item.label.isEmpty() ? text("label.questionNumber").arg(i + 1) : item.label)
                            + (q.required ? QStringLiteral(" *") : QString());

        f->label = new QLabel(label, inner);
        f->label->setTextFormat(Qt::PlainText);
        f->label->setWordWrap(true);
        f->label->setObjectName(QStringLiteral("createChannelSection"));
        column->addWidget(f->label);

        const QJsonObject was = before.value(i);

        switch (q.type) {
            case c::QuestionType::Short:
                f->line = new QLineEdit(was["text"].toString().left(c::kMaxShortAnswerChars), inner);
                f->line->setMaxLength(c::kMaxShortAnswerChars);
                column->addWidget(f->line);
                break;

            case c::QuestionType::Paragraph:
                f->para = new QPlainTextEdit(was["text"].toString().left(c::kMaxParagraphChars), inner);
                f->para->setFixedHeight(96);
                limitPlainText(f->para, c::kMaxParagraphChars);
                column->addWidget(f->para);
                break;

            case c::QuestionType::One:
            case c::QuestionType::Several: {
                f->group = new QButtonGroup(inner);
                f->group->setExclusive(q.type == c::QuestionType::One);

                QSet<int> picked;
                for (const QJsonValue& p : was["picks"].toArray()) picked.insert(p.toInt(-1));

                for (int k = 0; k < q.choices; ++k) {
                    const QString choice = k < item.choices.size() && !item.choices[k].isEmpty()
                                         ? item.choices[k] : text("label.choiceNumber").arg(k + 1);
                    QAbstractButton* b = q.type == c::QuestionType::One ? static_cast<QAbstractButton*>(new QRadioButton(inner))
                                                                         : static_cast<QAbstractButton*>(new QCheckBox(inner));
                    b->setText(synapsys::ui::literalMnemonic(choice));
                    b->setChecked(picked.contains(k));
                    f->group->addButton(b, k);
                    column->addWidget(b);
                }

                // One answer that is not required can be taken back.
                if (q.type == c::QuestionType::One && !q.required) {
                    auto* clear = new QPushButton(text("button.clearChoice"), inner);
                    clear->setProperty("class", QStringLiteral("link"));
                    clear->setCursor(Qt::PointingHandCursor);
                    QButtonGroup* group = f->group;

                    connect(clear, &QPushButton::clicked, this, [group] {
                        group->setExclusive(false);
                        for (QAbstractButton* b : group->buttons()) b->setChecked(false);
                        group->setExclusive(true);
                    });
                    column->addWidget(clear, 0, Qt::AlignLeft);
                }
                break;
            }

            case c::QuestionType::Number: {
                f->line = new QLineEdit(inner);
                auto* validator = new QDoubleValidator(-c::kMaxNumber, c::kMaxNumber, 6, f->line);
                validator->setNotation(QDoubleValidator::StandardNotation);
                f->line->setValidator(validator);

                if (was["number"].isDouble()) f->line->setText(QLocale().toString(was["number"].toDouble(), 'g', 12));
                column->addWidget(f->line);
                break;
            }

            case c::QuestionType::Date: {
                f->date = new QDateEdit(inner);
                f->date->setCalendarPopup(true);
                f->date->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
                f->date->setDateRange(kNoDate, QDate(2200, 12, 31));

                // The earliest date stands for none, and says so.
                f->date->setSpecialValueText(text("label.noDate"));
                const QDate d = QDate::fromString(was["date"].toString(), Qt::ISODate);
                f->date->setDate(d.isValid() ? d : kNoDate);
                column->addWidget(f->date, 0, Qt::AlignLeft);
                break;
            }

            case c::QuestionType::Scale: {
                f->group = new QButtonGroup(inner);
                f->group->setExclusive(true);

                auto* row = new QHBoxLayout;
                for (int k = c::kScaleMin; k <= c::kScaleMax; ++k) {
                    auto* b = new QPushButton(QString::number(k), inner);
                    b->setCheckable(true);
                    b->setObjectName(QStringLiteral("formScaleButton"));
                    b->setFixedWidth(44);
                    b->setChecked(was["scale"].toInt() == k);
                    f->group->addButton(b, k);
                    row->addWidget(b);
                }

                row->addStretch(1);
                column->addLayout(row);
                break;
            }
        }

        fields_.append(f);
    }

    column->addStretch(1);
    scroll->setWidget(inner);
    root->addWidget(scroll, 1);

    missing_ = new QLabel(this);
    missing_->setObjectName(QStringLiteral("formBuilderTooLong"));
    missing_->setWordWrap(true);
    missing_->setTextFormat(Qt::PlainText);
    missing_->hide();
    root->addWidget(missing_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    auto* send = buttons->addButton(given.isEmpty() ? text("button.sendAnswers") : text("button.updateAnswers"),
                                    QDialogButtonBox::AcceptRole);
    send->setDefault(true);

    connect(buttons, &QDialogButtonBox::accepted, this, &FormFillDialog::trySend);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    root->addWidget(buttons);
}

FormFillDialog::~FormFillDialog() {
    qDeleteAll(fields_);
}

void FormFillDialog::trySend() {
    QStringList blank;
    for (int i = 0; i < fields_.size(); ++i)
        if (spec_.questions[i].required && !fields_[i]->answer(i)) blank << QString::number(i + 1);

    if (!blank.isEmpty()) {
        missing_->setText(text("label.answerRequired").arg(blank.join(QStringLiteral(", "))));
        missing_->show();
        return;
    }

    accept();
}

QJsonArray FormFillDialog::answers() const {
    QJsonArray out;
    for (int i = 0; i < fields_.size(); ++i)
        if (const auto a = fields_[i]->answer(i)) out.append(*a);
    return out;
}

// --- FormAnswersDialog ------------------------------------------------------------------

namespace {
    constexpr int kAvatar = 22;

    /** @brief Someone's initial in a circle: the picture of whoever has none, or until theirs is ready. */
    QPixmap initialAvatar(const QString& name, qreal ratio) {
        QPixmap pm(QSize(kAvatar, kAvatar) * ratio);
        pm.setDevicePixelRatio(ratio);
        pm.fill(Qt::transparent);

        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);

        const auto& colors = synapsys::theme::ThemeColors::instance();
        p.setPen(Qt::NoPen);
        p.setBrush(colors.color(QStringLiteral("hover-surface")));
        p.drawEllipse(QRectF(0, 0, kAvatar, kAvatar));

        QFont f = p.font();
        f = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, f);
        f.setBold(true);
        p.setFont(f);
        p.setPen(colors.color(QStringLiteral("text-bright")));
        p.drawText(QRectF(0, 0, kAvatar, kAvatar), Qt::AlignCenter, name.left(1).toUpper());
        return pm;
    }
}

FormAnswersDialog::FormAnswersDialog(const c::FormText& words, const c::FormSpec& spec, QWidget* parent)
    : QDialog(parent), words_(words), spec_(spec) {
    setObjectName(QStringLiteral("formAnswersDialog"));
    setWindowTitle(text("dialog.answers.title").arg(words.title));
    setMinimumSize(560, 540);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    auto* head = new QHBoxLayout;
    count_ = new QLabel(this);
    count_->setObjectName(QStringLiteral("createChannelWhere"));
    head->addWidget(count_, 1);

    auto* save = new QPushButton(text("button.exportCsv"), this);
    save->setObjectName(QStringLiteral("formAnswersExport"));
    connect(save, &QPushButton::clicked, this, &FormAnswersDialog::exportCsv);
    head->addWidget(save);
    root->addLayout(head);

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("formBuilderQuestions"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("formBuilderInner"));
    cards_ = new QVBoxLayout(inner);
    cards_->setContentsMargins(0, 0, 6, 0);
    cards_->setSpacing(6);

    empty_ = new QLabel(text("label.noResponses"), inner);
    empty_->setObjectName(QStringLiteral("createChannelWhere"));
    cards_->addWidget(empty_);
    cards_->addStretch(1);
    scroll->setWidget(inner);
    root->addWidget(scroll, 1);

    connect(scroll->verticalScrollBar(), &QScrollBar::valueChanged, this, [this, scroll](int value) {
        if (value >= scroll->verticalScrollBar()->maximum() - 40) emit moreWanted();
    });

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    addResponses({}, 0);
}

QString FormAnswersDialog::answerText(int question, const QJsonObject& a) const {
    if (question < 0 || question >= spec_.questions.size()) return {};

    const c::Question& q = spec_.questions[question];
    const QStringList choices = question < words_.questions.size() ? words_.questions[question].choices : QStringList();

    switch (q.type) {
        case c::QuestionType::Short:
        case c::QuestionType::Paragraph: return a["text"].toString();

        case c::QuestionType::One:
        case c::QuestionType::Several: {
            QStringList picked;
            for (const QJsonValue& p : a["picks"].toArray()) {
                const int k = p.toInt(-1);
                picked << (k >= 0 && k < choices.size() ? choices[k] : text("label.choiceNumber").arg(k + 1));
            }
            return picked.join(QStringLiteral(", "));
        }

        case c::QuestionType::Number: return a["number"].isDouble() ? QLocale().toString(a["number"].toDouble(), 'g', 12) : QString();

        case c::QuestionType::Date: {
            const QDate d = QDate::fromString(a["date"].toString(), Qt::ISODate);
            return d.isValid() ? QLocale().toString(d, QLocale::LongFormat) : QString();
        }

        case c::QuestionType::Scale: return a["scale"].isDouble() ? text("label.scaleValue").arg(a["scale"].toInt()).arg(c::kScaleMax) : QString();
    }
    return {};
}

QWidget* FormAnswersDialog::cardFor(const Response& r) {
    auto* card = new QFrame;
    card->setObjectName(QStringLiteral("formResponseCard"));
    auto* column = new QVBoxLayout(card);
    column->setContentsMargins(10, 8, 10, 8);
    column->setSpacing(6);

    // Who and when, on one line.
    auto* head = new QHBoxLayout;
    head->setSpacing(8);

    auto* picture = new QLabel(card);
    picture->setFixedSize(kAvatar, kAvatar);

    const qreal ratio = devicePixelRatioF();
    auto paintPicture = [picture, r, ratio] {
        const QPixmap pm = r.avatar.isEmpty() ? QPixmap() : AvatarCache::instance().get(r.name, r.avatar, kAvatar);
        picture->setPixmap(pm.isNull() ? initialAvatar(r.name, ratio) : pm);
    };

    paintPicture();

    // A picture still being decoded shows once it is ready.
    if (!r.avatar.isEmpty())
        connect(&AvatarCache::instance(), &AvatarCache::avatarReady, picture, [paintPicture, name = r.name](const QString& key) {
            if (key == name) paintPicture();
        });

    auto* name = new QLabel(r.name, card);
    name->setTextFormat(Qt::PlainText);
    name->setObjectName(QStringLiteral("formResponseName"));

    auto* when = new QLabel(r.at, card);
    when->setTextFormat(Qt::PlainText);
    when->setObjectName(QStringLiteral("formResponseWhen"));

    head->addWidget(picture);
    head->addWidget(name, 1);
    head->addWidget(when);
    column->addLayout(head);

    // Each question beside its answer: the questions in a narrow column, the answers wrapping in the rest.
    auto* grid = new QGridLayout;
    grid->setContentsMargins(kAvatar + 8, 0, 0, 0);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(3);
    grid->setColumnStretch(0, 2);
    grid->setColumnStretch(1, 3);

    QHash<int, QJsonObject> byQuestion;
    for (const QJsonValue& v : r.answers) byQuestion.insert(v.toObject()["q"].toInt(-1), v.toObject());

    for (int q = 0; q < spec_.questions.size(); ++q) {
        const QString label = q < words_.questions.size() && !words_.questions[q].label.isEmpty()
                            ? words_.questions[q].label : text("label.questionNumber").arg(q + 1);
        auto* question = new QLabel(label, card);
        question->setTextFormat(Qt::PlainText);
        question->setWordWrap(true);
        question->setObjectName(QStringLiteral("formResponseQuestion"));

        const QString given = byQuestion.contains(q) ? answerText(q, byQuestion.value(q)) : QString();
        auto* answer = new QLabel(given.isEmpty() ? text("label.noAnswer") : given, card);
        answer->setTextFormat(Qt::PlainText);
        answer->setWordWrap(true);
        answer->setTextInteractionFlags(Qt::TextSelectableByMouse);
        answer->setObjectName(given.isEmpty() ? QStringLiteral("formResponseNone") : QStringLiteral("formResponseAnswer"));

        grid->addWidget(question, q, 0, Qt::AlignTop);
        grid->addWidget(answer, q, 1, Qt::AlignTop);
    }

    column->addLayout(grid);
    return card;
}

void FormAnswersDialog::addResponses(const QVector<Response>& responses, int total) {
    for (const Response& r : responses) {
        responses_.append(r);
        // Above the stretch that keeps them at the top.
        cards_->insertWidget(cards_->count() - 1, cardFor(r));
    }

    empty_->setVisible(responses_.isEmpty());
    count_->setText(text("label.answersCount").arg(total));
}

void FormAnswersDialog::exportCsv() {
    const QString start = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString path = QFileDialog::getSaveFileName(this, text("dialog.exportCsv.title"), start + QStringLiteral("/answers.csv"),
                                                      text("dialog.exportCsv.filter") + QStringLiteral(" (*.csv)"));
    if (path.isEmpty()) return;

    // Quoted as the format has it; and a cell a spreadsheet would take for a formula starts with a quote mark instead.
    auto quote = [](QString v) {
        if (!v.isEmpty() && QStringLiteral("=+-@\t\r").contains(v.front())) v.prepend(QLatin1Char('\''));
        v.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        return QLatin1Char('"') + v + QLatin1Char('"');
    };

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return;

    QStringList line{ quote(text("label.answersMember")), quote(text("label.answersAt")) };
    for (int q = 0; q < spec_.questions.size(); ++q)
        line << quote(q < words_.questions.size() && !words_.questions[q].label.isEmpty() ? words_.questions[q].label
                                                                                          : text("label.questionNumber").arg(q + 1));

    file.write((line.join(QLatin1Char(',')) + QStringLiteral("\r\n")).toUtf8());

    for (const Response& r : std::as_const(responses_)) {
        QHash<int, QJsonObject> byQuestion;
        for (const QJsonValue& v : r.answers) byQuestion.insert(v.toObject()["q"].toInt(-1), v.toObject());
        line = QStringList{ quote(r.name), quote(r.at) };
        for (int q = 0; q < spec_.questions.size(); ++q)
            line << quote(byQuestion.contains(q) ? answerText(q, byQuestion.value(q)) : QString());
        file.write((line.join(QLatin1Char(',')) + QStringLiteral("\r\n")).toUtf8());
    }

    file.commit();
}
