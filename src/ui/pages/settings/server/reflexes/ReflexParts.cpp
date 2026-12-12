#include "ReflexParts.h"
#include "FieldGrid.h"

#include "ReflexValueEdit.h"
#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/Style.h"
#include "src/ui/base/TimeText.h"
#include "src/ui/base/widgets/FlowLayout.h"
#include "src/ui/people/RolePill.h"

#include <QCheckBox>
#include <QComboBox>
#include <QStandardItemModel>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace synapsys::ui::reflexes {

    namespace {
        /** @brief How long an account must be, or may be, as the menu offers it. */
        const QVector<int> kAges = { 3600, 86400, 7 * 86400, 30 * 86400, 90 * 86400, 365 * 86400 };

        /** @return The server's roles, highest first, as the roles list shows them. */
        QVector<synapsys::model::RoleDef> rolesHighFirst(const EditorContext& ctx) {
            QVector<synapsys::model::RoleDef> roles = ctx.session ? ctx.session->roles() : QVector<synapsys::model::RoleDef>();
            std::sort(roles.begin(), roles.end(), [](const auto& a, const auto& b) { return a.position > b.position; });
            return roles;
        }

        void appendChannelRows(QStandardItemModel* rows, const model::NamedIds& channels) {
            for (const auto& [name, id] : channels) {
                auto* item = new QStandardItem(QLatin1Char('#') + name);
                item->setData(QString::number(id), Qt::UserRole);
                rows->appendRow(item);
            }
        }

        using synapsys::ui::repolish;
    }

    // --- Pieces ---

    QPushButton* linkButton(const QString& text, QWidget* parent) {
        auto* b = new QPushButton(text, parent);
        b->setObjectName(QStringLiteral("reflexLink"));
        b->setCursor(Qt::PointingHandCursor);
        b->setMinimumHeight(kLineHeight);
        return b;
    }

    void chooseData(QComboBox* combo, const QVariant& data) {
        combo->setCurrentIndex(std::max(0, combo->findData(data)));
    }

    QColor mutedColour() {
        return synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted"));
    }

    QLabel* word(const QString& text, QWidget* parent) {
        auto* l = new QLabel(text, parent);
        l->setObjectName(QStringLiteral("reflexWord"));
        l->setMinimumHeight(kLineHeight);
        l->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        return l;
    }

    QLabel* glyphLabel(Glyph g, QWidget* parent) {
        auto* l = new QLabel(parent);
        l->setObjectName(QStringLiteral("reflexGlyph"));
        l->setMinimumHeight(kLineHeight);
        l->setAlignment(Qt::AlignCenter);
        l->setPixmap(glyph(g, 16, mutedColour(), parent->devicePixelRatioF()));
        return l;
    }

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

    model::NamedIds holdableRoles(const EditorContext& ctx, bool everyone) {
        model::NamedIds out;
        for (const auto& r : rolesHighFirst(ctx)) {
            if (r.isEveryone()) {
                if (everyone) out.append({ QStringLiteral("@everyone"), r.id });
                continue;
            }
            if (synapsys::model::isAssignable(r)) out.append({ r.name, r.id });
        }
        return out;
    }

    model::NamedIds whoRoles(const EditorContext& ctx, bool everyone) {
        // The owner's role too: chosen alone, it leaves something to the owner, who may always.
        model::NamedIds out;
        for (const auto& r : rolesHighFirst(ctx)) {
            if (r.isEveryone()) {
                if (everyone) out.prepend({ QStringLiteral("@everyone"), r.id });
            } else if (r.isOwner() || synapsys::model::isAssignable(r)) out.append({ r.name, r.id });
        }
        return out;
    }

    void fillRoles(QComboBox* combo, const EditorContext& ctx, quint64 chosen, bool everyone) {
        const QSignalBlocker hold(combo);
        combo->clear();
        combo->addItem(text("placeholder.chooseRole"), QString());

        for (const auto& [name, id] : holdableRoles(ctx, everyone)) combo->addItem(name, QString::number(id));
        chooseData(combo, chosen ? QString::number(chosen) : QString());
    }

    void fillChannels(QComboBox* combo, const model::NamedIds& channels, quint64 chosen) {
        const QSignalBlocker hold(combo);

        // Filled before the combo sees it, then handed over whole: a server's
        // hundreds of channels, once per step, were a signal and a relayout each.
        auto* model = new QStandardItemModel(combo);
        auto* none = new QStandardItem(text("placeholder.chooseChannel"));
        none->setData(QString(), Qt::UserRole);
        model->appendRow(none);
        appendChannelRows(model, channels);
        combo->setModel(model); // the one it had was its own, and goes with this
        chooseData(combo, chosen ? QString::number(chosen) : QString());
    }

    namespace {
        /** @brief A menu of ticks that stays open while one is clicked, so several roles go in at one opening. */
        class StayOpenMenu : public QMenu {
        public:
            using QMenu::QMenu;

        protected:
            void mouseReleaseEvent(QMouseEvent* event) override {
                QAction* action = actionAt(event->pos());
                if (action && action->isCheckable() && action->isEnabled()) {
                    action->trigger();
                    return;
                }
                QMenu::mouseReleaseEvent(event);
            }
        };
    }

    RoleSelect::RoleSelect(std::function<model::NamedIds()> offer, std::function<QString(quint64)> nameOf, QWidget* parent)
        : QComboBox(parent), offer_(std::move(offer)), nameOf_(std::move(nameOf)) {
        setObjectName(QStringLiteral("reflexPicker"));

        // As wide as its words at most, never wider than its row: a long list is cut with an ellipsis.
        setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        setMinimumContentsLength(8);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        addItem(QString());
        summarize();
    }

    void RoleSelect::setIds(const QVector<quint64>& ids) {
        ids_ = ids;
        summarize();
    }

    void RoleSelect::setEmptyText(const QString& text) {
        emptyText_ = text;
        summarize();
    }

    void RoleSelect::setMaxIds(int most) { most_ = most; }

    void RoleSelect::summarize() {
        QStringList names;
        for (quint64 id : std::as_const(ids_)) names << (nameOf_ ? nameOf_(id) : QString::number(id));
        const QString shown = names.isEmpty() ? emptyText_ : names.join(QStringLiteral(", "));
        setItemText(0, shown);
        setToolTip(ui::plainToolTip(shown));
        setAccessibleDescription(shown);
    }

    void RoleSelect::showPopup() {
        // On the heap and shown without waiting: if the editor is closed under it (the connection drops),
        // the menu goes with its parent instead of being deleted off the stack.
        auto* menu = new StayOpenMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->setMinimumWidth(width());

        // What is ticked and since gone is listed too, so it can be unticked.
        model::NamedIds listed = offer_ ? offer_() : model::NamedIds();
        for (quint64 id : std::as_const(ids_)) {
            const bool known = std::any_of(listed.cbegin(), listed.cend(), [id](const auto& r) { return r.id == id; });
            if (!known) listed.prepend({ nameOf_ ? nameOf_(id) : QString::number(id), id });
        }
        for (const auto& [name, id] : std::as_const(listed)) {
            QAction* action = menu->addAction(synapsys::ui::literalMnemonic(name));
            action->setCheckable(true);
            action->setChecked(ids_.contains(id));
            connect(action, &QAction::toggled, this, [this, id = id, action] {
                if (action->isChecked()) {
                    if (ids_.size() >= most_ && !ids_.contains(id)) {
                        const QSignalBlocker hold(action);
                        action->setChecked(false);
                        return;
                    }
                    if (!ids_.contains(id)) ids_.append(id);
                } else {
                    ids_.removeAll(id);
                }
                summarize();
                emit changed();
            });
        }
        if (listed.isEmpty()) menu->addAction(nothing_.isEmpty() ? text("look.dropdownNoRoles") : nothing_)->setEnabled(false);
        menu->popup(mapToGlobal(QPoint(0, height())));
    }

    void fillPostChannels(QComboBox* combo, const EditorContext& ctx, const model::NamedIds& channels, const QString& chosen) {
        const QSignalBlocker hold(combo);
        auto* model = new QStandardItemModel(combo);
        auto* none = new QStandardItem(text("placeholder.chooseChannel"));
        none->setData(QString(), Qt::UserRole);
        model->appendRow(none);

        // Where the run is, and what an earlier step made: by place, never by a value anyone typed.
        if (hasPlace(ctx.trigger) || ctx.inButton) {
            auto* here = new QStandardItem(text("step.channelHere"));
            here->setData(QStringLiteral("@here"), Qt::UserRole);
            model->appendRow(here);
        }
        if (!ctx.inButton) {
            auto* made = new QStandardItem(text("step.channelNew"));
            made->setData(QStringLiteral("@new"), Qt::UserRole);
            model->appendRow(made);
        }
        appendChannelRows(model, channels);
        combo->setModel(model);
        chooseData(combo, chosen);
    }

    void fillSubjects(QComboBox* combo, const EditorContext& ctx, const QString& chosen) {
        const QSignalBlocker hold(combo);
        combo->clear();

        // A command's member is whoever used it, as a message's and a reaction's is: offered once, as them.
        if (ctx.trigger != Trigger::Command && ctx.trigger != Trigger::Message && ctx.trigger != Trigger::Reaction
            && !countsMessages(ctx.trigger) && hasMember(ctx.trigger)) {
            const char* member = ctx.trigger == Trigger::MessageAction ? "subject.author"
                               : ctx.trigger == Trigger::MemberAction  ? "subject.picked"
                                                                       : "subject.member";
            combo->addItem(text(member), QStringLiteral("member"));
        }

        // Whoever pressed a button is the user of its steps; a schedule, a join wave, a calendar event are about nobody else.
        if (ctx.inButton) {
            combo->addItem(text("subject.presser"), QStringLiteral("user"));
        } else if (!hasMember(ctx.trigger)) {
            return;
        } else if (hasUser(ctx.trigger)) {
            combo->addItem(text(ctx.trigger == Trigger::Message || countsMessages(ctx.trigger) ? "subject.author"
                                : ctx.trigger == Trigger::Reaction ? "subject.reactor" : "subject.user"),
                           QStringLiteral("user"));
        }
        if (ctx.trigger == Trigger::Command)
            for (const OptionInfo& o : ctx.options)
                if (o.type == QLatin1String("member") && !o.name.isEmpty())
                    combo->addItem(text("value.option").arg(o.name), QStringLiteral("option.") + o.name);

        // A command's "member" is its user, so either key finds them.
        const int at = combo->findData(chosen);
        combo->setCurrentIndex(at >= 0 ? at : std::max(0, combo->findData(QStringLiteral("user"))));
    }

    // --- Pills ---

    IdPills::IdPills(std::function<QString(quint64)> nameOf, const QString& addLabel, QWidget* parent)
        : QWidget(parent), nameOf_(std::move(nameOf)), addLabel_(addLabel) {
        setObjectName(QStringLiteral("reflexPills"));
        auto* flow = new FlowLayout(this, 6);
        flow->setContentsMargins(0, 0, 0, 0);
        scheduleRebuild();
    }

    void IdPills::setIds(const QVector<quint64>& ids) {
        if (ids == ids_) return;
        ids_ = ids;
        scheduleRebuild();
    }

    void IdPills::setEmptyText(const QString& text) {
        if (text == emptyText_) return;
        emptyText_ = text;
        scheduleRebuild();
    }

    void IdPills::setCustomPicker(std::function<void(const QRect&, const QVector<quint64>&)> open) {
        customPicker_ = std::move(open);
    }

    void IdPills::addId(quint64 id) {
        if (id == 0 || ids_.contains(id) || ids_.size() >= kMaxListed) return;

        ids_.append(id);
        rebuild();
        emit changed();
    }

    void IdPills::refresh() {
        scheduleRebuild();
    }

    void IdPills::scheduleRebuild() {
        // A new editor sets ids, roles and its empty text one after another:
        // the pills are built once, when it is done.
        if (rebuildQueued_) return;
        rebuildQueued_ = true;
        QMetaObject::invokeMethod(this, [this] {
            if (rebuildQueued_) rebuild();
        }, Qt::QueuedConnection);
    }

    void IdPills::rebuild() {
        rebuildQueued_ = false;
        QLayout* flow = layout();
        synapsys::ui::clearLayout(flow);

        for (quint64 id : ids_) {
            auto* pill = RolePill::chip(nameOf_(id), QColor(), this);
            pill->addRemove(text("tooltip.removeFromList").arg(nameOf_(id)), this, [this, id] {
                ids_.removeAll(id);
                rebuild();
                emit changed();
            });
            flow->addWidget(pill);
        }
        // Everything as tall as a pill, centred in it, so a line reads level whatever is on it.
        constexpr int kPillHeight = 22;
        if (ids_.isEmpty() && !emptyText_.isEmpty()) {
            QLabel* none = word(emptyText_, this);
            none->setFixedHeight(kPillHeight);
            none->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            flow->addWidget(none);
        }

        auto* holder = new QWidget(this);
        holder->setObjectName(QStringLiteral("reflexSentence"));
        holder->setFixedHeight(kPillHeight);
        auto* centred = new QVBoxLayout(holder);
        centred->setContentsMargins(0, 0, 0, 0);
        auto* plus = new QPushButton(QStringLiteral("+"), holder);
        plus->setObjectName(QStringLiteral("memberCardAdd"));
        plus->setCursor(Qt::PointingHandCursor);
        plus->setToolTip(addLabel_);
        plus->setAccessibleName(addLabel_);
        plus->setEnabled(ids_.size() < kMaxListed);
        connect(plus, &QPushButton::clicked, this, [this, plus] {
            if (customPicker_) customPicker_(QRect(plus->mapToGlobal(QPoint(0, 0)), plus->size()), ids_);
        });
        centred->addWidget(plus, 0, Qt::AlignVCenter);
        flow->addWidget(holder);
    }

    // --- Conditions ---

    ConditionRow::ConditionRow(EditorContext* ctx, const QJsonObject& condition, QWidget* parent) : QWidget(parent), ctx_(ctx) {
        setObjectName(QStringLiteral("reflexSentence"));
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        rebuild(condition);
    }

    void ConditionRow::refreshContext() {
        rebuild(condition());
    }

    void ConditionRow::rebuild(const QJsonObject& condition) {
        building_ = true;
        if (line_) {
            line_->hide();
            line_->deleteLater();
        }
        auto* grid = new FieldGrid(this, true);
        line_ = grid;
        layout()->addWidget(line_);
        about_ = verb_ = role_ = age_ = value_ = nullptr;
        operand_ = nullptr;
        channels_ = nullptr;

        // What it is about: a member, a value, or where it was used.
        const QString kind = condition.value("kind").toString(QStringLiteral("has_role"));
        about_ = picker(this);
        fillSubjects(about_, *ctx_, condition.value("subject").toString(QStringLiteral("member")));
        about_->addItem(text("condition.aValue"), QStringLiteral("value"));
        if (hasPlace(ctx_->trigger)) about_->addItem(text("condition.theChannel"), QStringLiteral("channel"));
        if (kind == QLatin1String("compare")) chooseData(about_, QStringLiteral("value"));
        if (kind == QLatin1String("in_channel")) chooseData(about_, QStringLiteral("channel"));
        grid->addField(text("field.who"), about_);

        const QString about = about_->currentData().toString();
        if (about == QLatin1String("value")) {
            value_ = picker(this);
            for (const auto& group : valueGroups(ctx_->trigger, ctx_->options, ctx_->saved, -1, false, ctx_->madeChannel))
                for (const ValueInfo& info : group.second)
                    if (info.key != QLatin1String("channel:")) value_->addItem(info.label, info.key);
            chooseData(value_, condition.value("value").toString());
            grid->addField(text("field.value"), value_);

            verb_ = picker(this);
            for (const char* op : { "is", "is_not", "contains", "at_least", "at_most" })
                verb_->addItem(text(QStringLiteral("op.%1").arg(QLatin1String(op)).toLatin1().constData()), QString::fromLatin1(op));
            chooseData(verb_, condition.value("op").toString(QStringLiteral("is")));
            grid->addField(text("field.is"), verb_);

            operand_ = new QLineEdit(condition.value("operand").toString(), this);
            operand_->setObjectName(QStringLiteral("reflexField"));
            operand_->setMaxLength(kMaxOperand);
            operand_->setPlaceholderText(text("placeholder.operand"));
            operand_->setAccessibleName(text("field.comparedWith"));
            grid->addField(text("field.comparedWith"), operand_);
            connect(operand_, &QLineEdit::textEdited, this, &ConditionRow::changed);
        } else if (about == QLatin1String("channel")) {
            const auto channels = ctx_->trigger == Trigger::MessageAction ? ctx_->postChannels : ctx_->chatChannels;
            const Names names = ctx_->names;
            channels_ = new RoleSelect([channels] { return channels; },
                                       [names](quint64 id) { return names.channel ? names.channel(id) : QString(); }, this);
            channels_->setNothingToPickText(text("label.noChannels"));
            channels_->setEmptyText(text("label.everyChatChannel"));

            QVector<quint64> ids;
            for (const QJsonValue& id : condition.value("channels").toArray()) ids.append(id.toString().toULongLong());
            channels_->setIds(ids);
            grid->addField(text("field.inOneOf"), channels_, true);
            connect(channels_, &RoleSelect::changed, this, &ConditionRow::changed);
        } else {
            verb_ = picker(this);
            verb_->addItem(text("condition.hasRole"), QStringLiteral("has_role"));
            verb_->addItem(text("condition.lacksRole"), QStringLiteral("lacks_role"));
            verb_->addItem(text("condition.olderThan"), QStringLiteral("age_at_least"));
            verb_->addItem(text("condition.newerThan"), QStringLiteral("age_at_most"));

            const QString verb = kind == QLatin1String("account_age")
                ? (condition.value("op").toString() == QLatin1String("at_most") ? QStringLiteral("age_at_most") : QStringLiteral("age_at_least"))
                : kind;
            chooseData(verb_, verb);
            grid->addField(text("field.is"), verb_);

            if (verb_->currentData().toString().startsWith(QLatin1String("age_"))) {
                age_ = picker(this);
                for (int seconds : kAges) age_->addItem(TimeText::length(seconds), seconds);
                chooseData(age_, condition.value("seconds").toInt(86400));
                grid->addField(text("field.age"), age_);
            } else {
                role_ = picker(this);
                fillRoles(role_, *ctx_, condition.value("role").toString().toULongLong());
                grid->addField(text("field.role"), role_);
            }
        }

        // A choice that changes the shape builds it again; any other is only a change.
        for (QComboBox* c : { about_, verb_ }) {
            if (!c) continue;
            connect(c, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
                if (building_) return;
                QMetaObject::invokeMethod(this, [this] {
                    rebuild(this->condition());
                    emit changed();
                }, Qt::QueuedConnection);
            });
        }
        for (QComboBox* c : { role_, age_, value_ })
            if (c) connect(c, qOverload<int>(&QComboBox::currentIndexChanged), this, &ConditionRow::changed);
        building_ = false;
    }

    QJsonObject ConditionRow::condition() const {
        const QString about = about_ ? about_->currentData().toString() : QStringLiteral("member");
        if (about == QLatin1String("value"))
            return QJsonObject{ {"kind", "compare"}, {"value", value_ ? value_->currentData().toString() : QString()},
                                {"op", verb_ ? verb_->currentData().toString() : QStringLiteral("is")},
                                {"operand", operand_ ? operand_->text() : QString()} };
        if (about == QLatin1String("channel")) {
            QJsonArray ids;
            for (quint64 id : channels_ ? channels_->ids() : QVector<quint64>()) ids.append(QString::number(id));
            return QJsonObject{ {"kind", "in_channel"}, {"channels", ids} };
        }

        const QString verb = verb_ ? verb_->currentData().toString() : QStringLiteral("has_role");
        if (verb.startsWith(QLatin1String("age_")))
            return QJsonObject{ {"kind", "account_age"}, {"subject", about},
                                {"op", verb == QLatin1String("age_at_most") ? "at_most" : "at_least"},
                                {"seconds", age_ ? age_->currentData().toInt() : 86400} };
        return QJsonObject{ {"kind", verb}, {"subject", about}, {"role", role_ ? role_->currentData().toString() : QString()} };
    }

    // --- Words ---

    WordsBox::WordsBox(EditorContext* ctx, const QJsonObject& step, QWidget* parent) : QWidget(parent), ctx_(ctx) {
        setObjectName(QStringLiteral("reflexWords"));
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(6);

        boxes_ = new QVBoxLayout;
        boxes_->setSpacing(6);
        v->addLayout(boxes_);

        const QJsonArray choices = step.value("choices").toArray();
        if (choices.isEmpty()) addBox(step.value("text").toString());
        for (const QJsonValue& c : choices) addBox(c.toString());

        another_ = linkButton(text("button.addAnotherText"), this);
        v->addWidget(another_, 0, Qt::AlignLeft);
        connect(another_, &QPushButton::clicked, this, [this] {
            addBox(QString());
            edits_.last()->setFocus();
            refresh();
            emit changed();
        });

        // How the words are chosen and who they ping are fields of the card, set beside this box.
        mode_ = picker(this);
        mode_->addItem(text("words.one"), QStringLiteral("one"));
        mode_->addItem(text("words.random"), QStringLiteral("random"));
        chooseData(mode_, choices.isEmpty() ? QStringLiteral("one") : QStringLiteral("random"));
        pings_ = picker(this);
        pings_->addItem(text("pings.member"), QStringLiteral("member"));
        pings_->addItem(text("pings.none"), QStringLiteral("none"));
        chooseData(pings_, step.value("pings").toString(QStringLiteral("member")));

        connect(mode_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
            // Back to one: the first text stays, the others go.
            if (mode_->currentData().toString() == QLatin1String("one"))
                while (edits_.size() > 1) {
                    ReflexValueEdit* last = edits_.takeLast();
                    last->parentWidget()->hide();
                    last->parentWidget()->deleteLater();
                }
            refresh();
            emit changed();
        });
        connect(pings_, qOverload<int>(&QComboBox::currentIndexChanged), this, &WordsBox::changed);
        refresh();
    }

    void WordsBox::setCounter(QLabel* counter) {
        counter_ = counter;
        refresh();
    }

    void WordsBox::addBox(const QString& template_) {
        auto* row = new QWidget(this);
        row->setObjectName(QStringLiteral("reflexWordsRow"));
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(6);

        auto* edit = new ReflexValueEdit(row);
        edit->setNames(ctx_->names);
        edit->setTemplate(template_);
        edit->setAccessibleName(text("label.message"));
        h->addWidget(edit, 1);

        // In a list of several, each can go again.
        auto* remove = new QToolButton(row);
        remove->setObjectName(QStringLiteral("reflexStepMenu"));
        remove->setIcon(QIcon(glyph(Glyph::Close, 14, mutedColour(), devicePixelRatioF())));
        remove->setToolTip(text("tooltip.removeText"));
        remove->setAccessibleName(text("tooltip.removeText"));
        h->addWidget(remove, 0, Qt::AlignTop);
        connect(remove, &QToolButton::clicked, this, [this, row, edit] {
            if (edits_.size() <= 1) return;
            edits_.removeAll(edit);
            row->hide();
            row->deleteLater();
            refresh();
            emit changed();
        });

        connect(edit, &QTextEdit::textChanged, this, [this] {
            refresh();
            emit changed();
        });
        connect(edit, &ReflexValueEdit::focused, this, [this, edit] {
            if (ctx_->textFocused) ctx_->textFocused(edit);
        });
        boxes_->addWidget(row);
        edits_.append(edit);
    }

    void WordsBox::refresh() {
        const bool random = mode_ && mode_->currentData().toString() == QLatin1String("random");
        if (another_) {
            another_->setVisible(random);
            another_->setEnabled(edits_.size() < kMaxChoices);
        }
        for (ReflexValueEdit* e : edits_)
            if (QWidget* remove = e->parentWidget()->findChild<QToolButton*>()) remove->setVisible(random && edits_.size() > 1);

        // Counted as the server counts it: each text as written, values in braces.
        if (!counter_) return;
        int longest = 0;
        for (ReflexValueEdit* e : edits_) longest = std::max(longest, e->templateLength());
        const QString counted = random ? text("label.counterChoices").arg(edits_.size()).arg(longest).arg(kMaxTextLength)
                                       : text("label.counter").arg(longest).arg(kMaxTextLength);
        if (counter_->text() != counted) counter_->setText(counted);

        // Restyled only when it crosses the limit, not on every key.
        const bool over = longest > kMaxTextLength;
        if (counter_->property("over").toBool() != over) {
            synapsys::ui::setStyleProperty(counter_, "over", over);
        }
    }

    void WordsBox::write(QJsonObject& step) const {
        if (mode_->currentData().toString() == QLatin1String("random")) {
            QJsonArray choices;
            for (ReflexValueEdit* e : edits_) choices.append(e->templateText());
            step["choices"] = choices;
        } else {
            step["text"] = edits_.isEmpty() ? QString() : edits_.first()->templateText();
        }
        step["pings"] = pings_->currentData().toString();
    }

    ReflexValueEdit* WordsBox::firstBox() const {
        return edits_.isEmpty() ? nullptr : edits_.first();
    }

    // --- Options ---

    OptionsTable::OptionsTable(QWidget* parent) : QFrame(parent) {
        setObjectName(QStringLiteral("reflexOptions"));
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(8);
        rows_ = new QVBoxLayout;
        rows_->setSpacing(8);
        v->addLayout(rows_);

        add_ = linkButton(text("button.addOption"), this);
        v->addWidget(add_, 0, Qt::AlignLeft);
        connect(add_, &QPushButton::clicked, this, [this] {
            addRow(QJsonObject{ {"type", "text"} });
            list_.last().name->setFocus();
            emit changed();
        });
    }

    void OptionsTable::setOptions(const QJsonArray& options) {
        for (const Row& r : list_) {
            r.row->hide();
            r.row->deleteLater();
        }
        list_.clear();
        for (const QJsonValue& o : options) addRow(o.toObject());
        add_->setEnabled(list_.size() < kMaxOptions);
    }

    void OptionsTable::addRow(const QJsonObject& option) {
        // A sub-card: its title and remove button, then its fields, as every part of the editor has them.
        Row r;
        auto* card = new QFrame(this);
        card->setObjectName(QStringLiteral("reflexSub"));
        r.row = card;
        auto* v = new QVBoxLayout(card);
        v->setContentsMargins(10, 6, 6, 8);
        v->setSpacing(6);

        auto* head = new QHBoxLayout;
        head->setSpacing(8);
        auto* title = new QLabel(text("option.title"), card);
        title->setObjectName(QStringLiteral("reflexStepTitle"));
        head->addWidget(title, 1);
        auto* remove = new QToolButton(card);
        remove->setObjectName(QStringLiteral("reflexStepMenu"));
        remove->setIcon(QIcon(glyph(Glyph::Close, 14, mutedColour(), devicePixelRatioF())));
        remove->setToolTip(text("tooltip.removeOption"));
        remove->setAccessibleName(text("tooltip.removeOption"));
        head->addWidget(remove, 0, Qt::AlignTop);
        v->addLayout(head);

        auto* grid = new FieldGrid(card, true);
        r.grid = grid;
        v->addWidget(grid);

        // A name as the command list shows it: lower case, no spaces.
        r.name = new QLineEdit(option.value("name").toString(), card);
        r.name->setObjectName(QStringLiteral("reflexField"));
        r.name->setMaxLength(kMaxCommandName);
        r.name->setPlaceholderText(text("placeholder.optionName"));
        r.name->setAccessibleName(text("placeholder.optionName"));
        r.name->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[a-z0-9_-]{0,32}")), r.name));
        grid->addField(text("option.name"), r.name);

        r.type = picker(card);
        for (const char* type : { "text", "number", "member", "role", "channel", "choice", "yesno" })
            r.type->addItem(text(QStringLiteral("optionType.%1").arg(QLatin1String(type)).toLatin1().constData()), QString::fromLatin1(type));
        chooseData(r.type, option.value("type").toString(QStringLiteral("text")));
        grid->addField(text("option.type"), r.type);

        // A box to tick: the person must fill it in. Set after what the type asks for, in buildRule().
        r.required = new QCheckBox(text("label.requiredBox"), card);
        r.required->setChecked(option.value("required").toBool());

        rows_->addWidget(r.row);
        list_.append(r);
        buildRule(list_.last(), option);
        add_->setEnabled(list_.size() < kMaxOptions);

        QWidget* row = r.row;
        connect(r.name, &QLineEdit::textEdited, this, &OptionsTable::changed);
        connect(r.required, &QCheckBox::toggled, this, &OptionsTable::changed);
        connect(r.type, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, row] {
            for (Row& each : list_)
                if (each.row == row) buildRule(each, QJsonObject{ {"type", each.type->currentData().toString()} });
            emit changed();
        });
        connect(remove, &QToolButton::clicked, this, [this, row] {
            for (int i = 0; i < list_.size(); ++i)
                if (list_[i].row == row) list_.removeAt(i);
            row->hide();
            row->deleteLater();
            add_->setEnabled(list_.size() < kMaxOptions);
            emit changed();
        });
    }

    void OptionsTable::buildRule(Row& r, const QJsonObject& option) {
        // What the type asks for, in the card's own grid: the old fields go, then the new ones, then the ticks.
        FieldGrid* grid = r.grid;
        for (QWidget* w : std::as_const(r.ruleItems)) {
            w->hide();
            w->deleteLater();
        }
        r.ruleItems.clear();
        grid->release(r.required);
        if (r.flag) {
            r.flag->hide();
            r.flag->deleteLater();
        }
        r.first = r.second = nullptr;
        r.flag = nullptr;

        const auto box = [&](const QString& value, const QString& label, bool full = false) {
            auto* f = new QLineEdit(value, r.row);
            f->setObjectName(QStringLiteral("reflexField"));
            f->setAccessibleName(label);
            connect(f, &QLineEdit::textEdited, this, &OptionsTable::changed);
            r.ruleItems.append(grid->addField(label, f, full));
            return f;
        };
        const auto number = [](const QJsonValue& v) { return v.isDouble() ? QString::number(v.toInteger()) : QString(); };

        const QString type = r.type->currentData().toString();
        if (type == QLatin1String("text")) {
            r.first = box(QString::number(option.value("maxLength").toInt(kDefaultOptionText)), text("rule.fieldLongest"));
            r.first->setValidator(new QIntValidator(1, kMaxOptionText, r.first));
        } else if (type == QLatin1String("number")) {
            r.first = box(number(option.value("min")), text("rule.fieldLeast"));
            r.first->setPlaceholderText(text("rule.any"));
            r.second = box(number(option.value("max")), text("rule.fieldMost"));
            r.second->setPlaceholderText(text("rule.any"));
            for (QLineEdit* f : { r.first, r.second })
                f->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("-?[0-9]{0,10}")), f));
        } else if (type == QLatin1String("choice")) {
            QStringList choices;
            for (const QJsonValue& c : option.value("choices").toArray()) choices << c.toString();
            r.first = box(choices.join(QStringLiteral(", ")), text("rule.fieldChoices"), true);
            r.first->setToolTip(text("rule.choicesTip"));
        } else if (type != QLatin1String("member")) {
            auto* note = new QLabel(text(QStringLiteral("rule.%1").arg(type).toLatin1().constData()), r.row);
            note->setObjectName(QStringLiteral("reflexHint"));
            note->setWordWrap(true);
            grid->addWidget(note, true);
            r.ruleItems.append(note);
        }

        // Required, and for a member whether they may pick themselves: level with the boxes beside them, or side by side.
        grid->addField(QString(), r.required);
        if (type == QLatin1String("member")) {
            r.flag = new QCheckBox(text("rule.notSelf"), r.row);
            r.flag->setChecked(option.value("notSelf").toBool());
            connect(r.flag, &QCheckBox::toggled, this, &OptionsTable::changed);
            grid->addField(QString(), r.flag);
        }
    }

    QJsonObject OptionsTable::optionOf(const Row& r) const {
        const QString type = r.type->currentData().toString();
        QJsonObject o{ {"name", r.name->text().trimmed()}, {"type", type} };
        if (r.required->isChecked()) o["required"] = true;

        if (type == QLatin1String("text") && r.first && !r.first->text().isEmpty()) {
            o["maxLength"] = r.first->text().toInt();
        } else if (type == QLatin1String("number")) {
            if (r.first && !r.first->text().isEmpty() && r.first->text() != QLatin1String("-")) o["min"] = r.first->text().toLongLong();
            if (r.second && !r.second->text().isEmpty() && r.second->text() != QLatin1String("-")) o["max"] = r.second->text().toLongLong();
        } else if (type == QLatin1String("member") && r.flag && r.flag->isChecked()) {
            o["notSelf"] = true;
        } else if (type == QLatin1String("choice") && r.first) {
            QJsonArray choices;
            for (const QString& c : r.first->text().split(QLatin1Char(','), Qt::SkipEmptyParts))
                if (!c.trimmed().isEmpty()) choices.append(c.trimmed());
            o["choices"] = choices;
        }
        return o;
    }

    QJsonArray OptionsTable::options() const {
        QJsonArray out;
        for (const Row& r : list_) out.append(optionOf(r));
        return out;
    }

    QVector<OptionInfo> OptionsTable::infos() const {
        QVector<OptionInfo> out;
        for (const Row& r : list_) out.append({ r.name->text().trimmed(), r.type->currentData().toString() });
        return out;
    }

}
