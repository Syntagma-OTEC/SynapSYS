#include "NewReflexDialog.h"

#include "ReflexUi.h"
#include "src/theme/ThemeColors.h"

#include <QButtonGroup>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QTimeZone>
#include <QVBoxLayout>

#include <algorithm>

namespace rx = synapsys::ui::reflexes;

namespace {
    enum Choice { ScratchEvent, ScratchCommand, ScratchAction, Welcome, Goodbye, EightBall, Report,
                  ScratchSchedule, Warnings, Quotes, Levels, Rank, Weekly, Faq, Alert, Reminders,
                  RoleButtons, Tickets, Applications, RaidAlarm, FloodGuard, MassMentions, NewLinks, Countdown };

    /** @brief The templates: up to four to a row, with this much between them. */
    constexpr int kMostColumns = 4;
    constexpr int kCardGap = 10;

    /** @brief @everyone: anyone may use what a template makes, until its maker says otherwise. */
    const QString kEveryone = QStringLiteral("1");

    /**
     * @brief A choice as a card: a glyph, a name, a line under it, and its kind beside the name for a template.
     * @return The card, checkable; its labels let clicks through.
     */
    QPushButton* card(rx::Glyph g, const QString& name, const QString& line, const QString& kind, QWidget* parent) {
        auto* button = new rx::CardButton(parent);
        button->setObjectName(QStringLiteral("reflexChoice"));
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setAccessibleName(name);
        button->setMinimumHeight(kind.isEmpty() ? 118 : 90);

        auto* v = new QVBoxLayout(button);
        v->setContentsMargins(12, 10, 12, 10);
        v->setSpacing(5);

        auto* head = new QHBoxLayout;
        head->setSpacing(8);
        auto* icon = new QLabel(button);
        icon->setObjectName(kind.isEmpty() ? QStringLiteral("reflexChoiceIcon") : QStringLiteral("reflexGlyph"));
        const int edge = kind.isEmpty() ? 32 : 16;
        icon->setFixedSize(edge, edge);
        icon->setAlignment(Qt::AlignCenter);
        icon->setPixmap(rx::glyph(g, 16, synapsys::theme::ThemeColors::instance().color(
                                             kind.isEmpty() ? QStringLiteral("danger") : QStringLiteral("text-muted")),
                                  button->devicePixelRatioF()));
        auto* title = new QLabel(name, button);
        title->setObjectName(QStringLiteral("reflexChoiceName"));
        title->setWordWrap(true);

        if (kind.isEmpty()) {
            v->addWidget(icon);
            v->addWidget(title);
        } else {
            // As tall as the title's first line, the glyph in its middle, so both sit on one line.
            // The line's middle sits above its letters' middle, so the glyph goes a little lower than centred.
            title->ensurePolished();
            icon->setFixedHeight(std::max(edge, title->fontMetrics().lineSpacing()) + 1);
            icon->setContentsMargins(0, 2, 0, 0);
            head->addWidget(icon, 0, Qt::AlignTop);
            head->addWidget(title, 1);
            // As tall as its word, beside the title's first line however many lines the title takes.
            auto* chip = new QLabel(kind, button);
            chip->setObjectName(QStringLiteral("reflexKind"));
            chip->setAlignment(Qt::AlignCenter);
            chip->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            head->addWidget(chip, 0, Qt::AlignTop);
            v->addLayout(head);
        }

        auto* about = new QLabel(line, button);
        about->setObjectName(QStringLiteral("reflexHint"));
        about->setWordWrap(true);
        v->addWidget(about);
        v->addStretch(1);

        for (QLabel* l : button->findChildren<QLabel*>()) l->setAttribute(Qt::WA_TransparentForMouseEvents);
        return button;
    }
}

NewReflexDialog::NewReflexDialog(QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("newReflexDialog"));
    setWindowTitle(rx::text("dialog.newReflex.title"));
    setMinimumWidth(900);

    auto* v = new QVBoxLayout(this);
    v->setSpacing(14);

    auto* intro = new QLabel(rx::text("label.newReflexIntro"), this);
    intro->setObjectName(QStringLiteral("memberNote"));
    intro->setWordWrap(true);
    v->addWidget(intro);

    choices_ = new QButtonGroup(this);
    choices_->setExclusive(true);

    // From scratch, by what sets it off: what is built so far.
    auto* scratchHeading = new QLabel(rx::text("label.fromScratch"), this);
    scratchHeading->setObjectName(QStringLiteral("reflexPanelHeading"));
    v->addWidget(scratchHeading);

    auto* scratch = new QGridLayout;
    scratch->setSpacing(10);
    QPushButton* event = card(rx::Glyph::Bolt, rx::text("kind.event"), rx::text("kind.eventLine"), QString(), this);
    QPushButton* command = card(rx::Glyph::Command, rx::text("kind.command"), rx::text("kind.commandLine"), QString(), this);
    QPushButton* action = card(rx::Glyph::Flag, rx::text("kind.action"), rx::text("kind.actionLine"), QString(), this);
    QPushButton* schedule = card(rx::Glyph::Clock, rx::text("kind.schedule"), rx::text("kind.scheduleLine"), QString(), this);
    choices_->addButton(event, ScratchEvent);
    choices_->addButton(command, ScratchCommand);
    choices_->addButton(schedule, ScratchSchedule);
    choices_->addButton(action, ScratchAction);

    scratch->addWidget(event, 0, 0);
    scratch->addWidget(command, 0, 1);
    scratch->addWidget(schedule, 0, 2);
    scratch->addWidget(action, 0, 3);
    for (int c = 0; c < 4; ++c) scratch->setColumnStretch(c, 1);
    v->addLayout(scratch);

    auto* templateHeading = new QLabel(rx::text("label.fromTemplate"), this);
    templateHeading->setObjectName(QStringLiteral("reflexPanelHeading"));
    v->addWidget(templateHeading);
    auto* templates = new QGridLayout;
    templates->setSpacing(kCardGap);
    templates_ = templates;
    QPushButton* welcome = card(rx::Glyph::Join, rx::text("template.welcome"), rx::text("template.welcomeLine"),
                                rx::text("label.kindChipEvent"), this);
    QPushButton* goodbye = card(rx::Glyph::Leave, rx::text("template.goodbye"), rx::text("template.goodbyeLine"),
                                rx::text("label.kindChipEvent"), this);
    QPushButton* eightBall = card(rx::Glyph::Command, rx::text("template.eightBall"), rx::text("template.eightBallLine"),
                                  rx::text("label.kindChipCommand"), this);
    QPushButton* report = card(rx::Glyph::Flag, rx::text("template.report"), rx::text("template.reportLine"),
                               rx::text("label.kindChipAction"), this);
    choices_->addButton(welcome, Welcome);
    choices_->addButton(goodbye, Goodbye);
    choices_->addButton(eightBall, EightBall);
    choices_->addButton(report, Report);

    // The rest: each a reflex of its own kind, with what it does in a line.
    struct More { int id; rx::Glyph glyph; const char* name; const char* line; const char* kind; };
    const More more[] = {
        { Warnings, rx::Glyph::Mute, "template.warnings", "template.warningsLine", "label.kindChipCommand" },
        { Quotes, rx::Glyph::Database, "template.quotes", "template.quotesLine", "label.kindChipCommand" },
        { Levels, rx::Glyph::Message, "template.levels", "template.levelsLine", "label.kindChipEvent" },
        { Rank, rx::Glyph::Command, "template.rank", "template.rankLine", "label.kindChipCommand" },
        { Weekly, rx::Glyph::Clock, "template.weekly", "template.weeklyLine", "label.kindChipSchedule" },
        { Faq, rx::Glyph::Reply, "template.faq", "template.faqLine", "label.kindChipEvent" },
        { Alert, rx::Glyph::Flag, "template.alert", "template.alertLine", "label.kindChipEvent" },
        { Reminders, rx::Glyph::Clock, "template.reminders", "template.remindersLine", "label.kindChipCommand" },
        { RoleButtons, rx::Glyph::Button, "template.roleButtons", "template.roleButtonsLine", "label.kindChipCommand" },
        { Tickets, rx::Glyph::Thread, "template.tickets", "template.ticketsLine", "label.kindChipCommand" },
        { Applications, rx::Glyph::Form, "template.applications", "template.applicationsLine", "label.kindChipCommand" },
        { RaidAlarm, rx::Glyph::Shield, "template.raidAlarm", "template.raidAlarmLine", "label.kindChipProtection" },
        { FloodGuard, rx::Glyph::Shield, "template.flood", "template.floodLine", "label.kindChipProtection" },
        { MassMentions, rx::Glyph::Person, "template.mentions", "template.mentionsLine", "label.kindChipProtection" },
        { NewLinks, rx::Glyph::Lock, "template.newLinks", "template.newLinksLine", "label.kindChipProtection" },
        { Countdown, rx::Glyph::Calendar, "template.countdown", "template.countdownLine", "label.kindChipEvent" },
    };

    QVector<QPushButton*> all{ welcome, goodbye, eightBall, report };
    for (const More& m : more) {
        QPushButton* c = card(m.glyph, rx::text(m.name), rx::text(m.line), rx::text(m.kind), this);
        choices_->addButton(c, m.id);
        all.append(c);
    }
    templateCards_ = all;
    placeTemplates(kMostColumns);

    // Twenty of them: they scroll, so the dialog fits the window.
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("reflexScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    templatesScroll_ = scroll;
    auto* grid = new QWidget(scroll);
    grid->setObjectName(QStringLiteral("reflexRows"));
    grid->setLayout(templates);
    scroll->setWidget(grid);
    scroll->setMinimumHeight(330);
    v->addWidget(scroll, 1);
    welcome->setChecked(true);

    auto* footer = new QFrame(this);
    footer->setObjectName(QStringLiteral("reflexFooter"));
    auto* row = new QHBoxLayout(footer);
    row->setContentsMargins(0, 12, 0, 0);
    row->setSpacing(10);
    about_ = new QLabel(footer);
    about_->setObjectName(QStringLiteral("reflexWord"));
    about_->setWordWrap(true);
    row->addWidget(about_, 1);
    auto* cancel = new QPushButton(rx::text("button.cancel"), footer);
    cancel->setProperty("class", "secondary");
    auto* go = new QPushButton(rx::text("button.continue"), footer);
    go->setProperty("class", "primary");
    row->addWidget(cancel);
    row->addWidget(go);
    v->addWidget(footer);

    connect(choices_, &QButtonGroup::idClicked, this, &NewReflexDialog::describe);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(go, &QPushButton::clicked, this, &QDialog::accept);
    describe();
}

void NewReflexDialog::describe() {
    switch (choices_->checkedId()) {
        case Welcome: about_->setText(rx::text("label.aboutWelcome")); break;
        case Goodbye: about_->setText(rx::text("label.aboutGoodbye")); break;
        case EightBall: about_->setText(rx::text("label.aboutEightBall")); break;
        case Report: about_->setText(rx::text("label.aboutReport")); break;
        case ScratchCommand: about_->setText(rx::text("label.aboutScratchCommand")); break;
        case ScratchSchedule: about_->setText(rx::text("label.aboutScratchSchedule")); break;
        case Warnings: about_->setText(rx::text("label.aboutWarnings")); break;
        case Quotes: about_->setText(rx::text("label.aboutQuotes")); break;
        case Levels: about_->setText(rx::text("label.aboutLevels")); break;
        case Rank: about_->setText(rx::text("label.aboutRank")); break;
        case Weekly: about_->setText(rx::text("label.aboutWeekly")); break;
        case Faq: about_->setText(rx::text("label.aboutFaq")); break;
        case Alert: about_->setText(rx::text("label.aboutAlert")); break;
        case Reminders: about_->setText(rx::text("label.aboutReminders")); break;
        case RoleButtons: about_->setText(rx::text("label.aboutRoleButtons")); break;
        case Tickets: about_->setText(rx::text("label.aboutTickets")); break;
        case Applications: about_->setText(rx::text("label.aboutApplications")); break;
        case RaidAlarm: about_->setText(rx::text("label.aboutRaidAlarm")); break;
        case FloodGuard: about_->setText(rx::text("label.aboutFlood")); break;
        case MassMentions: about_->setText(rx::text("label.aboutMentions")); break;
        case NewLinks: about_->setText(rx::text("label.aboutNewLinks")); break;
        case Countdown: about_->setText(rx::text("label.aboutCountdown")); break;
        case ScratchAction: about_->setText(rx::text("label.aboutScratchAction")); break;
        default:      about_->setText(rx::text("label.aboutScratch")); break;
    }
}

QSize NewReflexDialog::sizeHint() const {
    QSize hint = QDialog::sizeHint();
    const QWidget* top = window();
    const int room = top && top != this ? top->width() - 96 : 1180;
    hint.setWidth(std::clamp(room, minimumWidth(), 1240));
    return hint;
}

void NewReflexDialog::resizeEvent(QResizeEvent* event) {
    QDialog::resizeEvent(event);

    // As many to a row as fit beside the scroll bar, each as wide as the widest needs.
    if (cardLeast_ == 0)
        for (const QPushButton* card : std::as_const(templateCards_)) cardLeast_ = std::max(cardLeast_, card->minimumSizeHint().width());
    const int bar = templatesScroll_->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, templatesScroll_);
    const int room = templatesScroll_->width() - bar + kCardGap;
    const int columns = std::clamp(room / std::max(1, cardLeast_ + kCardGap), 1, kMostColumns);
    if (columns != templateColumns_) placeTemplates(columns);
}

void NewReflexDialog::placeTemplates(int columns) {
    templateColumns_ = columns;
    for (QPushButton* card : std::as_const(templateCards_)) templates_->removeWidget(card);
    for (int n = 0; n < templateCards_.size(); ++n) templates_->addWidget(templateCards_[n], n / columns, n % columns);
    for (int c = 0; c < kMostColumns; ++c) templates_->setColumnStretch(c, c < columns ? 1 : 0);
}

QJsonArray NewReflexDialog::neededValues() const {
    const QJsonObject warnings{ {"key", "warnings"}, {"kind", "number"}, {"scope", "member"}, {"min", 0}, {"max", 1000}, {"start", 0} };
    const QJsonObject points{ {"key", "points"}, {"kind", "number"}, {"scope", "member"}, {"min", 0}, {"max", 1000000000}, {"start", 0} };
    const QJsonObject quotes{ {"key", "quotes"}, {"kind", "list"}, {"scope", "server"} };
    switch (choices_->checkedId()) {
        case Warnings: return QJsonArray{ warnings };
        case Quotes:   return QJsonArray{ quotes };
        case Levels:
        case Rank:     return QJsonArray{ points };
        default:       return {};
    }
}

QJsonObject NewReflexDialog::chosen() const {
    // A schedule runs in the time zone of whoever makes it, unless they choose another.
    const QString zone = QString::fromUtf8(QTimeZone::systemTimeZoneId());
    const auto post = [](const QString& text, const QString& pings) {
        return QJsonObject{ {"kind", "post"}, {"channel", QString()}, {"text", text}, {"pings", pings} };
    };

    // Buttons the roles chosen may press (none chosen yet: the editor asks), and what a press runs.
    const auto button = [](const QString& label, const char* style, bool again, const QJsonArray& steps, bool forRoles = true) {
        Q_UNUSED(forRoles);
        return QJsonObject{ {"label", label}, {"style", QString::fromLatin1(style)}, {"roles", QJsonArray()}, {"again", again},
                            {"steps", steps} };
    };
    const auto withButtons = [](QJsonObject step, const QJsonArray& buttons) {
        step["buttons"] = buttons;
        return step;
    };
    const auto mark = [](const QString& text) { return QJsonObject{ {"kind", "mark"}, {"text", text} }; };

    // Filled in for its purpose, in the words of whoever makes it; the channel and role are theirs to choose.
    switch (choices_->checkedId()) {
        case Welcome:
            return QJsonObject{ {"name", rx::text("template.welcome")}, {"persona", rx::text("template.welcomePersona")},
                                {"trigger", QJsonObject{ {"kind", "member_join"} }},
                                {"steps", QJsonArray{ post(rx::text("template.welcomeText"), QStringLiteral("member")),
                                                      QJsonObject{ {"kind", "give_role"}, {"role", QString()}, {"seconds", 0} } }} };
        case Goodbye:
            return QJsonObject{ {"name", rx::text("template.goodbye")}, {"persona", rx::text("template.goodbyePersona")},
                                {"trigger", QJsonObject{ {"kind", "member_leave"} }},
                                {"steps", QJsonArray{ post(rx::text("template.goodbyeText"), QStringLiteral("none")) }} };
        case EightBall: {
            // Twenty answers, one picked each time, in the words of whoever makes it.
            QJsonArray answers;
            for (const QString& a : rx::text("template.eightBallAnswers").split(QLatin1Char('\n'), Qt::SkipEmptyParts))
                answers.append(a.trimmed());
            return QJsonObject{ {"name", rx::text("template.eightBall")}, {"persona", rx::text("template.eightBallPersona")},
                                {"trigger", QJsonObject{ {"kind", "command"}, {"name", "8ball"},
                                                         {"description", rx::text("template.eightBallDescription")},
                                                         {"roles", QJsonArray{ kEveryone }},
                                                         {"options", QJsonArray{ QJsonObject{ {"name", rx::text("template.eightBallOption")},
                                                                                              {"type", "text"}, {"required", true} } }},
                                                         {"cooldown", QJsonObject{ {"per", "member"}, {"seconds", 5} }} }},
                                {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"choices", answers},
                                                                   {"pings", "none"} } }} };
        }
        case Report:
            return QJsonObject{ {"name", rx::text("template.report")}, {"persona", rx::text("template.reportPersona")},
                                {"trigger", QJsonObject{ {"kind", "message_action"}, {"label", rx::text("template.reportLabel")},
                                                         {"roles", QJsonArray{ kEveryone }},
                                                         {"cooldown", QJsonObject{ {"per", "member"}, {"seconds", 30} }} }},
                                {"steps", QJsonArray{ withButtons(post(rx::text("template.reportText"), QStringLiteral("none")), QJsonArray{
                                                          button(rx::text("template.reportDelete"), "danger", false, QJsonArray{
                                                              QJsonObject{ {"kind", "delete"}, {"what", "message"} },
                                                              mark(rx::text("template.reportDeleted")) }),
                                                          button(rx::text("template.reportDismiss"), "secondary", false, QJsonArray{
                                                              mark(rx::text("template.reportDismissed")) }) }),
                                                      QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"text", rx::text("template.reportThanks")},
                                                                   {"pings", "none"} } }} };
        case RoleButtons: {
            // Pressed, the role; pressed again, gone. The role is theirs to choose.
            const QJsonObject toggle{ {"kind", "if"}, {"condition", QJsonObject{ {"kind", "has_role"}, {"subject", "user"}, {"role", QString()} }},
                                      {"then", QJsonArray{ QJsonObject{ {"kind", "take_role"}, {"role", QString()}, {"target", "user"} } }},
                                      {"else", QJsonArray{ QJsonObject{ {"kind", "give_role"}, {"role", QString()}, {"target", "user"} } }} };
            return QJsonObject{ {"name", rx::text("template.roleButtons")}, {"persona", rx::text("template.roleButtonsPersona")},
                {"trigger", QJsonObject{ {"kind", "command"}, {"name", "rolemenu"}, {"description", rx::text("template.roleButtonsDescription")},
                                         {"roles", QJsonArray()} }},
                {"steps", QJsonArray{ withButtons(post(rx::text("template.roleButtonsText"), QStringLiteral("none")), QJsonArray{
                    button(rx::text("template.roleButtonsButton"), "primary", true, QJsonArray{ toggle }, false) }) }} };
        }
        case Tickets: {
            // A private channel for the member and the staff: made in a category and for roles the author chooses, and
            // closed from its own button, which locks it and deletes it after three days.
            const QString about = QStringLiteral("option.") + rx::text("template.optionAbout");
            const QJsonArray closing{
                QJsonObject{ {"kind", "post"}, {"into", "here"}, {"pings", "none"}, {"text", rx::text("template.ticketsClosed")} },
                QJsonObject{ {"kind", "lock"}, {"into", "here"}, {"roles", QJsonArray()}, {"minutes", 0} },
                QJsonObject{ {"kind", "delete_channel"}, {"into", "here"}, {"minutes", 3 * 24 * 60} } };
            QJsonObject welcome = post(rx::text("template.ticketsFirst").arg(about), QStringLiteral("none"));
            welcome.remove("channel");
            welcome["into"] = QStringLiteral("new");
            return QJsonObject{ {"name", rx::text("template.tickets")}, {"persona", rx::text("template.ticketsPersona")},
                {"trigger", QJsonObject{ {"kind", "command"}, {"name", "ticket"}, {"description", rx::text("template.ticketsDescription")},
                                         {"roles", QJsonArray{ kEveryone }},
                                         {"options", QJsonArray{ QJsonObject{ {"name", rx::text("template.optionAbout")}, {"type", "text"},
                                                                              {"required", true}, {"maxLength", 200} } }},
                                         {"cooldown", QJsonObject{ {"per", "member"}, {"seconds", 300} }} }},
                {"steps", QJsonArray{
                    QJsonObject{ {"kind", "create_channel"}, {"name", rx::text("template.ticketsName")}, {"category", QString()}, {"type", "text"},
                                 {"target", "member"}, {"roles", QJsonArray()}, {"perMember", 1}, {"idleDays", 7} },
                    withButtons(welcome, QJsonArray{ button(rx::text("template.ticketsClose"), "danger", false, closing) }),
                    QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"pings", "none"}, {"text", rx::text("template.ticketsReply")} } }} };
        }
        case Applications: {
            const QJsonArray questions{
                QJsonObject{ {"label", rx::text("template.applicationsWhy")}, {"type", "paragraph"}, {"required", true} },
                QJsonObject{ {"label", rx::text("template.applicationsHours")}, {"type", "number"}, {"required", true} },
                QJsonObject{ {"label", rx::text("template.applicationsZone")}, {"type", "short"}, {"required", false} } };
            QJsonObject card = post(QString(), QStringLiteral("none"));
            card["style"] = QStringLiteral("card");
            card["title"] = rx::text("template.applicationsTitle");
            card["color"] = QStringLiteral("teal");
            card["fields"] = QJsonArray{ QJsonObject{ {"name", rx::text("template.applicationsWhy")}, {"value", "{form.1}"} },
                                         QJsonObject{ {"name", rx::text("template.applicationsHours")}, {"value", "{form.2}"} },
                                         QJsonObject{ {"name", rx::text("template.applicationsZone")}, {"value", "{form.3}"} } };
            return QJsonObject{ {"name", rx::text("template.applications")}, {"persona", rx::text("template.applicationsPersona")},
                {"trigger", QJsonObject{ {"kind", "command"}, {"name", "apply"}, {"description", rx::text("template.applicationsDescription")},
                                         {"roles", QJsonArray{ kEveryone }}, {"cooldown", QJsonObject{ {"per", "member"}, {"seconds", 3600} }} }},
                {"steps", QJsonArray{
                    QJsonObject{ {"kind", "ask_form"}, {"title", rx::text("template.applicationsForm")},
                                 {"description", rx::text("template.applicationsFormLine")}, {"questions", questions} },
                    withButtons(card, QJsonArray{
                        button(rx::text("template.applicationsAccept"), "primary", false, QJsonArray{
                            QJsonObject{ {"kind", "give_role"}, {"role", QString()}, {"target", "member"} },
                            mark(rx::text("template.applicationsAccepted")) }),
                        button(rx::text("template.applicationsReject"), "danger", false, QJsonArray{
                            mark(rx::text("template.applicationsRejected")) }) }),
                    QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"pings", "none"}, {"text", rx::text("template.applicationsThanks")} } }} };
        }
        case RaidAlarm: {
            QJsonObject alarm = post(rx::text("template.raidAlarmText"), QStringLiteral("none"));
            alarm["style"] = QStringLiteral("card");
            alarm["title"] = rx::text("template.raidAlarm");
            alarm["color"] = QStringLiteral("red");
            return QJsonObject{ {"name", rx::text("template.raidAlarm")}, {"persona", rx::text("template.raidAlarmPersona")},
                {"trigger", QJsonObject{ {"kind", "join_wave"}, {"count", 10}, {"seconds", 10},
                                         {"cooldown", QJsonObject{ {"per", "all"}, {"seconds", 1800} }} }},
                {"steps", QJsonArray{
                    QJsonObject{ {"kind", "slow_mode"}, {"seconds", 30}, {"channels", QJsonArray()}, {"minutes", 15} },
                    QJsonObject{ {"kind", "pause_invites"}, {"minutes", 15} },
                    withButtons(alarm, QJsonArray{
                        button(rx::text("template.raidAlarmEnd"), "danger", false, QJsonArray{
                            QJsonObject{ {"kind", "slow_mode"}, {"seconds", 0}, {"channels", QJsonArray()} },
                            QJsonObject{ {"kind", "pause_invites"}, {"minutes", 0} },
                            mark(rx::text("template.raidAlarmEnded")) }) }) }} };
        }
        case FloodGuard: {
            return QJsonObject{ {"name", rx::text("template.flood")}, {"persona", rx::text("template.guardPersona")},
                {"trigger", QJsonObject{ {"kind", "flood"}, {"count", 6}, {"seconds", 10}, {"scope", "channel"},
                                         {"cooldown", QJsonObject{ {"per", "member"}, {"seconds", 60} }} }},
                {"steps", QJsonArray{
                    QJsonObject{ {"kind", "delete"}, {"what", "recent"}, {"target", "user"}, {"count", 10} },
                    QJsonObject{ {"kind", "timeout"}, {"target", "user"}, {"seconds", 2 * 3600} },
                    post(rx::text("template.floodText"), QStringLiteral("none")) }} };
        }
        case MassMentions:
            return QJsonObject{ {"name", rx::text("template.mentions")}, {"persona", rx::text("template.guardPersona")},
                {"trigger", QJsonObject{ {"kind", "mentions"}, {"count", 5} }},
                {"steps", QJsonArray{
                    QJsonObject{ {"kind", "delete"}, {"what", "message"} },
                    QJsonObject{ {"kind", "timeout"}, {"target", "user"}, {"seconds", 600} },
                    QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"pings", "none"}, {"text", rx::text("template.mentionsReply")} } }} };
        case NewLinks:
            return QJsonObject{ {"name", rx::text("template.newLinks")}, {"persona", rx::text("template.guardPersona")},
                {"trigger", QJsonObject{ {"kind", "new_links"}, {"seconds", 86400} }},
                {"steps", QJsonArray{
                    QJsonObject{ {"kind", "delete"}, {"what", "message"} },
                    QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"pings", "none"}, {"text", rx::text("template.newLinksReply")} },
                    post(rx::text("template.newLinksText"), QStringLiteral("none")) }} };
        case Countdown:
            return QJsonObject{ {"name", rx::text("template.countdown")}, {"persona", rx::text("template.countdownPersona")},
                {"trigger", QJsonObject{ {"kind", "event_soon"}, {"minutes", 60} }},
                {"steps", QJsonArray{ post(rx::text("template.countdownText"), QStringLiteral("none")) }} };
        case ScratchCommand:
            return QJsonObject{ {"name", QString()}, {"persona", QString()},
                                {"trigger", QJsonObject{ {"kind", "command"}, {"name", QString()}, {"description", QString()},
                                                         {"roles", QJsonArray{ kEveryone }} }},
                                {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"text", QString()}, {"pings", "member"} } }} };
        case ScratchSchedule:
            return QJsonObject{ {"name", QString()}, {"persona", QString()},
                                {"trigger", QJsonObject{ {"kind", "schedule"}, {"every", "day"}, {"time", "09:00"}, {"zone", zone} }},
                                {"steps", QJsonArray{ post(QString(), QStringLiteral("none")) }} };
        case Warnings: {
            const QJsonObject member{ {"name", rx::text("template.optionMember")}, {"type", "member"}, {"required", true}, {"notSelf", true} };
            const QJsonObject reason{ {"name", rx::text("template.optionReason")}, {"type", "text"}, {"maxLength", 200} };
            const QString m = QStringLiteral("option.") + rx::text("template.optionMember");
            const QString r = QStringLiteral("option.") + rx::text("template.optionReason");
            return QJsonObject{ {"name", rx::text("template.warnings")}, {"persona", rx::text("template.warningsPersona")},
                {"trigger", QJsonObject{ {"kind", "command"}, {"name", "warn"}, {"description", rx::text("template.warningsDescription")},
                                         {"roles", QJsonArray()}, {"options", QJsonArray{ member, reason }},
                                         {"cooldown", QJsonObject{ {"per", "member"}, {"seconds", 10} }} }},
                {"steps", QJsonArray{
                    QJsonObject{ {"kind", "change_value"}, {"value", "warnings"}, {"target", m}, {"op", "add"}, {"amount", 1} },
                    post(rx::text("template.warningsPost").arg(m, r), QStringLiteral("none")),
                    QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"pings", "none"}, {"text", rx::text("template.warningsReply").arg(m)} },
                    QJsonObject{ {"kind", "if"},
                                 {"condition", QJsonObject{ {"kind", "compare"}, {"value", m + QStringLiteral(".value.warnings")},
                                                            {"op", "at_least"}, {"operand", "3"} }},
                                 {"then", QJsonArray{ QJsonObject{ {"kind", "timeout"}, {"target", m}, {"seconds", 3600} },
                                                      QJsonObject{ {"kind", "change_value"}, {"value", "warnings"}, {"target", m},
                                                                   {"op", "set"}, {"amount", 0} } }} } }} };
        }
        case Quotes: {
            const QString line = QStringLiteral("option.") + rx::text("template.optionLine");
            return QJsonObject{ {"name", rx::text("template.quotes")}, {"persona", rx::text("template.quotesPersona")},
                {"trigger", QJsonObject{ {"kind", "command"}, {"name", "quote"}, {"description", rx::text("template.quotesDescription")},
                                         {"roles", QJsonArray{ kEveryone }},
                                         {"options", QJsonArray{ QJsonObject{ {"name", rx::text("template.optionLine")},
                                                                              {"type", "text"}, {"maxLength", 300} } }} }},
                {"steps", QJsonArray{ QJsonObject{ {"kind", "if"},
                    {"condition", QJsonObject{ {"kind", "compare"}, {"value", line}, {"op", "is_not"}, {"operand", ""} }},
                    {"then", QJsonArray{ QJsonObject{ {"kind", "add_line"}, {"value", "quotes"},
                                                      {"text", rx::text("template.quotesLineText").arg(line)} },
                                         QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"pings", "none"},
                                                      {"text", rx::text("template.quotesSaved")} } }},
                    {"else", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"pings", "none"},
                                                      {"text", QStringLiteral("{server.value.quotes}")} } }} } }} };
        }
        case Levels:
            return QJsonObject{ {"name", rx::text("template.levels")}, {"persona", rx::text("template.levelsPersona")},
                {"trigger", QJsonObject{ {"kind", "message"}, {"cooldown", QJsonObject{ {"per", "member"}, {"seconds", 60} }} }},
                {"steps", QJsonArray{
                    QJsonObject{ {"kind", "change_value"}, {"value", "points"}, {"target", "member"}, {"op", "add"}, {"amount", 1} },
                    QJsonObject{ {"kind", "if"},
                                 {"condition", QJsonObject{ {"kind", "compare"}, {"value", "member.value.points"},
                                                            {"op", "is"}, {"operand", "100"} }},
                                 {"then", QJsonArray{ QJsonObject{ {"kind", "give_role"}, {"role", QString()}, {"target", "member"} },
                                                      QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"pings", "member"},
                                                                   {"text", rx::text("template.levelsUp")} } }} } }} };
        case Rank:
            return QJsonObject{ {"name", rx::text("template.rank")}, {"persona", rx::text("template.levelsPersona")},
                {"trigger", QJsonObject{ {"kind", "command"}, {"name", "rank"}, {"description", rx::text("template.rankDescription")},
                                         {"roles", QJsonArray{ kEveryone }}, {"cooldown", QJsonObject{ {"per", "member"}, {"seconds", 10} }} }},
                {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"pings", "none"},
                                                   {"text", rx::text("template.rankText")} } }} };
        case Weekly:
            return QJsonObject{ {"name", rx::text("template.weekly")}, {"persona", rx::text("template.weeklyPersona")},
                {"trigger", QJsonObject{ {"kind", "schedule"}, {"every", "weekdays"}, {"days", QJsonArray{ 1 }}, {"time", "09:00"}, {"zone", zone} }},
                {"steps", QJsonArray{ post(rx::text("template.weeklyText"), QStringLiteral("none")) }} };
        case Faq:
            return QJsonObject{ {"name", rx::text("template.faq")}, {"persona", rx::text("template.faqPersona")},
                {"trigger", QJsonObject{ {"kind", "message"},
                                         {"words", QJsonArray::fromStringList(rx::text("template.faqWords").split(QLatin1Char(',')))},
                                         {"match", "word"}, {"cooldown", QJsonObject{ {"per", "all"}, {"seconds", 300} }} }},
                {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"pings", "member"},
                                                   {"text", rx::text("template.faqText")} } }} };
        case Alert:
            return QJsonObject{ {"name", rx::text("template.alert")}, {"persona", rx::text("template.alertPersona")},
                {"trigger", QJsonObject{ {"kind", "message"},
                                         {"words", QJsonArray::fromStringList(rx::text("template.alertWords").split(QLatin1Char(',')))},
                                         {"match", "word"} }},
                {"steps", QJsonArray{ post(rx::text("template.alertText"), QStringLiteral("none")) }} };
        case Reminders: {
            const QString in = QStringLiteral("option.") + rx::text("template.optionIn");
            const QString what = QStringLiteral("option.") + rx::text("template.optionWhat");
            return QJsonObject{ {"name", rx::text("template.reminders")}, {"persona", rx::text("template.remindersPersona")},
                {"trigger", QJsonObject{ {"kind", "command"}, {"name", "remindme"}, {"description", rx::text("template.remindersDescription")},
                                         {"roles", QJsonArray{ kEveryone }},
                                         {"options", QJsonArray{ QJsonObject{ {"name", rx::text("template.optionIn")}, {"type", "number"},
                                                                              {"required", true}, {"min", 1}, {"max", 43200} },
                                                                 QJsonObject{ {"name", rx::text("template.optionWhat")}, {"type", "text"},
                                                                              {"required", true}, {"maxLength", 200} } }} }},
                {"steps", QJsonArray{
                    QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"pings", "none"}, {"text", rx::text("template.remindersReply").arg(in)} },
                    QJsonObject{ {"kind", "wait"}, {"option", rx::text("template.optionIn")}, {"unit", "minutes"} },
                    QJsonObject{ {"kind", "reply"}, {"to", "channel"}, {"pings", "member"},
                                 {"text", rx::text("template.remindersText").arg(what)} } }} };
        }
        case ScratchAction:
            return QJsonObject{ {"name", QString()}, {"persona", QString()},
                                {"trigger", QJsonObject{ {"kind", "message_action"}, {"label", QString()}, {"roles", QJsonArray{ kEveryone }} }},
                                {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"text", QString()}, {"pings", "member"} } }} };
        default:
            return QJsonObject{ {"name", QString()}, {"persona", QString()},
                                {"trigger", QJsonObject{ {"kind", "member_join"} }},
                                {"steps", QJsonArray{ post(QString(), QStringLiteral("member")) }} };
    }
}
