#include "SchedulingPanel.h"
#include "src/ui/base/PlainText.h"

#include "src/theme/WallpaperSurface.h"

#include <QCoreApplication>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
    QString text(const char* key) { return QCoreApplication::translate("SchedulingPanel", key); }

    QLabel* plainLabel(const QString& words, const char* objectName, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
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

SchedulingPanel::SchedulingPanel(QWidget* parent) : SidePanel(parent) {
    // How the poll stands, and the polls before it: a tab each, the second only once there are any.
    setTitle(text("label.panelSchedulingTitle"));
    results_ = addTab(text("tab.schedulingResults"));
    earlier_ = addTab(text("tab.schedulingEarlier"));

    // The best times, the first one to make an event of.
    QVBoxLayout* bestColumn = addSection(text("label.schedulingBestHeading"), results_);
    bestBox_ = bestColumn->parentWidget();
    bestColumn->setSpacing(8);
    bestRows_ = new QVBoxLayout;
    bestRows_->setSpacing(8);
    bestColumn->addLayout(bestRows_);
    noBest_ = plainLabel(text("label.schedulingNoBest"), "sidePanelMuted", bestBox_);
    bestColumn->addWidget(noBest_);

    // Who has answered, and who has not.
    QVBoxLayout* answeredColumn = addSection(QString(), results_);
    answeredBox_ = answeredColumn->parentWidget();
    answeredHeading_ = plainLabel(QString(), "sidePanelHeading", answeredBox_);
    answeredColumn->addWidget(answeredHeading_);
    notYet_ = plainLabel(QString(), "schedulingNotYet", answeredBox_);
    answeredColumn->addWidget(notYet_);
    remind_ = new QPushButton(text("button.schedulingRemind"), answeredBox_);
    remind_->setObjectName(QStringLiteral("schedulingRemind"));
    remind_->setCursor(Qt::PointingHandCursor);
    answeredColumn->addWidget(remind_, 0, Qt::AlignLeft);
    remindNote_ = plainLabel(QString(), "sidePanelMuted", answeredBox_);
    answeredColumn->addWidget(remindNote_);

    close_ = new QPushButton(text("button.schedulingClose"), page(results_));
    close_->setObjectName(QStringLiteral("sidePanelLink"));
    close_->setProperty("danger", true);
    close_->setCursor(Qt::PointingHandCursor);
    foot(results_)->addWidget(close_, 0, Qt::AlignLeft);

    // Polls before this one.
    pastRows_ = addSection(QString(), earlier_);
    pastRows_->setSpacing(8);
    pastBox_ = pastRows_->parentWidget();

    connect(remind_, &QPushButton::clicked, this, &SchedulingPanel::remindRequested);
    connect(close_, &QPushButton::clicked, this, &SchedulingPanel::closePollRequested);
}

void SchedulingPanel::setData(const Data& data) {
    // The best times: the first a card of its own, outlined, with its way to the calendar.
    clearLater(bestRows_);
    for (int i = 0; i < data.best.size(); ++i) {
        const bool first = i == 0;
        auto* card = new QWidget(bestBox_);
        card->setObjectName(QStringLiteral("schedulingBest"));
        card->setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
        card->setProperty("first", first);
        card->setAttribute(Qt::WA_StyledBackground, true);

        auto* rows = new QVBoxLayout(card);
        rows->setContentsMargins(12, 12, 12, 12);
        rows->setSpacing(first ? 6 : 4);

        auto* when = plainLabel(data.best[i].when, "schedulingBestWhen", card);
        when->setProperty("first", first);
        rows->addWidget(when);
        rows->addWidget(plainLabel(data.best[i].detail, "schedulingBestDetail", card));

        if (first && !data.createEvent.isEmpty()) {
            // It names the calendar channel, whose name is anyone's text.
            auto* create = new QPushButton(synapsys::ui::literalMnemonic(data.createEvent), card);
            create->setObjectName(QStringLiteral("schedulingCreateEvent"));
            create->setCursor(Qt::PointingHandCursor);
            create->setToolTip(synapsys::ui::plainToolTip(data.createEvent));
            create->setMinimumWidth(0);
            create->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            rows->addSpacing(4);
            rows->addWidget(create, 0, Qt::AlignLeft);
            connect(create, &QPushButton::clicked, this, &SchedulingPanel::createEventRequested);
        }
        bestRows_->addWidget(card);
    }

    noBest_->setVisible(data.hasPoll && data.best.isEmpty());
    bestBox_->setVisible(data.hasPoll);

    // Answered so far, and the rest.
    answeredHeading_->setText(text("label.schedulingAnswered").arg(data.answered).arg(data.couldAnswer));
    notYet_->setText(data.notYet);
    notYet_->setVisible(!data.notYet.isEmpty());
    remind_->setVisible(data.mayRemind && !data.notYet.isEmpty());
    remind_->setEnabled(data.remindEnabled);
    remindNote_->setText(data.remindNote);
    remindNote_->setVisible(data.mayRemind && !data.remindNote.isEmpty() && !data.notYet.isEmpty());
    answeredBox_->setVisible(data.hasPoll);

    setTabVisible(results_, data.hasPoll);

    // Each earlier poll, its title over how it ended.
    clearLater(pastRows_);
    for (const Past& p : data.past) {
        auto* row = new QWidget(pastBox_);
        row->setObjectName(QStringLiteral("sidePanelSection"));
        auto* lines = new QVBoxLayout(row);
        lines->setContentsMargins(0, 0, 0, 0);
        lines->setSpacing(2);
        lines->addWidget(plainLabel(p.title, "sidePanelText", row));
        lines->addWidget(plainLabel(p.detail, "sidePanelMuted", row));
        pastRows_->addWidget(row);
    }
    setTabVisible(earlier_, !data.past.isEmpty());

    close_->setVisible(data.mayClose);
}
