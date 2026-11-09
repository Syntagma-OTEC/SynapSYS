#include "ListItemPanel.h"
#include "src/ui/PlainText.h"
#include "src/ui/Icons.h"
#include "src/ui/components/elements/Lists/ListDialogs.h"
#include "src/model/Lists.h"

#include "src/theme/ThemeColors.h"

#include <QCalendarWidget>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDate>
#include <QFontMetricsF>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <memory>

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

ListItemPanel::ListItemPanel(QWidget* parent) : SidePanel(parent) {
    // Its title over it, the way out beside; what it is, and its fields, a tab each.
    setClosable(true, text("tooltip.listCloseItem"));
    edit_ = addAction(text("button.listEditItem"));

    const int about = addTab(text("tab.listItemAbout"));
    const int details = addTab(text("tab.listItemDetails"));

    // Its words.
    QVBoxLayout* words = addSection(QString(), about);
    body_ = plainLabel(QString(), "sidePanelText", page(about));
    body_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    words->addWidget(body_);

    // Where it came from, when a message: the way back to it.
    source_ = linkButton(QString(), page(about));
    words->addWidget(source_, 0, Qt::AlignLeft);
    connect(source_, &QPushButton::clicked, this, &ListItemPanel::sourceRequested);

    // Its subtasks: how far they are, each ticked where it is, and one more written in.
    QVBoxLayout* checklistColumn = addSection(QString(), about);
    checklist_ = checklistColumn->parentWidget();
    checklistColumn->setSpacing(8);
    auto* heading = new QHBoxLayout;
    heading->setSpacing(10);
    checklistHeading_ = plainLabel(QString(), "sidePanelHeading", checklist_);
    checklistHeading_->setWordWrap(false);
    heading->addWidget(checklistHeading_);
    progress_ = new QProgressBar(checklist_);
    progress_->setObjectName(QStringLiteral("listSubtaskProgress"));
    progress_->setTextVisible(false);
    progress_->setFixedHeight(4);
    heading->addWidget(progress_, 1, Qt::AlignVCenter);
    checklistColumn->addLayout(heading);
    checklistRows_ = new QVBoxLayout;
    checklistRows_->setSpacing(6);
    checklistColumn->addLayout(checklistRows_);
    addSubtask_ = new QLineEdit(checklist_);
    addSubtask_->setObjectName(QStringLiteral("listAddSubtask"));
    addSubtask_->setPlaceholderText(text("placeholder.listAddSubtask"));
    addSubtask_->setMaxLength(synapsys::model::lists::kMaxChecklistChars);
    checklistColumn->addWidget(addSubtask_);

    // What happened to it, and its comments.
    QVBoxLayout* activityColumn = addSection(text("label.listActivity"), about);
    activity_ = activityColumn->parentWidget();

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

    delete_ = linkButton(text("button.listDeleteItem"), page(about));
    delete_->setProperty("danger", true);
    foot(about)->addWidget(delete_, 0, Qt::AlignLeft);

    // Its fields, each changed where it is.
    QWidget* fieldsPage = page(details);
    auto* fields = new QGridLayout;
    fields->setHorizontalSpacing(10);
    fields->setVerticalSpacing(8);
    fields->setColumnMinimumWidth(0, 64);
    fields->setColumnStretch(1, 1);
    auto addField = [&](const char* key, QWidget* field) {
        const int row = fields->rowCount();
        fields->addWidget(plainLabel(text(key), "sidePanelMuted", fieldsPage), row, 0, Qt::AlignVCenter);
        fields->addWidget(field, row, 1);
    };

    status_ = new QComboBox(fieldsPage);
    assignee_ = new QComboBox(fieldsPage);
    due_ = new QPushButton(fieldsPage);
    due_->setObjectName(QStringLiteral("listField"));
    due_->setCursor(Qt::PointingHandCursor);
    label_ = new QComboBox(fieldsPage);
    votes_ = new QPushButton(fieldsPage);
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

    // How it comes back: counted from its due date, said in a line under the fields.
    repeat_ = new QComboBox(fieldsPage);
    repeat_->setObjectName(QStringLiteral("listFieldCombo"));
    repeat_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    repeat_->setMinimumContentsLength(6);
    repeat_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    const QStringList repeats = listRepeatNames();
    for (int i = 0; i < repeats.size(); ++i) repeat_->addItem(repeats[i], i);
    addField("label.listRepeats", repeat_);

    QVBoxLayout* detailsColumn = addSection(QString(), details);
    detailsColumn->addLayout(fields);
    repeatNote_ = plainLabel(QString(), "sidePanelMuted", fieldsPage);
    detailsColumn->addWidget(repeatNote_);

    connect(status_, &QComboBox::activated, this, [this](int i) { emit columnPicked(status_->itemData(i).toString()); });
    connect(assignee_, &QComboBox::activated, this, [this](int i) { emit assigneePicked(assignee_->itemData(i).toULongLong()); });
    connect(label_, &QComboBox::activated, this, [this](int i) { emit labelPicked(label_->itemData(i).toString()); });
    connect(repeat_, &QComboBox::activated, this, [this](int i) { emit repeatPicked(repeat_->itemData(i).toInt()); });
    connect(addSubtask_, &QLineEdit::returnPressed, this, [this] {
        const QString words = addSubtask_->text().simplified();
        if (words.isEmpty()) return;
        addSubtask_->clear();
        emit subtaskAdded(words);
    });
    connect(due_, &QPushButton::clicked, this, &ListItemPanel::pickDue);
    connect(votes_, &QPushButton::clicked, this, [this] { emit voteToggled(!data_.voted); });
    connect(comments_, &QPushButton::clicked, this, &ListItemPanel::commentsRequested);
    connect(edit_, &QPushButton::clicked, this, &ListItemPanel::editRequested);
    connect(delete_, &QPushButton::clicked, this, &ListItemPanel::deleteRequested);
}

void ListItemPanel::setData(const Data& data) {
    data_ = data;
    setTitle(data.title);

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

    {
        const QSignalBlocker hold(repeat_);
        repeat_->setCurrentIndex(std::max(0, repeat_->findData(data.repeat)));
        repeat_->setEnabled(data.mayChange && !data.due.isEmpty());
        repeat_->setToolTip(data.due.isEmpty() ? text("tooltip.listRepeatNeedsDue") : QString());
    }
    repeatNote_->setText(text("label.listRepeatNote").arg(data.nextColumn, data.nextDue));
    repeatNote_->setVisible(data.repeat != 0 && !data.nextDue.isEmpty());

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
    source_->setText(synapsys::ui::literalMnemonic(text("button.listFromMessage").arg(data.source)));
    source_->setVisible(!data.source.isEmpty());

    // Its subtasks, each with a way to remove it for whoever may change the item.
    clearLater(checklistRows_);
    const int done = int(std::count(data.checks.begin(), data.checks.end(), true));
    checklistHeading_->setText(data.checklist.isEmpty() ? text("label.listSubtasks")
                                                        : text("label.listSubtasksCount").arg(done).arg(data.checklist.size()));
    progress_->setRange(0, std::max(1, int(data.checklist.size())));
    progress_->setValue(done);
    progress_->setVisible(!data.checklist.isEmpty());
    for (int i = 0; i < data.checklist.size(); ++i) {
        auto* row = new QWidget(checklist_);
        row->setObjectName(QStringLiteral("listSubtaskRow"));
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(6);

        auto* box = new QCheckBox(synapsys::ui::literalMnemonic(data.checklist[i]), row);
        box->setChecked(i < data.checks.size() && data.checks[i]);
        box->setEnabled(data.mayChange);
        box->setProperty("done", box->isChecked());
        connect(box, &QCheckBox::toggled, this, [this, i](bool on) { emit checkToggled(i, on); });
        line->addWidget(box, 1);

        if (data.mayChange) {
            auto* remove = new QToolButton(row);
            remove->setObjectName(QStringLiteral("listSubtaskRemove"));
            remove->setIcon(synapsys::ui::themedIcon(u"close"));
            remove->setIconSize(QSize(12, 12));
            remove->setFixedSize(22, 22);
            remove->setAutoRaise(true);
            remove->setCursor(Qt::PointingHandCursor);
            remove->setToolTip(text("tooltip.listRemoveSubtask"));
            connect(remove, &QToolButton::clicked, this, [this, i] { emit subtaskRemoved(i); });
            line->addWidget(remove);
        }
        checklistRows_->addWidget(row);
    }

    addSubtask_->setVisible(data.mayChange && !data.loading && data.checklist.size() < synapsys::model::lists::kMaxChecklist);
    checklist_->setVisible(!data.checklist.isEmpty() || addSubtask_->isVisibleTo(checklist_));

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
    // On the heap and shown without waiting: the panel can go (the connection drops) while the menu is open,
    // and a stack menu under it would be deleted by its parent. The choice is applied as the menu hides.
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto* calendar = new QCalendarWidget(menu);
    calendar->setGridVisible(false);

    const QDate current = QDate::fromString(data_.due, Qt::ISODate);
    if (current.isValid()) calendar->setSelectedDate(current);

    auto* holder = new QWidgetAction(menu);
    holder->setDefaultWidget(calendar);
    menu->addAction(holder);

    QAction* none = menu->addAction(text("action.listNoDue"));
    none->setEnabled(!data_.due.isEmpty());

    // Shared with the handlers, which run before the menu is gone.
    auto picked = std::make_shared<QString>();
    auto chosen = std::make_shared<bool>(false);
    connect(calendar, &QCalendarWidget::activated, menu, [menu, picked, chosen](const QDate& d) {
        *picked = d.toString(Qt::ISODate);
        *chosen = true;
        menu->close();
    });
    connect(calendar, &QCalendarWidget::clicked, menu, [menu, picked, chosen](const QDate& d) {
        *picked = d.toString(Qt::ISODate);
        *chosen = true;
        menu->close();
    });
    connect(none, &QAction::triggered, menu, [chosen] { *chosen = true; });

    connect(menu, &QMenu::aboutToHide, this, [this, picked, chosen] {
        if (*chosen && *picked != data_.due) emit duePicked(*picked);
    });
    menu->popup(due_->mapToGlobal(QPoint(0, due_->height())));
}
