#include "ListItemPanel.h"
#include "src/ui/PlainText.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"

#include <QCalendarWidget>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDate>
#include <QFontMetricsF>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>

namespace {
    QString text(const char* key) { return QCoreApplication::translate("ListItemPanel", key); }

    QLabel* plainLabel(const QString& words, const char* objectName, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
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

    /** @brief How many of what happened to an item show before the rest is scrolled to. */
    constexpr int kRecentActivity = 5;

    /**
     * @class RecentScroll
     * @brief As tall as its first few rows at the width it has; the older ones are scrolled to.
     */
    class RecentScroll : public QScrollArea {
    public:
        RecentScroll(int shown, QWidget* parent) : QScrollArea(parent), shown_(shown) {
            setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        }

        QSize sizeHint() const override { return { QScrollArea::sizeHint().width(), shownHeight() }; }
        QSize minimumSizeHint() const override { return { 0, shownHeight() }; }

    protected:
        void resizeEvent(QResizeEvent* event) override {
            QScrollArea::resizeEvent(event);

            // Narrower, the rows wrap onto more lines: as tall as they now are.
            if (event->size().width() != event->oldSize().width()) updateGeometry();
        }

    private:
        int shownHeight() const {
            const QWidget* inner = widget();
            const auto* rows = inner ? inner->layout() : nullptr;
            if (!rows) return 0;

            const int width = std::max(1, viewport()->width());
            int height = 0;
            int counted = 0;
            for (int i = 0; i < rows->count() && counted < shown_; ++i) {
                const QWidget* row = rows->itemAt(i)->widget();
                if (!row || row->isHidden()) continue;

                if (counted > 0) height += rows->spacing();
                height += row->hasHeightForWidth() ? row->heightForWidth(width) : row->sizeHint().height();
                ++counted;
            }
            return height;
        }

        int shown_;
    };

    /**
     * @brief The vote mark, drawn rather than a glyph so it sits on the middle of the digits beside it.
     *
     * As tall as the line, so a button centring it and its text alike puts the
     * triangle where the digits are.
     */
    QIcon voteIcon(const QFont& font, const QColor& colour, qreal dpr, QSize* size) {
        const QFontMetricsF fm(font);
        const qreal markHeight = std::round(fm.capHeight() * 0.9);
        const qreal markWidth = std::round(markHeight * 1.15);
        *size = QSize(int(markWidth), int(std::ceil(fm.height())));

        QPixmap pm(*size * dpr);
        pm.setDevicePixelRatio(dpr);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);

        const qreal middle = fm.ascent() - fm.capHeight() / 2.0;
        QPainterPath mark;
        mark.moveTo(markWidth / 2.0, middle - markHeight / 2.0);
        mark.lineTo(markWidth, middle + markHeight / 2.0);
        mark.lineTo(0, middle + markHeight / 2.0);
        mark.closeSubpath();

        p.setPen(Qt::NoPen);
        p.setBrush(colour);
        p.drawPath(mark);
        p.end();
        return QIcon(pm);
    }

    /** @return A due date as the panel says it: "24 October", with the year when it is not this one. */
    QString dueText(const QString& due) {
        const QDate d = QDate::fromString(due, Qt::ISODate);
        if (!d.isValid()) return text("label.listNoDue");
        const QLocale locale;
        return locale.toString(d, d.year() == QDate::currentDate().year() ? QStringLiteral("d MMMM") : QStringLiteral("d MMMM yyyy"));
    }
}

ListItemPanel::ListItemPanel(QWidget* parent) : QWidget(parent) {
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

    // Its title, and the way out.
    auto* head = new QHBoxLayout;
    head->setSpacing(8);
    title_ = plainLabel(QString(), "listItemTitle", inner);
    auto* close = new QToolButton(inner);
    close->setObjectName(QStringLiteral("listItemClose"));
    close->setText(QStringLiteral("✕"));
    close->setToolTip(text("tooltip.listCloseItem"));
    close->setCursor(Qt::PointingHandCursor);

    head->addWidget(title_, 1, Qt::AlignTop);
    head->addWidget(close, 0, Qt::AlignTop);
    column->addLayout(head);

    // Its fields, each changed where it is.
    auto* fields = new QGridLayout;
    fields->setHorizontalSpacing(10);
    fields->setVerticalSpacing(8);
    fields->setColumnMinimumWidth(0, 64);
    fields->setColumnStretch(1, 1);
    auto addField = [&](const char* key, QWidget* field) {
        const int row = fields->rowCount();
        fields->addWidget(plainLabel(text(key), "sidePanelMuted", inner), row, 0, Qt::AlignVCenter);
        fields->addWidget(field, row, 1);
    };

    status_ = new QComboBox(inner);
    assignee_ = new QComboBox(inner);
    due_ = new QPushButton(inner);
    due_->setObjectName(QStringLiteral("listField"));
    due_->setCursor(Qt::PointingHandCursor);
    label_ = new QComboBox(inner);
    votes_ = new QPushButton(inner);
    votes_->setObjectName(QStringLiteral("listField"));
    votes_->setCursor(Qt::PointingHandCursor);

    // As wide as the panel lets them be, a long name shortened rather than the panel widened.
    for (QComboBox* combo : { status_, assignee_, label_ }) {
        combo->setObjectName(QStringLiteral("listFieldCombo"));
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(6);
        combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    addField("label.listStatus", status_);
    addField("label.listAssignee", assignee_);
    addField("label.listDue", due_);
    addField("label.listLabel", label_);
    addField("label.listVotes", votes_);
    column->addLayout(fields);

    body_ = plainLabel(QString(), "sidePanelText", inner);
    body_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    column->addWidget(body_);

    // Its checklist, ticked where it is.
    checklist_ = new QWidget(inner);
    checklist_->setObjectName(QStringLiteral("sidePanelSection"));
    auto* checklistColumn = new QVBoxLayout(checklist_);
    checklistColumn->setContentsMargins(0, 0, 0, 0);
    checklistColumn->setSpacing(8);
    checklistHeading_ = plainLabel(QString(), "sidePanelHeading", checklist_);
    checklistColumn->addWidget(checklistHeading_);
    checklistRows_ = new QVBoxLayout;
    checklistRows_->setSpacing(6);
    checklistColumn->addLayout(checklistRows_);
    column->addWidget(checklist_);

    // What happened to it, and its comments.
    activity_ = new QWidget(inner);
    activity_->setObjectName(QStringLiteral("sidePanelSection"));
    auto* activityColumn = new QVBoxLayout(activity_);
    activityColumn->setContentsMargins(0, 0, 0, 0);
    activityColumn->setSpacing(6);
    activityColumn->addWidget(plainLabel(text("label.listActivity"), "sidePanelHeading", activity_));

    // The newest few, the older ones scrolled to.
    activityScroll_ = new RecentScroll(kRecentActivity, activity_);
    activityScroll_->setObjectName(QStringLiteral("sidePanelScroll"));
    activityScroll_->setWidgetResizable(true);
    activityScroll_->setFrameShape(QFrame::NoFrame);
    activityScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    activityScroll_->viewport()->setAutoFillBackground(false);

    auto* activityInner = new QWidget(activityScroll_);
    activityInner->setObjectName(QStringLiteral("sidePanelSection"));
    activityRows_ = new QVBoxLayout(activityInner);
    activityRows_->setContentsMargins(0, 0, 0, 0);
    activityRows_->setSpacing(4);
    activityScroll_->setWidget(activityInner);
    activityColumn->addWidget(activityScroll_);

    comments_ = linkButton(QString(), activity_);
    activityColumn->addWidget(comments_, 0, Qt::AlignLeft);
    column->addWidget(activity_);

    column->addStretch(1);
    auto* actions = new QHBoxLayout;
    edit_ = linkButton(text("button.listEditItem"), inner);
    delete_ = linkButton(text("button.listDeleteItem"), inner);
    delete_->setProperty("danger", true);
    actions->addWidget(edit_);
    actions->addStretch(1);
    actions->addWidget(delete_);
    column->addLayout(actions);

    connect(close, &QToolButton::clicked, this, &ListItemPanel::closeRequested);
    connect(status_, &QComboBox::activated, this, [this](int i) { emit columnPicked(status_->itemData(i).toString()); });
    connect(assignee_, &QComboBox::activated, this, [this](int i) { emit assigneePicked(assignee_->itemData(i).toULongLong()); });
    connect(label_, &QComboBox::activated, this, [this](int i) { emit labelPicked(label_->itemData(i).toString()); });
    connect(due_, &QPushButton::clicked, this, &ListItemPanel::pickDue);
    connect(votes_, &QPushButton::clicked, this, [this] { emit voteToggled(!data_.voted); });
    connect(comments_, &QPushButton::clicked, this, &ListItemPanel::commentsRequested);
    connect(edit_, &QPushButton::clicked, this, &ListItemPanel::editRequested);
    connect(delete_, &QPushButton::clicked, this, &ListItemPanel::deleteRequested);
}

void ListItemPanel::setData(const Data& data) {
    data_ = data;
    title_->setText(data.title);

    // The fields, set without their being taken for a change.
    {
        const QSignalBlocker hold(status_);
        status_->clear();
        for (const auto& [id, name] : data.columns) status_->addItem(name, id);
        status_->setCurrentIndex(std::max(0, status_->findData(data.column)));
        status_->setEnabled(data.mayChange);
    }

    {
        const QSignalBlocker hold(assignee_);
        assignee_->clear();
        assignee_->addItem(text("label.listNobody"), QVariant::fromValue<quint64>(0));
        bool listed = false;
        for (const auto& [id, name] : data.members) {
            assignee_->addItem(name, QVariant::fromValue<quint64>(id));
            listed = listed || id == data.assignee;
        }
        if (data.assignee != 0 && !listed) assignee_->addItem(data.assigneeName, QVariant::fromValue<quint64>(data.assignee));
        assignee_->setCurrentIndex(std::max(0, assignee_->findData(QVariant::fromValue<quint64>(data.assignee))));
        assignee_->setEnabled(data.mayChange);
    }

    {
        const QSignalBlocker hold(label_);
        label_->clear();
        label_->addItem(text("label.listNoLabel"), QString());
        for (const auto& [id, name] : data.labels) label_->addItem(name, id);
        label_->setCurrentIndex(std::max(0, label_->findData(data.label)));
        label_->setEnabled(data.mayChange && !data.labels.isEmpty());
    }

    due_->setText(dueText(data.due));
    due_->setEnabled(data.mayChange);

    votes_->setText(data.voted ? text("label.listVotesYou").arg(data.votes) : text("label.listVotesCount").arg(data.votes));
    {
        // In the colour of its words: the accent once this account has voted.
        const auto& theme = synapsys::theme::ThemeColors::instance();
        const QColor colour = theme.color(data.voted ? QStringLiteral("accent") : QStringLiteral("text-primary"));
        QSize size;
        votes_->setIcon(voteIcon(votes_->font(), colour.isValid() ? colour : palette().text().color(), devicePixelRatioF(), &size));
        votes_->setIconSize(size);
    }

    votes_->setProperty("on", data.voted);
    votes_->setEnabled(data.mayVote);

    body_->setText(data.loading ? text("label.listLoading") : data.body);
    body_->setVisible(data.loading || !data.body.isEmpty());

    // Its checklist.
    clearLater(checklistRows_);
    const int done = int(std::count(data.checks.begin(), data.checks.end(), true));
    checklistHeading_->setText(text("label.listChecklistCount").arg(done).arg(data.checklist.size()));
    for (int i = 0; i < data.checklist.size(); ++i) {
        auto* box = new QCheckBox(synapsys::ui::literalMnemonic(data.checklist[i]), checklist_);
        box->setChecked(i < data.checks.size() && data.checks[i]);
        box->setEnabled(data.mayChange);
        connect(box, &QCheckBox::toggled, this, [this, i](bool on) { emit checkToggled(i, on); });
        checklistRows_->addWidget(box);
    }

    checklist_->setVisible(!data.checklist.isEmpty());

    // What happened to it.
    clearLater(activityRows_);
    for (const QString& line : data.activity) activityRows_->addWidget(plainLabel(line, "sidePanelMuted", activityScroll_->widget()));
    activityScroll_->setVisible(!data.activity.isEmpty());
    activityScroll_->verticalScrollBar()->setValue(0);
    activityScroll_->updateGeometry();

    comments_->setText(data.comments > 1 ? text("button.listComments").arg(data.comments)
                       : data.comments == 1 ? text("button.listCommentOne") : text("button.listComment"));
    comments_->setVisible(data.comments > 0 || data.mayComment);

    edit_->setVisible(data.mayChange);
    delete_->setVisible(data.mayChange);
}

void ListItemPanel::pickDue() {
    QMenu menu(this);
    auto* calendar = new QCalendarWidget(&menu);
    calendar->setGridVisible(false);

    const QDate current = QDate::fromString(data_.due, Qt::ISODate);
    if (current.isValid()) calendar->setSelectedDate(current);

    auto* holder = new QWidgetAction(&menu);
    holder->setDefaultWidget(calendar);
    menu.addAction(holder);

    QAction* none = menu.addAction(text("action.listNoDue"));
    none->setEnabled(!data_.due.isEmpty());

    QString picked;
    bool chosen = false;
    connect(calendar, &QCalendarWidget::activated, &menu, [&](const QDate& d) {
        picked = d.toString(Qt::ISODate);
        chosen = true;
        menu.close();
    });
    connect(calendar, &QCalendarWidget::clicked, &menu, [&](const QDate& d) {
        picked = d.toString(Qt::ISODate);
        chosen = true;
        menu.close();
    });
    connect(none, &QAction::triggered, &menu, [&] { chosen = true; });

    menu.exec(due_->mapToGlobal(QPoint(0, due_->height())));
    if (chosen && picked != data_.due) emit duePicked(picked);
}
