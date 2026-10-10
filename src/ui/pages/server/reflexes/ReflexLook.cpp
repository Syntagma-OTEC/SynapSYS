#include "ReflexLook.h"

#include "ReflexValueEdit.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QToolButton>
#include <QVBoxLayout>

namespace synapsys::ui::reflexes {

    namespace {
        constexpr int kMaxButtons = 5;
        constexpr int kMaxFields = 10;
        constexpr int kMaxButtonLabel = 40;
        constexpr int kMaxFieldName = 64;

        const char* const kColours[] = { "accent", "teal", "amber", "red", "green", "blue", "purple", "grey" };

        /** @brief A button's own context, kept by its box: whether it may be pressed again is its alone. */
        struct ButtonContext : QObject {
            using QObject::QObject;
            EditorContext ctx;
        };
    }

    LookEditor::LookEditor(EditorContext* ctx, const QJsonObject& step, int depth, QWidget* parent)
        : QWidget(parent), ctx_(ctx), buttonCtx_(*ctx), depth_(depth) {
        setObjectName(QStringLiteral("reflexWords"));
        buttonCtx_.inButton = true;
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(6);
        const auto changed = [this] { emit this->changed(); };

        // Plain or a card, as one switch in two halves.
        QWidget* line = sentence(this);
        line->layout()->addWidget(word(text("look.style"), line));
        auto* segments = new QFrame(line);
        segments->setObjectName(QStringLiteral("reflexSegments"));
        auto* sh = new QHBoxLayout(segments);
        sh->setContentsMargins(1, 1, 1, 1);
        sh->setSpacing(0);

        plain_ = new QPushButton(text("look.plain"), segments);
        card_ = new QPushButton(text("look.card"), segments);
        auto* group = new QButtonGroup(this);
        for (QPushButton* b : { plain_, card_ }) {
            b->setObjectName(QStringLiteral("reflexSegment"));
            b->setCheckable(true);
            b->setCursor(Qt::PointingHandCursor);
            group->addButton(b);
            sh->addWidget(b);
        }
        line->layout()->addWidget(segments);
        v->addWidget(line);

        // A card's parts: title, fields, colour, footer, a bar.
        cardBox_ = new QWidget(this);
        cardBox_->setObjectName(QStringLiteral("reflexWords"));
        auto* cv = new QVBoxLayout(cardBox_);
        cv->setContentsMargins(0, 0, 0, 0);
        cv->setSpacing(6);
        cv->addWidget(word(text("look.title"), cardBox_));
        title_ = valueBox(step.value("title").toString(), text("look.title"), cardBox_);
        cv->addWidget(title_);

        cv->addWidget(word(text("look.fields"), cardBox_));
        fieldRows_ = new QVBoxLayout;
        fieldRows_->setSpacing(6);
        cv->addLayout(fieldRows_);
        for (const QJsonValue& f : step.value("fields").toArray())
            addField(f.toObject().value("name").toString(), f.toObject().value("value").toString());
        addField_ = linkButton(text("button.addField"), cardBox_);
        cv->addWidget(addField_, 0, Qt::AlignLeft);
        connect(addField_, &QPushButton::clicked, this, [this] {
            addField(QString(), QString());
            refresh();
            emit this->changed();
        });

        QWidget* tone = sentence(cardBox_);
        tone->layout()->addWidget(word(text("look.colour"), tone));
        color_ = picker(tone);
        for (const char* c : kColours)
            color_->addItem(text(QStringLiteral("colour.%1").arg(QLatin1String(c)).toLatin1().constData()), QString::fromLatin1(c));
        chooseData(color_, step.value("color").toString(QStringLiteral("accent")));
        tone->layout()->addWidget(color_);

        tone->layout()->addWidget(word(text("look.progress"), tone));
        progress_ = picker(tone);
        progress_->addItem(text("look.noProgress"), QString());
        for (const auto& [heading, values] : valueGroups(ctx_->trigger, ctx_->options, ctx_->saved))
            for (const ValueInfo& info : values)
                if (info.key.contains(QLatin1String(".value.")) || info.key.contains(QLatin1String(".rank."))
                    || info.key == QLatin1String("trigger.count"))
                    progress_->addItem(info.label, info.key);
        chooseData(progress_, step.value("progress").toObject().value("value").toString());
        tone->layout()->addWidget(progress_);
        tone->layout()->addWidget(word(text("look.outOf"), tone));
        progressMax_ = new QLineEdit(step.value("progress").toObject().value("max").toString(QStringLiteral("100")), tone);
        progressMax_->setObjectName(QStringLiteral("reflexField"));
        progressMax_->setFixedWidth(90);
        progressMax_->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[1-9][0-9]{0,9}")), progressMax_));
        progressMax_->setAccessibleName(text("look.outOf"));
        tone->layout()->addWidget(progressMax_);
        cv->addWidget(tone);

        cv->addWidget(word(text("look.footer"), cardBox_));
        footer_ = valueBox(step.value("footer").toString(), text("look.footer"), cardBox_);
        cv->addWidget(footer_);
        v->addWidget(cardBox_);

        // Buttons, each with who may press it and the steps a press runs.
        buttonsBox_ = new QWidget(this);
        buttonsBox_->setObjectName(QStringLiteral("reflexWords"));
        auto* bv = new QVBoxLayout(buttonsBox_);
        bv->setContentsMargins(0, 0, 0, 0);
        bv->setSpacing(6);
        buttonRows_ = new QVBoxLayout;
        buttonRows_->setSpacing(6);
        bv->addLayout(buttonRows_);
        for (const QJsonValue& b : step.value("buttons").toArray()) addButton(b.toObject());
        addButton_ = linkButton(text("button.addButton"), buttonsBox_);
        bv->addWidget(addButton_, 0, Qt::AlignLeft);
        connect(addButton_, &QPushButton::clicked, this, [this] {
            addButton(QJsonObject{ {"label", text("look.newButton")}, {"style", "secondary"} });
            refresh();
            emit this->changed();
        });
        v->addWidget(buttonsBox_);

        (step.value("style").toString() == QLatin1String("card") ? card_ : plain_)->setChecked(true);
        connect(group, &QButtonGroup::idClicked, this, [this] {
            refresh();
            emit this->changed();
        });
        for (QComboBox* c : { color_, progress_ }) connect(c, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
        connect(progressMax_, &QLineEdit::textEdited, this, changed);
        refresh();
    }

    ReflexValueEdit* LookEditor::valueBox(const QString& tmpl, const QString& accessible, QWidget* parent) {
        auto* edit = new ReflexValueEdit(parent);
        edit->setNames(ctx_->names);
        edit->setTemplate(tmpl);
        edit->setAccessibleName(accessible);
        edit->setFixedHeight(40);
        connect(edit, &QTextEdit::textChanged, this, &LookEditor::changed);
        connect(edit, &ReflexValueEdit::focused, this, [this, edit] { if (ctx_->textFocused) ctx_->textFocused(edit); });
        return edit;
    }

    void LookEditor::addField(const QString& name, const QString& value) {
        if (fields_.size() >= kMaxFields) return;
        Field f;
        f.row = new QWidget(cardBox_);
        f.row->setObjectName(QStringLiteral("reflexWordsRow"));
        auto* h = new QHBoxLayout(f.row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(6);

        f.name = new QLineEdit(name, f.row);
        f.name->setObjectName(QStringLiteral("reflexField"));
        f.name->setMaxLength(kMaxFieldName);
        f.name->setPlaceholderText(text("placeholder.fieldName"));
        f.name->setAccessibleName(text("placeholder.fieldName"));
        f.name->setFixedWidth(140);
        h->addWidget(f.name, 0, Qt::AlignTop);
        f.value = valueBox(value, text("placeholder.fieldValue"), f.row);
        h->addWidget(f.value, 1);

        auto* remove = new QToolButton(f.row);
        remove->setObjectName(QStringLiteral("reflexStepMenu"));
        remove->setIcon(QIcon(glyph(Glyph::Close, 14, mutedColour(), devicePixelRatioF())));
        remove->setToolTip(text("tooltip.removeField"));
        remove->setAccessibleName(text("tooltip.removeField"));
        h->addWidget(remove, 0, Qt::AlignTop);

        QWidget* row = f.row;
        connect(remove, &QToolButton::clicked, this, [this, row] {
            for (int i = 0; i < fields_.size(); ++i)
                if (fields_[i].row == row) fields_.removeAt(i);
            row->hide();
            row->deleteLater();
            refresh();
            emit changed();
        });
        connect(f.name, &QLineEdit::textEdited, this, &LookEditor::changed);
        fieldRows_->addWidget(f.row);
        fields_.append(f);
    }

    void LookEditor::addButton(const QJsonObject& button) {
        if (buttons_.size() >= kMaxButtons) return;
        Button b;
        b.box = new QFrame(buttonsBox_);
        b.box->setObjectName(QStringLiteral("reflexBranch"));
        b.box->setProperty("tone", QStringLiteral("button"));
        auto* v = new QVBoxLayout(b.box);
        v->setContentsMargins(12, 2, 0, 2);
        v->setSpacing(4);

        // "Button [label] [style] · only [roles] · can be pressed again", then its steps.
        QWidget* line = sentence(b.box);
        line->layout()->addWidget(glyphLabel(Glyph::Button, line));
        line->layout()->addWidget(word(text("look.button"), line));
        b.label = new QLineEdit(button.value("label").toString(), line);
        b.label->setObjectName(QStringLiteral("reflexField"));
        b.label->setMaxLength(kMaxButtonLabel);
        b.label->setFixedWidth(150);
        b.label->setAccessibleName(text("look.button"));
        line->layout()->addWidget(b.label);

        b.style = picker(line);
        for (const char* s : { "primary", "secondary", "danger" })
            b.style->addItem(text(QStringLiteral("buttonStyle.%1").arg(QLatin1String(s)).toLatin1().constData()), QString::fromLatin1(s));
        chooseData(b.style, button.value("style").toString(QStringLiteral("secondary")));
        line->layout()->addWidget(b.style);

        line->layout()->addWidget(word(text("look.pressedBy"), line));
        EditorContext* ctx = ctx_;
        b.roles = new IdPills([ctx] { return whoRoles(*ctx, false); },
                              [ctx](quint64 id) { return ctx->names.role ? ctx->names.role(id) : QString(); },
                              text("tooltip.addRole"), line);
        b.roles->pickRolesFrom([ctx] { return ctx->session ? ctx->session->roles() : QVector<synapsys::model::RoleDef>(); });
        QVector<quint64> roles;
        for (const QJsonValue& r : button.value("roles").toArray()) roles.append(r.toString().toULongLong());
        b.roles->setIds(roles);
        b.roles->setEmptyText(text("look.anyone"));
        line->layout()->addWidget(b.roles);

        b.again = new QCheckBox(text("look.again"), line);
        b.again->setChecked(button.value("again").toBool());
        line->layout()->addWidget(b.again);
        auto* remove = new QToolButton(line);
        remove->setObjectName(QStringLiteral("reflexStepMenu"));
        remove->setIcon(QIcon(glyph(Glyph::Close, 14, mutedColour(), devicePixelRatioF())));
        remove->setToolTip(text("tooltip.removeButton"));
        remove->setAccessibleName(text("tooltip.removeButton"));
        line->layout()->addWidget(remove);
        v->addWidget(line);

        b.ctx = &(new ButtonContext(b.box))->ctx;
        *b.ctx = buttonCtx_;
        b.ctx->again = b.again->isChecked();
        b.steps = new StepList(b.ctx, depth_ + 1, b.box);
        b.steps->setSteps(button.value("steps").toArray());
        v->addWidget(b.steps);
        auto* add = linkButton(text("button.addStepHere"), b.box);
        auto* kinds = new QMenu(add);
        StepList* target = b.steps;
        connect(kinds, &QMenu::aboutToShow, this, [kinds, target] {
            kinds->clear();
            target->fillAddMenu(kinds);
        });
        connect(add, &QPushButton::clicked, this, [add, kinds] { kinds->popup(add->mapToGlobal(QPoint(0, add->height()))); });
        v->addWidget(add, 0, Qt::AlignLeft);

        QFrame* box = b.box;
        connect(remove, &QToolButton::clicked, this, [this, box] {
            for (int i = 0; i < buttons_.size(); ++i)
                if (buttons_[i].box == box) buttons_.removeAt(i);
            box->hide();
            box->deleteLater();
            refresh();
            emit changed();
        });
        connect(b.label, &QLineEdit::textEdited, this, &LookEditor::changed);
        connect(b.style, qOverload<int>(&QComboBox::currentIndexChanged), this, &LookEditor::changed);
        connect(b.roles, &IdPills::changed, this, &LookEditor::changed);
        connect(b.again, &QCheckBox::toggled, this, [this, ctx = b.ctx, steps = b.steps](bool on) {
            ctx->again = on;
            steps->refreshContext();
            emit changed();
        });
        buttonRows_->addWidget(b.box);
        buttons_.append(b);
    }

    void LookEditor::refresh() {
        cardBox_->setVisible(card_->isChecked());
        addField_->setVisible(fields_.size() < kMaxFields);
        buttonsBox_->setVisible(buttonsAllowed_);
        addButton_->setVisible(buttonsAllowed_ && buttons_.size() < kMaxButtons);
    }

    void LookEditor::setButtonsAllowed(bool allowed) {
        buttonsAllowed_ = allowed && !ctx_->inButton;
        refresh();
    }

    void LookEditor::write(QJsonObject& step) const {
        if (card_->isChecked()) {
            step["style"] = QStringLiteral("card");
            const QString title = title_->templateText();
            if (!title.isEmpty()) step["title"] = title;
            QJsonArray fields;
            for (const Field& f : fields_) fields.append(QJsonObject{ {"name", f.name->text().trimmed()}, {"value", f.value->templateText()} });
            if (!fields.isEmpty()) step["fields"] = fields;
            step["color"] = color_->currentData().toString();
            const QString footer = footer_->templateText();
            if (!footer.isEmpty()) step["footer"] = footer;
            if (!progress_->currentData().toString().isEmpty())
                step["progress"] = QJsonObject{ {"value", progress_->currentData().toString()},
                                                {"max", progressMax_->text().isEmpty() ? QStringLiteral("100") : progressMax_->text()} };
        }

        if (buttonsAllowed_ && !buttons_.isEmpty()) {
            QJsonArray buttons;
            for (const Button& b : buttons_) {
                QJsonArray roles;
                for (quint64 id : b.roles->ids()) roles.append(QString::number(id));
                buttons.append(QJsonObject{ {"label", b.label->text().trimmed()}, {"style", b.style->currentData().toString()},
                                            {"roles", roles}, {"again", b.again->isChecked()}, {"steps", b.steps->steps()} });
            }
            step["buttons"] = buttons;
        }
    }

    int LookEditor::count() const {
        int n = 0;
        if (buttonsAllowed_)
            for (const Button& b : buttons_) n += b.steps->count();
        return n;
    }

    bool LookEditor::handsOutRoles() const {
        if (!buttonsAllowed_) return false;
        for (const Button& b : buttons_)
            if (b.roles->ids().isEmpty() && b.steps->handsOutRoles()) return true;
        return false;
    }

    ReflexValueEdit* LookEditor::firstBox() const {
        if (card_->isChecked()) return title_;
        for (const Button& b : buttons_)
            if (ReflexValueEdit* box = b.steps->firstBox()) return box;
        return nullptr;
    }

    void LookEditor::refreshContext() {
        // A button's steps see what the reflex sees, and whoever pressed as the user.
        buttonCtx_ = *ctx_;
        buttonCtx_.inButton = true;
        for (const Button& b : buttons_) {
            *b.ctx = buttonCtx_;
            b.ctx->again = b.again->isChecked();
            b.steps->refreshContext();
        }
        refresh();
    }
}
