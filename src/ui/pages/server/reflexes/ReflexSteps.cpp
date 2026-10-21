/**
 * @file ReflexSteps.cpp
 * @brief The steps added with buttons and forms, each as a sentence: moderation that ends on its own, things made
 *        in the other kinds of channel, a form to ask with, and a mark on a decided post.
 * @author SashexSRB
 */
#include "ReflexParts.h"
#include "ReflexValueEdit.h"
#include "src/session/ClientSession.h"
#include "src/model/Card.h"
#include "src/ui/components/elements/Cards/CardDialogs.h"
#include "src/ui/pages/Overlay.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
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

    void StepCard::buildMore(const QJsonObject& step, QVBoxLayout* middle, QWidget* line) {
        auto* flow = line->layout();
        const auto changed = [this] { if (ctx_->changed) ctx_->changed(); };
        const QString kind = kind_;

        // A template box with values, as a message's; short ones kept short.
        const auto valueBox = [this, changed](const QString& tmpl, const QString& accessible, int height) {
            auto* edit = new ReflexValueEdit(this);
            edit->setNames(ctx_->names);
            edit->setTemplate(tmpl);
            edit->setAccessibleName(accessible);
            if (height > 0) edit->setFixedHeight(height);
            connect(edit, &QTextEdit::textChanged, this, changed);
            connect(edit, &ReflexValueEdit::focused, this, [this, edit] { if (ctx_->textFocused) ctx_->textFocused(edit); });
            return edit;
        };

        const auto minutesPicker = [&](const QVector<int>& choices, int chosen) {
            QComboBox* c = picker(line);
            for (int m : choices) c->addItem(lengthText(m * 60), m);
            chooseData(c, chosen);
            connect(c, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
            return c;
        };

        const auto channelPills = [&](const QVector<QPair<QString, quint64>>* offered, const QJsonValue& ids, const QString& empty) {
            EditorContext* ctx = ctx_;
            auto* pills = new IdPills([offered] { return *offered; },
                                      [ctx](quint64 id) { return ctx->names.channel ? ctx->names.channel(id) : QString(); },
                                      text("tooltip.addChannel"), line);
            pills->setIds(idsFrom(ids));
            pills->setEmptyText(empty);
            connect(pills, &IdPills::changed, this, changed);
            return pills;
        };

        if (kind == QLatin1String("mark")) {
            flow->addWidget(glyphLabel(Glyph::Check, line));
            flow->addWidget(word(text("step.mark"), line));
            middle->addWidget(line);
            ReflexValueEdit* note = valueBox(step.value("text").toString(), text("step.mark"), 40);
            middle->addWidget(note);
            reader_ = [note] { return QJsonObject{ {"kind", "mark"}, {"text", note->templateText()} }; };
            return;
        }

        if (kind == QLatin1String("ask_form")) {
            // The app's own form builder writes the questions; the title is the reflex's.
            flow->addWidget(glyphLabel(Glyph::Form, line));
            flow->addWidget(word(text("step.askForm"), line));
            auto* title = new QLineEdit(step.value("title").toString(), line);
            title->setObjectName(QStringLiteral("reflexField"));
            title->setMaxLength(cards::kMaxTitleChars);
            title->setPlaceholderText(text("placeholder.formTitle"));
            title->setAccessibleName(text("placeholder.formTitle"));
            title->setFixedWidth(220);
            flow->addWidget(title);
            auto* edit = linkButton(QString(), line);
            flow->addWidget(edit);
            middle->addWidget(line);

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
            flow->addWidget(glyphLabel(Glyph::Clock, line));
            flow->addWidget(word(text("step.slowMode"), line));
            QComboBox* seconds = picker(line);
            for (int s : kSlowModes) seconds->addItem(s == 0 ? text("slow.off") : lengthText(s), s);
            chooseData(seconds, step.value("seconds").toInt(30));
            flow->addWidget(seconds);

            flow->addWidget(word(text("step.in"), line));
            IdPills* channels = channelPills(&ctx_->chatChannels, step.value("channels"), text("label.everyChatChannel"));
            flow->addWidget(channels);
            QLabel* forWord = word(text("step.for"), line);
            flow->addWidget(forWord);
            QComboBox* minutes = minutesPicker(kModerationMinutes, step.value("minutes").toInt(15));
            flow->addWidget(minutes);

            const auto shown = [seconds, forWord, minutes] {
                const bool on = seconds->currentData().toInt() > 0;
                forWord->setVisible(on);
                minutes->setVisible(on);
            };
            shown();
            connect(seconds, qOverload<int>(&QComboBox::currentIndexChanged), this, [shown, changed] { shown(); changed(); });
            middle->addWidget(line);

            reader_ = [seconds, channels, minutes] {
                QJsonObject o{ {"kind", "slow_mode"}, {"seconds", seconds->currentData().toInt()}, {"channels", idsJson(channels->ids())} };
                if (seconds->currentData().toInt() > 0) o["minutes"] = minutes->currentData().toInt();
                return o;
            };
            return;
        }

        if (kind == QLatin1String("lock")) {
            flow->addWidget(glyphLabel(Glyph::Lock, line));
            QComboBox* action = picker(line);
            action->addItem(text("step.lock"), true);
            action->addItem(text("step.unlock"), false);
            chooseData(action, step.value("locked").toBool(true));
            flow->addWidget(action);

            IdPills* channels = channelPills(&ctx_->postChannels, step.value("channels"), text("placeholder.chooseChannel"));
            flow->addWidget(channels);
            QLabel* forWord = word(text("step.for"), line);
            flow->addWidget(forWord);
            QComboBox* minutes = minutesPicker(kModerationMinutes, step.value("minutes").toInt(15));
            flow->addWidget(minutes);

            QLabel* openTo = word(text("step.stillOpenTo"), line);
            flow->addWidget(openTo);
            EditorContext* ctx = ctx_;
            auto* roles = new IdPills([ctx] { return holdableRoles(*ctx); },
                                      [ctx](quint64 id) { return ctx->names.role ? ctx->names.role(id) : QString(); },
                                      text("tooltip.addRole"), line);
            roles->pickRolesFrom([ctx] { return ctx->session ? ctx->session->roles() : QVector<synapsys::model::RoleDef>(); });
            roles->setIds(idsFrom(step.value("roles")));
            roles->setEmptyText(text("label.nobodyElse"));
            flow->addWidget(roles);

            const auto shown = [action, forWord, minutes, openTo, roles] {
                const bool locking = action->currentData().toBool();
                for (QWidget* w : { static_cast<QWidget*>(forWord), static_cast<QWidget*>(minutes), static_cast<QWidget*>(openTo),
                                    static_cast<QWidget*>(roles) })
                    w->setVisible(locking);
            };
            shown();
            connect(action, qOverload<int>(&QComboBox::currentIndexChanged), this, [shown, changed] { shown(); changed(); });
            connect(roles, &IdPills::changed, this, changed);
            middle->addWidget(line);

            reader_ = [action, channels, minutes, roles] {
                const bool locking = action->currentData().toBool();
                QJsonObject o{ {"kind", "lock"}, {"locked", locking}, {"channels", idsJson(channels->ids())} };
                if (locking) {
                    o["minutes"] = minutes->currentData().toInt();
                    o["roles"] = idsJson(roles->ids());
                }
                return o;
            };
            return;
        }

        if (kind == QLatin1String("pause_invites")) {
            flow->addWidget(glyphLabel(Glyph::Shield, line));
            QComboBox* minutes = picker(line);
            minutes->addItem(text("step.resumeInvites"), 0);
            for (int m : kModerationMinutes) minutes->addItem(text("step.pauseInvitesFor").arg(lengthText(m * 60)), m);
            chooseData(minutes, step.value("minutes").toInt(15));
            connect(minutes, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
            flow->addWidget(minutes);
            middle->addWidget(line);
            reader_ = [minutes] { return QJsonObject{ {"kind", "pause_invites"}, {"minutes", minutes->currentData().toInt()} }; };
            return;
        }

        if (kind == QLatin1String("delete")) {
            flow->addWidget(glyphLabel(Glyph::Trash, line));
            if (step.value("what").toString() != QLatin1String("recent")) {
                flow->addWidget(word(text("step.deleteMessage"), line));
                middle->addWidget(line);
                reader_ = [] { return QJsonObject{ {"kind", "delete"}, {"what", "message"} }; };
                return;
            }

            flow->addWidget(word(text("step.deleteLast"), line));
            auto* count = new QSpinBox(line);
            count->setObjectName(QStringLiteral("reflexSpin"));
            count->setRange(1, 50);
            count->setValue(step.value("count").toInt(10));
            count->setAccessibleName(text("step.deleteLast"));
            flow->addWidget(count);

            flow->addWidget(word(text("step.messagesBy"), line));
            target_ = picker(line);
            fillSubjects(target_, *ctx_, step.value("target").toString(QStringLiteral("member")));
            flow->addWidget(target_);
            flow->addWidget(word(text("step.whereItHappened"), line));
            connect(count, qOverload<int>(&QSpinBox::valueChanged), this, changed);
            middle->addWidget(line);

            reader_ = [this, count] {
                return QJsonObject{ {"kind", "delete"}, {"what", "recent"}, {"target", target_->currentData().toString()},
                                    {"count", count->value()} };
            };
            return;
        }

        if (kind == QLatin1String("create_thread")) {
            flow->addWidget(glyphLabel(Glyph::Thread, line));
            flow->addWidget(word(text("step.startThread"), line));
            channel_ = picker(line);
            if (hasMessage(ctx_->trigger)) channel_->addItem(text("step.onTheMessage"), QString());
            for (const auto& [name, id] : ctx_->chatChannels) channel_->addItem(text("step.inChannel").arg(name), QString::number(id));
            chooseData(channel_, step.value("channel").toString());
            flow->addWidget(channel_);
            middle->addWidget(line);

            middle->addWidget(word(text("look.threadName"), this));
            ReflexValueEdit* name = valueBox(step.value("title").toString(), text("look.threadName"), 40);
            middle->addWidget(name);
            middle->addWidget(word(text("look.firstMessage"), this));
            ReflexValueEdit* first = valueBox(step.value("text").toString(), text("look.firstMessage"), 0);
            middle->addWidget(first);

            reader_ = [this, name, first] {
                QJsonObject o{ {"kind", "create_thread"}, {"title", name->templateText()} };
                if (!channel_->currentData().toString().isEmpty()) o["channel"] = channel_->currentData().toString();
                if (!first->templateText().isEmpty()) o["text"] = first->templateText();
                return o;
            };
            return;
        }

        if (kind == QLatin1String("create_poll")) {
            flow->addWidget(glyphLabel(Glyph::Check, line));
            flow->addWidget(word(text("step.startPoll"), line));
            channel_ = picker(line);
            channelsOf_ = &ctx_->chatChannels;
            fillChannels(channel_, *channelsOf_, step.value("channel").toString().toULongLong());
            flow->addWidget(channel_);
            middle->addWidget(line);
            middle->addWidget(word(text("look.question"), this));
            ReflexValueEdit* question = valueBox(step.value("title").toString(), text("look.question"), 40);
            middle->addWidget(question);

            // Its options, in words; two to ten.
            QWidget* options = sentence(this);
            QVector<QLineEdit*> edits;
            QJsonArray given = step.value("choices").toArray();
            while (given.size() < 2) given.append(QString());
            for (int i = 0; i < cards::kMaxPollOptions; ++i) {
                auto* e = new QLineEdit(i < given.size() ? unliteral(given[i].toString()) : QString(), options);
                e->setObjectName(QStringLiteral("reflexField"));
                e->setMaxLength(cards::kMaxOptionChars);
                e->setPlaceholderText(text("placeholder.pollOption").arg(i + 1));
                e->setAccessibleName(text("placeholder.pollOption").arg(i + 1));
                e->setFixedWidth(150);
                e->setVisible(i < std::max(3, static_cast<int>(given.size()) + 1));
                options->layout()->addWidget(e);
                edits.append(e);
                connect(e, &QLineEdit::textEdited, this, changed);
            }

            // One more appears as the last shown is filled.
            for (int i = 0; i + 1 < edits.size(); ++i) {
                QLineEdit* next = edits[i + 1];
                connect(edits[i], &QLineEdit::textEdited, next, [next](const QString& t) { if (!t.isEmpty()) next->show(); });
            }
            middle->addWidget(options);

            QWidget* settings = sentence(this);
            auto* multiple = new QCheckBox(text("look.multiple"), settings);
            multiple->setChecked(step.value("multiple").toBool());
            settings->layout()->addWidget(multiple);
            settings->layout()->addWidget(word(text("look.closes"), settings));
            QComboBox* closes = picker(settings);
            for (int s : kPollCloses) closes->addItem(s == 0 ? text("look.never") : lengthText(s), s);
            chooseData(closes, step.value("closesIn").toInt(86400));
            settings->layout()->addWidget(closes);
            middle->addWidget(settings);
            connect(multiple, &QCheckBox::toggled, this, changed);
            connect(closes, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);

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
            flow->addWidget(glyphLabel(Glyph::Calendar, line));
            flow->addWidget(word(text("step.addEvent"), line));
            channel_ = picker(line);
            channelsOf_ = &ctx_->calendars;
            fillChannels(channel_, *channelsOf_, step.value("channel").toString().toULongLong());
            flow->addWidget(channel_);

            flow->addWidget(word(text("step.starting"), line));
            QComboBox* starts = picker(line);
            for (int m : kEventStarts) starts->addItem(m == 0 ? text("look.rightAway") : text("look.inTime").arg(lengthText(m * 60)), m);
            chooseData(starts, step.value("minutes").toInt(60));
            flow->addWidget(starts);
            flow->addWidget(word(text("step.lasting"), line));
            QComboBox* lasts = minutesPicker(kEventLengths, step.value("duration").toInt(60));
            flow->addWidget(lasts);
            connect(starts, qOverload<int>(&QComboBox::currentIndexChanged), this, changed);
            middle->addWidget(line);

            middle->addWidget(word(text("look.eventTitle"), this));
            ReflexValueEdit* title = valueBox(step.value("title").toString(), text("look.eventTitle"), 40);
            middle->addWidget(title);
            reader_ = [this, starts, lasts, title] {
                return QJsonObject{ {"kind", "create_event"}, {"channel", channel_->currentData().toString()}, {"title", title->templateText()},
                                    {"minutes", starts->currentData().toInt()}, {"duration", lasts->currentData().toInt()} };
            };
            return;
        }

        if (kind == QLatin1String("create_list_item") || kind == QLatin1String("create_forum_post")) {
            const bool forum = kind == QLatin1String("create_forum_post");
            flow->addWidget(glyphLabel(forum ? Glyph::Thread : Glyph::List, line));
            flow->addWidget(word(text(forum ? "step.postInForum" : "step.addListItem"), line));
            channel_ = picker(line);
            channelsOf_ = forum ? &ctx_->forums : &ctx_->lists;
            fillChannels(channel_, *channelsOf_, step.value("channel").toString().toULongLong());
            flow->addWidget(channel_);
            middle->addWidget(line);

            middle->addWidget(word(text("look.itemTitle"), this));
            ReflexValueEdit* title = valueBox(step.value("title").toString(), text("look.itemTitle"), 40);
            middle->addWidget(title);
            ReflexValueEdit* body = nullptr;
            if (forum) {
                body = valueBox(step.value("text").toString(), text("label.message"), 0);
                middle->addWidget(body);
            }

            reader_ = [this, kind, title, body] {
                QJsonObject o{ {"kind", kind}, {"channel", channel_->currentData().toString()}, {"title", title->templateText()} };
                if (body) o["text"] = body->templateText();
                return o;
            };
            return;
        }

        // A kind this client doesn't know: kept as it came, so saving it changes nothing.
        flow->addWidget(word(text("step.unknown").arg(kind), line));
        middle->addWidget(line);
        reader_ = [step] { return step; };
    }
}
