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
#include <QVBoxLayout>

namespace rx = synapsys::ui::reflexes;

namespace {
    enum Choice { ScratchEvent, ScratchCommand, ScratchAction, Welcome, Goodbye, EightBall, Report };

    /** @brief @everyone: anyone may use what a template makes, until its maker says otherwise. */
    const QString kEveryone = QStringLiteral("1");

    /**
     * @brief A choice as a card: a glyph, a name, a line under it, and its kind beside the name for a template.
     * @return The card, checkable; its labels let clicks through.
     */
    QPushButton* card(rx::Glyph g, const QString& name, const QString& line, const QString& kind, QWidget* parent) {
        auto* button = new QPushButton(parent);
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
            head->addWidget(icon);
            head->addWidget(title, 1);
            auto* chip = new QLabel(kind, button);
            chip->setObjectName(QStringLiteral("reflexKind"));
            head->addWidget(chip);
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
    setMinimumWidth(720);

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
    choices_->addButton(event, ScratchEvent);
    choices_->addButton(command, ScratchCommand);
    choices_->addButton(action, ScratchAction);
    scratch->addWidget(event, 0, 0);
    scratch->addWidget(command, 0, 1);
    scratch->addWidget(action, 0, 2);
    for (int c = 0; c < 3; ++c) scratch->setColumnStretch(c, 1);
    v->addLayout(scratch);

    auto* templateHeading = new QLabel(rx::text("label.fromTemplate"), this);
    templateHeading->setObjectName(QStringLiteral("reflexPanelHeading"));
    v->addWidget(templateHeading);
    auto* templates = new QGridLayout;
    templates->setSpacing(10);
    QPushButton* welcome = card(rx::Glyph::Join, rx::text("template.welcome"), rx::text("template.welcomeLine"), rx::text("label.kindChipEvent"), this);
    QPushButton* goodbye = card(rx::Glyph::Leave, rx::text("template.goodbye"), rx::text("template.goodbyeLine"), rx::text("label.kindChipEvent"), this);
    QPushButton* eightBall = card(rx::Glyph::Command, rx::text("template.eightBall"), rx::text("template.eightBallLine"),
                                  rx::text("label.kindChipCommand"), this);
    QPushButton* report = card(rx::Glyph::Flag, rx::text("template.report"), rx::text("template.reportLine"),
                               rx::text("label.kindChipAction"), this);
    choices_->addButton(welcome, Welcome);
    choices_->addButton(goodbye, Goodbye);
    choices_->addButton(eightBall, EightBall);
    choices_->addButton(report, Report);
    templates->addWidget(welcome, 0, 0);
    templates->addWidget(goodbye, 0, 1);
    templates->addWidget(eightBall, 0, 2);
    templates->addWidget(report, 1, 0);
    for (int c = 0; c < 3; ++c) templates->setColumnStretch(c, 1);
    v->addLayout(templates);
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
        case ScratchAction: about_->setText(rx::text("label.aboutScratchAction")); break;
        default:      about_->setText(rx::text("label.aboutScratch")); break;
    }
}

QJsonObject NewReflexDialog::chosen() const {
    const auto post = [](const QString& text, const QString& pings) {
        return QJsonObject{ {"kind", "post"}, {"channel", QString()}, {"text", text}, {"pings", pings} };
    };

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
                                {"steps", QJsonArray{ post(rx::text("template.reportText"), QStringLiteral("none")),
                                                      QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"text", rx::text("template.reportThanks")},
                                                                   {"pings", "none"} } }} };
        case ScratchCommand:
            return QJsonObject{ {"name", QString()}, {"persona", QString()},
                                {"trigger", QJsonObject{ {"kind", "command"}, {"name", QString()}, {"description", QString()},
                                                         {"roles", QJsonArray{ kEveryone }} }},
                                {"steps", QJsonArray{ QJsonObject{ {"kind", "reply"}, {"to", "user"}, {"text", QString()}, {"pings", "member"} } }} };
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
