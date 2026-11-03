#include "ReflexParts.h"

#include "ReflexMedia.h"
#include "src/theme/DisplayPrefs.h"

#include "ReflexLook.h"
#include "ReflexValueEdit.h"
#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/ui/PlainText.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/MemberCard/RolePicker.h"
#include "src/ui/components/elements/MemberCard/RolePill.h"

#include <QCheckBox>
#include <QComboBox>
#include <QPointer>
#include <QStandardItemModel>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <limits>

namespace synapsys::ui::reflexes {

    namespace {
        /**
         * @brief The steps built by the load going on, in every list under it, so one budget covers them all.
         *
         * Loads run on the GUI thread, one at a time; a list built inside a step card is part of its parent's.
         */
        int gLoadDepth = 0;
        int gLoaded = 0;

        /** @brief How long an account must be, or may be, as the menu offers it. */
        const QVector<int> kAges = { 3600, 86400, 7 * 86400, 30 * 86400, 90 * 86400, 365 * 86400 };

        /** @brief How long a given role lasts, as the menu offers it. */
        const QVector<int> kRoleLengths = { 0, 600, 3600, 6 * 3600, 86400, 7 * 86400, 30 * 86400 };

        QColor muted() {
            return synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted"));
        }

        void choose(QComboBox* combo, const QVariant& data) {
            combo->setCurrentIndex(std::max(0, combo->findData(data)));
        }

        /** @brief Restyles a widget whose dynamic property changed. */
        void repolish(QWidget* w) {
            w->style()->unpolish(w);
            w->style()->polish(w);
        }

        /** @brief A small text button in a sentence: "+ Add a condition". */
        QPushButton* link(const QString& text, QWidget* parent) {
            auto* b = new QPushButton(text, parent);
            b->setObjectName(QStringLiteral("reflexLink"));
            b->setCursor(Qt::PointingHandCursor);
            b->setMinimumHeight(kLineHeight);
            return b;
        }
    }

    // --- Pieces ---

    QPushButton* linkButton(const QString& text, QWidget* parent) { return link(text, parent); }
    void chooseData(QComboBox* combo, const QVariant& data) { choose(combo, data); }
    QColor mutedColour() { return muted(); }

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
        l->setPixmap(glyph(g, 16, muted(), parent->devicePixelRatioF()));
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

    QVector<QPair<QString, quint64>> holdableRoles(const EditorContext& ctx, bool everyone) {
        QVector<synapsys::model::RoleDef> roles = ctx.session ? ctx.session->roles() : QVector<synapsys::model::RoleDef>();
        std::sort(roles.begin(), roles.end(), [](const auto& a, const auto& b) { return a.position > b.position; });
        QVector<QPair<QString, quint64>> out;
        for (const auto& r : roles) {
            if (r.isEveryone()) {
                if (everyone) out.append({ QStringLiteral("@everyone"), r.id });
                continue;
            }
            if (synapsys::model::isAssignable(r)) out.append({ r.name, r.id });
        }
        return out;
    }

    QVector<QPair<QString, quint64>> whoRoles(const EditorContext& ctx, bool everyone) {
        // The owner's role too: chosen alone, it leaves something to the owner, who may always.
        QVector<synapsys::model::RoleDef> roles = ctx.session ? ctx.session->roles() : QVector<synapsys::model::RoleDef>();
        std::sort(roles.begin(), roles.end(), [](const auto& a, const auto& b) { return a.position > b.position; });
        QVector<QPair<QString, quint64>> out;
        for (const auto& r : roles) {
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

        // The roles that can be held, highest first, as the roles list shows them.
        QVector<synapsys::model::RoleDef> roles = ctx.session ? ctx.session->roles() : QVector<synapsys::model::RoleDef>();
        std::sort(roles.begin(), roles.end(), [](const auto& a, const auto& b) { return a.position > b.position; });
        for (const auto& r : roles) {
            if (r.isEveryone()) {
                if (everyone) combo->addItem(QStringLiteral("@everyone"), QString::number(r.id));
                continue;
            }
            if (synapsys::model::isAssignable(r)) combo->addItem(r.name, QString::number(r.id));
        }
        choose(combo, chosen ? QString::number(chosen) : QString());
    }

    void fillChannels(QComboBox* combo, const QVector<QPair<QString, quint64>>& channels, quint64 chosen) {
        const QSignalBlocker hold(combo);

        // Filled before the combo sees it, then handed over whole: a server's
        // hundreds of channels, once per step, were a signal and a relayout each.
        auto* model = new QStandardItemModel(combo);
        auto* none = new QStandardItem(text("placeholder.chooseChannel"));
        none->setData(QString(), Qt::UserRole);
        model->appendRow(none);
        for (const auto& [name, id] : channels) {
            auto* item = new QStandardItem(QLatin1Char('#') + name);
            item->setData(QString::number(id), Qt::UserRole);
            model->appendRow(item);
        }
        combo->setModel(model); // the one it had was its own, and goes with this
        choose(combo, chosen ? QString::number(chosen) : QString());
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

    RoleSelect::RoleSelect(std::function<QVector<QPair<QString, quint64>>()> offer, std::function<QString(quint64)> nameOf, QWidget* parent)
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
        setToolTip(shown);
        setAccessibleDescription(shown);
    }

    void RoleSelect::showPopup() {
        StayOpenMenu menu(this);
        menu.setMinimumWidth(width());

        // What is ticked and since gone is listed too, so it can be unticked.
        QVector<QPair<QString, quint64>> listed = offer_ ? offer_() : QVector<QPair<QString, quint64>>();
        for (quint64 id : std::as_const(ids_)) {
            const bool known = std::any_of(listed.cbegin(), listed.cend(), [id](const auto& r) { return r.second == id; });
            if (!known) listed.prepend({ nameOf_ ? nameOf_(id) : QString::number(id), id });
        }
        for (const auto& [name, id] : std::as_const(listed)) {
            QAction* action = menu.addAction(name);
            action->setCheckable(true);
            action->setChecked(ids_.contains(id));
            connect(action, &QAction::toggled, this, [this, id, action] {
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
        if (listed.isEmpty()) menu.addAction(text("look.dropdownNoRoles"))->setEnabled(false);
        menu.exec(mapToGlobal(QPoint(0, height())));
    }

    void fillPostChannels(QComboBox* combo, const EditorContext& ctx, const QVector<QPair<QString, quint64>>& channels, const QString& chosen) {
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
        for (const auto& [name, id] : channels) {
            auto* item = new QStandardItem(QLatin1Char('#') + name);
            item->setData(QString::number(id), Qt::UserRole);
            model->appendRow(item);
        }
        combo->setModel(model);
        choose(combo, chosen);
    }

    void fillSubjects(QComboBox* combo, const EditorContext& ctx, const QString& chosen) {
        const QSignalBlocker hold(combo);
        combo->clear();

        // A command's member is whoever used it, as a message's and a reaction's is: offered once, as them.
        if (ctx.trigger != QLatin1String("command") && ctx.trigger != QLatin1String("message") && ctx.trigger != QLatin1String("reaction")
            && !countsMessages(ctx.trigger) && hasMember(ctx.trigger)) {
            const char* member = ctx.trigger == QLatin1String("message_action") ? "subject.author"
                               : ctx.trigger == QLatin1String("member_action")  ? "subject.picked"
                                                                                : "subject.member";
            combo->addItem(text(member), QStringLiteral("member"));
        }

        // Whoever pressed a button is the user of its steps; a schedule, a join wave, a calendar event are about nobody else.
        if (ctx.inButton) {
            combo->addItem(text("subject.presser"), QStringLiteral("user"));
        } else if (!hasMember(ctx.trigger)) {
            return;
        } else if (hasUser(ctx.trigger)) {
            combo->addItem(text(ctx.trigger == QLatin1String("message") || countsMessages(ctx.trigger) ? "subject.author"
                                : ctx.trigger == QLatin1String("reaction") ? "subject.reactor" : "subject.user"),
                           QStringLiteral("user"));
        }
        if (ctx.trigger == QLatin1String("command"))
            for (const OptionInfo& o : ctx.options)
                if (o.type == QLatin1String("member") && !o.name.isEmpty())
                    combo->addItem(text("value.option").arg(o.name), QStringLiteral("option.") + o.name);

        // A command's "member" is its user, so either key finds them.
        const int at = combo->findData(chosen);
        combo->setCurrentIndex(at >= 0 ? at : std::max(0, combo->findData(QStringLiteral("user"))));
    }

    // --- Pills ---

    IdPills::IdPills(std::function<QVector<QPair<QString, quint64>>()> offer, std::function<QString(quint64)> nameOf,
                     const QString& addLabel, QWidget* parent)
        : QWidget(parent), offer_(std::move(offer)), nameOf_(std::move(nameOf)), addLabel_(addLabel) {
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

    void IdPills::pickRolesFrom(std::function<QVector<synapsys::model::RoleDef>()> everyRole) {
        everyRole_ = std::move(everyRole);
        if (!picker_) {
            picker_ = new RolePicker(this);
            connect(picker_, &RolePicker::picked, this, [this](const QVector<quint64>& roleIds) {
                for (quint64 id : roleIds)
                    if (!ids_.contains(id) && ids_.size() < kMaxListed) ids_.append(id);
                rebuild();
                emit changed();
            });
        }
        scheduleRebuild();
    }

    void IdPills::rebuild() {
        rebuildQueued_ = false;
        QLayout* flow = layout();
        while (QLayoutItem* item = flow->takeAt(0)) {
            if (QWidget* w = item->widget()) {
                w->hide();
                w->deleteLater();
            }
            delete item;
        }

        // Roles in their own colour, as the member card shows them; channels plain.
        QHash<quint64, quint32> colours;
        if (everyRole_)
            for (const synapsys::model::RoleDef& r : everyRole_()) colours.insert(r.id, r.color);
        for (quint64 id : ids_) {
            const quint32 colour = colours.value(id, 0);
            auto* pill = new RolePill(nameOf_(id), colour ? QColor::fromRgb(colour) : QColor(), [this, id] {
                ids_.removeAll(id);
                rebuild();
                emit changed();
            }, this);
            pill->setRemoveTip(text("tooltip.removeFromList").arg(nameOf_(id)));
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
            // Something else to pick from, with a popup of its own.
            if (customPicker_) {
                customPicker_(QRect(plus->mapToGlobal(QPoint(0, 0)), plus->size()), ids_);
                return;
            }

            // Roles in the picker, grouped under their dividers, several at a time; @everyone heads the list.
            if (picker_ && everyRole_) {
                QVector<quint64> offered;
                for (const auto& [name, id] : offer_())
                    if (!ids_.contains(id)) offered.append(id);
                if (offered.isEmpty()) return;
                QVector<synapsys::model::RoleDef> roles = everyRole_();
                for (synapsys::model::RoleDef& r : roles)
                    if (r.isEveryone()) {
                        r.name = QStringLiteral("@everyone");
                        r.position = std::numeric_limits<int>::max();
                    }
                picker_->popUp(roles, offered, QRect(plus->mapToGlobal(QPoint(0, 0)), plus->size()));
                return;
            }

            QMenu menu(plus);
            for (const auto& [name, id] : offer_())
                if (!ids_.contains(id))
                    menu.addAction(synapsys::ui::literalMnemonic(name), this, [this, id = id] {
                        ids_.append(id);
                        rebuild();
                        emit changed();
                    });
            if (menu.isEmpty()) return;
            menu.exec(plus->mapToGlobal(QPoint(0, plus->height())));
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
        line_ = sentence(this);
        layout()->addWidget(line_);
        auto* flow = line_->layout();
        about_ = verb_ = role_ = age_ = value_ = nullptr;
        operand_ = nullptr;
        channels_ = nullptr;

        // What it is about: a member, a value, or where it was used.
        const QString kind = condition.value("kind").toString(QStringLiteral("has_role"));
        about_ = picker(line_);
        fillSubjects(about_, *ctx_, condition.value("subject").toString(QStringLiteral("member")));
        about_->addItem(text("condition.aValue"), QStringLiteral("value"));
        if (hasPlace(ctx_->trigger)) about_->addItem(text("condition.theChannel"), QStringLiteral("channel"));
        if (kind == QLatin1String("compare")) choose(about_, QStringLiteral("value"));
        if (kind == QLatin1String("in_channel")) choose(about_, QStringLiteral("channel"));
        flow->addWidget(about_);

        const QString about = about_->currentData().toString();
        if (about == QLatin1String("value")) {
            value_ = picker(line_);
            for (const auto& group : valueGroups(ctx_->trigger, ctx_->options, ctx_->saved, -1, false, ctx_->madeChannel))
                for (const ValueInfo& info : group.second)
                    if (info.key != QLatin1String("channel:")) value_->addItem(info.label, info.key);
            choose(value_, condition.value("value").toString());
            flow->addWidget(value_);

            verb_ = picker(line_);
            for (const char* op : { "is", "is_not", "contains", "at_least", "at_most" })
                verb_->addItem(text(QStringLiteral("op.%1").arg(QLatin1String(op)).toLatin1().constData()), QString::fromLatin1(op));
            choose(verb_, condition.value("op").toString(QStringLiteral("is")));
            flow->addWidget(verb_);

            operand_ = new QLineEdit(condition.value("operand").toString(), line_);
            operand_->setObjectName(QStringLiteral("reflexField"));
            operand_->setMaxLength(kMaxOperand);
            operand_->setPlaceholderText(text("placeholder.operand"));
            operand_->setAccessibleName(text("placeholder.operand"));
            operand_->setFixedWidth(150);
            flow->addWidget(operand_);
            connect(operand_, &QLineEdit::textEdited, this, &ConditionRow::changed);
        } else if (about == QLatin1String("channel")) {
            flow->addWidget(word(text("condition.isOneOf"), line_));
            const auto channels = ctx_->trigger == QLatin1String("message_action") ? ctx_->postChannels : ctx_->chatChannels;
            const Names names = ctx_->names;
            channels_ = new IdPills([channels] { return channels; },
                                    [names](quint64 id) { return names.channel ? names.channel(id) : QString(); },
                                    text("tooltip.addChannel"), line_);

            QVector<quint64> ids;
            for (const QJsonValue& id : condition.value("channels").toArray()) ids.append(id.toString().toULongLong());
            channels_->setIds(ids);
            flow->addWidget(channels_);
            connect(channels_, &IdPills::changed, this, &ConditionRow::changed);
        } else {
            verb_ = picker(line_);
            verb_->addItem(text("condition.hasRole"), QStringLiteral("has_role"));
            verb_->addItem(text("condition.lacksRole"), QStringLiteral("lacks_role"));
            verb_->addItem(text("condition.olderThan"), QStringLiteral("age_at_least"));
            verb_->addItem(text("condition.newerThan"), QStringLiteral("age_at_most"));

            const QString verb = kind == QLatin1String("account_age")
                ? (condition.value("op").toString() == QLatin1String("at_most") ? QStringLiteral("age_at_most") : QStringLiteral("age_at_least"))
                : kind;
            choose(verb_, verb);
            flow->addWidget(verb_);

            if (verb_->currentData().toString().startsWith(QLatin1String("age_"))) {
                age_ = picker(line_);
                for (int seconds : kAges) age_->addItem(lengthText(seconds), seconds);
                choose(age_, condition.value("seconds").toInt(86400));
                flow->addWidget(age_);
            } else {
                role_ = picker(line_);
                fillRoles(role_, *ctx_, condition.value("role").toString().toULongLong());
                flow->addWidget(role_);
            }
        }

        // A choice that changes the sentence's shape builds it again; any other is only a change.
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

        another_ = link(text("button.addAnotherText"), this);
        v->addWidget(another_, 0, Qt::AlignLeft);
        connect(another_, &QPushButton::clicked, this, [this] {
            addBox(QString());
            edits_.last()->setFocus();
            refresh();
            emit changed();
        });

        QWidget* under = sentence(this);
        mode_ = picker(under);
        mode_->addItem(text("words.one"), QStringLiteral("one"));
        mode_->addItem(text("words.random"), QStringLiteral("random"));
        choose(mode_, choices.isEmpty() ? QStringLiteral("one") : QStringLiteral("random"));
        under->layout()->addWidget(mode_);
        pings_ = picker(under);
        pings_->addItem(text("pings.member"), QStringLiteral("member"));
        pings_->addItem(text("pings.none"), QStringLiteral("none"));
        choose(pings_, step.value("pings").toString(QStringLiteral("member")));
        under->layout()->addWidget(pings_);
        counter_ = new QLabel(under);
        counter_->setObjectName(QStringLiteral("reflexHint"));
        counter_->setMinimumHeight(kLineHeight);
        counter_->setAlignment(Qt::AlignVCenter);
        under->layout()->addWidget(counter_);
        v->addWidget(under);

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
        remove->setIcon(QIcon(glyph(Glyph::Close, 14, muted(), devicePixelRatioF())));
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
            counter_->setProperty("over", over);
            repolish(counter_);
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
        v->setSpacing(0);
        rows_ = new QVBoxLayout;
        rows_->setSpacing(0);
        v->addLayout(rows_);

        add_ = new QPushButton(text("button.addOption"), this);
        add_->setObjectName(QStringLiteral("reflexOptionAdd"));
        add_->setCursor(Qt::PointingHandCursor);
        v->addWidget(add_);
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
        Row r;
        r.row = new QWidget(this);
        r.row->setObjectName(QStringLiteral("reflexOptionRow"));
        // The parts wrap onto a second line when the room is narrow, as a sentence's do.
        // The remove button stays at the row's end; the fields before it wrap, level with each other.
        auto* outer = new QHBoxLayout(r.row);
        outer->setContentsMargins(10, 4, 6, 4);
        outer->setSpacing(8);
        auto* parts = new QWidget(r.row);
        parts->setObjectName(QStringLiteral("reflexSentence"));
        auto* h = new FlowLayout(parts, 8);
        h->setLineAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        outer->addWidget(parts, 1);

        // A name as the command list shows it: lower case, no spaces.
        r.name = new QLineEdit(option.value("name").toString(), parts);
        r.name->setObjectName(QStringLiteral("reflexField"));
        r.name->setMaxLength(kMaxCommandName);
        r.name->setPlaceholderText(text("placeholder.optionName"));
        r.name->setAccessibleName(text("placeholder.optionName"));
        r.name->setFixedWidth(96);
        r.name->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[a-z0-9_-]{0,32}")), r.name));
        h->addWidget(r.name);

        r.type = picker(parts);
        for (const char* type : { "text", "number", "member", "role", "channel", "choice", "yesno" })
            r.type->addItem(text(QStringLiteral("optionType.%1").arg(QLatin1String(type)).toLatin1().constData()), QString::fromLatin1(type));
        choose(r.type, option.value("type").toString(QStringLiteral("text")));
        h->addWidget(r.type);

        r.rule = new QWidget(parts);
        r.rule->setObjectName(QStringLiteral("reflexSentence"));
        auto* rule = new QHBoxLayout(r.rule);
        rule->setContentsMargins(0, 0, 0, 0);
        rule->setSpacing(6);
        h->addWidget(r.rule);

        // A box to tick: the person must fill it in.
        r.required = new QCheckBox(text("label.requiredBox"), parts);
        r.required->setChecked(option.value("required").toBool());
        h->addWidget(r.required);

        auto* remove = new QToolButton(r.row);
        remove->setObjectName(QStringLiteral("reflexStepMenu"));
        remove->setIcon(QIcon(glyph(Glyph::Close, 14, muted(), devicePixelRatioF())));
        remove->setToolTip(text("tooltip.removeOption"));
        remove->setAccessibleName(text("tooltip.removeOption"));
        outer->addWidget(remove, 0, Qt::AlignTop);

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
        QLayout* rule = r.rule->layout();
        while (QLayoutItem* item = rule->takeAt(0)) {
            if (QWidget* w = item->widget()) {
                w->hide();
                w->deleteLater();
            }
            delete item;
        }
        r.first = r.second = nullptr;
        r.flag = nullptr;

        const auto field = [&](const QString& value, int width, const QString& hint) {
            auto* f = new QLineEdit(value, r.rule);
            f->setObjectName(QStringLiteral("reflexField"));
            f->setPlaceholderText(hint);
            f->setAccessibleName(hint);
            if (width > 0) f->setFixedWidth(width);
            connect(f, &QLineEdit::textEdited, this, &OptionsTable::changed);
            rule->addWidget(f);
            return f;
        };
        const auto number = [](const QJsonValue& v) { return v.isDouble() ? QString::number(v.toInteger()) : QString(); };

        const QString type = r.type->currentData().toString();
        if (type == QLatin1String("text")) {
            rule->addWidget(word(text("rule.upTo"), r.rule));
            r.first = field(QString::number(option.value("maxLength").toInt(kDefaultOptionText)), 52, text("rule.characters"));
            r.first->setValidator(new QIntValidator(1, kMaxOptionText, r.first));
            rule->addWidget(word(text("rule.characters"), r.rule));
        } else if (type == QLatin1String("number")) {
            rule->addWidget(word(text("rule.from"), r.rule));
            r.first = field(number(option.value("min")), 72, text("rule.any"));
            rule->addWidget(word(text("rule.to"), r.rule));
            r.second = field(number(option.value("max")), 72, text("rule.any"));
            for (QLineEdit* f : { r.first, r.second })
                f->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("-?[0-9]{0,10}")), f));
        } else if (type == QLatin1String("member")) {
            r.flag = new QPushButton(text("rule.notSelf"), r.rule);
            r.flag->setObjectName(QStringLiteral("reflexRequired"));
            r.flag->setCheckable(true);
            r.flag->setCursor(Qt::PointingHandCursor);
            r.flag->setChecked(option.value("notSelf").toBool());
            connect(r.flag, &QPushButton::toggled, this, &OptionsTable::changed);
            rule->addWidget(r.flag);
        } else if (type == QLatin1String("choice")) {
            QStringList choices;
            for (const QJsonValue& c : option.value("choices").toArray()) choices << c.toString();
            r.first = field(choices.join(QStringLiteral(", ")), 0, text("rule.choices"));
            r.first->setToolTip(text("rule.choicesTip"));
        } else {
            rule->addWidget(word(text(QStringLiteral("rule.%1").arg(type).toLatin1().constData()), r.rule));
        }
        if (type != QLatin1String("choice")) static_cast<QHBoxLayout*>(rule)->addStretch(1);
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

    // --- Step cards ---

    StepCard::StepCard(EditorContext* ctx, const QJsonObject& step, int depth, StepList* list)
        : QFrame(list), ctx_(ctx), kind_(step.value("kind").toString()), depth_(depth) {
        setObjectName(QStringLiteral("reflexStep"));
        setProperty("nested", depth > 0);
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(depth > 0 ? 0 : 10, depth > 0 ? 2 : 9, depth > 0 ? 0 : 8, depth > 0 ? 2 : 9);
        row->setSpacing(10);

        number_ = new QLabel(this);
        number_->setObjectName(QStringLiteral("reflexStepNumber"));
        number_->setAlignment(Qt::AlignCenter);
        number_->setFixedSize(22, 22);
        number_->setVisible(depth == 0);
        row->addWidget(number_, 0, Qt::AlignTop);

        auto* middle = new QVBoxLayout;
        middle->setSpacing(8);
        QWidget* line = sentence(this);
        auto* flow = line->layout();
        const auto changed = [this] { if (ctx_->changed) ctx_->changed(); };

        if (kind_ == QLatin1String("post") || kind_ == QLatin1String("reply")) {
            if (kind_ == QLatin1String("post")) {
                flow->addWidget(glyphLabel(Glyph::Message, line));
                flow->addWidget(word(text("step.postIn"), line));
                channel_ = picker(line);
                channelsOf_ = &ctx_->postChannels;
                fillPostChannels(channel_, *ctx_, *channelsOf_,
                                 step.contains("into") ? QStringLiteral("@") + step.value("into").toString() : step.value("channel").toString());
                flow->addWidget(channel_);
            } else {
                flow->addWidget(glyphLabel(Glyph::Reply, line));
                flow->addWidget(word(text("step.reply"), line));
                to_ = picker(line);
                to_->addItem(text("reply.toUser"), QStringLiteral("user"));
                if (ctx_->trigger != QLatin1String("member_action")) to_->addItem(text("reply.inChannel"), QStringLiteral("channel"));
                choose(to_, step.value("to").toString(QStringLiteral("user")));
                flow->addWidget(to_);
            }
            middle->addWidget(line);

            words_ = new WordsBox(ctx_, step, this);
            middle->addWidget(words_);
            connect(words_, &WordsBox::changed, this, changed);

            // Plain or a card, and buttons where there can be some: not in an answer only one person sees.
            look_ = new LookEditor(ctx_, step, depth_, this);
            middle->addWidget(look_);
            connect(look_, &LookEditor::changed, this, changed);
            if (to_) {
                const auto allowed = [this] { look_->setButtonsAllowed(to_->currentData().toString() == QLatin1String("channel")); };
                allowed();
                connect(to_, qOverload<int>(&QComboBox::currentIndexChanged), this, allowed);
            } else {
                look_->setButtonsAllowed(true);
            }
        } else if (kind_ == QLatin1String("if")) {
            // "If" beside the condition, whose own words wrap in the room left: not a sentence in a sentence.
            line->deleteLater();
            auto* head = new QWidget(this);
            head->setObjectName(QStringLiteral("reflexSentence"));
            auto* row = new QHBoxLayout(head);
            row->setContentsMargins(0, 0, 0, 0);
            row->setSpacing(6);
            row->addWidget(glyphLabel(Glyph::Branch, head), 0, Qt::AlignTop);
            row->addWidget(word(text("step.if"), head), 0, Qt::AlignTop);
            condition_ = new ConditionRow(ctx_, step.value("condition").toObject(), head);
            row->addWidget(condition_, 1);
            middle->addWidget(head);
            connect(condition_, &ConditionRow::changed, this, changed);
            buildBranches(step, middle);
        } else if (kind_ == QLatin1String("wait")) {
            // As long as the step says, or as a number option of the command says, in minutes, hours or days.
            flow->addWidget(glyphLabel(Glyph::Clock, line));
            flow->addWidget(word(text("step.wait"), line));
            waitFrom_ = picker(line);
            waitFrom_->addItem(text("wait.for"), QString());
            for (const OptionInfo& o : ctx_->options)
                if (o.type == QLatin1String("number") && !o.name.isEmpty())
                    waitFrom_->addItem(text("wait.asOption").arg(o.name), o.name);
            choose(waitFrom_, step.value("option").toString());
            flow->addWidget(waitFrom_);

            const int seconds = step.value("seconds").toInt(86400);
            const int unit = step.contains("option")
                ? (step.value("unit").toString() == QLatin1String("days") ? 86400
                   : step.value("unit").toString() == QLatin1String("hours") ? 3600 : 60)
                : seconds % 86400 == 0 ? 86400 : seconds % 3600 == 0 ? 3600 : 60;
            amount_ = new QLineEdit(QString::number(std::max(1, seconds / unit)), line);
            amount_->setObjectName(QStringLiteral("reflexField"));
            amount_->setFixedWidth(56);
            amount_->setValidator(new QIntValidator(1, 43200, amount_));
            amount_->setAccessibleName(text("step.wait"));
            flow->addWidget(amount_);

            unit_ = picker(line);
            unit_->addItem(text("unit.minutes"), 60);
            unit_->addItem(text("unit.hours"), 3600);
            unit_->addItem(text("unit.days"), 86400);
            choose(unit_, unit);
            flow->addWidget(unit_);

            const auto shown = [this] { amount_->setVisible(waitFrom_->currentData().toString().isEmpty()); };
            shown();
            connect(waitFrom_, qOverload<int>(&QComboBox::currentIndexChanged), this, shown);
            connect(amount_, &QLineEdit::textEdited, this, changed);
            middle->addWidget(line);
        } else if (kind_ == QLatin1String("change_value") || kind_ == QLatin1String("add_line")) {
            const bool change = kind_ == QLatin1String("change_value");
            flow->addWidget(glyphLabel(Glyph::Database, line));
            line_ = line;
            value_ = picker(line);
            for (const SavedValueInfo& v : ctx_->saved)
                if (v.number == change) value_->addItem(v.key, v.key);
            choose(value_, step.value("value").toString());
            target_ = picker(line);
            fillSubjects(target_, *ctx_, step.value("target").toString(QStringLiteral("member")));

            if (change) {
                op_ = picker(line);
                op_->addItem(text("op.add"), QStringLiteral("add"));
                op_->addItem(text("op.set"), QStringLiteral("set"));
                choose(op_, step.value("op").toString(QStringLiteral("add")));
                amount_ = new QLineEdit(QString::number(static_cast<qint64>(step.value("amount").toDouble(1))), line);
                amount_->setObjectName(QStringLiteral("reflexField"));
                amount_->setFixedWidth(80);
                amount_->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("-?[0-9]{0,10}")), amount_));
                amount_->setAccessibleName(text("op.add"));
                connect(op_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { arrangeValueStep(); });
                connect(amount_, &QLineEdit::textEdited, this, changed);
            }
            connect(value_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { arrangeValueStep(); });
            arrangeValueStep();
            middle->addWidget(line);

            if (!change) {
                lineText_ = new ReflexValueEdit(this);
                lineText_->setNames(ctx_->names);
                lineText_->setTemplate(step.value("text").toString());
                lineText_->setAccessibleName(text("label.line"));
                middle->addWidget(lineText_);
                connect(lineText_, &QTextEdit::textChanged, this, changed);
                connect(lineText_, &ReflexValueEdit::focused, this, [this] { if (ctx_->textFocused) ctx_->textFocused(lineText_); });
            }
        } else if (kind_ == QLatin1String("timeout")) {
            flow->addWidget(glyphLabel(Glyph::Mute, line));
            flow->addWidget(word(text("step.timeout"), line));
            target_ = picker(line);
            fillSubjects(target_, *ctx_, step.value("target").toString(QStringLiteral("member")));
            flow->addWidget(target_);

            flow->addWidget(word(text("step.for"), line));
            duration_ = picker(line);
            for (int seconds : { 60, 300, 600, 3600, 2 * 3600, 86400, 7 * 86400, 28 * 86400 }) duration_->addItem(lengthText(seconds), seconds);
            choose(duration_, step.value("seconds").toInt(3600));
            flow->addWidget(duration_);
            middle->addWidget(line);
        } else if (kind_ != QLatin1String("give_role") && kind_ != QLatin1String("take_role")) {
            buildMore(step, middle, line);
        } else {
            const bool give = kind_ == QLatin1String("give_role");
            flow->addWidget(glyphLabel(Glyph::Role, line));
            flow->addWidget(word(text(give ? "step.give" : "step.take"), line));
            role_ = picker(line);
            fillRoles(role_, *ctx_, step.value("role").toString().toULongLong());
            flow->addWidget(role_);

            flow->addWidget(word(text(give ? "step.to" : "step.from"), line));
            target_ = picker(line);
            fillSubjects(target_, *ctx_, step.value("target").toString(QStringLiteral("member")));
            flow->addWidget(target_);

            if (give) {
                duration_ = picker(line);
                for (int seconds : kRoleLengths)
                    duration_->addItem(seconds == 0 ? text("duration.untilTaken") : text("duration.for").arg(lengthText(seconds)), seconds);
                choose(duration_, step.value("seconds").toInt());
                flow->addWidget(duration_);
            }
            middle->addWidget(line);
        }
        row->addLayout(middle, 1);

        // Moved, copied or taken out from its menu.
        auto* more = new QToolButton(this);
        more->setObjectName(QStringLiteral("reflexStepMenu"));
        more->setIcon(QIcon(glyph(Glyph::More, 16, muted(), devicePixelRatioF())));
        more->setAccessibleName(text("tooltip.stepMenu"));
        more->setToolTip(text("tooltip.stepMenu"));
        more->setPopupMode(QToolButton::InstantPopup);
        auto* menu = new QMenu(more);
        menu->addAction(text("menu.moveUp"), this, [list, this] { list->moveCard(this, -1); });
        menu->addAction(text("menu.moveDown"), this, [list, this] { list->moveCard(this, 1); });
        menu->addAction(text("menu.duplicate"), this, [list, this] { list->duplicateCard(this); });
        menu->addSeparator();
        menu->addAction(text("menu.deleteStep"), this, [list, this] { list->removeCard(this); });
        more->setMenu(menu);
        row->addWidget(more, 0, Qt::AlignTop);

        for (QComboBox* c : { channel_, to_, role_, target_, duration_, waitFrom_, unit_, op_, value_ })
            if (c) connect(c, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
    }

    void StepCard::arrangeValueStep() {
        if (!line_ || !value_) return;
        QLayout* flow = line_->layout();

        // Taken out, words dropped, then put back in the order the op reads.
        QWidget* glyphWidget = flow->itemAt(0) ? flow->itemAt(0)->widget() : nullptr;
        while (QLayoutItem* item = flow->takeAt(0)) {
            QWidget* w = item->widget();
            if (w && w->objectName() == QLatin1String("reflexWord")) {
                w->hide();
                w->deleteLater();
            }
            delete item;
        }

        // A value for the server is nobody's: no "of whom".
        bool perMember = true;
        for (const SavedValueInfo& v : ctx_->saved)
            if (v.key == value_->currentData().toString()) perMember = v.perMember;
        target_->setVisible(perMember && target_->count() > 0);

        const auto put = [&](QWidget* w) {
            flow->addWidget(w);
            w->setVisible(w != target_ || (perMember && target_->count() > 0));
        };
        const auto say = [&](const char* key) { flow->addWidget(word(text(key), line_)); };
        if (glyphWidget) flow->addWidget(glyphWidget);

        if (!op_) {
            say("step.addLine");
            put(value_);
            if (perMember) say("step.of");
            put(target_);
            return;
        }

        put(op_);
        if (op_->currentData().toString() == QLatin1String("add")) {
            put(amount_);
            say("step.to");
            put(value_);
            if (perMember) say("step.of");
            put(target_);
        } else {
            put(value_);
            if (perMember) say("step.of");
            put(target_);
            say("step.to");
            put(amount_);
        }
    }

    void StepCard::buildBranches(const QJsonObject& step, QVBoxLayout* middle) {
        // A branch: its name, a line down the side in its colour, its steps, and a way to add one.
        const auto branch = [&](const char* name, const char* tone, StepList*& list, const QJsonArray& steps) {
            auto* bar = new QFrame(this);
            bar->setObjectName(QStringLiteral("reflexBranch"));
            bar->setProperty("tone", QString::fromLatin1(tone));
            auto* v = new QVBoxLayout(bar);
            v->setContentsMargins(12, 2, 0, 2);
            v->setSpacing(4);
            auto* label = new QLabel(text(name), bar);
            label->setObjectName(QStringLiteral("reflexBranchLabel"));
            label->setProperty("tone", QString::fromLatin1(tone));
            v->addWidget(label);

            list = new StepList(ctx_, depth_ + 1, bar);
            list->setSteps(steps);
            v->addWidget(list);

            auto* add = link(text("button.addStepHere"), bar);
            auto* kinds = new QMenu(add);
            StepList* target = list;
            connect(kinds, &QMenu::aboutToShow, this, [kinds, target] {
                kinds->clear();
                target->fillAddMenu(kinds);
            });
            connect(add, &QPushButton::clicked, this, [add, kinds] { kinds->popup(add->mapToGlobal(QPoint(0, add->height()))); });
            v->addWidget(add, 0, Qt::AlignLeft);
            middle->addWidget(bar);
            return bar;
        };

        branch("label.then", "then", then_, step.value("then").toArray());
        const QJsonArray otherwise = step.value("else").toArray();
        otherwiseBar_ = branch("label.otherwise", "otherwise", otherwise_, otherwise);

        // Otherwise only once it is asked for.
        addOtherwise_ = link(text("button.addOtherwise"), this);
        middle->addWidget(addOtherwise_, 0, Qt::AlignLeft);
        const bool has = !otherwise.isEmpty();
        otherwiseBar_->setVisible(has);
        addOtherwise_->setVisible(!has);
        connect(addOtherwise_, &QPushButton::clicked, this, [this] {
            otherwiseBar_->show();
            addOtherwise_->hide();
        });
    }

    void StepCard::setNumber(int n) {
        number_->setText(QString::number(n));
    }

    QJsonObject StepCard::step() const {
        if (reader_) return reader_();
        QJsonObject o{ {"kind", kind_} };
        if (kind_ == QLatin1String("post")) {
            const QString where = channel_->currentData().toString();
            if (where.startsWith(QLatin1Char('@'))) o["into"] = where.mid(1);
            else o["channel"] = where;
            words_->write(o);
            look_->write(o);
        } else if (kind_ == QLatin1String("reply")) {
            o["to"] = to_->currentData().toString();
            words_->write(o);
            look_->write(o);
        } else if (kind_ == QLatin1String("wait")) {
            const QString option = waitFrom_->currentData().toString();
            const int unit = unit_->currentData().toInt();
            if (!option.isEmpty()) {
                o["option"] = option;
                o["unit"] = unit == 86400 ? QStringLiteral("days") : unit == 3600 ? QStringLiteral("hours") : QStringLiteral("minutes");
            } else {
                o["seconds"] = std::clamp(amount_->text().toInt() * unit, 60, kMaxWaitSeconds);
            }
        } else if (kind_ == QLatin1String("change_value") || kind_ == QLatin1String("add_line")) {
            o["value"] = value_->currentData().toString();
            bool perMember = true;
            for (const SavedValueInfo& v : ctx_->saved)
                if (v.key == o["value"].toString()) perMember = v.perMember;
            if (perMember) o["target"] = target_->currentData().toString();
            if (op_) {
                o["op"] = op_->currentData().toString();
                o["amount"] = static_cast<double>(amount_->text().toLongLong());
            } else {
                o["text"] = lineText_->templateText();
            }
        } else if (kind_ == QLatin1String("timeout")) {
            o["target"] = target_->currentData().toString();
            o["seconds"] = duration_->currentData().toInt();
        } else if (kind_ == QLatin1String("if")) {
            o["condition"] = condition_->condition();
            o["then"] = then_->steps();
            if (!otherwise_->isEmpty()) o["else"] = otherwise_->steps();
        } else {
            o["role"] = role_->currentData().toString();
            o["target"] = target_->currentData().toString();
            if (duration_) o["seconds"] = duration_->currentData().toInt();
        }
        return o;
    }

    int StepCard::count() const {
        int n = 1;
        if (then_) n += then_->count();
        if (otherwise_) n += otherwise_->count();
        if (look_) n += look_->count();
        return n;
    }

    bool StepCard::handsOutRoles() const {
        if (kind_ == QLatin1String("give_role") || kind_ == QLatin1String("take_role") || kind_ == QLatin1String("timeout")
            || kind_ == QLatin1String("slow_mode") || kind_ == QLatin1String("lock") || kind_ == QLatin1String("pause_invites")
            || kind_ == QLatin1String("delete") || kind_ == QLatin1String("create_channel") || kind_ == QLatin1String("delete_channel"))
            return true;
        return (then_ && then_->handsOutRoles()) || (otherwise_ && otherwise_->handsOutRoles()) || (look_ && look_->handsOutRoles());
    }

    ReflexValueEdit* StepCard::firstBox() const {
        if (words_) return words_->firstBox();
        if (lineText_) return lineText_;
        if (ReflexValueEdit* box = look_ ? look_->firstBox() : nullptr) return box;
        if (ReflexValueEdit* box = then_ ? then_->firstBox() : nullptr) return box;
        return otherwise_ ? otherwise_->firstBox() : nullptr;
    }

    void StepCard::refreshContext() {
        // Roles and channels made since it was built are offered too; what was chosen stays chosen.
        if (role_) fillRoles(role_, *ctx_, role_->currentData().toString().toULongLong());
        if (channel_ && channelsOf_ && kind_ == QLatin1String("post"))
            fillPostChannels(channel_, *ctx_, *channelsOf_, channel_->currentData().toString());
        else if (channel_ && channelsOf_)
            fillChannels(channel_, *channelsOf_, channel_->currentData().toString().toULongLong());

        // Whom it is about, and where it answers, follow what sets the reflex off.
        if (target_) fillSubjects(target_, *ctx_, target_->currentData().toString());
        if (to_) {
            const QString was = to_->currentData().toString();
            const QSignalBlocker hold(to_);
            to_->clear();
            to_->addItem(text("reply.toUser"), QStringLiteral("user"));
            if (ctx_->trigger != QLatin1String("member_action")) to_->addItem(text("reply.inChannel"), QStringLiteral("channel"));
            choose(to_, was);
        }
        if (condition_) condition_->refreshContext();
        if (look_) look_->refreshContext();
        if (then_) then_->refreshContext();
        if (otherwise_) otherwise_->refreshContext();
    }

    // --- Step lists ---

    StepList::StepList(EditorContext* ctx, int depth, QWidget* parent) : QWidget(parent), ctx_(ctx), depth_(depth) {
        setObjectName(QStringLiteral("reflexStepList"));
        layout_ = new QVBoxLayout(this);
        layout_->setContentsMargins(0, 0, 0, 0);
        layout_->setSpacing(depth > 0 ? 4 : 8);
    }

    void StepList::setSteps(const QJsonArray& steps) {
        for (StepCard* card : cards_) {
            discardMedia(card);
            card->hide();
            card->deleteLater();
        }
        cards_.clear();

        // What the server sends is not trusted to fit: as many steps as an editor may hold, no deeper than it
        // nests, however many it says. The server keeps to the same limits, so a real reflex is never cut.
        if (depth_ > kMaxDepth) return;

        struct Load {
            explicit Load(int existing) { if (gLoadDepth++ == 0) gLoaded = existing; }
            ~Load() { --gLoadDepth; }
        } load(ctx_->stepCount ? ctx_->stepCount() : 0);

        for (const QJsonValue& v : steps) {
            if (gLoaded >= kMaxSteps) break;

            ++gLoaded;
            addCard(v.toObject());
        }
        renumber();
    }

    QJsonArray StepList::steps() const {
        QJsonArray out;
        for (const StepCard* card : cards_) out.append(card->step());
        return out;
    }

    int StepList::count() const {
        int n = 0;
        for (const StepCard* card : cards_) n += card->count();
        return n;
    }

    bool StepList::handsOutRoles() const {
        return std::any_of(cards_.begin(), cards_.end(), [](const StepCard* c) { return c->handsOutRoles(); });
    }

    ReflexValueEdit* StepList::firstBox() const {
        for (const StepCard* card : cards_)
            if (ReflexValueEdit* box = card->firstBox()) return box;
        return nullptr;
    }

    void StepList::fillAddMenu(QMenu* menu) {
        const bool room = !ctx_->stepCount || ctx_->stepCount() < kMaxSteps;
        const auto add = [&](const char* label, const char* kind) {
            QAction* a = menu->addAction(text(label), this, [this, kind] { addStep(QString::fromLatin1(kind)); });
            a->setEnabled(room);
        };
        add("menu.stepPost", "post");
        if (hasUser(ctx_->trigger)) add("menu.stepReply", "reply");
        if (hasMember(ctx_->trigger)) {
            add("menu.stepGiveRole", "give_role");
            add("menu.stepTakeRole", "take_role");
            add("menu.stepTimeout", "timeout");
        }
        if (depth_ < kMaxDepth) add("menu.stepIf", "if");
        if (!ctx_->inButton) add("menu.stepWait", "wait");
        if (ctx_->inButton && !ctx_->again) add("menu.stepMark", "mark");
        if (isUsed(ctx_->trigger) && !ctx_->inButton) add("menu.stepAskForm", "ask_form");

        // A value step for each kind there is a saved value of; those for a member only where there is one.
        bool numbers = false, lists = false;
        for (const SavedValueInfo& v : ctx_->saved) {
            if (v.perMember && !hasMember(ctx_->trigger)) continue;
            (v.number ? numbers : lists) = true;
        }
        if (numbers) add("menu.stepChangeValue", "change_value");
        if (lists) add("menu.stepAddLine", "add_line");

        // Moderation, and things made in the other kinds of channel.
        menu->addSeparator();
        add("menu.stepSlowMode", "slow_mode");
        add("menu.stepLock", "lock");
        add("menu.stepPauseInvites", "pause_invites");
        if (hasMessage(ctx_->trigger)) add("menu.stepDeleteMessage", "delete_message");
        if (hasPlace(ctx_->trigger) && (hasMember(ctx_->trigger) || ctx_->inButton)) add("menu.stepDeleteRecent", "delete_recent");
        menu->addSeparator();
        add("menu.stepCreateThread", "create_thread");
        add("menu.stepCreatePoll", "create_poll");
        if (!ctx_->calendars.isEmpty()) add("menu.stepCreateEvent", "create_event");
        if (!ctx_->lists.isEmpty()) add("menu.stepCreateListItem", "create_list_item");
        if (!ctx_->forums.isEmpty()) add("menu.stepCreateForumPost", "create_forum_post");

        // Channels a reflex makes for someone, and closes: only where there is someone, and a place.
        menu->addSeparator();
        if (hasUser(ctx_->trigger) || ctx_->inButton) add("menu.stepCreateChannel", "create_channel");
        if (hasPlace(ctx_->trigger) || ctx_->inButton || ctx_->madeChannel) add("menu.stepDeleteChannel", "delete_channel");
    }

    void StepList::addStep(const QString& kind) {
        if (ctx_->stepCount && ctx_->stepCount() >= kMaxSteps) return;
        QJsonObject step{ {"kind", kind} };
        if (kind == QLatin1String("post") || kind == QLatin1String("reply")) step["pings"] = QStringLiteral("member");
        if (kind == QLatin1String("wait")) step["seconds"] = 3600;
        if (kind == QLatin1String("timeout")) step["seconds"] = 3600;
        if (kind == QLatin1String("change_value")) step["amount"] = 1;

        // Two menu items, one kind of step.
        if (kind == QLatin1String("delete_message")) step = QJsonObject{ {"kind", "delete"}, {"what", "message"} };
        if (kind == QLatin1String("delete_recent")) step = QJsonObject{ {"kind", "delete"}, {"what", "recent"}, {"count", 10} };
        if (kind == QLatin1String("slow_mode")) { step["seconds"] = 30; step["minutes"] = 15; }
        if (kind == QLatin1String("lock")) { step["locked"] = true; step["minutes"] = 15; }
        if (kind == QLatin1String("create_channel")) {
            const QString who = ctx_->inButton || !hasMember(ctx_->trigger) ? QStringLiteral("user") : QStringLiteral("member");
            step["name"] = QStringLiteral("channel-{%1.name}").arg(who);
            step["category"] = ctx_->categories.isEmpty() ? QString() : QString::number(ctx_->categories.first().second);
            step["type"] = QStringLiteral("text");
            step["target"] = who;
            step["roles"] = QJsonArray();
            step["perMember"] = 1;
            step["idleDays"] = 0;
        }
        if (kind == QLatin1String("delete_channel")) { step["into"] = hasPlace(ctx_->trigger) || ctx_->inButton ? QStringLiteral("here") : QStringLiteral("new"); step["minutes"] = 0; }
        if (kind == QLatin1String("pause_invites")) step["minutes"] = 15;
        if (kind == QLatin1String("create_poll")) { step["choices"] = QJsonArray{ QString(), QString() }; step["closesIn"] = 86400; }
        if (kind == QLatin1String("create_event")) { step["minutes"] = 60; step["duration"] = 60; }
        if (kind == QLatin1String("ask_form"))
            step = QJsonObject{ {"kind", "ask_form"}, {"title", QString()}, {"questions", QJsonArray()} };
        addCard(step);
        renumber();
        if (ctx_->changed) ctx_->changed();
    }

    void StepList::addCard(const QJsonObject& step) {
        auto* card = new StepCard(ctx_, step, depth_, this);
        layout_->addWidget(card);
        cards_.append(card);
    }

    void StepList::renumber() {
        for (int i = 0; i < cards_.size(); ++i) cards_[i]->setNumber(i + 1);
    }

    void StepList::refreshContext() {
        for (StepCard* card : cards_) card->refreshContext();
    }

    void StepList::moveCard(StepCard* card, int by) {
        const int from = static_cast<int>(cards_.indexOf(card));
        const int to = from + by;
        if (from < 0 || to < 0 || to >= cards_.size()) return;

        // The card itself moves, with everything typed into it; nothing is built again.
        layout_->removeWidget(card);
        layout_->insertWidget(to, card);
        cards_.move(from, to);
        renumber();
        if (ctx_->changed) ctx_->changed();
    }

    void StepList::duplicateCard(StepCard* card) {
        const int at = static_cast<int>(cards_.indexOf(card));
        if (at < 0 || (ctx_->stepCount && ctx_->stepCount() + card->count() > kMaxSteps)) return;

        // One card more, made from the step as shown, under the one copied.
        auto* copy = new StepCard(ctx_, card->step(), depth_, this);
        layout_->insertWidget(at + 1, copy);
        cards_.insert(at + 1, copy);
        renumber();
        if (ctx_->changed) ctx_->changed();
    }

    void StepList::removeCard(StepCard* card) {
        if (!cards_.contains(card)) return;

        // Last thing done: the card asking is the one going.
        QMetaObject::invokeMethod(this, [this, gone = QPointer<StepCard>(card)] {
            if (!gone || !cards_.removeOne(gone.data())) return;
            discardMedia(gone);
            layout_->removeWidget(gone);
            gone->hide();
            gone->deleteLater();
            renumber();
            if (ctx_->changed) ctx_->changed();
        }, Qt::QueuedConnection);
    }
}
