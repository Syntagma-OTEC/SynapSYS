#include "EventPanel.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/utils/AvatarCache.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

namespace {
    QString text(const char* key) { return QCoreApplication::translate("EventPanel", key); }

    QLabel* plainLabel(const QString& words, const char* objectName, QWidget* parent, bool wrap = true) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(wrap);
        return l;
    }

    QPushButton* linkButton(const QString& words, QWidget* parent) {
        auto* b = new QPushButton(words, parent);
        b->setObjectName(QStringLiteral("sidePanelLink"));
        b->setCursor(Qt::PointingHandCursor);
        return b;
    }

    /** @brief Clears a layout's rows, later: one of them may be what is being clicked. */
    void clearLater(QVBoxLayout* rows) {
        while (QLayoutItem* item = rows->takeAt(0)) {
            if (QWidget* w = item->widget()) {
                w->hide();
                w->deleteLater();
            }
            delete item;
        }
    }
}

/**
 * @class EventPeople
 * @brief The first few going, as the board's circles, and how many more.
 */
class EventPeople : public QWidget {
public:
    explicit EventPeople(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("eventPeople"));
        setFixedHeight(kSize);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

        QObject::connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this](const QString&) { update(); });
    }

    void setPeople(const QVector<EventPanel::Person>& people, int more) {
        people_ = people;
        more_ = more;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        int x = 0;
        auto circle = [&](const QColor& fill, const QString& words, const QColor& ink) {
            const QRectF r(x, 0, kSize, kSize);
            p.setPen(Qt::NoPen);
            p.setBrush(fill);
            p.drawEllipse(r);

            QFont f = font();
            f.setPixelSize(11);
            f.setWeight(QFont::DemiBold);
            p.setFont(f);
            p.setPen(ink);
            p.drawText(r, Qt::AlignCenter, words);
        };

        for (const EventPanel::Person& person : std::as_const(people_)) {
            // Their picture, still; their initial on their colour otherwise.
            const QPixmap picture = person.picture.isEmpty() ? QPixmap()
                                  : AvatarCache::instance().get(person.name, person.picture, kSize, true);
            if (!picture.isNull()) p.drawPixmap(QRect(x, 0, kSize, kSize), picture);
            else circle(person.colour, person.name.left(1).toUpper(), Qt::white);
            x += kSize + 4;
        }

        if (more_ > 0) {
            const QColor muted = synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted"));
            circle(synapsys::theme::ThemeColors::instance().surface(QStringLiteral("hover-surface")),
                   QStringLiteral("+%1").arg(more_), muted);
        }
    }

private:
    static constexpr int kSize = 26;
    QVector<EventPanel::Person> people_;
    int more_ = 0;
};

EventPanel::EventPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("sidePanel"));
    setAttribute(Qt::WA_StyledBackground, true);

    // A panel: with a wallpaper, it lets it through at the chosen opacity.
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("sidePanelScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);

    auto* inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("sidePanelInner"));
    auto* column = new QVBoxLayout(inner);
    column->setContentsMargins(16, 16, 16, 16);
    column->setSpacing(14);

    scroll->setWidget(inner);
    outer->addWidget(scroll);

    // When, what, and by whom; the way out beside them.
    auto* head = new QHBoxLayout;
    auto* heading = new QVBoxLayout;
    heading->setSpacing(4);
    when_ = plainLabel(QString(), "eventWhen", inner);
    title_ = plainLabel(QString(), "eventTitle", inner);
    byline_ = plainLabel(QString(), "sidePanelMuted", inner);

    heading->addWidget(when_);
    heading->addWidget(title_);
    heading->addWidget(byline_);

    auto* close = new QToolButton(inner);
    close->setObjectName(QStringLiteral("listItemClose"));
    close->setText(QStringLiteral("✕"));
    close->setToolTip(text("tooltip.eventClose"));
    close->setCursor(Qt::PointingHandCursor);

    head->addLayout(heading, 1);
    head->addWidget(close, 0, Qt::AlignTop);
    column->addLayout(head);

    description_ = plainLabel(QString(), "sidePanelText", inner);
    description_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    column->addWidget(description_);

    // Going, maybe, can't: how many said each, this account's outlined.
    auto* answers = new QHBoxLayout;
    answers->setSpacing(6);

    auto rsvpButton = [&](const char* key) {
        auto* b = new QPushButton(inner);
        b->setObjectName(QStringLiteral("eventRsvp"));
        b->setProperty("answer", QString::fromLatin1(key));
        b->setCursor(Qt::PointingHandCursor);
        b->setMinimumWidth(0);
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        answers->addWidget(b, 1);
        return b;
    };

    going_ = rsvpButton("going");
    maybe_ = rsvpButton("maybe");
    cant_ = rsvpButton("cant");
    column->addLayout(answers);

    // This account's answers to what it asks.
    answersBox_ = new QWidget(inner);
    answersBox_->setObjectName(QStringLiteral("eventAnswers"));
    answersBox_->setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    answersBox_->setAttribute(Qt::WA_StyledBackground, true);

    auto* answersColumn = new QVBoxLayout(answersBox_);
    answersColumn->setContentsMargins(12, 12, 12, 12);
    answersColumn->setSpacing(8);

    answersColumn->addWidget(plainLabel(text("label.eventYourAnswers"), "sidePanelHeading", answersBox_));
    answerRows_ = new QVBoxLayout;
    answerRows_->setSpacing(4);
    answersColumn->addLayout(answerRows_);

    auto* change = linkButton(text("button.eventChangeAnswers"), answersBox_);
    answersColumn->addWidget(change, 0, Qt::AlignLeft);
    column->addWidget(answersBox_);

    // Who is going.
    goingBox_ = new QWidget(inner);
    goingBox_->setObjectName(QStringLiteral("sidePanelSection"));
    auto* goingColumn = new QVBoxLayout(goingBox_);
    goingColumn->setContentsMargins(0, 0, 0, 0);
    goingColumn->setSpacing(8);

    goingHeading_ = plainLabel(text("label.eventGoingHeading"), "sidePanelHeading", goingBox_);
    goingColumn->addWidget(goingHeading_);
    people_ = new EventPeople(goingBox_);
    goingColumn->addWidget(people_);
    column->addWidget(goingBox_);

    // Its reminder, and taking it along: a line each, the panel being narrow.
    auto* foot = new QVBoxLayout;
    foot->setSpacing(2);
    reminder_ = linkButton(QString(), inner);
    reminder_->setObjectName(QStringLiteral("eventFootLink"));
    export_ = linkButton(text("button.eventExport"), inner);
    export_->setObjectName(QStringLiteral("eventFootLink"));
    foot->addWidget(reminder_, 0, Qt::AlignLeft);
    foot->addWidget(export_, 0, Qt::AlignLeft);
    column->addLayout(foot);

    column->addStretch(1);
    // Reading everyone's answers on a line of its own; changing and cancelling under it.
    readAnswers_ = linkButton(text("button.eventReadAnswers"), inner);
    column->addWidget(readAnswers_, 0, Qt::AlignLeft);

    auto* actions = new QHBoxLayout;
    edit_ = linkButton(text("button.eventEdit"), inner);
    delete_ = linkButton(text("button.eventDelete"), inner);
    delete_->setProperty("danger", true);

    actions->addWidget(edit_);
    actions->addStretch(1);
    actions->addWidget(delete_);
    column->addLayout(actions);

    connect(close, &QToolButton::clicked, this, &EventPanel::closeRequested);
    for (QPushButton* b : { going_, maybe_, cant_ })
        connect(b, &QPushButton::clicked, this, [this, b] {
            const QString answer = b->property("answer").toString();
            emit rsvpRequested(answer == data_.mine ? QString() : answer);
        });

    connect(change, &QPushButton::clicked, this, &EventPanel::changeAnswersRequested);
    connect(reminder_, &QPushButton::clicked, this, [this] {
        emit reminderRequested(reminder_->mapToGlobal(QPoint(0, reminder_->height())));
    });
    connect(export_, &QPushButton::clicked, this, &EventPanel::exportRequested);
    connect(readAnswers_, &QPushButton::clicked, this, &EventPanel::answersRequested);
    connect(edit_, &QPushButton::clicked, this, &EventPanel::editRequested);
    connect(delete_, &QPushButton::clicked, this, &EventPanel::deleteRequested);
}

void EventPanel::setData(const Data& data) {
    data_ = data;

    when_->setText(data.when);
    title_->setText(data.title);
    byline_->setText(data.byline);
    byline_->setVisible(!data.byline.isEmpty());

    description_->setText(data.loading ? text("label.eventLoading") : data.description);
    description_->setVisible(data.loading || !data.description.isEmpty());

    // The three answers, the one this account gave outlined in its colour.
    const QVector<QPair<QPushButton*, QPair<const char*, int>>> buttons = {
        { going_, { "button.eventGoing", data.going } }, { maybe_, { "button.eventMaybe", data.maybe } },
        { cant_, { "button.eventCant", data.cant } } };
    for (const auto& [button, words] : buttons) {
        button->setText(text(words.first).arg(words.second));
        button->setProperty("on", button->property("answer").toString() == data.mine);
        button->setEnabled(data.mayAnswer && !data.loading);
        button->style()->unpolish(button);
        button->style()->polish(button);
    }

    // What it asks, as this account answered it, once it is coming.
    clearLater(answerRows_);
    for (const auto& [question, answer] : data.answers) {
        answerRows_->addWidget(plainLabel(question, "sidePanelMuted", answersBox_));
        answerRows_->addWidget(plainLabel(answer.isEmpty() ? text("label.eventNoAnswer") : answer, "sidePanelText", answersBox_));
    }

    const bool coming = data.mine == QLatin1String("going") || data.mine == QLatin1String("maybe");
    answersBox_->setVisible(data.asks && coming && !data.loading);

    people_->setPeople(data.people, data.moreGoing);
    goingBox_->setVisible(!data.people.isEmpty());

    reminder_->setText(data.reminder);
    readAnswers_->setVisible(data.mayReadAnswers && data.asks);
    edit_->setVisible(data.mayChange);
    delete_->setVisible(data.mayChange);
}
