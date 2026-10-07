#include "AvailabilityPollDialog.h"

#include "src/model/Scheduling.h"
#include "src/utils/DateTimeFormat.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDateEdit>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTimeZone>
#include <QVBoxLayout>

namespace sc = synapsys::model::scheduling;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("AvailabilityPollDialog", key); }

    QLabel* sectionLabel(const QString& words, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QStringLiteral("createChannelSection"));
        l->setTextFormat(Qt::PlainText);
        return l;
    }

    /** @return A choice of half hours, @p first to @p last minutes into the day, the end of the day as "24:00". */
    QComboBox* halfHours(int first, int last, int picked, QWidget* parent) {
        auto* combo = new QComboBox(parent);
        for (int m = first; m <= last; m += sc::kSlotMinutes) {
            const QString label = m == 24 * 60 ? QStringLiteral("24:00") : DateTimeFormat::instance().formatTime(QTime(m / 60, m % 60));
            combo->addItem(label, m);
        }
        combo->setCurrentIndex(std::max(0, combo->findData(picked)));
        return combo;
    }
}

AvailabilityPollDialog::AvailabilityPollDialog(bool replacing, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("pollDialog"));
    setWindowTitle(text("dialog.newPoll.title"));
    setMinimumWidth(480);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    root->addWidget(sectionLabel(text("label.pollTitle"), this));
    title_ = new QLineEdit(this);
    title_->setMaxLength(sc::kMaxTitleChars);
    title_->setPlaceholderText(text("placeholder.pollTitle"));
    root->addWidget(title_);

    auto* form = new QFormLayout;
    form->setHorizontalSpacing(12);

    // Which days: from one, for so many.
    const Values start;
    auto* daysRow = new QHBoxLayout;
    daysRow->setSpacing(8);
    firstDay_ = new QDateEdit(QDate::currentDate().addDays(1), this);
    firstDay_->setCalendarPopup(true);
    firstDay_->setDisplayFormat(DateTimeFormat::instance().datePattern());
    firstDay_->setMinimumDate(QDate::currentDate());
    firstDay_->setMaximumDate(QDate::currentDate().addDays(365));

    days_ = new QSpinBox(this);
    days_->setRange(1, sc::kMaxDays);
    days_->setValue(start.days);
    days_->setSuffix(text("label.pollDaysSuffix"));

    daysRow->addWidget(firstDay_, 1);
    daysRow->addWidget(days_);
    form->addRow(text("label.pollDays"), daysRow);

    // Between which times of day.
    auto* timesRow = new QHBoxLayout;
    timesRow->setSpacing(8);
    from_ = halfHours(0, 24 * 60 - sc::kSlotMinutes, start.fromMinute, this);
    to_ = halfHours(sc::kSlotMinutes, 24 * 60, start.toMinute, this);
    auto* andLabel = new QLabel(text("label.pollAnd"), this);
    timesRow->addWidget(from_, 1);
    timesRow->addWidget(andLabel);
    timesRow->addWidget(to_, 1);
    form->addRow(text("label.pollBetween"), timesRow);

    closes_ = new QComboBox(this);
    const QVector<QPair<Closes, const char*>> closings = {
        { Closes::AfterLastDay, "label.pollClosesAfterLastDay" }, { Closes::InADay, "label.pollClosesInADay" },
        { Closes::InThreeDays, "label.pollClosesInThreeDays" }, { Closes::InAWeek, "label.pollClosesInAWeek" },
        { Closes::ByHand, "label.pollClosesByHand" } };
    for (const auto& [c, key] : closings) closes_->addItem(text(key), static_cast<int>(c));
    form->addRow(text("label.pollCloses"), closes_);
    root->addLayout(form);

    // Asked in this device's time; everyone sees it in theirs.
    auto* zone = new QLabel(text("label.pollZone").arg(QTimeZone::systemTimeZone().abbreviation(QDateTime::currentDateTime())), this);
    zone->setObjectName(QStringLiteral("memberNote"));
    zone->setWordWrap(true);
    root->addWidget(zone);

    // Replacing one still open: it ends, and only its best times are kept.
    if (replacing) {
        auto* warning = new QLabel(text("label.pollReplaces"), this);
        warning->setObjectName(QStringLiteral("formBuilderTooLong"));
        warning->setWordWrap(true);
        root->addWidget(warning);
    }

    problem_ = new QLabel(this);
    problem_->setObjectName(QStringLiteral("formBuilderTooLong"));
    problem_->setWordWrap(true);
    problem_->hide();
    root->addWidget(problem_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    start_ = buttons->addButton(text("button.pollStart"), QDialogButtonBox::AcceptRole);
    start_->setDefault(true);
    root->addWidget(buttons);

    connect(title_, &QLineEdit::textChanged, this, &AvailabilityPollDialog::refresh);
    connect(from_, &QComboBox::currentIndexChanged, this, &AvailabilityPollDialog::refresh);
    connect(to_, &QComboBox::currentIndexChanged, this, &AvailabilityPollDialog::refresh);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    refresh();
    title_->setFocus();
}

void AvailabilityPollDialog::refresh() {
    const Values v = values();
    const QString problem = v.toMinute <= v.fromMinute ? text("label.pollEndsFirst") : QString();
    problem_->setText(problem);
    problem_->setVisible(!problem.isEmpty());
    start_->setEnabled(problem.isEmpty() && !v.title.isEmpty());
}

AvailabilityPollDialog::Values AvailabilityPollDialog::values() const {
    Values v;
    v.title = title_->text().simplified().left(sc::kMaxTitleChars);
    v.firstDay = firstDay_->date();
    v.days = days_->value();
    v.fromMinute = from_->currentData().toInt();
    v.toMinute = to_->currentData().toInt();
    v.closes = static_cast<Closes>(closes_->currentData().toInt());
    return v;
}
