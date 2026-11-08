#include "EventPanel.h"
#include "src/ui/Avatars.h"
#include "src/ui/Icons.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/theme/Typography.h"

#include "src/theme/WallpaperSurface.h"
#include "src/utils/AvatarCache.h"

#include <QCoreApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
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
 * @brief The first few going, a row each: their picture, or their initial on their color, and their name.
 */
class EventPeople : public QWidget {
public:
    explicit EventPeople(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("eventPeople"));
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setFixedHeight(0);

        QObject::connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this](const QString&) { update(); });
    }

    void setPeople(const QVector<EventPanel::Person>& people) {
        people_ = people;
        setFixedHeight(static_cast<int>(people_.size()) * kRow);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QFont name = synapsys::theme::textFont(synapsys::theme::Text::Body, font());
        const QColor ink = synapsys::theme::textColor(synapsys::theme::Text::Body);

        for (int i = 0; i < people_.size(); ++i) {
            const EventPanel::Person& person = people_[i];
            const QRect circle(0, i * kRow + (kRow - kSize) / 2, kSize, kSize);

            // Their picture, still, or the one made for them.
            p.drawPixmap(circle, synapsys::ui::avatar::of(person.username.isEmpty() ? person.name : person.username,
                                                          person.picture, kSize, true));

            const QRect line(kSize + 10, i * kRow, std::max(0, width() - kSize - 10), kRow);
            p.setFont(name);
            p.setPen(ink);
            p.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(name).elidedText(person.name, Qt::ElideRight, line.width()));
        }
    }

private:
    static constexpr int kSize = 26;
    static constexpr int kRow = 34;
    QVector<EventPanel::Person> people_;
};

EventPanel::EventPanel(QWidget* parent) : SidePanel(parent) {
    // Its title over it, the way out beside; what it is, and who is going, a tab each.
    setClosable(true, text("tooltip.eventClose"));
    edit_ = addAction(text("button.eventEdit"));

    const int about = addTab(text("tab.eventAbout"));
    const int going = addTab(text("tab.eventGoing"));
    QWidget* aboutPage = page(about);

    // When, by whom, and what it is.
    QVBoxLayout* heading = addSection(QString(), about);
    heading->setSpacing(4);
    when_ = plainLabel(QString(), "eventWhen", aboutPage);
    byline_ = plainLabel(QString(), "sidePanelMuted", aboutPage);
    heading->addWidget(when_);
    heading->addWidget(byline_);

    description_ = plainLabel(QString(), "sidePanelText", aboutPage);
    description_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    heading->addSpacing(8);
    heading->addWidget(description_);

    // Going, maybe, can't: how many said each, this account's outlined.
    QVBoxLayout* answering = addSection(QString(), about);
    auto* answers = new QHBoxLayout;
    answers->setSpacing(6);

    auto rsvpButton = [&](const char* key) {
        auto* b = new QPushButton(aboutPage);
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
    answering->addLayout(answers);

    // This account's answers to what it asks.
    answersBox_ = new QWidget(aboutPage);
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
    answering->addSpacing(6);
    answering->addWidget(answersBox_);

    // Where it happens, when that is a call: its name, and a way in from a little before it starts.
    QVBoxLayout* whereColumn = addSection(text("label.eventWhere"), about);
    where_ = whereColumn->parentWidget();
    auto* placeBox = new QFrame(aboutPage);
    placeBox->setObjectName(QStringLiteral("eventPlaceBox"));
    auto* placeRow = new QHBoxLayout(placeBox);
    placeRow->setContentsMargins(10, 4, 4, 4);
    placeRow->setSpacing(8);
    whereIcon_ = new QLabel(placeBox);
    whereIcon_->setObjectName(QStringLiteral("eventPlaceIcon"));
    whereIcon_->setFixedSize(16, 16);
    placeRow->addWidget(whereIcon_);
    auto* placeName = new ElidedLabel(placeBox);
    placeName->setObjectName(QStringLiteral("eventPlaceName"));
    placeName_ = placeName;
    placeRow->addWidget(placeName_, 1);
    join_ = new QPushButton(text("button.eventJoin"), placeBox);
    join_->setObjectName(QStringLiteral("eventJoin"));
    join_->setProperty("class", "success");
    join_->setCursor(Qt::PointingHandCursor);
    placeRow->addWidget(join_);
    whereColumn->addWidget(placeBox);

    // What is said about it: its own thread, started the first time somebody opens it.
    QVBoxLayout* talkColumn = addSection(text("label.eventDiscussion"), about);
    discuss_ = new QPushButton(synapsys::ui::themedIcon(u"thread"), text("button.eventDiscuss"), aboutPage);
    discuss_->setObjectName(QStringLiteral("eventDiscuss"));
    discuss_->setCursor(Qt::PointingHandCursor);
    auto* discussRow = new QHBoxLayout(discuss_);
    discussRow->setContentsMargins(0, 0, 10, 0);
    discussRow->addStretch(1);
    replies_ = plainLabel(QString(), "eventReplies", discuss_, false);
    replies_->setAttribute(Qt::WA_TransparentForMouseEvents);
    discussRow->addWidget(replies_);
    talkColumn->addWidget(discuss_);

    // Its reminder, and taking it along: a line each, the panel being narrow.
    QVBoxLayout* along = addSection(QString(), about);
    along->setSpacing(2);
    reminder_ = linkButton(QString(), aboutPage);
    reminder_->setObjectName(QStringLiteral("eventFootLink"));
    export_ = linkButton(text("button.eventExport"), aboutPage);
    export_->setObjectName(QStringLiteral("eventFootLink"));
    along->addWidget(reminder_, 0, Qt::AlignLeft);
    along->addWidget(export_, 0, Qt::AlignLeft);

    delete_ = linkButton(text("button.eventDelete"), aboutPage);
    delete_->setProperty("danger", true);
    foot(about)->addWidget(delete_, 0, Qt::AlignLeft);

    // Who is going, the first few by name; everyone's answers under them.
    QVBoxLayout* goingColumn = addSection(QString(), going);
    people_ = new EventPeople(page(going));
    goingColumn->addWidget(people_);
    moreGoing_ = plainLabel(QString(), "sidePanelMuted", page(going));
    goingColumn->addWidget(moreGoing_);
    nobodyGoing_ = plainLabel(text("label.eventNobodyGoing"), "sidePanelMuted", page(going));
    goingColumn->addWidget(nobodyGoing_);

    readAnswers_ = linkButton(text("button.eventReadAnswers"), page(going));
    foot(going)->addWidget(readAnswers_, 0, Qt::AlignLeft);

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
    connect(join_, &QPushButton::clicked, this, &EventPanel::joinRequested);
    connect(discuss_, &QPushButton::clicked, this, &EventPanel::discussRequested);
    connect(delete_, &QPushButton::clicked, this, &EventPanel::deleteRequested);
}

void EventPanel::setData(const Data& data) {
    data_ = data;

    when_->setText(data.when);
    setTitle(data.title);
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

    people_->setPeople(data.people);
    moreGoing_->setText(text("label.eventMoreGoing").arg(data.moreGoing));
    moreGoing_->setVisible(data.moreGoing > 0);
    nobodyGoing_->setVisible(data.people.isEmpty());

    // Where, and the way in only while it is near; greyed for one who may not connect there.
    where_->setVisible(!data.place.isEmpty());
    whereIcon_->setPixmap(synapsys::ui::iconPixmap(data.placeStreaming ? u"channel-types/streaming" : u"channel-types/voice", 16,
                                                   synapsys::theme::textColor(synapsys::theme::Text::Meta), devicePixelRatioF()));
    static_cast<ElidedLabel*>(placeName_)->setFullText(data.place);
    join_->setVisible(data.joinOpen);
    join_->setEnabled(data.mayJoin);
    join_->setToolTip(data.mayJoin ? QString() : text("tooltip.eventCantJoin"));

    discuss_->setEnabled(!data.loading);
    replies_->setText(data.replies > 0 ? (data.replies == 1 ? text("label.eventOneReply") : text("label.eventReplies").arg(data.replies)) : QString());
    replies_->setVisible(data.replies > 0);

    reminder_->setText(data.reminder);
    readAnswers_->setVisible(data.mayReadAnswers && data.asks);
    edit_->setVisible(data.mayChange);
    delete_->setVisible(data.mayChange);
}
