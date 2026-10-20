#include "SchedulingPanel.h"
#include "src/ui/PlainText.h"

#include "src/theme/WallpaperSurface.h"

#include <QCoreApplication>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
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

SchedulingPanel::SchedulingPanel(QWidget* parent) : QWidget(parent) {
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

    // The best times, the first one to make an event of.
    bestBox_ = new QWidget(inner);
    bestBox_->setObjectName(QStringLiteral("sidePanelSection"));
    auto* bestColumn = new QVBoxLayout(bestBox_);
    bestColumn->setContentsMargins(0, 0, 0, 0);
    bestColumn->setSpacing(8);
    bestColumn->addWidget(plainLabel(text("label.schedulingBestHeading"), "sidePanelHeading", bestBox_));
    bestRows_ = new QVBoxLayout;
    bestRows_->setSpacing(8);
    bestColumn->addLayout(bestRows_);
    noBest_ = plainLabel(text("label.schedulingNoBest"), "sidePanelMuted", bestBox_);
    bestColumn->addWidget(noBest_);
    column->addWidget(bestBox_);

    // Who has answered, and who has not.
    answeredBox_ = new QWidget(inner);
    answeredBox_->setObjectName(QStringLiteral("sidePanelSection"));
    auto* answeredColumn = new QVBoxLayout(answeredBox_);
    answeredColumn->setContentsMargins(0, 0, 0, 0);
    answeredColumn->setSpacing(6);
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
    column->addWidget(answeredBox_);

    // Polls before this one.
    pastBox_ = new QWidget(inner);
    pastBox_->setObjectName(QStringLiteral("sidePanelSection"));
    auto* pastColumn = new QVBoxLayout(pastBox_);
    pastColumn->setContentsMargins(0, 0, 0, 0);
    pastColumn->setSpacing(6);
    pastColumn->addWidget(plainLabel(text("label.schedulingPastHeading"), "sidePanelHeading", pastBox_));
    pastRows_ = new QVBoxLayout;
    pastRows_->setSpacing(8);
    pastColumn->addLayout(pastRows_);
    column->addWidget(pastBox_);

    column->addStretch(1);

    close_ = new QPushButton(text("button.schedulingClose"), inner);
    close_->setObjectName(QStringLiteral("sidePanelLink"));
    close_->setProperty("danger", true);
    close_->setCursor(Qt::PointingHandCursor);
    column->addWidget(close_, 0, Qt::AlignLeft);

    connect(remind_, &QPushButton::clicked, this, &SchedulingPanel::remindRequested);
    connect(close_, &QPushButton::clicked, this, &SchedulingPanel::closeRequested);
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

    clearLater(pastRows_);
    for (const Past& p : data.past) {
        pastRows_->addWidget(plainLabel(p.title, "sidePanelText", pastBox_));
        pastRows_->addWidget(plainLabel(p.detail, "sidePanelMuted", pastBox_));
    }
    pastBox_->setVisible(!data.past.isEmpty());

    close_->setVisible(data.mayClose);
}
