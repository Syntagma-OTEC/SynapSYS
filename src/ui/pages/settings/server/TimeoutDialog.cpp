#include "TimeoutDialog.h"

#include "src/model/Role.h"
#include "src/prefs/DateTimeFormat.h"

#include <QButtonGroup>
#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

TimeoutDialog::TimeoutDialog(const QString& shownName, QWidget* parent) : QDialog(parent) {
    setObjectName("timeoutDialog");
    setWindowTitle(tr("dialog.timeout.title").arg(shownName));
    setMinimumWidth(440);

    auto* v = new QVBoxLayout(this);
    v->setSpacing(10);

    auto* what = new QLabel(tr("label.timeoutWhat"), this);
    what->setObjectName("memberNote");
    what->setWordWrap(true);
    v->addWidget(what);
    v->addSpacing(4);

    // The lengths the server takes, from a minute to its longest.
    v->addWidget(new QLabel(tr("label.timeoutLength"), this));
    auto* chips = new QHBoxLayout;
    chips->setSpacing(6);
    lengths_ = new QButtonGroup(this);
    const QList<QPair<int, QString>> lengths = {
        {60, tr("button.timeout60Seconds")}, {300, tr("button.timeout5Minutes")}, {600, tr("button.timeout10Minutes")},
        {3600, tr("button.timeout1Hour")}, {86400, tr("button.timeout1Day")}, {7 * 86400, tr("button.timeout1Week")},
        {synapsys::model::kTimeoutMaxSeconds, tr("button.timeout28Days")},
    };
    for (const auto& [seconds, text] : lengths) {
        auto* chip = new QPushButton(text, this);
        chip->setProperty("class", "chip");
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        lengths_->addButton(chip, seconds);
        chips->addWidget(chip);
    }
    chips->addStretch(1);
    lengths_->button(3600)->setChecked(true);
    v->addLayout(chips);

    // Why, for the audit log; one line, as the server keeps it.
    v->addWidget(new QLabel(tr("label.timeoutReason"), this));
    reason_ = new QLineEdit(this);
    reason_->setMaxLength(synapsys::model::kTimeoutReasonMaxLength);
    v->addWidget(reason_);

    ends_ = new QLabel(this);
    ends_->setObjectName("memberNote");
    v->addWidget(ends_);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto* cancel = new QPushButton(tr("label.cancelButton"), this);
    cancel->setProperty("class", "secondary");
    auto* confirm = new QPushButton(tr("dialog.timeout.confirm.button"), this);
    confirm->setProperty("class", "destructive");
    buttons->addWidget(cancel);
    buttons->addWidget(confirm);
    v->addSpacing(6);
    v->addLayout(buttons);

    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(confirm, &QPushButton::clicked, this, &QDialog::accept);
    connect(lengths_, &QButtonGroup::idClicked, this, &TimeoutDialog::refreshEnd);

    refreshEnd();
    reason_->setFocus();
}

int TimeoutDialog::seconds() const {
    return lengths_->checkedId() > 0 ? lengths_->checkedId() : 3600;
}

QString TimeoutDialog::reason() const {
    return reason_->text().simplified();
}

void TimeoutDialog::refreshEnd() {
    const QDateTime end = QDateTime::currentDateTime().addSecs(seconds());
    ends_->setText(tr("label.timeoutEnds").arg(DateTimeFormat::instance().formatDate(end.date()),
                                              DateTimeFormat::instance().formatTime(end.time())));
}
