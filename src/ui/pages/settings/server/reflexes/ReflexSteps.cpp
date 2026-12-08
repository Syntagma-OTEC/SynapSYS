/**
 * @file ReflexSteps.cpp
 * @brief Step cards and their lists; the steps added with buttons and forms (moderation, other channels, a form, a mark) as sentences.
 * @author SashexSRB
 */
#include "ReflexSteps.h"
#include "ReflexLook.h"
#include "ReflexMedia.h"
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
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

namespace synapsys::ui::reflexes {

    namespace {
        namespace cards = synapsys::model::cards;

        /** @brief The steps built by the load going on, in every list under it, so one budget covers them all. */
        int gLoadDepth = 0;
        int gLoaded = 0;

        /** @brief How long a given role lasts, as the menu offers it. */
        const QVector<int> kRoleLengths = { 0, 600, 3600, 6 * 3600, 86400, 7 * 86400, 30 * 86400 };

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
        const StepKind kind = kind_;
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
        const auto channelSelect = [&](const model::NamedIds* offered, const QJsonValue& ids, const QString& empty) {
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

        if (kind == StepKind::Mark) {
            setHead(Glyph::Check, text("title.mark"));
            ReflexValueEdit* note = valueBox(step.value("text").toString(), text("field.note"));
            grid->addField(text("field.note"), note, true);
            reader_ = [note] { return QJsonObject{ {"kind", "mark"}, {"text", note->templateText()} }; };
            return;
        }

        if (kind == StepKind::AskForm) {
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

        if (kind == StepKind::SlowMode) {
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

        if (kind == StepKind::Lock) {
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

        if (kind == StepKind::PauseInvites) {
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

        if (kind == StepKind::Delete) {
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

        if (kind == StepKind::CreateThread) {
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

        if (kind == StepKind::CreatePoll) {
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

        if (kind == StepKind::CreateEvent) {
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

        if (kind == StepKind::LockThread || kind == StepKind::ArchiveThread) {
            // The thread it happened in: locked or archived, or opened again.
            const bool archive = kind == StepKind::ArchiveThread;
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
            reader_ = [action, kind, flag] { return QJsonObject{ {"kind", keyOf(kind)}, {flag, action->currentData().toBool()} }; };
            return;
        }

        if (kind == StepKind::MoveListItem) {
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

        if (kind == StepKind::CreateListItem || kind == StepKind::CreateForumPost) {
            const bool forum = kind == StepKind::CreateForumPost;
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
                QJsonObject o{ {"kind", keyOf(kind)}, {"channel", channel_->currentData().toString()}, {"title", title->templateText()} };
                if (body) o["text"] = body->templateText();
                return o;
            };
            return;
        }

        if (kind == StepKind::CreateChannel) {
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

        if (kind == StepKind::DeleteChannel) {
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
        setHead(Glyph::Bolt, text("step.unknown").arg(synapsys::text::displayName(step.value("kind").toString(), 40)));
        Q_UNUSED(middle);
        reader_ = [step] { return step; };
    }

    QWidget* numberWithUnit(QLineEdit* number, QComboBox* unit, QWidget* parent) {
        auto* box = new QWidget(parent);
        box->setObjectName(QStringLiteral("reflexSentence"));
        auto* row = new QHBoxLayout(box);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(8);
        number->setParent(box);
        number->setFixedWidth(88);
        unit->setParent(box);
        FieldGrid::fit(unit);
        row->addWidget(number);
        row->addWidget(unit, 1);
        return box;
    }

    // --- Step cards ---

    void StepCard::setHead(Glyph g, const QString& title) {
        glyph_->setPixmap(glyph(g, 16, mutedColour(), devicePixelRatioF()));
        title_->setText(title);
    }

    StepCard::StepCard(EditorContext* ctx, const QJsonObject& step, int depth, StepList* list)
        : QFrame(list), ctx_(ctx), kind_(model::reflex::stepOf(step.value("kind").toString())), depth_(depth) {
        setObjectName(QStringLiteral("reflexStep"));
        setProperty("nested", depth > 0);

        // A card: its header (number, glyph, title, and the menu at the far right), then its fields, then what is more.
        auto* middle = new QVBoxLayout(this);
        middle->setContentsMargins(depth > 0 ? 12 : 14, 10, depth > 0 ? 8 : 10, depth > 0 ? 10 : 12);
        middle->setSpacing(10);

        auto* head = new QHBoxLayout;
        head->setSpacing(8);
        number_ = new QLabel(this);
        number_->setObjectName(QStringLiteral("reflexStepNumber"));
        number_->setAlignment(Qt::AlignCenter);
        number_->setFixedSize(22, 22);
        number_->setVisible(depth == 0);
        head->addWidget(number_);
        glyph_ = new QLabel(this);
        glyph_->setObjectName(QStringLiteral("reflexGlyph"));
        head->addWidget(glyph_);
        title_ = new QLabel(this);
        title_->setObjectName(QStringLiteral("reflexStepTitle"));
        title_->setTextFormat(Qt::PlainText);
        head->addWidget(title_, 1);
        middle->addLayout(head);

        grid_ = new FieldGrid(this);
        middle->addWidget(grid_);
        const auto changed = [this] { if (ctx_->changed) ctx_->changed(); };

        if (kind_ == StepKind::Post || kind_ == StepKind::Reply) {
            if (kind_ == StepKind::Post) {
                setHead(Glyph::Message, text("title.post"));
                channel_ = picker(this);
                channelsOf_ = &ctx_->postChannels;
                fillPostChannels(channel_, *ctx_, *channelsOf_,
                                 step.contains("into") ? QStringLiteral("@") + step.value("into").toString() : step.value("channel").toString());
                grid_->addField(text("field.in"), channel_);
            } else {
                setHead(Glyph::Reply, text("title.reply"));
                to_ = picker(this);
                to_->addItem(text("reply.toUser"), QStringLiteral("user"));
                if (ctx_->trigger != Trigger::MemberAction) to_->addItem(text("reply.inChannel"), QStringLiteral("channel"));
                chooseData(to_, step.value("to").toString(QStringLiteral("user")));
                grid_->addField(text("field.to"), to_);
            }

            // Its words, with how they are chosen and who they ping, then how it looks, with its buttons.
            words_ = new WordsBox(ctx_, step, this);
            QLabel* counter = nullptr;
            grid_->addField(text("field.message"), words_, true, &counter);
            words_->setCounter(counter);
            grid_->addField(text("field.words"), words_->modeBox());
            grid_->addField(text("field.pings"), words_->pingsBox());
            connect(words_, &WordsBox::changed, this, changed);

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
        } else if (kind_ == StepKind::If) {
            setHead(Glyph::Branch, text("title.if"));
            condition_ = new ConditionRow(ctx_, step.value("condition").toObject(), this);
            grid_->addWidget(condition_, true);
            connect(condition_, &ConditionRow::changed, this, changed);
            buildBranches(step, middle);
        } else if (kind_ == StepKind::Wait) {
            // As long as the step says, or as a number option of the command says, in minutes, hours or days.
            setHead(Glyph::Clock, text("title.wait"));
            waitFrom_ = picker(this);
            waitFrom_->addItem(text("wait.for"), QString());
            for (const OptionInfo& o : ctx_->options)
                if (o.type == QLatin1String("number") && !o.name.isEmpty())
                    waitFrom_->addItem(text("wait.asOption").arg(o.name), o.name);
            chooseData(waitFrom_, step.value("option").toString());
            grid_->addField(text("field.wait"), waitFrom_);

            const int seconds = step.value("seconds").toInt(86400);
            const int unit = step.contains("option")
                ? (step.value("unit").toString() == QLatin1String("days") ? 86400
                   : step.value("unit").toString() == QLatin1String("hours") ? 3600 : 60)
                : seconds % 86400 == 0 ? 86400 : seconds % 3600 == 0 ? 3600 : 60;
            amount_ = new QLineEdit(QString::number(std::max(1, seconds / unit)), this);
            amount_->setObjectName(QStringLiteral("reflexField"));
            amount_->setValidator(new QIntValidator(1, 43200, amount_));
            amount_->setAccessibleName(text("field.for"));

            unit_ = picker(this);
            unit_->addItem(text("unit.minutes"), 60);
            unit_->addItem(text("unit.hours"), 3600);
            unit_->addItem(text("unit.days"), 86400);
            chooseData(unit_, unit);
            grid_->addField(text("field.for"), numberWithUnit(amount_, unit_, this));

            const auto shown = [this] { amount_->setVisible(waitFrom_->currentData().toString().isEmpty()); };
            shown();
            connect(waitFrom_, qOverload<int>(&QComboBox::currentIndexChanged), this, shown);
            connect(amount_, &QLineEdit::textEdited, this, changed);
        } else if (kind_ == StepKind::ChangeValue || kind_ == StepKind::AddLine) {
            const bool change = kind_ == StepKind::ChangeValue;
            setHead(Glyph::Database, text(change ? "title.changeValue" : "title.addLine"));
            value_ = picker(this);
            for (const SavedValueInfo& v : ctx_->saved)
                if (v.number == change) value_->addItem(v.key, v.key);
            chooseData(value_, step.value("value").toString());
            grid_->addField(text("field.value"), value_);
            target_ = picker(this);
            fillSubjects(target_, *ctx_, step.value("target").toString(QStringLiteral("member")));
            grid_->addField(text("field.whose"), target_);

            if (change) {
                op_ = picker(this);
                op_->addItem(text("op.add"), QStringLiteral("add"));
                op_->addItem(text("op.set"), QStringLiteral("set"));
                chooseData(op_, step.value("op").toString(QStringLiteral("add")));
                grid_->addField(text("field.do"), op_);
                amount_ = new QLineEdit(QString::number(static_cast<qint64>(step.value("amount").toDouble(1))), this);
                amount_->setObjectName(QStringLiteral("reflexField"));
                amount_->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("-?[0-9]{0,10}")), amount_));
                amount_->setAccessibleName(text("field.amount"));
                grid_->addField(text("field.amount"), amount_);
                connect(amount_, &QLineEdit::textEdited, this, changed);
            }
            connect(value_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { arrangeValueStep(); });
            arrangeValueStep();

            if (!change) {
                lineText_ = new ReflexValueEdit(this);
                lineText_->setNames(ctx_->names);
                lineText_->setTemplate(step.value("text").toString());
                lineText_->setAccessibleName(text("field.line"));
                grid_->addField(text("field.line"), lineText_, true);
                connect(lineText_, &QTextEdit::textChanged, this, changed);
                connect(lineText_, &ReflexValueEdit::focused, this, [this] { if (ctx_->textFocused) ctx_->textFocused(lineText_); });
            }
        } else if (kind_ == StepKind::Timeout) {
            setHead(Glyph::Mute, text("title.timeout"));
            target_ = picker(this);
            fillSubjects(target_, *ctx_, step.value("target").toString(QStringLiteral("member")));
            grid_->addField(text("field.who"), target_);
            duration_ = picker(this);
            for (int seconds : { 60, 300, 600, 3600, 2 * 3600, 86400, 7 * 86400, 28 * 86400 }) duration_->addItem(TimeText::length(seconds), seconds);
            chooseData(duration_, step.value("seconds").toInt(3600));
            grid_->addField(text("field.for"), duration_);
        } else if (kind_ != StepKind::GiveRole && kind_ != StepKind::TakeRole) {
            buildMore(step, middle);
        } else {
            const bool give = kind_ == StepKind::GiveRole;
            setHead(Glyph::Role, text(give ? "title.give" : "title.take"));
            role_ = picker(this);
            fillRoles(role_, *ctx_, step.value("role").toString().toULongLong());
            grid_->addField(text("field.role"), role_);

            target_ = picker(this);
            fillSubjects(target_, *ctx_, step.value("target").toString(QStringLiteral("member")));
            grid_->addField(text(give ? "field.to" : "field.from"), target_);

            if (give) {
                duration_ = picker(this);
                for (int seconds : kRoleLengths)
                    duration_->addItem(seconds == 0 ? text("duration.untilTaken") : text("duration.for").arg(TimeText::length(seconds)), seconds);
                chooseData(duration_, step.value("seconds").toInt());
                grid_->addField(text("field.for"), duration_);
            }
        }

        // Moved, copied or taken out from its menu: at the far right of the header.
        auto* more = new QToolButton(this);
        more->setObjectName(QStringLiteral("reflexStepMenu"));
        more->setIcon(QIcon(glyph(Glyph::More, 16, mutedColour(), devicePixelRatioF())));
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
        head->addWidget(more, 0, Qt::AlignTop);

        for (QComboBox* c : { channel_, to_, role_, target_, duration_, waitFrom_, unit_, op_, value_ })
            if (c) connect(c, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
    }

    void StepCard::arrangeValueStep() {
        if (!value_) return;

        // A value for the server is nobody's: no "of whom".
        bool perMember = true;
        for (const SavedValueInfo& v : ctx_->saved)
            if (v.key == value_->currentData().toString()) perMember = v.perMember;
        FieldGrid::setFieldVisible(target_, perMember && target_->count() > 0);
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

            auto* add = linkButton(text("button.addStepHere"), bar);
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
        addOtherwise_ = linkButton(text("button.addOtherwise"), this);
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
        QJsonObject o{ {"kind", keyOf(kind_)} };
        if (kind_ == StepKind::Post) {
            const QString where = channel_->currentData().toString();
            if (where.startsWith(QLatin1Char('@'))) o["into"] = where.mid(1);
            else o["channel"] = where;
            words_->write(o);
            look_->write(o);
        } else if (kind_ == StepKind::Reply) {
            o["to"] = to_->currentData().toString();
            words_->write(o);
            look_->write(o);
        } else if (kind_ == StepKind::Wait) {
            const QString option = waitFrom_->currentData().toString();
            const int unit = unit_->currentData().toInt();
            if (!option.isEmpty()) {
                o["option"] = option;
                o["unit"] = unit == 86400 ? QStringLiteral("days") : unit == 3600 ? QStringLiteral("hours") : QStringLiteral("minutes");
            } else {
                o["seconds"] = std::clamp(amount_->text().toInt() * unit, 60, kMaxWaitSeconds);
            }
        } else if (kind_ == StepKind::ChangeValue || kind_ == StepKind::AddLine) {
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
        } else if (kind_ == StepKind::Timeout) {
            o["target"] = target_->currentData().toString();
            o["seconds"] = duration_->currentData().toInt();
        } else if (kind_ == StepKind::If) {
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
        for (StepKind k : { StepKind::GiveRole, StepKind::TakeRole, StepKind::Timeout, StepKind::SlowMode, StepKind::Lock,
                            StepKind::PauseInvites, StepKind::Delete, StepKind::CreateChannel, StepKind::DeleteChannel })
            if (kind_ == k) return true;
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
        if (channel_ && channelsOf_ && kind_ == StepKind::Post)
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
            if (ctx_->trigger != Trigger::MemberAction) to_->addItem(text("reply.inChannel"), QStringLiteral("channel"));
            chooseData(to_, was);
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
        if (isListItem(ctx_->trigger)) add("menu.stepMoveListItem", "move_list_item");
        if (hasPlace(ctx_->trigger) && !ctx_->inButton) {
            add("menu.stepLockThread", "lock_thread");
            add("menu.stepArchiveThread", "archive_thread");
        }
        if (!ctx_->forums.isEmpty()) add("menu.stepCreateForumPost", "create_forum_post");

        // Channels a reflex makes for someone, and closes: only where there is someone, and a place.
        menu->addSeparator();
        if (hasUser(ctx_->trigger) || ctx_->inButton) add("menu.stepCreateChannel", "create_channel");
        if (hasPlace(ctx_->trigger) || ctx_->inButton || ctx_->madeChannel) add("menu.stepDeleteChannel", "delete_channel");
    }

    void StepList::addStep(const QString& kind) {
        if (ctx_->stepCount && ctx_->stepCount() >= kMaxSteps) return;
        QJsonObject step{ {"kind", kind} };
        const StepKind k = model::reflex::stepOf(kind);
        if (k == StepKind::Post || k == StepKind::Reply) step["pings"] = QStringLiteral("member");
        if (k == StepKind::Wait || k == StepKind::Timeout) step["seconds"] = 3600;
        if (k == StepKind::ChangeValue) step["amount"] = 1;

        // Two menu items, one kind of step.
        if (kind == QLatin1String("delete_message")) step = QJsonObject{ {"kind", "delete"}, {"what", "message"} };
        if (kind == QLatin1String("delete_recent")) step = QJsonObject{ {"kind", "delete"}, {"what", "recent"}, {"count", 10} };
        if (k == StepKind::SlowMode) { step["seconds"] = 30; step["minutes"] = 15; }
        if (k == StepKind::Lock) { step["locked"] = true; step["minutes"] = 15; }
        if (k == StepKind::LockThread) step["locked"] = true;
        if (k == StepKind::ArchiveThread) step["archived"] = true;
        if (k == StepKind::CreateChannel) {
            const QString who = ctx_->inButton || !hasMember(ctx_->trigger) ? QStringLiteral("user") : QStringLiteral("member");
            step["name"] = QStringLiteral("channel-{%1.name}").arg(who);
            step["category"] = ctx_->categories.isEmpty() ? QString() : QString::number(ctx_->categories.first().id);
            step["type"] = QStringLiteral("text");
            step["target"] = who;
            step["roles"] = QJsonArray();
            step["perMember"] = 1;
            step["idleDays"] = 0;
        }
        if (k == StepKind::DeleteChannel) { step["into"] = hasPlace(ctx_->trigger) || ctx_->inButton ? QStringLiteral("here") : QStringLiteral("new"); step["minutes"] = 0; }
        if (k == StepKind::PauseInvites) step["minutes"] = 15;
        if (k == StepKind::CreatePoll) { step["choices"] = QJsonArray{ QString(), QString() }; step["closesIn"] = 86400; }
        if (k == StepKind::CreateEvent) { step["minutes"] = 60; step["duration"] = 60; }
        if (k == StepKind::AskForm)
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
