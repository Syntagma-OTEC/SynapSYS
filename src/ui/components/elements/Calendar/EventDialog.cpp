#include "EventDialog.h"

#include "src/ui/components/elements/Cards/CardDialogs.h"
#include "src/ui/pages/Overlay.h"
#include "src/prefs/DateTimeFormat.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimeEdit>
#include <QVBoxLayout>

#include <algorithm>

namespace events = synapsys::model::events;
namespace lists = synapsys::model::lists;
namespace cards = synapsys::model::cards;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("EventDialog", key); }

    QLabel* sectionLabel(const QString& words, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QStringLiteral("createChannelSection"));
        l->setTextFormat(Qt::PlainText);
        return l;
    }

    /** @return A swatch of colour @p index. */
    QIcon swatch(int index) {
        QPixmap pm(14, 14);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(lists::colourOf(index)));
        p.drawEllipse(QRectF(1, 1, 12, 12));
        return QIcon(pm);
    }
}

EventDialog::EventDialog(const Choices& choices, const Values& start, bool editing, QWidget* parent)
    : QDialog(parent), words_(start.questions), spec_(start.spec) {
    personal_ = choices.personal;
    setObjectName(QStringLiteral("eventDialog"));
    setWindowTitle(editing ? text("dialog.editEvent.title") : text("dialog.newEvent.title"));
    setMinimumWidth(540);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    // My calendar's: whose it is.
    if (personal_) {
        auto* whose = new QLabel(text("label.personalEventWhose"), this);
        whose->setObjectName(QStringLiteral("createChannelWhere"));
        whose->setWordWrap(true);
        root->addWidget(whose);
    }

    root->addWidget(sectionLabel(text("label.eventTitle"), this));
    title_ = new QLineEdit(start.title, this);
    title_->setMaxLength(events::kMaxTitleChars);
    title_->setPlaceholderText(text("placeholder.eventTitle"));
    root->addWidget(title_);

    auto* form = new QFormLayout;
    form->setHorizontalSpacing(12);

    // When: a day and its hours, or whole days; written as the settings say dates and times are.
    const DateTimeFormat& format = DateTimeFormat::instance();
    auto dateEdit = [this, &format](const QDate& day) {
        auto* edit = new QDateEdit(day, this);
        edit->setCalendarPopup(true);
        edit->setDisplayFormat(format.datePattern());
        return edit;
    };

    auto timeEdit = [this, &format](const QTime& time) {
        auto* edit = new QTimeEdit(time, this);
        edit->setDisplayFormat(format.timePattern());
        edit->setButtonSymbols(QAbstractSpinBox::NoButtons);
        edit->setMinimumWidth(110);
        return edit;
    };

    auto* startRow = new QHBoxLayout;
    startRow->setSpacing(8);
    date_ = dateEdit(start.start.date());
    startTime_ = timeEdit(start.start.time());
    startRow->addWidget(date_, 1);
    startRow->addWidget(startTime_);
    form->addRow(text("label.eventStarts"), startRow);

    auto* endRow = new QHBoxLayout;
    endRow->setSpacing(8);
    // A whole-day event ends on its last day, not at the start of the next.
    endDate_ = dateEdit(start.allDay ? start.end.date().addDays(-1) : start.end.date());
    endTime_ = timeEdit(start.end.time());
    endRow->addWidget(endDate_, 1);
    endRow->addWidget(endTime_);
    form->addRow(text("label.eventEnds"), endRow);

    allDay_ = new QCheckBox(text("label.eventAllDay"), this);
    allDay_->setChecked(start.allDay);
    form->addRow(QString(), allDay_);

    // How it repeats, and until when.
    auto* repeatRow = new QHBoxLayout;
    repeatRow->setSpacing(8);
    repeat_ = new QComboBox(this);
    const QVector<QPair<events::Repeat, const char*>> repeats = {
        { events::Repeat::None, "label.repeatNone" }, { events::Repeat::Daily, "label.repeatDaily" },
        { events::Repeat::Weekly, "label.repeatWeekly" }, { events::Repeat::Biweekly, "label.repeatBiweekly" },
        { events::Repeat::Monthly, "label.repeatMonthly" } };
    for (const auto& [r, key] : repeats) repeat_->addItem(text(key), static_cast<int>(r));
    // Every year, as birthdays come: My calendar's alone, no server keeps it.
    if (personal_) repeat_->addItem(text("label.repeatYearly"), static_cast<int>(events::Repeat::Yearly));
    repeat_->setCurrentIndex(std::max(0, repeat_->findData(static_cast<int>(start.repeat))));

    hasUntil_ = new QCheckBox(text("label.eventUntil"), this);
    hasUntil_->setChecked(start.until.isValid());
    until_ = dateEdit(start.until.isValid() ? start.until : start.start.date().addMonths(3));

    repeatRow->addWidget(repeat_, 1);
    repeatRow->addWidget(hasUntil_);
    repeatRow->addWidget(until_);
    form->addRow(text("label.eventRepeats"), repeatRow);

    // My calendar's reminder, this device's alone.
    reminder_ = new QComboBox(this);
    const QVector<QPair<int, const char*>> reminders = { { -1, "label.reminderNone" }, { 0, "label.reminderAtStart" },
        { 15, "label.reminder15" }, { 60, "label.reminder60" }, { 1440, "label.reminderDay" } };
    for (const auto& [minutes, key] : reminders) reminder_->addItem(text(key), minutes);
    reminder_->setCurrentIndex(std::max(0, reminder_->findData(start.reminder)));
    if (personal_) form->addRow(text("label.eventReminder"), reminder_);
    else reminder_->hide();

    colour_ = new QComboBox(this);
    static const char* colourNames[lists::kColours] = { "label.colourGrey", "label.colourBlue", "label.colourAmber", "label.colourGreen",
                                                        "label.colourRed", "label.colourViolet", "label.colourTeal", "label.colourOrange" };
    for (int i = 0; i < lists::kColours; ++i)
        colour_->addItem(swatch(i), QCoreApplication::translate("ListDialogs", colourNames[i]), i);
    colour_->setCurrentIndex(std::clamp(start.colour, 0, lists::kColours - 1));
    if (!personal_) form->addRow(text("label.eventColour"), colour_);

    // Where: one of the server's channels, or anywhere, in words.
    auto* placeRow = new QHBoxLayout;
    placeRow->setSpacing(8);
    placeChannel_ = new QComboBox(this);
    placeChannel_->addItem(text("label.eventNoChannel"), QVariant::fromValue<quint64>(0));
    for (const auto& [id, name] : choices.places) placeChannel_->addItem(QStringLiteral("#") + name, QVariant::fromValue<quint64>(id));
    placeChannel_->setCurrentIndex(std::max(0, placeChannel_->findData(QVariant::fromValue<quint64>(start.placeChannelId))));

    place_ = new QLineEdit(start.place, this);
    place_->setMaxLength(events::kMaxPlaceChars);
    place_->setPlaceholderText(text("placeholder.eventPlace"));

    // In a voice channel, one of its rooms beside it: the lobby, or a permanent one, shown only where there are some.
    choices_ = choices;
    wantedRoom_ = start.placeRoomId;
    room_ = new QComboBox(this);
    room_->setObjectName(QStringLiteral("eventRoom"));
    room_->setAccessibleName(text("label.eventRoom"));
    room_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    room_->setMinimumContentsLength(12);

    placeRow->addWidget(placeChannel_);
    placeRow->addWidget(room_);
    placeRow->addWidget(place_, 1);
    form->addRow(text("label.eventPlace"), placeRow);
    // My calendar's: a place in words only, then its colour, as the board has them.
    if (personal_) {
        placeChannel_->hide();
        form->addRow(text("label.eventColour"), colour_);
    }
    connect(placeChannel_, &QComboBox::currentIndexChanged, this, [this] {
        wantedRoom_ = 0;
        showRooms();
    });
    showRooms();
    root->addLayout(form);

    root->addWidget(sectionLabel(text("label.eventDescription"), this));
    description_ = new QPlainTextEdit(start.description, this);
    description_->setPlaceholderText(text("placeholder.eventDescription"));
    description_->setFixedHeight(96);
    root->addWidget(description_);

    // What it asks whoever comes; nobody comes to My calendar's.
    QLabel* questionsHeading = sectionLabel(text("label.eventQuestions"), this);
    root->addWidget(questionsHeading);
    auto* questionsRow = new QHBoxLayout;
    questions_ = new QLabel(this);
    questions_->setObjectName(QStringLiteral("createChannelWhere"));

    editQuestions_ = new QPushButton(this);
    editQuestions_->setProperty("class", QStringLiteral("link"));
    editQuestions_->setCursor(Qt::PointingHandCursor);

    removeQuestions_ = new QPushButton(text("button.eventRemoveQuestions"), this);
    removeQuestions_->setProperty("class", QStringLiteral("link"));
    removeQuestions_->setCursor(Qt::PointingHandCursor);

    questionsRow->addWidget(questions_, 1);
    questionsRow->addWidget(editQuestions_);
    questionsRow->addWidget(removeQuestions_);

    // Never squeezed: on a short window the pop-up scrolls instead.
    for (QPushButton* b : { editQuestions_, removeQuestions_ }) b->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    root->addLayout(questionsRow);
    if (personal_) {
        questionsHeading->hide();
        for (QWidget* w : { static_cast<QWidget*>(questions_), static_cast<QWidget*>(editQuestions_),
                            static_cast<QWidget*>(removeQuestions_) })
            w->hide();
    }

    problem_ = new QLabel(this);
    problem_->setObjectName(QStringLiteral("formBuilderTooLong"));
    problem_->setWordWrap(true);
    problem_->hide();
    root->addWidget(problem_);

    // My calendar's: where it is kept, and the note it came from, beside the buttons.
    auto* footer = new QHBoxLayout;
    if (personal_) {
        auto* where = new QLabel(choices.fromNote.isEmpty() ? text("label.personalEventKept")
                                                            : text("label.personalEventFromNote").arg(choices.fromNote)
                                                                  + QLatin1Char(' ') + text("label.personalEventKept"),
                                 this);
        where->setObjectName(QStringLiteral("createChannelWhere"));
        where->setTextFormat(Qt::PlainText);
        where->setWordWrap(true);
        footer->addWidget(where, 1);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    save_ = buttons->addButton(personal_ ? text("button.personalEventSave") : editing ? text("button.eventSave") : text("button.eventCreate"),
                               QDialogButtonBox::AcceptRole);
    save_->setDefault(true);
    footer->addWidget(buttons, personal_ ? 0 : 1);
    root->addLayout(footer);

    connect(title_, &QLineEdit::textChanged, this, &EventDialog::refresh);
    for (QDateEdit* d : { date_, endDate_, until_ }) connect(d, &QDateEdit::dateChanged, this, &EventDialog::refresh);
    for (QTimeEdit* t : { startTime_, endTime_ }) connect(t, &QTimeEdit::timeChanged, this, &EventDialog::refresh);
    connect(allDay_, &QCheckBox::toggled, this, &EventDialog::refresh);
    connect(hasUntil_, &QCheckBox::toggled, this, &EventDialog::refresh);
    connect(repeat_, &QComboBox::currentIndexChanged, this, &EventDialog::refresh);

    // Its start moved, its end moves with it, as long as it was.
    connect(date_, &QDateEdit::dateChanged, this, [this](const QDate& d) {
        if (endDate_->date() < d) endDate_->setDate(d);
    });

    connect(editQuestions_, &QPushButton::clicked, this, [this] {
        auto* builder = new FormBuilderDialog(words_, spec_);
        connect(builder, &QDialog::accepted, this, [this, builder] {
            words_ = builder->words();
            spec_ = builder->spec();
            showQuestions();
        });
        synapsys::ui::Overlay::open(builder, window());
    });

    connect(removeQuestions_, &QPushButton::clicked, this, [this] {
        words_ = cards::FormText{};
        spec_ = cards::FormSpec{};
        showQuestions();
    });

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    showQuestions();
    refresh();
    title_->setFocus();
}

void EventDialog::showQuestions() {
    const int n = int(spec_.questions.size());
    questions_->setText(n == 0 ? text("label.eventNoQuestions") : text("label.eventQuestionCount").arg(n));
    editQuestions_->setText(n == 0 ? text("button.eventAddQuestions") : text("button.eventChangeQuestions"));
    removeQuestions_->setVisible(n > 0);
}

void EventDialog::refresh() {
    if (!save_) return;

    const bool allDay = allDay_->isChecked();
    startTime_->setVisible(!allDay);
    endTime_->setVisible(!allDay);

    const bool repeats = repeat_->currentData().toInt() != static_cast<int>(events::Repeat::None);
    hasUntil_->setVisible(repeats);
    until_->setVisible(repeats && hasUntil_->isChecked());

    // Named, over after it starts, and within a fortnight.
    const Values v = values();
    QString problem;
    if (v.end <= v.start) problem = text("label.eventEndsFirst");
    else if (v.start.msecsTo(v.end) > events::kMaxDurationMs) problem = text("label.eventTooLong");
    else if (repeats && hasUntil_->isChecked() && until_->date() < date_->date()) problem = text("label.eventUntilFirst");

    problem_->setText(problem);
    problem_->setVisible(!problem.isEmpty());
    save_->setEnabled(problem.isEmpty() && !title_->text().simplified().isEmpty());
}

EventDialog::Values EventDialog::values() const {
    Values v;
    v.title = title_->text().simplified().left(events::kMaxTitleChars);
    v.description = description_->toPlainText().trimmed().left(events::kMaxDescriptionChars);
    v.place = place_->text().simplified().left(events::kMaxPlaceChars);
    v.placeChannelId = placeChannel_->currentData().toULongLong();
    v.placeRoomId = room_->isHidden() ? 0 : room_->currentData().toULongLong();
    v.allDay = allDay_->isChecked();

    if (v.allDay) {
        v.start = QDateTime(date_->date(), QTime(0, 0));
        v.end = QDateTime(endDate_->date().addDays(1), QTime(0, 0));
    } else {
        v.start = QDateTime(date_->date(), startTime_->time());
        v.end = QDateTime(endDate_->date(), endTime_->time());
    }

    v.repeat = static_cast<events::Repeat>(repeat_->currentData().toInt());
    if (v.repeat != events::Repeat::None && hasUntil_->isChecked()) v.until = until_->date();

    v.colour = colour_->currentData().toInt();
    v.questions = words_;
    v.spec = spec_;
    v.reminder = personal_ ? reminder_->currentData().toInt() : -1;
    return v;
}

void EventDialog::setRooms(quint64 channelId, const QVector<QPair<quint64, QString>>& rooms) {
    if (!choices_.voice.contains(channelId)) return;
    choices_.rooms.insert(channelId, rooms);
    if (placeChannel_->currentData().toULongLong() == channelId) showRooms();
}

void EventDialog::showRooms() {
    const quint64 channel = placeChannel_->currentData().toULongLong();
    const QVector<QPair<quint64, QString>> rooms = choices_.voice.contains(channel) ? choices_.rooms.value(channel)
                                                                                     : QVector<QPair<quint64, QString>>();
    const quint64 kept = room_->count() > 0 ? room_->currentData().toULongLong() : wantedRoom_;

    const QSignalBlocker hold(room_);
    room_->clear();
    room_->addItem(text("label.eventLobby"), QVariant::fromValue<quint64>(0));
    for (const auto& [id, name] : rooms) room_->addItem(name, QVariant::fromValue<quint64>(id));
    room_->setCurrentIndex(std::max(0, room_->findData(QVariant::fromValue<quint64>(kept != 0 ? kept : wantedRoom_))));
    room_->setVisible(!rooms.isEmpty());
}
