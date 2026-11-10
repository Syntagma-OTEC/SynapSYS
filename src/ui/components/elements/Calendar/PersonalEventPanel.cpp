/**
 * @file PersonalEventPanel.cpp
 * @brief Implementation of PersonalEventPanel.h.
 * @author SashexSRB
 */

#include "PersonalEventPanel.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
    QString text(const char* key) { return QCoreApplication::translate("PersonalEventPanel", key); }

    QLabel* plainLabel(const QString& words, const char* objectName, QWidget* parent, bool wrap = true) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(wrap);
        return l;
    }

    /** @brief A small dot of an event's colour, as the board marks the next ones. */
    class Dot : public QWidget {
    public:
        Dot(const QColor& colour, QWidget* parent) : QWidget(parent), colour_(colour) { setFixedSize(8, 8); }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(Qt::NoPen);
            p.setBrush(colour_);
            p.drawEllipse(rect());
        }

    private:
        QColor colour_;
    };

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

PersonalEventPanel::PersonalEventPanel(QWidget* parent) : SidePanel(parent) {
    setObjectName(QStringLiteral("personalEventPanel"));
    setTitle(text("label.myCalendar"));

    // The open event: when, what, where and how often, what it is.
    QVBoxLayout* heading = addSection(QString());
    heading->setSpacing(4);
    event_ = page();
    when_ = plainLabel(QString(), "eventWhen", event_);
    title_ = plainLabel(QString(), "personalEventTitle", event_);
    byline_ = plainLabel(QString(), "sidePanelMuted", event_);
    description_ = plainLabel(QString(), "sidePanelText", event_);
    description_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    heading->addWidget(when_);
    heading->addWidget(title_);
    heading->addWidget(byline_);
    heading->addSpacing(8);
    heading->addWidget(description_);

    // Its reminder, this device's alone.
    QVBoxLayout* remind = addSection(QString());
    remind->setSpacing(2);
    reminderBox_ = new QWidget(event_);
    auto* reminderColumn = new QVBoxLayout(reminderBox_);
    reminderColumn->setContentsMargins(0, 0, 0, 0);
    reminderColumn->setSpacing(2);
    reminderColumn->addWidget(plainLabel(text("label.reminderHeading"), "sidePanelHeading", reminderBox_));
    reminder_ = plainLabel(QString(), "sidePanelText", reminderBox_);
    reminderColumn->addWidget(reminder_);
    remind->addWidget(reminderBox_);

    // Changed or let go.
    auto* actions = new QHBoxLayout;
    actions->setSpacing(8);
    edit_ = new QPushButton(text("button.personalEventEdit"), event_);
    edit_->setObjectName(QStringLiteral("personalEventEdit"));
    edit_->setProperty("class", QStringLiteral("secondary"));
    delete_ = new QPushButton(text("button.personalEventDelete"), event_);
    delete_->setObjectName(QStringLiteral("personalEventDelete"));
    delete_->setProperty("class", QStringLiteral("destructive"));
    actions->addWidget(edit_);
    actions->addWidget(delete_);
    actions->addStretch(1);
    remind->addSpacing(8);
    remind->addLayout(actions);

    // What comes next, any time it is open.
    QVBoxLayout* next = addSection(text("label.nextHeading"));
    next->setSpacing(4);
    next_ = new QVBoxLayout;
    next_->setSpacing(2);
    next->addLayout(next_);
    nothingNext_ = plainLabel(text("label.nothingNext"), "sidePanelMuted", page());
    next->addWidget(nothingNext_);

    connect(edit_, &QPushButton::clicked, this, &PersonalEventPanel::editRequested);
    connect(delete_, &QPushButton::clicked, this, &PersonalEventPanel::deleteRequested);

    setData({});
}

void PersonalEventPanel::setData(const Data& data) {
    for (QWidget* w : { static_cast<QWidget*>(when_), static_cast<QWidget*>(title_), static_cast<QWidget*>(byline_),
                        static_cast<QWidget*>(edit_), static_cast<QWidget*>(delete_) })
        w->setVisible(data.shown);
    when_->setText(data.when);
    title_->setText(data.title);
    byline_->setText(data.byline);
    byline_->setVisible(data.shown && !data.byline.isEmpty());
    description_->setText(data.description);
    description_->setVisible(data.shown && !data.description.isEmpty());
    reminder_->setText(data.reminder.isEmpty() ? text("label.noReminder") : data.reminder);
    reminderBox_->setVisible(data.shown);
}

void PersonalEventPanel::setNext(const QVector<Next>& next) {
    clearLater(next_);
    nothingNext_->setVisible(next.isEmpty());
    for (const Next& n : next) {
        auto* row = new QPushButton(page());
        row->setObjectName(QStringLiteral("personalNextRow"));
        row->setCursor(Qt::PointingHandCursor);
        row->setAccessibleName(n.when + QLatin1Char(' ') + n.title);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(6, 4, 6, 4);
        line->setSpacing(8);
        line->addWidget(new Dot(n.colour, row), 0, Qt::AlignVCenter);
        QLabel* when = plainLabel(n.when, n.today ? "personalNextToday" : "personalNextWhen", row, false);
        when->setFixedWidth(64);
        when->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* title = new ElidedLabel(row);
        title->setObjectName(QStringLiteral("personalNextTitle"));
        title->setFullText(n.title);
        title->setAttribute(Qt::WA_TransparentForMouseEvents);
        line->addWidget(when);
        line->addWidget(title, 1);
        const QString id = n.eventId;
        const qint64 occurrence = n.occurrence;
        connect(row, &QPushButton::clicked, this, [this, id, occurrence] { emit nextActivated(id, occurrence); });
        next_->addWidget(row);
    }
}
