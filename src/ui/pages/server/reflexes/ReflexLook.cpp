#include "ReflexLook.h"
#include "FieldGrid.h"

#include "ReflexMedia.h"
#include "ReflexValueEdit.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/FlowLayout/FlowRow.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"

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
        constexpr int kMaxMenuPlaceholder = 100;   // as the server reads a dropdown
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

        // Its pictures and videos first, as the post shows them above its words.
        media_ = new MediaBox(ctx_, step.value("media").toArray(), this);
        v->addWidget(media_);

        // Plain or a card, as one switch in two halves.
        auto* looks = new FieldGrid(this);
        auto* segments = new QFrame(this);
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
        looks->addField(text("look.style"), segments);
        v->addWidget(looks);

        // A card's parts: title, fields, colour, footer, a bar.
        cardBox_ = new FieldGrid(this);
        auto* cg = static_cast<FieldGrid*>(cardBox_);
        title_ = valueBox(step.value("title").toString(), text("look.title"), cardBox_);
        cg->addField(text("look.title"), title_, true);

        // Its fields: a name and a value each, as many as it may have.
        auto* fieldsHolder = new QWidget(cardBox_);
        fieldsHolder->setObjectName(QStringLiteral("reflexSentence"));
        auto* fh = new QVBoxLayout(fieldsHolder);
        fh->setContentsMargins(0, 0, 0, 0);
        fh->setSpacing(6);
        fieldRows_ = new QVBoxLayout;
        fieldRows_->setSpacing(6);
        fh->addLayout(fieldRows_);
        for (const QJsonValue& f : step.value("fields").toArray())
            addField(f.toObject().value("name").toString(), f.toObject().value("value").toString());
        addField_ = linkButton(text("button.addField"), fieldsHolder);
        fh->addWidget(addField_, 0, Qt::AlignLeft);
        connect(addField_, &QPushButton::clicked, this, [this] {
            addField(QString(), QString());
            refresh();
            emit this->changed();
        });
        cg->addField(text("look.fields"), fieldsHolder, true);

        color_ = picker(cardBox_);
        for (const char* c : kColours)
            color_->addItem(text(QStringLiteral("colour.%1").arg(QLatin1String(c)).toLatin1().constData()), QString::fromLatin1(c));
        chooseData(color_, step.value("color").toString(QStringLiteral("accent")));
        cg->addField(text("look.colour"), color_);

        progress_ = picker(cardBox_);
        progress_->addItem(text("look.noProgress"), QString());
        for (const auto& [heading, values] : valueGroups(ctx_->trigger, ctx_->options, ctx_->saved, -1, false, ctx_->madeChannel))
            for (const ValueInfo& info : values)
                if (info.key.contains(QLatin1String(".value.")) || info.key.contains(QLatin1String(".rank."))
                    || info.key == QLatin1String("trigger.count"))
                    progress_->addItem(info.label, info.key);
        chooseData(progress_, step.value("progress").toObject().value("value").toString());
        cg->addField(text("look.progress"), progress_);

        progressMax_ = new QLineEdit(step.value("progress").toObject().value("max").toString(QStringLiteral("100")), cardBox_);
        progressMax_->setObjectName(QStringLiteral("reflexField"));
        progressMax_->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[1-9][0-9]{0,9}")), progressMax_));
        progressMax_->setAccessibleName(text("look.outOf"));
        cg->addField(text("look.outOf"), progressMax_);

        footer_ = valueBox(step.value("footer").toString(), text("look.footer"), cardBox_);
        cg->addField(text("look.footer"), footer_, true);
        v->addWidget(cardBox_);

        // A dropdown of roles, then buttons, each with who may press it and the steps a press runs.
        buttonsBox_ = new QWidget(this);
        buttonsBox_->setObjectName(QStringLiteral("reflexWords"));
        auto* bv = new QVBoxLayout(buttonsBox_);
        bv->setContentsMargins(0, 0, 0, 0);
        bv->setSpacing(6);
        menuRow_ = new QVBoxLayout;
        menuRow_->setSpacing(6);
        bv->addLayout(menuRow_);
        if (step.value("menu").isObject()) addMenu(step.value("menu").toObject());
        buttonRows_ = new QVBoxLayout;
        buttonRows_->setSpacing(6);
        bv->addLayout(buttonRows_);
        for (const QJsonValue& b : step.value("buttons").toArray()) addButton(b.toObject());

        // Side by side, or one under the other in a narrow step; pictures can be added where buttons cannot.
        auto* adds = new FlowRow(this, 16);
        adds->setObjectName(QStringLiteral("reflexAdds"));
        adds_ = adds;
        addMenu_ = linkButton(text("button.addDropdown"), adds);
        addButton_ = linkButton(text("button.addButton"), adds);
        media_->addLink()->setParent(adds);
        adds->addWidget(media_->addLink());
        media_->updateLink();
        adds->addWidget(addMenu_);
        adds->addWidget(addButton_);
        connect(addMenu_, &QPushButton::clicked, this, [this] {
            addMenu(QJsonObject{ {"multiple", false} });
            refresh();
            emit this->changed();
        });
        connect(addButton_, &QPushButton::clicked, this, [this] {
            addButton(QJsonObject{ {"label", text("look.newButton")}, {"style", "secondary"} });
            refresh();
            emit this->changed();
        });
        v->addWidget(buttonsBox_);
        v->addWidget(adds);
        connect(media_, &MediaBox::changed, this, [this] {
            refresh();
            emit this->changed();
        });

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
        // As wide as a short name, narrower in a narrow step rather than widening it.
        f.name->setMinimumWidth(90);
        f.name->setMaximumWidth(140);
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

    namespace {
        /** @brief A sub-card's header: its glyph and title, and its remove button at the far right. */
        QToolButton* subHeader(QVBoxLayout* into, QWidget* parent, Glyph g, const QString& title, const QString& removeTip) {
            auto* row = new QHBoxLayout;
            row->setSpacing(8);
            row->addWidget(glyphLabel(g, parent));
            auto* name = new QLabel(title, parent);
            name->setObjectName(QStringLiteral("reflexStepTitle"));
            row->addWidget(name, 1);
            auto* remove = new QToolButton(parent);
            remove->setObjectName(QStringLiteral("reflexStepMenu"));
            remove->setIcon(QIcon(glyph(Glyph::Close, 14, mutedColour(), parent->devicePixelRatioF())));
            remove->setToolTip(removeTip);
            remove->setAccessibleName(removeTip);
            row->addWidget(remove, 0, Qt::AlignTop);
            into->addLayout(row);
            return remove;
        }

        /** @return A segmented switch of two halves, the first or the second one on. */
        QFrame* twoHalves(QWidget* parent, QPushButton*& first, QPushButton*& second, const QString& a, const QString& b) {
            auto* segments = new QFrame(parent);
            segments->setObjectName(QStringLiteral("reflexSegments"));
            auto* sh = new QHBoxLayout(segments);
            sh->setContentsMargins(1, 1, 1, 1);
            sh->setSpacing(0);
            first = new QPushButton(a, segments);
            second = new QPushButton(b, segments);
            auto* group = new QButtonGroup(segments);
            for (QPushButton* x : { first, second }) {
                x->setObjectName(QStringLiteral("reflexSegment"));
                x->setCheckable(true);
                x->setCursor(Qt::PointingHandCursor);
                group->addButton(x);
                sh->addWidget(x);
            }
            return segments;
        }
    }

    void LookEditor::addButton(const QJsonObject& button) {
        if (buttons_.size() >= kMaxButtons) return;
        Button b;
        b.box = new QFrame(buttonsBox_);
        b.box->setObjectName(QStringLiteral("reflexSub"));
        auto* v = new QVBoxLayout(b.box);
        v->setContentsMargins(10, 6, 6, 8);
        v->setSpacing(6);

        // A sub-card: its title and remove button, then its fields; its steps under them.
        QToolButton* remove = subHeader(v, b.box, Glyph::Button, text("look.button"), text("tooltip.removeButton"));
        auto* grid = new FieldGrid(b.box, true);

        b.label = new QLineEdit(button.value("label").toString(), b.box);
        b.label->setObjectName(QStringLiteral("reflexField"));
        b.label->setMaxLength(kMaxButtonLabel);
        b.label->setAccessibleName(text("look.buttonLabel"));
        grid->addField(text("look.buttonLabel"), b.label);

        b.style = picker(b.box);
        for (const char* s : { "primary", "secondary", "danger" })
            b.style->addItem(text(QStringLiteral("buttonStyle.%1").arg(QLatin1String(s)).toLatin1().constData()), QString::fromLatin1(s));
        chooseData(b.style, button.value("style").toString(QStringLiteral("secondary")));
        grid->addField(text("look.buttonStyle"), b.style);

        // Who may press it: roles ticked from a list, "anyone who sees it" while none is.
        EditorContext* ctx = ctx_;
        b.roles = new RoleSelect([ctx] { return whoRoles(*ctx, false); },
                                 [ctx](quint64 id) { return ctx->names.role ? ctx->names.role(id) : QString(); }, b.box);
        QVector<quint64> roles;
        for (const QJsonValue& r : button.value("roles").toArray()) roles.append(r.toString().toULongLong());
        b.roles->setIds(roles);
        b.roles->setEmptyText(text("look.anyone"));
        grid->addField(text("look.whoMayPress"), b.roles);

        // Pressed again, or once: a box to tick, and what off means.
        auto* toggle = new QCheckBox(text("look.againOn"), b.box);
        toggle->setChecked(button.value("again").toBool());
        toggle->setToolTip(text("look.againHint"));
        b.again = toggle;
        grid->addField(QString(), toggle);
        v->addWidget(grid);
        auto* againHint = new QLabel(text("look.againHint"), b.box);
        againHint->setObjectName(QStringLiteral("reflexHint"));
        againHint->setWordWrap(true);
        v->addWidget(againHint);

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
            discardMedia(box);
            box->hide();
            box->deleteLater();
            refresh();
            emit changed();
        });
        connect(b.label, &QLineEdit::textEdited, this, &LookEditor::changed);
        connect(b.style, qOverload<int>(&QComboBox::currentIndexChanged), this, &LookEditor::changed);
        connect(b.roles, &RoleSelect::changed, this, &LookEditor::changed);
        connect(b.again, &QAbstractButton::toggled, this, [this, ctx = b.ctx, steps = b.steps](bool on) {
            ctx->again = on;
            steps->refreshContext();
            emit changed();
        });
        buttonRows_->addWidget(b.box);
        buttons_.append(b);
    }

    void LookEditor::addMenu(const QJsonObject& menu) {
        if (menuBox_) return;
        menuBox_ = new QFrame(buttonsBox_);
        menuBox_->setObjectName(QStringLiteral("reflexSub"));
        auto* v = new QVBoxLayout(menuBox_);
        v->setContentsMargins(10, 6, 6, 8);
        v->setSpacing(6);

        // A sub-card of fields: what the dropdown says, one role or several, the roles it offers, who may pick.
        QToolButton* remove = subHeader(v, menuBox_, Glyph::List, text("look.dropdown"), text("tooltip.removeDropdown"));
        auto* grid = new FieldGrid(menuBox_, true);

        menuPlaceholder_ = new QLineEdit(menu.value("placeholder").toString(), menuBox_);
        menuPlaceholder_->setObjectName(QStringLiteral("reflexField"));
        menuPlaceholder_->setMaxLength(kMaxMenuPlaceholder);
        menuPlaceholder_->setPlaceholderText(text("look.dropdownPlaceholder"));
        menuPlaceholder_->setAccessibleName(text("look.dropdownSays"));
        grid->addField(text("look.dropdownSays"), menuPlaceholder_);

        QPushButton* one = nullptr;
        QFrame* segments = twoHalves(menuBox_, one, menuSeveral_, text("look.oneRole"), text("look.severalRoles"));
        (menu.value("multiple").toBool() ? menuSeveral_ : one)->setChecked(true);
        grid->addField(text("look.dropdownPicks"), segments);

        EditorContext* ctx = ctx_;
        const auto roleName = [ctx](quint64 id) { return ctx->names.role ? ctx->names.role(id) : QString(); };
        const auto ids = [](const QJsonValue& list) {
            QVector<quint64> out;
            for (const QJsonValue& r : list.toArray()) out.append(r.toString().toULongLong());
            return out;
        };

        menuRoles_ = new RoleSelect([ctx] { return holdableRoles(*ctx); }, roleName, menuBox_);
        menuRoles_->setMaxIds(25);   // as many as a dropdown of roles may offer
        menuRoles_->setIds(ids(menu.value("roles")));
        menuRoles_->setEmptyText(text("look.dropdownNoRoles"));
        grid->addField(text("look.dropdownRoles"), menuRoles_);

        menuWho_ = new RoleSelect([ctx] { return whoRoles(*ctx, false); }, roleName, menuBox_);
        menuWho_->setIds(ids(menu.value("who")));
        menuWho_->setEmptyText(text("look.anyone"));
        grid->addField(text("look.whoMayPick"), menuWho_);
        v->addWidget(grid);

        connect(remove, &QToolButton::clicked, this, [this] {
            menuBox_->hide();
            menuBox_->deleteLater();
            menuBox_ = nullptr;
            refresh();
            emit changed();
        });
        connect(menuPlaceholder_, &QLineEdit::textEdited, this, &LookEditor::changed);
        for (QPushButton* half : { one, menuSeveral_ }) connect(half, &QPushButton::clicked, this, &LookEditor::changed);
        connect(menuRoles_, &RoleSelect::changed, this, &LookEditor::changed);
        connect(menuWho_, &RoleSelect::changed, this, &LookEditor::changed);
        menuRow_->addWidget(menuBox_);
    }

    void LookEditor::refresh() {
        cardBox_->setVisible(card_->isChecked());
        addField_->setVisible(fields_.size() < kMaxFields);
        buttonsBox_->setVisible(buttonsAllowed_ && (menuBox_ || !buttons_.isEmpty()));
        addButton_->setVisible(buttonsAllowed_ && buttons_.size() < kMaxButtons);
        addMenu_->setVisible(buttonsAllowed_ && !menuBox_);
        adds_->setVisible(!addButton_->isHidden() || !addMenu_->isHidden() || !media_->addLink()->isHidden());
    }

    void LookEditor::setButtonsAllowed(bool allowed) {
        buttonsAllowed_ = allowed && !ctx_->inButton;
        refresh();
    }

    void LookEditor::write(QJsonObject& step) const {
        media_->write(step);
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

        if (buttonsAllowed_ && menuBox_) {
            QJsonArray roles, who;
            for (quint64 id : menuRoles_->ids()) roles.append(QString::number(id));
            for (quint64 id : menuWho_->ids()) who.append(QString::number(id));
            QJsonObject menu{ {"multiple", menuSeveral_->isChecked()}, {"roles", roles}, {"who", who} };
            const QString placeholder = menuPlaceholder_->text().simplified();
            if (!placeholder.isEmpty()) menu["placeholder"] = placeholder;
            step["menu"] = menu;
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

        // A dropdown hands out roles to whoever may pick it.
        if (menuBox_ && (menuWho_->ids().isEmpty() || menuWho_->ids().contains(synapsys::model::kEveryoneRoleId))) return true;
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
