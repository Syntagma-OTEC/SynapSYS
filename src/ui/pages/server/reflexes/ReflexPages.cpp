#include "ReflexPages.h"
#include "ValueEntryDelegate.h"

#include "src/controllers/reflex/ReflexController.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/prefs/DateTimeFormat.h"

#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QHeaderView>
#include <QKeyEvent>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QStyle>
#include <QTableView>
#include <QVBoxLayout>

#include <algorithm>
#include <vector>

namespace synapsys::ui::reflexes {

    namespace {
        QColor muted() { return synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")); }

        QLabel* plain(const QString& words, const char* name, QWidget* parent, bool wrap = false) {
            auto* l = new QLabel(words, parent);
            l->setObjectName(QLatin1String(name));
            l->setTextFormat(Qt::PlainText);
            l->setWordWrap(wrap);
            return l;
        }

        /** @brief A card of the editor's pages: a heading in capitals, then what it holds. */
        QFrame* card(const QString& heading, QVBoxLayout*& body, QWidget* parent) {
            auto* f = new QFrame(parent);
            f->setObjectName(QStringLiteral("reflexCard"));
            body = new QVBoxLayout(f);
            body->setContentsMargins(14, 12, 14, 12);
            body->setSpacing(8);
            if (!heading.isEmpty()) body->addWidget(plain(heading, "reflexPanelHeading", f));
            return f;
        }

        QLabel* chip(const QString& words, const QString& tone, QWidget* parent) {
            QLabel* c = plain(words, "reflexChip", parent);
            c->setProperty("tone", tone);
            return c;
        }

        /** @brief The page's top: back to the editor, and what the page is of. */
        QHBoxLayout* pageHead(QWidget* page, QLabel*& title, std::function<void()> back) {
            auto* row = new QHBoxLayout;
            row->setSpacing(10);
            auto* b = new QPushButton(text("button.backToEditor"), page);
            b->setObjectName(QStringLiteral("reflexBack"));
            b->setIcon(QIcon(glyph(Glyph::Back, 14, muted(), page->devicePixelRatioF())));
            b->setCursor(Qt::PointingHandCursor);
            QObject::connect(b, &QPushButton::clicked, page, std::move(back));
            row->addWidget(b);
            title = plain(QString(), "reflexPageTitle", page);
            row->addWidget(title, 1);
            return row;
        }

        void clear(QLayout* layout) {
            while (QLayoutItem* item = layout->takeAt(0)) {
                if (QWidget* w = item->widget()) {
                    w->hide();
                    w->deleteLater();
                } else if (QLayout* inner = item->layout()) {
                    clear(inner);
                }
                delete item;
            }
        }

        /** @return A step, in a line, for comparing versions. */
        QString stepLine(const QJsonObject& s, const Names& names) {
            const QString kind = s.value("kind").toString();
            const auto quoted = [&] {
                const QJsonArray choices = s.value("choices").toArray();
                const int media = static_cast<int>(s.value("media").toArray().size());
                if (choices.isEmpty() && s.value("text").toString().isEmpty() && media > 0) return text("test.media").arg(media);
                return choices.isEmpty() ? QStringLiteral("“%1”").arg(s.value("text").toString())
                                         : text("compare.choices").arg(choices.size());
            };
            const auto role = [&] { return names.role ? names.role(s.value("role").toString().toULongLong()) : QString(); };
            if (kind == QLatin1String("post"))
                return text("compare.post").arg(names.channel ? names.channel(s.value("channel").toString().toULongLong()) : QString(), quoted());
            if (kind == QLatin1String("reply")) return text("compare.reply").arg(quoted());
            if (kind == QLatin1String("give_role")) return text("compare.give").arg(role());
            if (kind == QLatin1String("take_role")) return text("compare.take").arg(role());
            if (kind == QLatin1String("if")) return text("compare.if");
            if (kind == QLatin1String("wait"))
                return s.contains("option") ? text("summary.waitOption") : text("summary.wait").arg(lengthText(s.value("seconds").toInt()));
            if (kind == QLatin1String("change_value"))
                return text(s.value("op").toString() == QLatin1String("set") ? "compare.set" : "compare.add")
                    .arg(s.value("value").toString(), QString::number(static_cast<qint64>(s.value("amount").toDouble())));
            if (kind == QLatin1String("add_line")) return text("summary.addLine").arg(s.value("value").toString());
            if (kind == QLatin1String("timeout")) return text("summary.timeout");
            return kind;
        }

        /** @return What sets it off, in words, from a definition. */
        QString triggerLine(const QJsonObject& definition, const Names& names) {
            const QString line = summaryLine(QJsonObject{ {"trigger", definition.value("trigger")} }, names);
            return line.section(QStringLiteral(" → "), 0, 0);
        }
    }

    // --- History ---

    HistoryList::HistoryList(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("reflexSentence"));
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(4);
        rows_ = new QVBoxLayout;
        rows_->setSpacing(4);
        v->addLayout(rows_);
        empty_ = plain(text("label.noRuns"), "reflexEmpty", this, true);
        v->addWidget(empty_);
        v->addStretch(1);
    }

    void HistoryList::setRuns(const QJsonArray& runs) {
        // A frame per run: the most the server keeps is shown, however many it says.
        runs_ = firstOf(runs, 100);
        rebuild();
    }

    void HistoryList::rebuild() {
        clear(rows_);
        empty_->setVisible(runs_.isEmpty());

        for (const QJsonValue& v : runs_) {
            const QJsonObject run = v.toObject();
            const QString id = run.value("id").toString();
            const QString state = run.value("state").toString();
            const bool open = id == open_;

            auto* row = new QFrame(this);
            row->setObjectName(QStringLiteral("reflexHistoryRow"));
            row->setProperty("open", open);
            row->setProperty("tone", state);
            auto* rv = new QVBoxLayout(row);
            rv->setContentsMargins(10, 6, 10, 6);
            rv->setSpacing(6);

            // When, who set it off, and how it went; a click opens it.
            auto* head = new CardButton(row);
            head->setObjectName(QStringLiteral("reflexHistoryHead"));
            head->setCursor(Qt::PointingHandCursor);
            auto* h = new QHBoxLayout(head);
            h->setContentsMargins(0, 0, 0, 0);
            h->setSpacing(10);
            h->addWidget(plain(whenText(static_cast<qint64>(run.value("at").toDouble())), "reflexRowMeta", head));
            const quint64 who = run.value("actor").toString().toULongLong() ? run.value("actor").toString().toULongLong()
                                                                           : run.value("member").toString().toULongLong();
            // A schedule's run, a join wave's, a calendar event's are nobody's doing.
            // Only a trigger this client knows names a text: an unknown key
            // would come back as the server's own words.
            static const QStringList kTriggers = {
                QStringLiteral("member_join"), QStringLiteral("member_leave"), QStringLiteral("role_given"),
                QStringLiteral("role_taken"), QStringLiteral("command"), QStringLiteral("message_action"),
                QStringLiteral("member_action"), QStringLiteral("schedule"), QStringLiteral("message"),
                QStringLiteral("reaction"), QStringLiteral("button"), QStringLiteral("flood"),
                QStringLiteral("mentions"), QStringLiteral("new_links"), QStringLiteral("join_wave"),
                QStringLiteral("event_soon"), QStringLiteral("role_picked"), QStringLiteral("role_dropped"),
                QStringLiteral("list_item_added"), QStringLiteral("list_item_moved"), QStringLiteral("list_item_done"),
                QStringLiteral("post_published"),
            };
            const QString trigger = run.value("trigger").toString();
            const bool knownTrigger = kTriggers.contains(trigger);
            QString what = knownTrigger ? text(QStringLiteral("who.%1").arg(trigger).toLatin1().constData()) : text("who.unknown");
            if (knownTrigger && trigger != QLatin1String("schedule") && trigger != QLatin1String("join_wave")
                && trigger != QLatin1String("event_soon"))
                what = what.arg(names_.member ? names_.member(who) : QString());
            if (reflexName_) what = reflexName_(run.value("reflex").toString()) + QStringLiteral(" · ") + what;
            h->addWidget(plain(what, "reflexWord", head), 1);

            const QString place = stepPlace(run.value("step").toArray());
            static const QStringList kStates = {
                QStringLiteral("done"), QStringLiteral("waiting"), QStringLiteral("failed"),
                QStringLiteral("skipped"), QStringLiteral("stopped"),
            };
            QString stateText = kStates.contains(state) ? text(QStringLiteral("state.%1").arg(state).toLatin1().constData())
                                                        : text("state.unknown");
            if (state == QLatin1String("waiting") || state == QLatin1String("failed")) stateText = stateText.arg(place);
            if (state == QLatin1String("skipped"))
                stateText = stateText.arg(runReasonText(run.value("reason").toString(), run.value("args").toObject(), names_));
            h->addWidget(chip(stateText, state, head));
            for (QLabel* l : head->findChildren<QLabel*>()) l->setAttribute(Qt::WA_TransparentForMouseEvents);
            connect(head, &QPushButton::clicked, this, [this, id] {
                open_ = open_ == id ? QString() : id;
                QMetaObject::invokeMethod(this, [this] { rebuild(); }, Qt::QueuedConnection);
            });
            rv->addWidget(head);

            // Opened: what happened, in words, and what can be done about it.
            if (open) {
                QString detail;
                if (state == QLatin1String("waiting"))
                    detail = text("detail.waiting").arg(DateTimeFormat::instance().messageTimestamp(
                        QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(run.value("due").toDouble())).toLocalTime()));
                else if (!run.value("reason").toString().isEmpty())
                    detail = runReasonText(run.value("reason").toString(), run.value("args").toObject(), names_);
                else
                    detail = text("detail.done");
                rv->addWidget(plain(detail, "reflexNoteText", row, true));

                auto* buttons = new QHBoxLayout;
                buttons->setSpacing(8);
                const QString reflex = run.value("reflex").toString();
                if (state == QLatin1String("waiting")) {
                    auto* stop = new QPushButton(text("button.stopRun"), row);
                    stop->setObjectName(QStringLiteral("reflexSmallButton"));
                    connect(stop, &QPushButton::clicked, this, [this, reflex, id] { emit stopRequested(reflex, id); });
                    buttons->addWidget(stop);
                } else if (run.value("trigger").toString() != QLatin1String("button")) {
                    // A press ran a button's steps: there is nothing of the reflex's own to run again.
                    auto* again = new QPushButton(text("button.runAgain"), row);
                    again->setObjectName(QStringLiteral("reflexSmallButton"));
                    connect(again, &QPushButton::clicked, this, [this, reflex, id] { emit againRequested(reflex, id); });
                    buttons->addWidget(again);
                }
                buttons->addStretch(1);
                rv->addLayout(buttons);
            }

            rows_->addWidget(row);
        }
    }

    // --- Test and history ---

    TestPage::TestPage(synapsys::controller::ReflexController* controller, QWidget* parent) : QWidget(parent), controller_(controller) {
        setObjectName(QStringLiteral("reflexSubPage"));
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(10);
        v->addLayout(pageHead(this, title_, [this] { emit backRequested(); }));

        auto* body = new QHBoxLayout;
        body->setSpacing(12);

        // A test run, as it would run now.
        QVBoxLayout* left = nullptr;
        QFrame* testCard = card(text("label.testRun"), left, this);
        left->addWidget(plain(text("label.testHint"), "reflexHint", testCard, true));
        auto* pretend = new QWidget(testCard);
        pretend->setObjectName(QStringLiteral("reflexSentence"));
        auto* flow = new FlowLayout(pretend, 6);
        flow->addWidget(plain(text("label.pretend"), "reflexWord", pretend));
        member_ = new QComboBox(pretend);
        member_->setObjectName(QStringLiteral("reflexPicker"));
        member_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        flow->addWidget(member_);
        happened_ = plain(QString(), "reflexWord", pretend);
        flow->addWidget(happened_);
        left->addWidget(pretend);

        optionsBox_ = new QWidget(testCard);
        optionsBox_->setObjectName(QStringLiteral("reflexSentence"));
        new QFormLayout(optionsBox_);
        left->addWidget(optionsBox_);
        text_ = new QLineEdit(testCard);
        text_->setObjectName(QStringLiteral("reflexField"));
        text_->setPlaceholderText(text("placeholder.testText"));
        text_->setAccessibleName(text("placeholder.testText"));
        left->addWidget(text_);

        auto* run = new QPushButton(text("button.runTest"), testCard);
        run->setProperty("class", "primary");
        run->setCursor(Qt::PointingHandCursor);
        run->setIcon(QIcon(glyph(Glyph::Play, 14, synapsys::theme::ThemeColors::instance().color(QStringLiteral("selected-text")),
                                 devicePixelRatioF())));
        left->addWidget(run, 0, Qt::AlignLeft);
        connect(run, &QPushButton::clicked, this, &TestPage::runTest);

        results_ = new QVBoxLayout;
        results_->setSpacing(6);
        left->addLayout(results_);
        summary_ = plain(QString(), "reflexTestSummary", testCard, true);
        left->addWidget(summary_);
        left->addStretch(1);
        body->addWidget(testCard, 3);

        // Its last runs.
        QVBoxLayout* right = nullptr;
        QFrame* historyCard = card(text("label.history"), right, this);
        right->addWidget(plain(text("label.historyHint"), "reflexHint", historyCard, true));
        history_ = new HistoryList(historyCard);
        auto* scroll = new QScrollArea(historyCard);
        scroll->setObjectName(QStringLiteral("reflexScroll"));
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidget(history_);
        right->addWidget(scroll, 1);
        right->addWidget(plain(text("label.historyNote"), "reflexHint", historyCard, true));
        body->addWidget(historyCard, 2);
        v->addLayout(body, 1);

        if (controller_) {
            connect(controller_, &synapsys::controller::ReflexController::testDone, this, &TestPage::showResults);
            connect(controller_, &synapsys::controller::ReflexController::testFailed, this,
                    [this](const QString& error, const QJsonObject& details) {
                clear(results_);
                summary_->setText(saveErrorText(error, details, names_));
                summary_->setProperty("over", true);
                summary_->style()->unpolish(summary_);
                summary_->style()->polish(summary_);
            });
            connect(controller_, &synapsys::controller::ReflexController::historyReceived, this,
                    [this](const QString& id, const QJsonArray& runs) { if (id == id_ && !id_.isEmpty()) history_->setRuns(runs); });
            connect(controller_, &synapsys::controller::ReflexController::runAnswered, this, [this] {
                if (isVisible() && !id_.isEmpty()) controller_->requestHistory(id_);
            });
            connect(history_, &HistoryList::stopRequested, this, [this](const QString&, const QString& runId) { controller_->stopRun(id_, runId); });
            connect(history_, &HistoryList::againRequested, this,
                    [this](const QString&, const QString& runId) { controller_->runAgain(id_, runId); });
        }
    }

    void TestPage::open(const QString& id, const QString& name, const QJsonObject& definition, const Names& names, const MemberList& members) {
        id_ = id;
        definition_ = definition;
        names_ = names;
        history_->setNames(names);
        title_->setText(text("label.testTitle").arg(name.isEmpty() ? text("label.unnamedReflex") : name));

        // Who it pretends set it off: the tester first, then everyone. The
        // roster is listed and sorted once here, for every picker below.
        const QString kind = definition.value("trigger").toObject().value("kind").toString();
        const QVector<QPair<QString, QString>> everyone = members ? members() : QVector<QPair<QString, QString>>();
        member_->clear();
        for (const auto& [shown, userId] : everyone) member_->addItem(shown, userId);
        member_->setVisible(hasMember(kind));
        happened_->setText(text(QStringLiteral("pretend.%1").arg(kind).toLatin1().constData()));

        // A command's options, each as it would be given; a message's words.
        QFormLayout* form = static_cast<QFormLayout*>(optionsBox_->layout());
        while (form->rowCount() > 0) form->removeRow(0);
        optionFields_.clear();

        for (const QJsonValue& o : definition.value("trigger").toObject().value("options").toArray()) {
            const QJsonObject option = o.toObject();
            const QString type = option.value("type").toString();
            QWidget* field = nullptr;
            if (type == QLatin1String("member")) {
                auto* c = new QComboBox(optionsBox_);
                c->setObjectName(QStringLiteral("reflexPicker"));
                c->addItem(text("placeholder.leaveOut"), QString());
                for (const auto& [shown, userId] : everyone) c->addItem(shown, userId);
                field = c;
            } else {
                auto* e = new QLineEdit(optionsBox_);
                e->setObjectName(QStringLiteral("reflexField"));
                e->setPlaceholderText(text(QStringLiteral("optionType.%1").arg(type).toLatin1().constData()));
                field = e;
            }
            field->setProperty("type", type);
            form->addRow(plain(option.value("name").toString(), "reflexHint", optionsBox_), field);
            optionFields_.append({ option.value("name").toString(), field });
        }
        optionsBox_->setVisible(!optionFields_.isEmpty());

        // A message's words; for a calendar event, its title.
        text_->setVisible(hasMessage(kind) || kind == QLatin1String("event_soon"));
        text_->setPlaceholderText(kind == QLatin1String("event_soon") ? text("placeholder.eventTitle") : text("placeholder.testText"));
        text_->clear();

        clear(results_);
        summary_->clear();
        history_->setRuns({});
        if (controller_ && !id_.isEmpty()) controller_->requestHistory(id_);
    }

    void TestPage::runTest() {
        if (!controller_) return;
        QJsonObject options;
        for (const auto& [name, field] : optionFields_) {
            const QString type = field->property("type").toString();
            if (auto* c = qobject_cast<QComboBox*>(field)) {
                if (!c->currentData().toString().isEmpty()) options.insert(name, c->currentData().toString());
                continue;
            }
            const QString value = static_cast<QLineEdit*>(field)->text().trimmed();
            if (value.isEmpty()) continue;
            if (type == QLatin1String("number")) options.insert(name, static_cast<double>(value.toLongLong()));
            else if (type == QLatin1String("yesno")) options.insert(name, value.compare(text("label.yes"), Qt::CaseInsensitive) == 0);
            else options.insert(name, value);
        }

        QJsonObject pretend{ {"options", options} };
        if (member_->isVisible() && !member_->currentData().toString().isEmpty()) pretend["member"] = member_->currentData().toString();
        if (text_->isVisible()) pretend["text"] = text_->text();
        summary_->setText(text("label.testing"));
        summary_->setProperty("over", false);
        controller_->test(id_, definition_, pretend);
    }

    void TestPage::showResults(const QJsonArray& allResults) {
        const QJsonArray results = firstOf(allResults, 300);
        clear(results_);
        int steps = 0, problems = 0;
        QString waits;
        const auto& colors = synapsys::theme::ThemeColors::instance();

        for (const QJsonValue& v : results) {
            const QJsonObject line = v.toObject();
            const QString where = line.value("where").toString();
            const QString what = line.value("what").toString();
            const bool ok = line.value("ok").toBool();
            if (where == QLatin1String("step") && what != QLatin1String("fail") && what != QLatin1String("if")) ++steps;
            if (!ok) ++problems;
            if (what == QLatin1String("wait") && waits.isEmpty())
                waits = text("test.waitNote").arg(stepPlace(line.value("step").toArray()),
                                                  lengthText(static_cast<int>(line.value("args").toObject().value("seconds").toDouble())));

            // A mark, where it is, what it would do; a message as it would read.
            auto* row = new QFrame(this);
            row->setObjectName(QStringLiteral("reflexTestRow"));
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(0, 2, 0, 2);
            h->setSpacing(10);
            auto* mark = new QLabel(row);
            mark->setObjectName(QStringLiteral("reflexTestMark"));
            mark->setProperty("tone", !ok ? "fail" : what == QLatin1String("wait") ? "skip" : "ok");
            mark->setFixedSize(22, 22);
            mark->setAlignment(Qt::AlignCenter);
            const QColor ink = !ok ? colors.color(QStringLiteral("danger"))
                                   : what == QLatin1String("wait") ? muted() : colors.color(QStringLiteral("status-online"));
            mark->setPixmap(glyph(!ok ? Glyph::Close : what == QLatin1String("wait") ? Glyph::Skip : Glyph::Check, 14, ink, devicePixelRatioF()));
            h->addWidget(mark, 0, Qt::AlignTop);

            auto* words = new QVBoxLayout;
            words->setSpacing(4);
            const QString place = where == QLatin1String("when") ? text("place.when")
                                : where == QLatin1String("only_if") ? text("place.onlyIf")
                                : stepPlace(line.value("step").toArray());
            auto* sentence = new QHBoxLayout;
            sentence->setSpacing(8);
            sentence->addWidget(plain(place, "reflexTestPlace", row));
            sentence->addWidget(plain(testLineText(line, names_), "reflexWord", row, true), 1);
            words->addLayout(sentence);
            if (line.contains("text") && !line.value("text").toString().isEmpty()) {
                auto* preview = plain(line.value("text").toString(), "reflexPreview", row, true);
                preview->setTextInteractionFlags(Qt::TextSelectableByMouse);
                words->addWidget(preview);
            }
            if (const int media = line.value("args").toObject().value("media").toInt(); media > 0)
                words->addWidget(plain(text("test.media").arg(media), "reflexHint", row, true));
            h->addLayout(words, 1);
            results_->addWidget(row);
        }

        summary_->setProperty("over", problems > 0);
        summary_->setText(problems == 0 ? text("test.noProblems").arg(steps) + (waits.isEmpty() ? QString() : QLatin1Char(' ') + waits)
                                        : text("test.problems").arg(problems));
        summary_->style()->unpolish(summary_);
        summary_->style()->polish(summary_);
    }

    // --- Notes and versions ---

    VersionsPage::VersionsPage(synapsys::controller::ReflexController* controller, QWidget* parent) : QWidget(parent), controller_(controller) {
        setObjectName(QStringLiteral("reflexSubPage"));
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(10);
        v->addLayout(pageHead(this, title_, [this] { emit backRequested(); }));

        auto* body = new QHBoxLayout;
        body->setSpacing(12);

        auto* left = new QVBoxLayout;
        left->setSpacing(12);

        QVBoxLayout* notesBody = nullptr;
        QFrame* notesCard = card(text("label.notes"), notesBody, this);
        notes_ = new QPlainTextEdit(notesCard);
        notes_->setObjectName(QStringLiteral("reflexNotes"));
        notes_->setFixedHeight(96);
        notes_->setAccessibleName(text("label.notes"));
        notesBody->addWidget(notes_);
        auto* under = new QHBoxLayout;
        under->addWidget(plain(text("label.notesHint"), "reflexHint", notesCard, true), 1);
        notesCount_ = plain(QString(), "reflexHint", notesCard);
        under->addWidget(notesCount_);
        notesBody->addLayout(under);
        left->addWidget(notesCard);

        connect(notes_, &QPlainTextEdit::textChanged, this, [this] {
            // Five hundred at most; more is taken off as it is typed.
            QString t = notes_->toPlainText();
            if (t.size() > kMaxNotes) {
                t.truncate(kMaxNotes);
                const QSignalBlocker hold(notes_);
                notes_->setPlainText(t);
                notes_->moveCursor(QTextCursor::End);
            }
            notesCount_->setText(QStringLiteral("%1 / %2").arg(t.size()).arg(kMaxNotes));
            emit notesChanged(t);
        });

        QVBoxLayout* versionsBody = nullptr;
        QFrame* versionsCard = card(text("label.versions"), versionsBody, this);
        versions_ = new QVBoxLayout;
        versions_->setSpacing(4);
        versionsBody->addLayout(versions_);
        versionsBody->addStretch(1);
        left->addWidget(versionsCard, 1);
        body->addLayout(left, 2);

        QVBoxLayout* right = nullptr;
        QFrame* compareCard = card(QString(), right, this);
        compareTitle_ = plain(text("label.pickVersion"), "reflexPanelHeading", compareCard);
        right->addWidget(compareTitle_);
        compareMeta_ = plain(QString(), "reflexHint", compareCard);
        right->addWidget(compareMeta_);

        changes_ = new QVBoxLayout;
        changes_->setSpacing(8);
        right->addLayout(changes_);
        right->addStretch(1);
        restoreNote_ = plain(QString(), "reflexWarning", compareCard, true);
        right->addWidget(restoreNote_);

        auto* buttons = new QHBoxLayout;
        buttons->addStretch(1);
        openButton_ = new QPushButton(text("button.openInEditor"), compareCard);
        openButton_->setProperty("class", "secondary");
        restoreButton_ = new QPushButton(compareCard);
        restoreButton_->setProperty("class", "primary");
        buttons->addWidget(openButton_);
        buttons->addWidget(restoreButton_);
        right->addLayout(buttons);
        body->addWidget(compareCard, 3);
        v->addLayout(body, 1);

        openButton_->setEnabled(false);
        restoreButton_->setEnabled(false);
        connect(openButton_, &QPushButton::clicked, this, [this] { emit openVersion(pickedDefinition_); });
        connect(restoreButton_, &QPushButton::clicked, this, [this] { if (controller_ && shown_ > 0) controller_->restore(id_, shown_, false); });

        if (controller_) {
            using synapsys::controller::ReflexController;
            connect(controller_, &ReflexController::versionsReceived, this,
                    [this](const QString& id, const QJsonArray& versions) { if (id == id_) showVersions(versions); });
            connect(controller_, &ReflexController::versionReceived, this,
                    [this](const QString& id, int n, const QJsonObject& definition, bool) { if (id == id_) compare(n, definition); });
            connect(controller_, &ReflexController::restored, this, [this](const QString& id) { if (id == id_) emit restored(); });
            connect(controller_, &ReflexController::restoreFailed, this, [this](const QString& error, const QJsonObject& details) {
                if (!isVisible()) return;
                if (error == QLatin1String("NEEDS_CONFIRM")) {
                    askToConfirm(this, text("messageBox.everyone.title"), text("messageBox.everyone.body"),
                                 [this] { if (controller_ && shown_ > 0) controller_->restore(id_, shown_, true); });
                    return;
                }
                restoreNote_->setText(saveErrorText(error, details, names_));
            });
        }
    }

    void VersionsPage::open(const QString& id, const QString& name, const QString& notes, const QJsonObject& now, const Names& names) {
        id_ = id;
        now_ = now;
        names_ = names;
        picked_ = 0;
        shown_ = 0;

        title_->setText(text("label.versionsTitle").arg(name.isEmpty() ? text("label.unnamedReflex") : name));
        {
            const QSignalBlocker hold(notes_);
            notes_->setPlainText(notes);
        }

        notesCount_->setText(QStringLiteral("%1 / %2").arg(notes.size()).arg(kMaxNotes));
        clear(versions_);
        clear(changes_);
        compareTitle_->setText(text("label.pickVersion"));
        compareMeta_->clear();
        restoreNote_->clear();
        openButton_->setEnabled(false);
        restoreButton_->setEnabled(false);
        restoreButton_->setText(text("button.restore"));
        if (controller_ && !id.isEmpty()) controller_->requestVersions(id);
    }

    QString VersionsPage::notes() const {
        return notes_->toPlainText();
    }

    void VersionsPage::showVersions(const QJsonArray& allVersions) {
        const QJsonArray versions = firstOf(allVersions, 100);
        list_ = versions;
        clear(versions_);
        for (const QJsonValue& v : versions) {
            const QJsonObject version = v.toObject();
            const int n = version.value("n").toInt();
            auto* row = new CardButton(this);
            row->setObjectName(QStringLiteral("reflexVersionRow"));
            row->setCheckable(true);
            row->setChecked(n == picked_);
            row->setCursor(Qt::PointingHandCursor);

            auto* rv = new QVBoxLayout(row);
            rv->setContentsMargins(10, 6, 10, 6);
            rv->setSpacing(2);
            auto* top = new QHBoxLayout;
            top->addWidget(plain(text("label.version").arg(n), "reflexRowName", row));
            const QString who = names_.member ? names_.member(version.value("saver").toString().toULongLong()) : QString();
            top->addWidget(plain(QStringLiteral("%1 · %2").arg(whenText(static_cast<qint64>(version.value("at").toDouble())), who),
                                 "reflexRowMeta", row), 1);
            if (version.value("current").toBool()) top->addWidget(chip(text("label.current"), QString(), row));
            rv->addLayout(top);
            rv->addWidget(plain(changesText(version.value("changes").toArray()), "reflexRowWhat", row, true));
            for (QLabel* l : row->findChildren<QLabel*>()) l->setAttribute(Qt::WA_TransparentForMouseEvents);

            connect(row, &QPushButton::clicked, this, [this, n] {
                // Nothing to open or restore until the version clicked is the one compared.
                picked_ = n;
                openButton_->setEnabled(false);
                restoreButton_->setEnabled(false);
                if (controller_) controller_->requestVersion(id_, n);
                QMetaObject::invokeMethod(this, [this] { showVersions(list_); }, Qt::QueuedConnection);
            });
            versions_->addWidget(row);
        }
    }

    void VersionsPage::compare(int n, const QJsonObject& then) {
        picked_ = n;
        shown_ = n;
        pickedDefinition_ = then;
        clear(changes_);
        compareTitle_->setText(text("label.compared").arg(n));
        for (const QJsonValue& v : list_)
            if (v.toObject().value("n").toInt() == n) {
                const QJsonObject version = v.toObject();
                compareMeta_->setText(text("label.savedBy").arg(names_.member ? names_.member(version.value("saver").toString().toULongLong())
                                                                              : QString())
                                      + QStringLiteral(" · ") + whenText(static_cast<qint64>(version.value("at").toDouble())));
            }

        // What differs, part by part: then, and now.
        const auto pair = [&](const QString& title, const QString& was, const QString& is) {
            if (was == is) return;
            auto* box = new QFrame(this);
            box->setObjectName(QStringLiteral("reflexChange"));
            auto* bv = new QVBoxLayout(box);
            bv->setContentsMargins(10, 8, 10, 8);
            bv->setSpacing(4);
            bv->addWidget(plain(title, "reflexRowName", box, true));

            auto* grid = new QGridLayout;
            grid->setHorizontalSpacing(10);
            grid->setVerticalSpacing(4);
            grid->setColumnMinimumWidth(0, 60);
            grid->setColumnStretch(1, 1);
            grid->addWidget(plain(text("compare.then"), "reflexThen", box), 0, 0, Qt::AlignTop);
            grid->addWidget(plain(was.isEmpty() ? text("compare.notThere") : was, "reflexNoteText", box, true), 0, 1);
            grid->addWidget(plain(text("label.now"), "reflexNow", box), 1, 0, Qt::AlignTop);
            grid->addWidget(plain(is.isEmpty() ? text("compare.notThere") : is, "reflexNoteText", box, true), 1, 1);
            bv->addLayout(grid);
            changes_->addWidget(box);
        };

        pair(text("compare.name"), then.value("name").toString(), now_.value("name").toString());
        pair(text("compare.persona"), then.value("persona").toString(), now_.value("persona").toString());
        pair(text("compare.notes"), then.value("notes").toString(), now_.value("notes").toString());
        pair(text("compare.trigger"), triggerLine(then, names_), triggerLine(now_, names_));
        if (then.value("conditions") != now_.value("conditions"))
            pair(text("compare.conditions"), text("compare.conditionCount").arg(then.value("conditions").toArray().size()),
                 text("compare.conditionCount").arg(now_.value("conditions").toArray().size()));
        const QJsonArray was = then.value("steps").toArray(), is = now_.value("steps").toArray();
        for (int i = 0; i < std::max(was.size(), is.size()); ++i) {
            if (i < was.size() && i < is.size() && was.at(i) == is.at(i)) continue;
            pair(text("place.step").arg(i + 1), i < was.size() ? stepLine(was.at(i).toObject(), names_) : QString(),
                 i < is.size() ? stepLine(is.at(i).toObject(), names_) : QString());
        }
        if (changes_->count() == 0) changes_->addWidget(plain(text("compare.same"), "reflexHint", this, true));

        restoreNote_->setText(text("label.restoreNote").arg(n).arg(list_.isEmpty() ? n : list_.first().toObject().value("n").toInt() + 1));
        openButton_->setEnabled(true);
        restoreButton_->setEnabled(true);
        restoreButton_->setText(text("button.restoreVersion").arg(n));
    }

    // --- Saved values ---

    namespace {
        /** @brief Under this width the page puts its parts one under another. */
        constexpr int kValuesNarrowBelow = 640;

        /** @brief The list of values and the search, beside the value picked. */
        constexpr int kValueListWidth = 300;
        constexpr int kValueSearchWidth = 200;

        /** @brief About as narrow as the page gets with its parts one under another. */
        constexpr int kValuesStackedMinimum = 280;
    }

    QSize ValuesPage::minimumSizeHint() const {
        const QSize laidOut = QWidget::minimumSizeHint();
        return narrow_ ? laidOut : QSize(std::min(laidOut.width(), kValuesStackedMinimum), laidOut.height());
    }

    void ValuesPage::resizeEvent(QResizeEvent* event) {
        QWidget::resizeEvent(event);
        fitToWidth();
    }

    void ValuesPage::fitToWidth() {
        const bool narrow = width() < kValuesNarrowBelow;
        if (narrow == narrow_) return;
        narrow_ = narrow;

        const auto direction = narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
        for (QBoxLayout* row : { topRow_, bodyRow_, headRow_ }) row->setDirection(direction);

        // One under the other, the list and the search are as wide as the page.
        if (narrow) {
            for (QWidget* w : { listBox_, static_cast<QWidget*>(search_) }) {
                w->setMinimumWidth(0);
                w->setMaximumWidth(QWIDGETSIZE_MAX);
            }
        } else {
            listBox_->setFixedWidth(kValueListWidth);
            search_->setFixedWidth(kValueSearchWidth);
        }
    }

    ValuesPage::ValuesPage(synapsys::controller::ReflexController* controller, QWidget* parent) : QWidget(parent), controller_(controller) {
        setObjectName(QStringLiteral("reflexSubPage"));
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(10);

        auto* top = new QBoxLayout(QBoxLayout::LeftToRight);
        topRow_ = top;
        top->addWidget(plain(text("label.valuesIntro"), "memberNote", this, true), 1);
        auto* create = new QPushButton(text("button.newValue"), this);
        create->setProperty("class", "primary");
        create->setCursor(Qt::PointingHandCursor);
        connect(create, &QPushButton::clicked, this, &ValuesPage::newValue);
        top->addWidget(create, 0, Qt::AlignTop | Qt::AlignLeft);
        v->addLayout(top);

        auto* body = new QBoxLayout(QBoxLayout::LeftToRight);
        body->setSpacing(12);
        bodyRow_ = body;
        auto* left = new QVBoxLayout;
        left->setSpacing(6);
        cards_ = new QVBoxLayout;
        cards_->setSpacing(6);
        left->addLayout(cards_);
        count_ = plain(QString(), "reflexHint", this, true);
        left->addWidget(count_);
        left->addStretch(1);
        auto* leftBox = new QWidget(this);
        leftBox->setObjectName(QStringLiteral("reflexSentence"));
        leftBox->setLayout(left);
        leftBox->setFixedWidth(kValueListWidth);
        body->addWidget(leftBox);
        listBox_ = leftBox;

        // The value picked: what it is, a search, its members; what is worth knowing under them.
        QVBoxLayout* right = nullptr;
        QFrame* table = card(QString(), right, this);
        auto* head = new QBoxLayout(QBoxLayout::LeftToRight);
        head->setSpacing(10);
        headRow_ = head;
        auto* titles = new QVBoxLayout;
        titles->setSpacing(2);
        valueTitle_ = plain(QString(), "reflexPageTitle", table);
        titles->addWidget(valueTitle_);
        valueLine_ = plain(QString(), "reflexHint", table, true);
        titles->addWidget(valueLine_);
        head->addLayout(titles, 1);

        search_ = new QLineEdit(table);
        search_->setObjectName(QStringLiteral("reflexSearch"));
        search_->setPlaceholderText(text("placeholder.findMember"));
        search_->setAccessibleName(text("placeholder.findMember"));
        search_->setClearButtonEnabled(true);
        search_->setFixedWidth(kValueSearchWidth);
        head->addWidget(search_, 0, Qt::AlignTop);
        delete_ = new QPushButton(text("button.deleteValue"), table);
        delete_->setProperty("class", "destructive");
        delete_->setCursor(Qt::PointingHandCursor);
        head->addWidget(delete_, 0, Qt::AlignTop | Qt::AlignLeft);
        right->addLayout(head);

        auto* scroll = new QScrollArea(table);
        scroll->setObjectName(QStringLiteral("reflexScroll"));
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto* rowsBox = new QWidget(scroll);
        rowsBox->setObjectName(QStringLiteral("reflexRows"));
        rows_ = new QVBoxLayout(rowsBox);
        rows_->setContentsMargins(0, 0, 0, 0);
        rows_->setSpacing(0);
        rows_->setAlignment(Qt::AlignTop);
        scroll->setWidget(rowsBox);
        right->addWidget(scroll, 1);
        rowsScroll_ = scroll;

        // Members (or the server) with a value: a view over a model, filtered
        // by the search, the highest first as they came in.
        entryModel_ = new QStandardItemModel(this);
        found_ = new QSortFilterProxyModel(this);
        found_->setSourceModel(entryModel_);
        found_->setFilterKeyColumn(0);
        found_->setFilterRole(ValueEntryDelegate::NameRole);
        found_->setFilterCaseSensitivity(Qt::CaseInsensitive);

        // The headings as the old rows had them, laid out as the delegate lays out a row.
        tableHead_ = new QFrame(table);
        tableHead_->setObjectName(QStringLiteral("reflexTableHead"));
        auto* hh = new QHBoxLayout(tableHead_);
        hh->setContentsMargins(ValueEntryDelegate::kPadding, 6, ValueEntryDelegate::kPadding, 6);
        hh->setSpacing(ValueEntryDelegate::kGap);
        firstHeading_ = plain(QString(), "reflexColumnHead", tableHead_);
        hh->addWidget(firstHeading_, 1);
        QLabel* valueHeading = plain(text("label.columnValue"), "reflexColumnHead", tableHead_);
        valueHeading->setFixedWidth(ValueEntryDelegate::kValueWidth);
        hh->addWidget(valueHeading);
        QLabel* changedHeading = plain(text("label.columnChanged"), "reflexColumnHead", tableHead_);
        changedHeading->setFixedWidth(ValueEntryDelegate::kChangedWidth);
        hh->addWidget(changedHeading);
        hh->addSpacing(ValueEntryDelegate::kGap + ValueEntryDelegate::kActionsWidth);   // no layout spacing beside a spacer: the gap is its own
        tableHead_->hide();
        right->addWidget(tableHead_);

        // One column the delegate paints whole: who, how much, when, and the buttons.
        table_ = new QTableView(table);
        table_->setObjectName(QStringLiteral("reflexValueTable"));
        table_->setStyleSheet(QStringLiteral("QTableView#reflexValueTable { background: transparent; border: none; }"));
        table_->setModel(found_);
        table_->horizontalHeader()->hide();
        table_->horizontalHeader()->setStretchLastSection(true);
        table_->verticalHeader()->hide();
        table_->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
        table_->verticalHeader()->setDefaultSectionSize(ValueEntryDelegate::kRowHeight);
        table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table_->setSelectionBehavior(QAbstractItemView::SelectRows);
        table_->setSelectionMode(QAbstractItemView::SingleSelection);
        table_->setShowGrid(false);
        table_->setWordWrap(false);
        table_->setFrameShape(QFrame::NoFrame);
        table_->setMouseTracking(true);
        table_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        entryDelegate_ = new ValueEntryDelegate([this](const QModelIndex& row) { changeEntry(row); },
                                                [this](const QModelIndex& row) { resetEntry(row); }, table_);
        table_->setItemDelegate(entryDelegate_);
        table_->installEventFilter(this);
        table_->viewport()->installEventFilter(this);
        table_->hide();
        right->addWidget(table_, 1);

        connect(table_, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& row) { changeEntry(row); });

        error_ = plain(QString(), "reflexError", table, true);
        right->addWidget(error_);

        auto* notesBox = new QFrame(table);
        notesBox->setObjectName(QStringLiteral("reflexChange"));
        auto* notes = new QVBoxLayout(notesBox);
        notes->setContentsMargins(12, 10, 12, 10);
        notes->setSpacing(4);
        notes->addWidget(plain(text("label.worthKnowing"), "reflexPanelHeading", notesBox));
        for (const char* key : { "note.valuesByHand", "note.valuesLeavers", "note.valuesInUse", "note.valuesSealed" })
            notes->addWidget(plain(text(key), "reflexNoteText", notesBox, true));
        right->addWidget(notesBox);
        body->addWidget(table, 1);
        v->addLayout(body, 1);

        // Filters the rows there are; nothing is built again for a keystroke.
        connect(search_, &QLineEdit::textChanged, this, [this](const QString& typed) {
            found_->setFilterFixedString(typed.trimmed());
        });
        connect(delete_, &QPushButton::clicked, this, [this] {
            if (picked_.isEmpty() || !controller_) return;
            askToConfirm(this, text("messageBox.deleteValue.title"), text("messageBox.deleteValue.body"),
                         [this] { controller_->deleteValue(picked_); });
        });

        if (controller_) {
            using synapsys::controller::ReflexController;
            connect(controller_, &ReflexController::valuesReceived, this, &ValuesPage::showValues);
            connect(controller_, &ReflexController::valueEntriesReceived, this, &ValuesPage::showEntries);
            connect(controller_, &ReflexController::valueAnswered, this,
                    [this](const QString& what, const QString& error, const QJsonObject& details) {
                // A value a template or an import made is theirs to report; the list is shown fresh either way.
                const bool ours = what != QLatin1String("save") || details.value("ref").toString() == QLatin1String("values");
                if (ours) error_->setText(error.isEmpty() ? QString() : saveErrorText(error, details, names_));
                if (!error.isEmpty()) return;
                if (what == QLatin1String("delete")) picked_.clear();
                refresh();
                if (!picked_.isEmpty()) controller_->requestValueEntries(picked_);
                emit valuesChanged();
            });
        }
    }

    void ValuesPage::refresh() {
        if (controller_) controller_->requestValues();
    }

    QVector<SavedValueInfo> ValuesPage::infos() const {
        QVector<SavedValueInfo> out;
        for (const QJsonValue& v : values_) {
            const QJsonObject o = v.toObject();
            out.append({ o.value("id").toString(), o.value("key").toString(), o.value("kind").toString() == QLatin1String("number"),
                         o.value("scope").toString() == QLatin1String("member") });
        }
        return out;
    }

    void ValuesPage::showValues(const QJsonArray& allValues, int limit) {
        const QJsonArray values = firstOf(allValues, kMaxSavedValues);
        values_ = values;
        clear(cards_);
        if (picked_.isEmpty() && !values.isEmpty()) picked_ = values.first().toObject().value("id").toString();

        for (const QJsonValue& v : values) {
            const QJsonObject o = v.toObject();
            const QString id = o.value("id").toString();
            const bool number = o.value("kind").toString() == QLatin1String("number");
            const bool member = o.value("scope").toString() == QLatin1String("member");

            auto* c = new CardButton(this);
            c->setObjectName(QStringLiteral("reflexValueCard"));
            c->setCheckable(true);
            c->setChecked(id == picked_);
            c->setCursor(Qt::PointingHandCursor);
            auto* cv = new QVBoxLayout(c);
            cv->setContentsMargins(12, 8, 12, 8);
            cv->setSpacing(2);

            auto* line = new QHBoxLayout;
            line->addWidget(plain(o.value("key").toString(), "reflexRowName", c), 1);
            const int count = o.value("count").toInt();
            line->addWidget(plain(member ? text("label.memberCount").arg(count) : number ? QString() : text("label.lineCount").arg(count),
                                  "reflexRowMeta", c));
            cv->addLayout(line);
            cv->addWidget(plain(text(number ? (member ? "kind.numberMember" : "kind.numberServer")
                                            : (member ? "kind.listMember" : "kind.listServer")),
                                "reflexRowWhat", c));
            QStringList used;
            for (const QJsonValue& u : o.value("usedBy").toArray()) used << u.toString();
            cv->addWidget(plain(used.isEmpty() ? text("label.usedByNone") : text("label.usedBy").arg(used.join(QStringLiteral(", "))),
                                "reflexHint", c, true));

            for (QLabel* l : c->findChildren<QLabel*>()) l->setAttribute(Qt::WA_TransparentForMouseEvents);
            connect(c, &QPushButton::clicked, this, [this, id] {
                picked_ = id;
                if (controller_) controller_->requestValueEntries(id);
                QMetaObject::invokeMethod(this, [this] { showValues(values_, kMaxSavedValues); }, Qt::QueuedConnection);
            });
            cards_->addWidget(c);
        }

        count_->setText(text("label.valueCount").arg(values.size()).arg(limit));
        if (values.isEmpty()) {
            valueTitle_->setText(text("label.noValues"));
            valueLine_->clear();
            clear(rows_);
            table_->hide();
            tableHead_->hide();
            rowsScroll_->show();
            delete_->hide();
        } else if (controller_) {
            controller_->requestValueEntries(picked_);
        }
    }

    void ValuesPage::showEntries(const QString& id, const QJsonArray& entries) {
        if (id != picked_) return;
        entries_ = entries;
        clear(rows_);
        delete_->show();
        table_->hide();
        tableHead_->hide();
        rowsScroll_->show();

        QJsonObject value;
        for (const QJsonValue& v : values_)
            if (v.toObject().value("id").toString() == id) value = v.toObject();
        const bool number = value.value("kind").toString() == QLatin1String("number");
        const bool member = value.value("scope").toString() == QLatin1String("member");
        valueTitle_->setText(value.value("key").toString());
        valueLine_->setText(number ? text(member ? "line.numberMember" : "line.numberServer")
                                         .arg(static_cast<qint64>(value.value("min").toDouble()))
                                         .arg(static_cast<qint64>(value.value("max").toDouble()))
                                         .arg(static_cast<qint64>(value.value("start").toDouble()))
                                   : text(member ? "line.listMember" : "line.listServer"));
        search_->setVisible(member);

        // The server's list: its lines, each to take out.
        if (!member && !number) {
            const QJsonArray lines = entries.isEmpty() ? QJsonArray() : entries.first().toObject().value("lines").toArray();
            for (int i = 0; i < lines.size(); ++i) {
                auto* row = new QFrame(this);
                row->setObjectName(QStringLiteral("reflexRow"));
                auto* h = new QHBoxLayout(row);
                h->setContentsMargins(10, 6, 10, 6);
                h->addWidget(plain(lines.at(i).toString(), "reflexWord", row, true), 1);
                auto* remove = new QPushButton(text("button.removeLine"), row);
                remove->setObjectName(QStringLiteral("reflexSmallButton"));
                connect(remove, &QPushButton::clicked, this, [this, id, i] {
                    if (controller_) controller_->setValue(id, QStringLiteral("0"), QJsonObject{ {"removeLine", i} });
                });
                h->addWidget(remove);
                rows_->addWidget(row);
            }
            if (lines.isEmpty()) rows_->addWidget(plain(text("label.noLines"), "reflexEmpty", this, true));
            return;
        }

        // Members (or the server) with a value: the highest first; the search finds one by name.
        std::vector<QJsonObject> list;
        for (const QJsonValue& e : entries) list.push_back(e.toObject());
        std::sort(list.begin(), list.end(), [](const QJsonObject& a, const QJsonObject& b) {
            return a.value("number").toDouble() != b.value("number").toDouble()
                       ? a.value("number").toDouble() > b.value("number").toDouble()
                       : a.value("lines").toArray().size() > b.value("lines").toArray().size();
        });

        if (list.empty()) {
            table_->hide();
            tableHead_->hide();
            rowsScroll_->show();
            rows_->addWidget(plain(text(member ? "label.noEntries" : "label.serverAtStart"), "reflexEmpty", this, true));
            return;
        }

        // A model filled away from the view, then handed to it whole: one
        // reset, rather than a signal per row.
        auto* model = new QStandardItemModel(0, 1, this);
        for (const QJsonObject& e : list) {
            const QString user = e.value("user").toString();
            const QString name = member ? (names_.member ? names_.member(user.toULongLong()) : user) : text("value.server");
            const quint64 byHand = e.value("byHand").toString().toULongLong();
            const QString by = byHand ? text("label.byHand").arg(names_.member ? names_.member(byHand) : QString()) : text("label.byReflex");
            const qint64 was = static_cast<qint64>(e.value("number").toDouble());

            auto* row = new QStandardItem(name + (e.contains("leftAt") ? QStringLiteral(" ") + text("label.leftMember") : QString()));
            row->setData(user, ValueEntryDelegate::UserRole);
            row->setData(name, ValueEntryDelegate::NameRole);
            row->setData(was, ValueEntryDelegate::NumberRole);
            row->setData(member, ValueEntryDelegate::MemberRole);
            row->setData(number ? QString::number(was) : text("label.lineCount").arg(e.value("lines").toArray().size()),
                         ValueEntryDelegate::ValueTextRole);
            row->setData(whenText(static_cast<qint64>(e.value("changedMs").toDouble())) + QStringLiteral(" · ") + by,
                         ValueEntryDelegate::ChangedTextRole);
            model->appendRow(row);
        }

        QStandardItemModel* old = entryModel_;
        entryModel_ = model;
        found_->setSourceModel(model);
        found_->setFilterFixedString(search_->text().trimmed());
        delete old;

        numberShown_ = number;
        entryDelegate_->setNumbers(number);
        firstHeading_->setText(text(member ? "label.columnMember" : "label.columnServer"));
        rowsScroll_->hide();
        tableHead_->show();
        table_->show();

        // The server's own number is the one row there is: picked already.
        if (found_->rowCount() == 1) table_->selectRow(0);
    }

    void ValuesPage::changeEntry(const QModelIndex& row) {
        if (!row.isValid() || !numberShown_) return;

        const QString id = picked_;
        const QString user = row.data(ValueEntryDelegate::UserRole).toString();
        const QString name = row.data(ValueEntryDelegate::NameRole).toString();
        const qint64 was = row.data(ValueEntryDelegate::NumberRole).toLongLong();
        askForText(this, text("dialog.changeValue.title"), text("dialog.changeValue.label").arg(name), QString::number(was),
                   [this, id, user](const QString& typed) {
            bool ok = false;
            const qint64 n = typed.trimmed().toLongLong(&ok);
            if (ok && controller_) controller_->setValue(id, user, QJsonObject{ {"number", static_cast<double>(n)} });
        });
    }

    void ValuesPage::resetEntry(const QModelIndex& row) {
        if (!row.isValid() || !controller_) return;
        controller_->setValue(picked_, row.data(ValueEntryDelegate::UserRole).toString(), QJsonObject{ {"reset", true} });
    }

    bool ValuesPage::eventFilter(QObject* watched, QEvent* event) {
        if (table_ && watched == table_->viewport() && event->type() == QEvent::Leave) entryDelegate_->clearHover(table_->viewport());

        // The keyboard's way to the buttons, on the row picked.
        if (table_ && watched == table_ && event->type() == QEvent::KeyPress) {
            const int key = static_cast<QKeyEvent*>(event)->key();
            const QModelIndex row = table_->currentIndex();
            if (row.isValid() && (key == Qt::Key_Return || key == Qt::Key_Enter)) { changeEntry(row); return true; }
            if (row.isValid() && key == Qt::Key_Delete) { resetEntry(row); return true; }
        }
        return QWidget::eventFilter(watched, event);
    }

    void ValuesPage::newValue() {
        // A name as templates write it, what it holds, whose it is; a number's range.
        auto* dialog = new QDialog;
        dialog->setObjectName(QStringLiteral("newValueDialog"));
        dialog->setWindowTitle(text("dialog.newValue.title"));
        auto* form = new QFormLayout(dialog);
        auto* key = new QLineEdit(dialog);
        key->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[a-z0-9_-]{0,32}")), key));
        key->setPlaceholderText(text("placeholder.valueKey"));
        form->addRow(text("label.valueName"), key);

        auto* kind = new QComboBox(dialog);
        kind->addItem(text("kind.number"), QStringLiteral("number"));
        kind->addItem(text("kind.list"), QStringLiteral("list"));
        form->addRow(text("label.valueKind"), kind);
        auto* scope = new QComboBox(dialog);
        scope->addItem(text("scope.member"), QStringLiteral("member"));
        scope->addItem(text("scope.server"), QStringLiteral("server"));
        form->addRow(text("label.valueScope"), scope);

        auto* min = new QLineEdit(QStringLiteral("0"), dialog);
        auto* max = new QLineEdit(QStringLiteral("1000000"), dialog);
        auto* start = new QLineEdit(QStringLiteral("0"), dialog);
        for (QLineEdit* e : { min, max, start })
            e->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("-?[0-9]{0,10}")), e));
        form->addRow(text("label.valueMin"), min);
        form->addRow(text("label.valueMax"), max);
        form->addRow(text("label.valueStart"), start);

        auto* buttons = new QHBoxLayout;
        buttons->addStretch(1);
        auto* cancel = new QPushButton(text("button.cancel"), dialog);
        cancel->setProperty("class", "secondary");
        auto* make = new QPushButton(text("button.makeValue"), dialog);
        make->setProperty("class", "primary");
        buttons->addWidget(cancel);
        buttons->addWidget(make);
        form->addRow(buttons);

        const auto numberFields = [=] {
            const bool number = kind->currentData().toString() == QLatin1String("number");
            for (QLineEdit* e : { min, max, start }) {
                e->setVisible(number);
                if (QWidget* label = form->labelForField(e)) label->setVisible(number);
            }
        };
        numberFields();
        connect(kind, qOverload<int>(&QComboBox::currentIndexChanged), dialog, numberFields);
        connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);

        // The dialog lives on the window: the page may be gone (its permission taken) before Make is clicked.
        const QPointer<ValuesPage> page(this);
        connect(make, &QPushButton::clicked, dialog, [page, dialog, key, kind, scope, min, max, start] {
            QJsonObject value{ {"key", key->text()}, {"kind", kind->currentData().toString()}, {"scope", scope->currentData().toString()} };
            if (kind->currentData().toString() == QLatin1String("number")) {
                value["min"] = static_cast<double>(min->text().toLongLong());
                value["max"] = static_cast<double>(max->text().toLongLong());
                value["start"] = static_cast<double>(start->text().toLongLong());
            }
            if (page && page->controller_) page->controller_->saveValue(value, QStringLiteral("values"));
            dialog->accept();
        });
        Overlay::open(dialog, this);
    }
}
