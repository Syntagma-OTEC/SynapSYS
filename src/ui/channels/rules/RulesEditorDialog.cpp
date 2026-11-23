#include "RulesEditorDialog.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>

namespace r = synapsys::model::rules;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("RulesEditorDialog", key); }

    QLabel* sectionLabel(const QString& words, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QStringLiteral("createChannelSection"));
        l->setTextFormat(Qt::PlainText);
        return l;
    }

    QToolButton* smallButton(const QString& glyph, const QString& tip, QWidget* parent) {
        auto* b = new QToolButton(parent);
        b->setText(glyph);
        b->setAutoRaise(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setToolTip(tip);
        return b;
    }

    /** @brief Keeps a plain text field to a number of characters, cutting what is pasted past it. */
    void limitPlainText(QPlainTextEdit* edit, int max) {
        QObject::connect(edit, &QPlainTextEdit::textChanged, edit, [edit, max] {
            const QString words = edit->toPlainText();
            if (words.size() <= max) return;
            const QSignalBlocker hold(edit);
            edit->setPlainText(words.left(max));
            edit->moveCursor(QTextCursor::End);
        });
    }
}

RulesEditorDialog::RulesEditorDialog(const r::RulesText& current, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("rulesEditorDialog"));
    setWindowTitle(text("dialog.rules.title"));
    setMinimumSize(600, 600);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    root->addWidget(sectionLabel(text("label.rulesTitle"), this));
    title_ = new QLineEdit(current.title, this);
    title_->setMaxLength(r::kMaxTitleChars);
    title_->setPlaceholderText(text("placeholder.rulesTitle"));
    root->addWidget(title_);

    root->addWidget(sectionLabel(text("label.rulesIntro"), this));
    intro_ = new QPlainTextEdit(current.intro, this);
    intro_->setPlaceholderText(text("placeholder.rulesIntro"));
    intro_->setFixedHeight(70);
    limitPlainText(intro_, r::kMaxIntroChars);
    root->addWidget(intro_);

    root->addWidget(sectionLabel(text("label.rulesList"), this));
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("formBuilderQuestions"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("formBuilderInner"));
    ruleRows_ = new QVBoxLayout(inner);
    ruleRows_->setContentsMargins(0, 0, 4, 0);
    ruleRows_->setSpacing(8);
    ruleRows_->addStretch(1);
    scroll->setWidget(inner);
    root->addWidget(scroll, 1);

    add_ = new QPushButton(text("button.addRule"), this);
    add_->setProperty("class", QStringLiteral("link"));
    add_->setCursor(Qt::PointingHandCursor);
    connect(add_, &QPushButton::clicked, this, [this, scroll] {
        addRule();
        rules_.last()->title->setFocus();
        QMetaObject::invokeMethod(scroll, [scroll] { scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum()); },
                                  Qt::QueuedConnection);
    });
    root->addWidget(add_, 0, Qt::AlignLeft);

    // Ticked: a change everyone has to have read. Unticked: a typo fixed.
    askAgain_ = new QCheckBox(text("label.askAgain"), this);
    askAgain_->setChecked(true);
    root->addWidget(askAgain_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    save_ = buttons->addButton(text("button.saveRules"), QDialogButtonBox::AcceptRole);
    save_->setDefault(true);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(title_, &QLineEdit::textChanged, this, &RulesEditorDialog::refresh);
    root->addWidget(buttons);

    for (const auto& rule : current.rules) addRule(rule.title, rule.text);
    if (rules_.isEmpty()) addRule();
    refresh();
    title_->setFocus();
}

RulesEditorDialog::~RulesEditorDialog() {
    qDeleteAll(rules_);
}

void RulesEditorDialog::addRule(const QString& title, const QString& body) {
    if (rules_.size() >= r::kMaxRules) return;

    auto* rule = new RuleEditor;
    rule->box = new QFrame(this);
    rule->box->setObjectName(QStringLiteral("formQuestionEditor"));
    auto* column = new QVBoxLayout(rule->box);
    column->setContentsMargins(10, 8, 10, 8);
    column->setSpacing(6);

    auto* top = new QHBoxLayout;
    auto* number = new QLabel(rule->box);
    number->setObjectName(QStringLiteral("rulesNumber"));
    number->setAlignment(Qt::AlignCenter);
    number->setFixedSize(26, 26);

    rule->title = new QLineEdit(title, rule->box);
    rule->title->setMaxLength(r::kMaxTitleChars);
    rule->title->setPlaceholderText(text("placeholder.ruleTitle"));

    auto* up = smallButton(QStringLiteral("↑"), text("tooltip.moveUp"), rule->box);
    auto* down = smallButton(QStringLiteral("↓"), text("tooltip.moveDown"), rule->box);
    auto* remove = smallButton(QStringLiteral("✕"), text("tooltip.removeRule"), rule->box);

    top->addWidget(number);
    top->addWidget(rule->title, 1);
    top->addWidget(up);
    top->addWidget(down);
    top->addWidget(remove);
    column->addLayout(top);

    rule->text = new QPlainTextEdit(body, rule->box);
    rule->text->setPlaceholderText(text("placeholder.ruleText"));
    rule->text->setFixedHeight(64);
    limitPlainText(rule->text, r::kMaxRuleChars);
    column->addWidget(rule->text);

    connect(rule->title, &QLineEdit::textChanged, this, &RulesEditorDialog::refresh);
    connect(up, &QToolButton::clicked, this, [this, rule] { move(rule, -1); });
    connect(down, &QToolButton::clicked, this, [this, rule] { move(rule, 1); });
    connect(remove, &QToolButton::clicked, this, [this, rule] {
        if (rules_.size() <= 1) return;
        rules_.removeAll(rule);
        rule->box->deleteLater();
        delete rule;
        refresh();
    });

    ruleRows_->insertWidget(ruleRows_->count() - 1, rule->box);
    rules_.append(rule);
    refresh();
}

void RulesEditorDialog::move(RuleEditor* rule, int by) {
    const int at = static_cast<int>(rules_.indexOf(rule));
    const int to = at + by;
    if (at < 0 || to < 0 || to >= rules_.size()) return;

    rules_.move(at, to);
    ruleRows_->removeWidget(rule->box);
    ruleRows_->insertWidget(to, rule->box);
    refresh();
}

void RulesEditorDialog::refresh() {
    if (!save_) return;

    bool any = false;
    for (int i = 0; i < rules_.size(); ++i) {
        if (auto* number = rules_[i]->box->findChild<QLabel*>(QStringLiteral("rulesNumber"))) number->setText(QString::number(i + 1));
        any = any || !rules_[i]->title->text().trimmed().isEmpty();
    }

    add_->setVisible(rules_.size() < r::kMaxRules);
    save_->setEnabled(!title_->text().trimmed().isEmpty() && any);
}

r::RulesText RulesEditorDialog::words() const {
    r::RulesText t;
    t.title = title_->text().simplified().left(r::kMaxTitleChars);
    t.intro = intro_->toPlainText().trimmed().left(r::kMaxIntroChars);

    for (const RuleEditor* rule : rules_) {
        const QString title = rule->title->text().simplified().left(r::kMaxTitleChars);
        if (title.isEmpty()) continue;

        t.rules.append({ title, rule->text->toPlainText().trimmed().left(r::kMaxRuleChars) });
    }
    return t;
}

bool RulesEditorDialog::askAgain() const {
    return askAgain_->isChecked();
}
