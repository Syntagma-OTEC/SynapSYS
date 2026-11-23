/**
 * @file ReflexSteps.cpp
 * @brief The steps added with buttons and forms, each as a sentence: moderation that ends on its own, things made
 *        in the other kinds of channel, a form to ask with, and a mark on a decided post.
 * @author SashexSRB
 */
#include "ReflexParts.h"
#include "FieldGrid.h"
#include "ReflexValueEdit.h"
#include "src/controllers/reflex/ReflexController.h"
#include "src/session/ClientSession.h"
#include "src/model/Card.h"
#include "src/content/TextSanitize.h"
#include "src/model/Thread.h"
#include "src/ui/base/TimeText.h"
#include "src/ui/channels/cards/CardDialogs.h"
#include "src/ui/shell/Overlay.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QComboBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

namespace synapsys::ui::reflexes {

    namespace {
        namespace cards = synapsys::model::cards;

        /** @brief Slow mode as the app has it, in seconds; 0 is off. */
        const QVector<int> kSlowModes = { 0, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600, 7200, 21600 };

        /** @brief How long moderation a step sets lasts, in minutes. */
        const QVector<int> kModerationMinutes = { 5, 15, 30, 60, 180, 360, 720, 1440 };

        /** @brief When an event a step makes starts, and how long it lasts, in minutes. */
        const QVector<int> kEventStarts = { 0, 15, 60, 24 * 60, 7 * 24 * 60 };
        const QVector<int> kEventLengths = { 15, 30, 60, 120, 24 * 60 };

        /** @brief How long a channel waits before a Delete channel step closes it, in minutes; 0 at once. */
        const QVector<int> kCloseDelays = { 0, 60, 24 * 60, 3 * 24 * 60, 7 * 24 * 60 };

        /** @brief The kinds a Create channel step may make, as the Create dialog names them: never the rules. */
        struct MadeKind { const char* key; const char* name; };
        const MadeKind kMadeKinds[] = { { "text", "label.typeText" }, { "announcements", "label.typeAnnouncements" }, { "forum", "label.typeForum" },
                                        { "list", "label.typeList" }, { "docs", "label.typeDocs" }, { "media", "label.typeMedia" },
                                        { "calendar", "label.typeCalendar" }, { "scheduling", "label.typeScheduling" },
                                        { "voice", "label.typeVoice" }, { "streaming", "label.typeStreaming" } };

        /** @brief When a poll a step makes closes, in seconds; 0 never. */
        const QVector<int> kPollCloses = { 0, 3600, 86400, 3 * 86400, 7 * 86400 };

        /** @return Braces as themselves: a poll option is words, not values. */
        QString literal(const QString& text) {
            QString out = text;
            out.replace(QLatin1Char('{'), QStringLiteral("{{")).replace(QLatin1Char('}'), QStringLiteral("}}"));
            return out;
        }

        QString unliteral(const QString& text) {
            QString out = text;
            out.replace(QStringLiteral("{{"), QStringLiteral("{")).replace(QStringLiteral("}}"), QStringLiteral("}"));
            return out;
        }

        QJsonArray idsJson(const QVector<quint64>& ids) {
            QJsonArray out;
            for (quint64 id : ids) out.append(QString::number(id));
            return out;
        }

        QVector<quint64> idsFrom(const QJsonValue& v) {
            QVector<quint64> out;
            for (const QJsonValue& id : v.toArray()) out.append(id.toString().toULongLong());
            return out;
        }
    }

    void StepCard::buildMore(const QJsonObject& step, QVBoxLayout* middle) {
        const auto changed = [this] { if (ctx_->changed) ctx_->changed(); };
        const QString kind = kind_;
        FieldGrid* grid = grid_;

        // A template box with values, as a message's; the grid gives it its height.
        const auto valueBox = [this, changed](const QString& tmpl, const QString& accessible) {
            auto* edit = new ReflexValueEdit(this);
            edit->setNames(ctx_->names);
            edit->setTemplate(tmpl);
            edit->setAccessibleName(accessible);
            connect(edit, &QTextEdit::textChanged, this, changed);
            connect(edit, &ReflexValueEdit::focused, this, [this, edit] { if (ctx_->textFocused) ctx_->textFocused(edit); });
            return edit;
        };

        const auto minutesPicker = [&](const QVector<int>& choices, int chosen) {
            QComboBox* c = picker(this);
            for (int m : choices) c->addItem(TimeText::length(m * 60), m);
            chooseData(c, chosen);
            connect(c, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
            return c;
        };

        // Channels ticked from a list: the box says which, or what none means.
        const auto channelSelect = [&](const QVector<QPair<QString, quint64>>* offered, const QJsonValue& ids, const QString& empty) {
            EditorContext* ctx = ctx_;
            auto* select = new RoleSelect([offered] { return *offered; },
                                          [ctx](quint64 id) { return ctx->names.channel ? ctx->names.channel(id) : QString(); }, this);
            select->setNothingToPickText(text("label.noChannels"));
            select->setMaxIds(kMaxListed);
            select->setIds(idsFrom(ids));
            select->setEmptyText(empty);
            connect(select, &RoleSelect::changed, this, changed);
            return select;
        };

        if (kind == QLatin1String("mark")) {
            setHead(Glyph::Check, text("title.mark"));
            ReflexValueEdit* note = valueBox(step.value("text").toString(), text("field.note"));
            grid->addField(text("field.note"), note, true);
            reader_ = [note] { return QJsonObject{ {"kind", "mark"}, {"text", note->templateText()} }; };
            return;
        }

        if (kind == QLatin1String("ask_form")) {
            // The app's own form builder writes the questions; the title is the reflex's.
            setHead(Glyph::Form, text("title.askForm"));
            auto* title = new QLineEdit(step.value("title").toString(), this);
            title->setObjectName(QStringLiteral("reflexField"));
            title->setMaxLength(cards::kMaxTitleChars);
            title->setPlaceholderText(text("placeholder.formTitle"));
            title->setAccessibleName(text("field.formTitle"));
            grid->addField(text("field.formTitle"), title);
            auto* edit = new QPushButton(this);
            edit->setObjectName(QStringLiteral("reflexAddLink"));
            edit->setCursor(Qt::PointingHandCursor);
            edit->setFlat(true);
            grid->addField(text("field.questions"), edit);

            form_ = step;
            const auto label = [this, edit] {
                edit->setText(text("button.editQuestions").arg(form_.value("questions").toArray().size()));
            };
            label();
            connect(title, &QLineEdit::textEdited, this, changed);

            connect(edit, &QPushButton::clicked, this, [this, label, changed] {
                const cards::FormText words = cards::FormText::fromJson(form_);
                cards::FormSpec spec;
                for (const QJsonValue& v : form_.value("questions").toArray()) {
                    cards::Question q;
                    q.type = cards::questionTypeFrom(v.toObject().value("type").toString(), nullptr);
                    q.required = v.toObject().value("required").toBool();
                    q.choices = static_cast<int>(v.toObject().value("choices").toArray().size());
                    spec.questions.append(q);
                }

                auto* dialog = new FormBuilderDialog(words, spec);
                connect(dialog, &QDialog::accepted, this, [this, dialog, label, changed] {
                    const cards::FormText w = dialog->words();
                    const cards::FormSpec s = dialog->spec();
                    QJsonArray questions;
                    for (int i = 0; i < s.questions.size() && i < w.questions.size(); ++i) {
                        QJsonObject q{ {"label", w.questions[i].label}, {"type", cards::questionTypeKey(s.questions[i].type)},
                                       {"required", s.questions[i].required} };
                        if (cards::hasChoices(s.questions[i].type)) q["choices"] = QJsonArray::fromStringList(w.questions[i].choices);
                        questions.append(q);
                    }
                    form_["questions"] = questions;
                    label();
                    changed();
                });
                Overlay::open(dialog, window());
            });

            reader_ = [this, title] {
                QJsonObject o{ {"kind", "ask_form"}, {"title", title->text().trimmed()}, {"questions", form_.value("questions").toArray()} };
                if (!form_.value("description").toString().isEmpty()) o["description"] = form_.value("description").toString();
                return o;
            };
            return;
        }

        if (kind == QLatin1String("slow_mode")) {
            setHead(Glyph::Clock, text("title.slowMode"));
            QComboBox* seconds = picker(this);
            for (int s : kSlowModes) seconds->addItem(s == 0 ? text("slow.off") : TimeText::length(s), s);
            chooseData(seconds, step.value("seconds").toInt(30));
            grid->addField(text("field.slowMode"), seconds);

            RoleSelect* channels = channelSelect(&ctx_->chatChannels, step.value("channels"), text("label.everyChatChannel"));
            grid->addField(text("field.in"), channels);
            QComboBox* minutes = minutesPicker(kModerationMinutes, step.value("minutes").toInt(15));
            grid->addField(text("field.for"), minutes);

            const auto shown = [seconds, minutes] { FieldGrid::setFieldVisible(minutes, seconds->currentData().toInt() > 0); };
            shown();
            connect(seconds, qOverload<int>(&QComboBox::currentIndexChanged), this, [shown, changed] { shown(); changed(); });

            reader_ = [seconds, channels, minutes] {
                QJsonObject o{ {"kind", "slow_mode"}, {"seconds", seconds->currentData().toInt()}, {"channels", idsJson(channels->ids())} };
                if (seconds->currentData().toInt() > 0) o["minutes"] = minutes->currentData().toInt();
                return o;
            };
            return;
        }

        if (kind == QLatin1String("lock")) {
            setHead(Glyph::Lock, text("title.lock"));
            QComboBox* action = picker(this);
            action->addItem(text("step.lock"), true);
            action->addItem(text("step.unlock"), false);
            chooseData(action, step.value("locked").toBool(true));
            grid->addField(text("field.action"), action);

            // Channels chosen, or the one the run is in, or the one an earlier step made: by place, never by a value.
            QComboBox* where = picker(this);
            where->addItem(text("step.lockChosen"), QString());
            if (hasPlace(ctx_->trigger) || ctx_->inButton) where->addItem(text("step.channelHere"), QStringLiteral("here"));
            if (!ctx_->inButton) where->addItem(text("step.channelNew"), QStringLiteral("new"));
            chooseData(where, step.value("into").toString());
            grid->addField(text("field.where"), where);

            RoleSelect* channels = channelSelect(&ctx_->postChannels, step.value("channels"), text("placeholder.chooseChannel"));
            grid->addField(text("field.channels"), channels);

            // Until lifted, for a channel named by place: the delete step or a person ends it.
            QComboBox* minutes = minutesPicker(kModerationMinutes, step.value("minutes").toInt(15));
            minutes->insertItem(0, text("step.untilLifted"), 0);
            chooseData(minutes, step.value("minutes").toInt(15));
            grid->addField(text("field.for"), minutes);

            EditorContext* ctx = ctx_;
            auto* roles = new RoleSelect([ctx] { return holdableRoles(*ctx); },
                                         [ctx](quint64 id) { return ctx->names.role ? ctx->names.role(id) : QString(); }, this);
            roles->setMaxIds(synapsys::model::kLockMaxExempt);
            roles->setIds(idsFrom(step.value("roles")));
            roles->setEmptyText(text("label.nobodyElse"));
            grid->addField(text("field.stillOpenTo"), roles);

            const auto shown = [action, where, channels, minutes, roles] {
                const bool locking = action->currentData().toBool();
                const bool chosen = where->currentData().toString().isEmpty();

                // "Until lifted" is for a place only: the server wants at least a minute for chosen channels.
                const int open = minutes->findData(0);
                if (!chosen && open < 0) minutes->insertItem(0, text("step.untilLifted"), 0);
                else if (chosen && open >= 0) {
                    const bool wasShown = minutes->currentIndex() == open;
                    minutes->removeItem(open);
                    if (wasShown) chooseData(minutes, 15);
                }

                FieldGrid::setFieldVisible(channels, chosen);
                FieldGrid::setFieldVisible(minutes, locking);
                FieldGrid::setFieldVisible(roles, locking);
            };
            shown();
            connect(action, qOverload<int>(&QComboBox::currentIndexChanged), this, [shown, changed] { shown(); changed(); });
            connect(where, qOverload<int>(&QComboBox::currentIndexChanged), this, [shown, changed] { shown(); changed(); });
            connect(roles, &RoleSelect::changed, this, changed);

            reader_ = [action, where, channels, minutes, roles] {
                const bool locking = action->currentData().toBool();
                QJsonObject o{ {"kind", "lock"}, {"locked", locking} };
                if (where->currentData().toString().isEmpty()) o["channels"] = idsJson(channels->ids());
                else o["into"] = where->currentData().toString();
                if (locking) {
                    o["minutes"] = minutes->currentData().toInt();
                    o["roles"] = idsJson(roles->ids());
                }
                return o;
            };
            return;
        }

        if (kind == QLatin1String("pause_invites")) {
            setHead(Glyph::Shield, text("title.pauseInvites"));
            QComboBox* minutes = picker(this);
            minutes->addItem(text("step.resumeInvites"), 0);
            for (int m : kModerationMinutes) minutes->addItem(text("step.pauseInvitesFor").arg(TimeText::length(m * 60)), m);
            chooseData(minutes, step.value("minutes").toInt(15));
            connect(minutes, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
            grid->addField(text("field.invites"), minutes);
            reader_ = [minutes] { return QJsonObject{ {"kind", "pause_invites"}, {"minutes", minutes->currentData().toInt()} }; };
            return;
        }

        if (kind == QLatin1String("delete")) {
            if (step.value("what").toString() != QLatin1String("recent")) {
                setHead(Glyph::Trash, text("title.deleteMessage"));
                auto* note = new QLabel(text("step.deleteMessage"), this);
                note->setObjectName(QStringLiteral("reflexHint"));
                note->setWordWrap(true);
                grid->addWidget(note, true);
                reader_ = [] { return QJsonObject{ {"kind", "delete"}, {"what", "message"} }; };
                return;
            }

            setHead(Glyph::Trash, text("title.deleteRecent"));
            auto* count = new QSpinBox(this);
            count->setObjectName(QStringLiteral("reflexSpin"));
            count->setRange(1, 50);
            count->setValue(step.value("count").toInt(10));
            count->setAccessibleName(text("field.last"));
            grid->addField(text("field.last"), count);

            target_ = picker(this);
            fillSubjects(target_, *ctx_, step.value("target").toString(QStringLiteral("member")));
            grid->addField(text("field.byWhom"), target_);
            connect(count, qOverload<int>(&QSpinBox::valueChanged), this, changed);

            reader_ = [this, count] {
                return QJsonObject{ {"kind", "delete"}, {"what", "recent"}, {"target", target_->currentData().toString()},
                                    {"count", count->value()} };
            };
            return;
        }

        if (kind == QLatin1String("create_thread")) {
            setHead(Glyph::Thread, text("title.createThread"));
            channel_ = picker(this);
            if (hasMessage(ctx_->trigger)) channel_->addItem(text("step.onTheMessage"), QString());
            for (const auto& [name, id] : ctx_->chatChannels) channel_->addItem(text("step.inChannel").arg(name), QString::number(id));
            chooseData(channel_, step.value("channel").toString());
            grid->addField(text("field.in"), channel_);

            ReflexValueEdit* name = valueBox(step.value("title").toString(), text("look.threadName"));
            grid->addField(text("look.threadName"), name, true);
            ReflexValueEdit* first = valueBox(step.value("text").toString(), text("look.firstMessage"));
            grid->addField(text("look.firstMessage"), first, true);

            // Private: seen by the reflex's saver, its roles and, where there is one, the member it is about.
            auto* privately = new QCheckBox(text("look.privateThread"), this);
            privately->setChecked(step.value("private").toBool());
            grid->addField(QString(), privately);

            EditorContext* ctx = ctx_;
            auto* roles = new RoleSelect([ctx] { return holdableRoles(*ctx); },
                                         [ctx](quint64 id) { return ctx->names.role ? ctx->names.role(id) : QString(); }, this);
            roles->setMaxIds(synapsys::model::kMaxPrivateThreadRoles);
            roles->setIds(idsFrom(step.value("roles")));
            roles->setEmptyText(text("label.noThreadRoles"));
            grid->addField(text("field.threadRoles"), roles);

            QCheckBox* member = nullptr;
            if (hasMember(ctx_->trigger)) {
                member = new QCheckBox(text("look.threadWithMember"), this);
                member->setChecked(step.value("member").toBool(true));
                grid->addField(QString(), member);
                connect(member, &QCheckBox::toggled, this, changed);
            }

            const auto shown = [privately, roles, member] {
                FieldGrid::setFieldVisible(roles, privately->isChecked());
                if (member) FieldGrid::setFieldVisible(member, privately->isChecked());
            };
            shown();
            connect(privately, &QCheckBox::toggled, this, [shown, changed] { shown(); changed(); });
            connect(roles, &RoleSelect::changed, this, changed);

            reader_ = [this, name, first, privately, roles, member] {
                QJsonObject o{ {"kind", "create_thread"}, {"title", name->templateText()} };
                if (!channel_->currentData().toString().isEmpty()) o["channel"] = channel_->currentData().toString();
                if (!first->templateText().isEmpty()) o["text"] = first->templateText();
                if (privately->isChecked()) {
                    o["private"] = true;
                    o["roles"] = idsJson(roles->ids());
                    if (member) o["member"] = member->isChecked();
                }
                return o;
            };
            return;
        }

        if (kind == QLatin1String("create_poll")) {
            setHead(Glyph::Check, text("title.createPoll"));
            channel_ = picker(this);
            channelsOf_ = &ctx_->chatChannels;
            fillChannels(channel_, *channelsOf_, step.value("channel").toString().toULongLong());
            grid->addField(text("field.in"), channel_);

            QComboBox* closes = picker(this);
            for (int s : kPollCloses) closes->addItem(s == 0 ? text("look.never") : TimeText::length(s), s);
            chooseData(closes, step.value("closesIn").toInt(86400));
            grid->addField(text("look.closes"), closes);
            connect(closes, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);

            ReflexValueEdit* question = valueBox(step.value("title").toString(), text("look.question"));
            grid->addField(text("look.question"), question, true);

            // Its options, in words; two to ten, one more appearing as the last shown is filled.
            QVector<QLineEdit*> edits;
            QJsonArray given = step.value("choices").toArray();
            while (given.size() < 2) given.append(QString());
            for (int i = 0; i < cards::kMaxPollOptions; ++i) {
                auto* e = new QLineEdit(i < given.size() ? unliteral(given[i].toString()) : QString(), this);
                e->setObjectName(QStringLiteral("reflexField"));
                e->setMaxLength(cards::kMaxOptionChars);
                e->setPlaceholderText(text("placeholder.pollOption").arg(i + 1));
                e->setAccessibleName(text("placeholder.pollOption").arg(i + 1));
                grid->addField(text("field.option").arg(i + 1), e);
                FieldGrid::setFieldVisible(e, i < std::max(3, static_cast<int>(given.size()) + 1));
                edits.append(e);
                connect(e, &QLineEdit::textEdited, this, changed);
            }
            for (int i = 0; i + 1 < edits.size(); ++i) {
                QLineEdit* next = edits[i + 1];
                connect(edits[i], &QLineEdit::textEdited, next, [next](const QString& t) { if (!t.isEmpty()) FieldGrid::setFieldVisible(next, true); });
            }

            auto* multiple = new QCheckBox(text("look.multiple"), this);
            multiple->setChecked(step.value("multiple").toBool());
            grid->addField(QString(), multiple);
            connect(multiple, &QCheckBox::toggled, this, changed);

            reader_ = [this, question, edits, multiple, closes] {
                QJsonArray choices;
                for (QLineEdit* e : edits)
                    if (!e->text().trimmed().isEmpty()) choices.append(literal(e->text().trimmed()));
                return QJsonObject{ {"kind", "create_poll"}, {"channel", channel_->currentData().toString()}, {"title", question->templateText()},
                                    {"choices", choices}, {"multiple", multiple->isChecked()}, {"closesIn", closes->currentData().toInt()} };
            };
            return;
        }

        if (kind == QLatin1String("create_event")) {
            setHead(Glyph::Calendar, text("title.createEvent"));
            channel_ = picker(this);
            channelsOf_ = &ctx_->calendars;
            fillChannels(channel_, *channelsOf_, step.value("channel").toString().toULongLong());
            grid->addField(text("field.in"), channel_);

            QComboBox* starts = picker(this);
            for (int m : kEventStarts) starts->addItem(m == 0 ? text("look.rightAway") : text("look.inTime").arg(TimeText::length(m * 60)), m);
            chooseData(starts, step.value("minutes").toInt(60));
            grid->addField(text("field.starts"), starts);
            QComboBox* lasts = minutesPicker(kEventLengths, step.value("duration").toInt(60));
            grid->addField(text("field.lasting"), lasts);
            connect(starts, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);

            ReflexValueEdit* title = valueBox(step.value("title").toString(), text("look.eventTitle"));
            grid->addField(text("look.eventTitle"), title, true);
            reader_ = [this, starts, lasts, title] {
                return QJsonObject{ {"kind", "create_event"}, {"channel", channel_->currentData().toString()}, {"title", title->templateText()},
                                    {"minutes", starts->currentData().toInt()}, {"duration", lasts->currentData().toInt()} };
            };
            return;
        }

        if (kind == QLatin1String("lock_thread") || kind == QLatin1String("archive_thread")) {
            // The thread it happened in: locked or archived, or opened again.
            const bool archive = kind == QLatin1String("archive_thread");
            const QString flag = archive ? QStringLiteral("archived") : QStringLiteral("locked");
            setHead(Glyph::Thread, text(archive ? "title.archiveThread" : "title.lockThread"));
            QComboBox* action = picker(this);
            action->addItem(text(archive ? "step.archiveThread" : "step.lockThread"), true);
            action->addItem(text(archive ? "step.unarchiveThread" : "step.unlockThread"), false);
            chooseData(action, step.value(flag).toBool(true));
            grid->addField(text("field.action"), action);
            auto* note = new QLabel(text("step.threadItHappenedIn"), this);
            note->setObjectName(QStringLiteral("reflexHint"));
            note->setWordWrap(true);
            grid->addWidget(note, true);
            connect(action, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
            reader_ = [action, kind, flag] { return QJsonObject{ {"kind", kind}, {flag, action->currentData().toBool()} }; };
            return;
        }

        if (kind == QLatin1String("move_list_item")) {
            // The item that set it off, to a column of its list: that list's columns, asked for.
            setHead(Glyph::List, text("title.moveListItem"));
            auto* column = picker(this);
            const QString wanted = step.value("column").toString();
            column->addItem(text("placeholder.chooseColumn"), QString());
            if (!wanted.isEmpty()) column->addItem(wanted, wanted);
            column->setCurrentIndex(column->count() - 1);
            grid->addField(text("field.toColumn"), column);
            if (ctx_->triggerList == 0) {
                column->setEnabled(false);
                column->setToolTip(text("tooltip.pickOneList"));
            } else if (ctx_->reflexes) {
                ctx_->reflexes->listColumns(ctx_->triggerList, [column = QPointer<QComboBox>(column), wanted](const QVector<QPair<QString, QString>>& columns) {
                    if (!column) return;
                    const QSignalBlocker hold(column);
                    while (column->count() > 1) column->removeItem(1);
                    for (const auto& [id, name] : columns) column->addItem(name, id);
                    column->setCurrentIndex(std::max(0, column->findData(wanted)));
                });
            }
            connect(column, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
            reader_ = [column] { return QJsonObject{ {"kind", "move_list_item"}, {"column", column->currentData().toString()} }; };
            return;
        }

        if (kind == QLatin1String("create_list_item") || kind == QLatin1String("create_forum_post")) {
            const bool forum = kind == QLatin1String("create_forum_post");
            setHead(forum ? Glyph::Thread : Glyph::List, text(forum ? "title.createForumPost" : "title.createListItem"));
            channel_ = picker(this);
            channelsOf_ = forum ? &ctx_->forums : &ctx_->lists;
            fillChannels(channel_, *channelsOf_, step.value("channel").toString().toULongLong());
            grid->addField(text("field.in"), channel_);

            ReflexValueEdit* title = valueBox(step.value("title").toString(), text("look.itemTitle"));
            grid->addField(text("look.itemTitle"), title, true);
            ReflexValueEdit* body = nullptr;
            if (forum) {
                body = valueBox(step.value("text").toString(), text("label.message"));
                grid->addField(text("field.message"), body, true);
            }

            reader_ = [this, kind, title, body] {
                QJsonObject o{ {"kind", kind}, {"channel", channel_->currentData().toString()}, {"title", title->templateText()} };
                if (body) o["text"] = body->templateText();
                return o;
            };
            return;
        }

        if (kind == QLatin1String("create_channel")) {
            setHead(Glyph::Thread, text("title.createChannel"));
            ReflexValueEdit* name = valueBox(step.value("name").toString(), text("step.fieldName"));
            grid->addField(text("step.fieldName"), name, true);

            // Where and what kind: fixed here, never from anything a member typed.
            QComboBox* category = picker(this);
            fillChannels(category, ctx_->categories, step.value("category").toString().toULongLong());
            category->setItemText(0, text("placeholder.chooseCategory"));
            grid->addField(text("step.fieldCategory"), category);
            QComboBox* type = picker(this);
            for (const MadeKind& k : kMadeKinds) type->addItem(QCoreApplication::translate("CreateChannelDialog", k.name), QString::fromLatin1(k.key));
            chooseData(type, step.value("type").toString(QStringLiteral("text")));
            grid->addField(text("step.fieldKind"), type);

            // For whom, and who else is let in: the short list of rights, and nothing else.
            QComboBox* target = picker(this);
            fillSubjects(target, *ctx_, step.value("target").toString());
            for (int i = target->count() - 1; i >= 0; --i)
                if (target->itemData(i).toString().startsWith(QLatin1String("option."))) target->removeItem(i);
            grid->addField(text("step.fieldFor"), target);

            EditorContext* ctx = ctx_;
            auto* roles = new RoleSelect([ctx] { return holdableRoles(*ctx); },
                                         [ctx](quint64 id) { return ctx->names.role ? ctx->names.role(id) : QString(); }, this);
            roles->setMaxIds(5);
            roles->setIds(idsFrom(step.value("roles")));
            roles->setEmptyText(text("label.nobodyElse"));
            grid->addField(text("step.fieldAlso"), roles);

            // How many, and how long it lives.
            auto* each = new QSpinBox(this);
            each->setObjectName(QStringLiteral("reflexSpin"));
            each->setRange(1, 5);
            each->setValue(step.value("perMember").toInt(1));
            each->setAccessibleName(text("step.fieldOpen"));
            grid->addField(text("step.fieldOpen"), each);
            auto* idle = new QSpinBox(this);
            idle->setObjectName(QStringLiteral("reflexSpin"));
            idle->setRange(0, 90);
            idle->setSpecialValueText(text("step.never"));
            idle->setValue(step.value("idleDays").toInt(0));
            idle->setAccessibleName(text("step.fieldQuiet"));
            grid->addField(text("step.fieldQuiet"), idle);

            auto* rights = new QLabel(text("step.channelRights"), this);
            rights->setObjectName(QStringLiteral("reflexHint"));
            rights->setWordWrap(true);
            grid->addWidget(rights, true);

            connect(category, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
            connect(type, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
            connect(target, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
            connect(roles, &RoleSelect::changed, this, changed);
            connect(each, qOverload<int>(&QSpinBox::valueChanged), this, changed);
            connect(idle, qOverload<int>(&QSpinBox::valueChanged), this, changed);
            reader_ = [name, category, type, target, roles, each, idle] {
                return QJsonObject{ {"kind", "create_channel"}, {"name", name->templateText()}, {"category", category->currentData().toString()},
                                    {"type", type->currentData().toString()}, {"target", target->currentData().toString()},
                                    {"roles", idsJson(roles->ids())}, {"perMember", each->value()}, {"idleDays", idle->value()} };
            };
            return;
        }

        if (kind == QLatin1String("delete_channel")) {
            setHead(Glyph::Trash, text("title.deleteChannel"));
            QComboBox* where = picker(this);
            if (hasPlace(ctx_->trigger) || ctx_->inButton) where->addItem(text("step.channelHere"), QStringLiteral("here"));
            if (!ctx_->inButton) where->addItem(text("step.channelNew"), QStringLiteral("new"));
            chooseData(where, step.value("into").toString());
            grid->addField(text("field.channel"), where);
            QComboBox* delay = picker(this);
            for (int m : kCloseDelays) delay->addItem(m == 0 ? text("step.rightAway") : TimeText::length(m * 60), m);
            chooseData(delay, step.value("minutes").toInt(0));
            grid->addField(text("field.after"), delay);
            auto* only = new QLabel(text("step.onlyItsOwn"), this);
            only->setObjectName(QStringLiteral("reflexHint"));
            only->setWordWrap(true);
            grid->addWidget(only, true);
            connect(where, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
            connect(delay, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
            reader_ = [where, delay] {
                return QJsonObject{ {"kind", "delete_channel"}, {"into", where->currentData().toString()}, {"minutes", delay->currentData().toInt()} };
            };
            return;
        }

        // A kind this client doesn't know: kept as it came, so saving it changes nothing.
        // The kind is the server's word: shown plain, cleaned, and cut short.
        setHead(Glyph::Bolt, text("step.unknown").arg(synapsys::text::displayName(kind, 40)));
        Q_UNUSED(middle);
        reader_ = [step] { return step; };
    }
}
