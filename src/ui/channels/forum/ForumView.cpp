#include "ForumView.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/PlainText.h"
#include "src/prefs/DateTimeFormat.h"

#include <QAbstractListModel>
#include <QAction>
#include <QButtonGroup>
#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QSvgRenderer>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace forum = synapsys::model::forum;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("ForumView", key); }

    constexpr int kRowHeight = 104;   // a post's card, and the gap under it
    constexpr int kGap = 10;
    constexpr int kPadX = 14;
    constexpr int kPadY = 12;
    constexpr int kRightColumn = 120;
    constexpr int kChipHeight = 20;

    enum Role { RowRole = Qt::UserRole + 1 };

    /** @return An icon, in the theme's colour for @p role. */
    QPixmap tinted(const QString& svg, int edge, const QColor& colour, qreal ratio) {
        QPixmap pm(QSize(edge, edge) * ratio);
        pm.fill(Qt::transparent);
        {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing, true);
            QSvgRenderer(svg).render(&p, QRectF(0, 0, pm.width(), pm.height()));
            p.setCompositionMode(QPainter::CompositionMode_SourceIn);
            p.fillRect(pm.rect(), colour);
        }
        pm.setDevicePixelRatio(ratio);
        return pm;
    }

    /** @return When something last happened, as the list says it: a while ago, or the day. */
    QString lastActivityText(const QDateTime& when) {
        if (!when.isValid()) return {};

        const QDateTime now = QDateTime::currentDateTimeUtc();
        const qint64 seconds = std::max<qint64>(0, when.secsTo(now));

        if (seconds < 60) return text("label.justNow");
        if (seconds < 3600) return text("label.minutesAgo").arg(seconds / 60);

        const QDate today = now.toLocalTime().date();
        const QDate day = when.toLocalTime().date();

        if (day == today) return text("label.hoursAgo").arg(seconds / 3600);
        if (day == today.addDays(-1)) return text("label.yesterday");
        if (day.daysTo(today) < 7) return text("label.daysAgo").arg(day.daysTo(today));
        return DateTimeFormat::instance().formatDate(day);
    }
}

/**
 * @class ForumListModel
 * @brief The posts a forum's list shows, a row each.
 */
class ForumListModel : public QAbstractListModel {
public:
    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex& parent = QModelIndex()) const override { return parent.isValid() ? 0 : rows_.size(); }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || index.row() >= rows_.size()) return {};

        if (role == RowRole) return index.row();
        if (role == Qt::AccessibleTextRole || role == Qt::DisplayRole) return rows_[index.row()].title;
        return {};
    }

    const ForumView::Row& row(int at) const { return rows_[at]; }

    /** @brief See ForumView::setAnswers(). */
    bool answers = false;

    void set(const QVector<ForumView::Row>& rows) {
        beginResetModel();
        rows_ = rows;
        endResetModel();
    }

    void replace(const ForumView::Row& row) {
        for (int i = 0; i < rows_.size(); ++i) {
            if (rows_[i].id != row.id) continue;

            rows_[i] = row;
            emit dataChanged(index(i), index(i));
            return;
        }
    }

    void append(const QVector<ForumView::Row>& rows) {
        // A page that overlaps the last, as posts move while it is read: each once.
        QVector<ForumView::Row> fresh;
        for (const ForumView::Row& r : rows) {
            const bool known = std::any_of(rows_.cbegin(), rows_.cend(), [&](const ForumView::Row& o) { return o.id == r.id; });
            if (!known) fresh.append(r);
        }

        if (fresh.isEmpty()) return;

        beginInsertRows(QModelIndex(), rows_.size(), rows_.size() + fresh.size() - 1);
        rows_ += fresh;
        endInsertRows();
    }

private:
    QVector<ForumView::Row> rows_;
};

/**
 * @class ForumRowDelegate
 * @brief Draws a post's row as a card: title, excerpt, tags and author; replies and when on the right.
 */
class ForumRowDelegate : public QStyledItemDelegate {
public:
    ForumRowDelegate(ForumListModel* model, QObject* parent) : QStyledItemDelegate(parent), model_(model) {}

    // No width of its own: a row is as wide as the list, which a width kept from a wider window would outgrow.
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override {
        return QSize(0, synapsys::theme::DisplayPrefs::textPx(kRowHeight));
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const ForumView::Row& row = model_->row(index.data(RowRole).toInt());
        const auto& colors = synapsys::theme::ThemeColors::instance();
        const bool over = option.state & QStyle::State_MouseOver;

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);

        const QRect card = option.rect.adjusted(0, 0, -1, -kGap);
        QPainterPath path;
        path.addRoundedRect(QRectF(card).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
        painter->fillPath(path, colors.surface(QStringLiteral("bg-elevated")));

        QColor edge = colors.color(over ? QStringLiteral("border-hover") : QStringLiteral("border"));
        if (row.pinned) {
            edge = colors.color(QStringLiteral("accent"));
            edge.setAlpha(over ? 200 : 120);
        }

        painter->setPen(QPen(edge, 1));
        painter->drawPath(path);

        const QFont base = option.font;
        QFont titleFont = base;
        titleFont.setBold(true);
        titleFont = synapsys::theme::textFont(synapsys::theme::Text::Heading, titleFont);

        QFont small = base;
        small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);

        QFont chipFont = base;
        chipFont = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, chipFont);

        const QFontMetrics tm(titleFont), bm(base), sm(small), cm(chipFont);

        // A question: how many answers, in a box that turns green once one is accepted.
        int boxRight = card.left();
        if (model_->answers) {
            constexpr int kBoxW = 58, kBoxH = 52;
            const QRect box(card.left() + kPadX, card.center().y() - kBoxH / 2, kBoxW, kBoxH);
            const QColor green = colors.color(QStringLiteral("status-online"));
            QColor fill = row.solved ? green : colors.surface(QStringLiteral("bg-panel"));
            if (row.solved) fill.setAlpha(40);
            painter->setPen(QPen(row.solved ? green : colors.color(QStringLiteral("border")), 1));
            painter->setBrush(fill);
            painter->drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);

            QFont number = base;
            number.setBold(true);
            number = synapsys::theme::textFont(synapsys::theme::Text::Heading, number);
            const QFontMetrics nm(number);
            const QString word = row.replies == 1 ? text("label.answerWord") : text("label.answersWord");
            const int stack = nm.height() + QFontMetrics(chipFont).height();
            const int top = box.center().y() - stack / 2;
            painter->setFont(number);
            painter->setPen(row.solved ? green : colors.color(QStringLiteral("text-bright")));
            painter->drawText(QRect(box.left(), top, box.width(), nm.height()), Qt::AlignCenter, QString::number(row.replies));
            painter->setFont(chipFont);
            painter->setPen(row.solved ? green : colors.color(QStringLiteral("text-muted")));
            painter->drawText(QRect(box.left(), top + nm.height(), box.width(), QFontMetrics(chipFont).height()), Qt::AlignCenter,
                              QFontMetrics(chipFont).elidedText(word, Qt::ElideRight, box.width() - 4));
            boxRight = box.right() + 14 - kPadX;
        }

        const int left = boxRight + kPadX;
        const int right = card.right() - kPadX - kRightColumn - 8;
        int y = card.top() + kPadY;

        // The title, with a pin before a pinned post and SOLVED after a solved one.
        int x = left;
        const int titleHeight = tm.height();
        if (row.pinned) {
            constexpr int kPin = 14;
            painter->drawPixmap(QRect(x, y + (titleHeight - kPin) / 2, kPin, kPin),
                                tinted(QStringLiteral(":/icons/assets/icons/pin.svg"), kPin, colors.color(QStringLiteral("accent")),
                                       painter->device() ? painter->device()->devicePixelRatioF() : 1.0));
            x += kPin + 8;
        }

        QFont badgeFont = chipFont;
        badgeFont.setBold(true);

        // After the title, how it stands: solved or answered, locked, a duplicate.
        QVector<QPair<QString, QColor>> badges;
        if (row.solved)
            badges.append({ model_->answers ? text("label.answered") : text("label.solved"), colors.color(QStringLiteral("status-online")) });
        if (row.locked && !row.duplicate) badges.append({ text("label.locked"), colors.color(QStringLiteral("text-muted")) });
        if (row.duplicate) badges.append({ text("label.duplicate"), colors.color(QStringLiteral("status-idle")) });
        int badgesWidth = 0;
        for (const auto& b : std::as_const(badges)) badgesWidth += QFontMetrics(badgeFont).horizontalAdvance(b.first) + 14 + 8;

        const int titleRoom = std::max(0, right - x - badgesWidth);
        const QString title = tm.elidedText(row.title, Qt::ElideRight, titleRoom);

        painter->setFont(titleFont);
        painter->setPen(colors.color(QStringLiteral("text-bright")));
        painter->drawText(QRect(x, y, titleRoom, titleHeight), Qt::AlignLeft | Qt::AlignVCenter, title);

        int bx = x + tm.horizontalAdvance(title) + 8;
        for (const auto& [words, tone] : std::as_const(badges)) {
            const QRect badge(bx, y + (titleHeight - 18) / 2, QFontMetrics(badgeFont).horizontalAdvance(words) + 14, 18);
            QColor fill = tone;
            fill.setAlpha(40);

            painter->setPen(Qt::NoPen);
            painter->setBrush(fill);
            painter->drawRoundedRect(badge, 4, 4);

            painter->setFont(badgeFont);
            painter->setPen(tone);
            painter->drawText(badge, Qt::AlignCenter, words);
            bx = badge.right() + 9;
        }
        y += titleHeight + 6;

        // The start of what it says.
        painter->setFont(base);
        painter->setPen(colors.color(QStringLiteral("text-muted")));
        painter->drawText(QRect(left, y, std::max(0, right - left), bm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                          bm.elidedText(row.excerpt, Qt::ElideRight, std::max(0, right - left)));
        y += bm.height() + 7;

        // Its tags, and who wrote it.
        x = left;
        painter->setFont(chipFont);
        for (const QString& name : row.tags) {
            const int w = cm.horizontalAdvance(name) + 16;
            if (x + w > right) break;
            const QRect chip(x, y, w, kChipHeight);
            painter->setPen(QPen(colors.color(QStringLiteral("border")), 1));
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(QRectF(chip).adjusted(0.5, 0.5, -0.5, -0.5), kChipHeight / 2.0, kChipHeight / 2.0);
            painter->setPen(colors.color(QStringLiteral("text-muted")));
            painter->drawText(chip, Qt::AlignCenter, name);
            x = chip.right() + 7;
        }

        painter->setFont(small);
        painter->setPen(colors.color(QStringLiteral("text-muted")));
        const QString author = (row.tags.isEmpty() ? QString() : QStringLiteral("· ")) + row.author;
        painter->drawText(QRect(x, y, std::max(0, right - x), kChipHeight), Qt::AlignLeft | Qt::AlignVCenter,
                          sm.elidedText(author, Qt::ElideRight, std::max(0, right - x)));

        // On the right: how many replies, and when it was last active.
        const QRect column(card.right() - kPadX - kRightColumn, card.top() + kPadY, kRightColumn, card.height() - 2 * kPadY);
        QFont count = base;
        count.setBold(true);

        // A question says its answers in its box.
        const QString replies = model_->answers ? QString()
                              : row.pinned && row.replies == 0 ? QStringLiteral("—")
                              : row.replies == 0 ? text("label.noReplies")
                              : row.replies == 1 ? text("label.oneReply") : text("label.replies").arg(row.replies);

        painter->setFont(count);
        painter->setPen(colors.color(QStringLiteral("text-primary")));
        painter->drawText(QRect(column.left(), column.center().y() - bm.height() - 1, column.width(), bm.height()),
                          Qt::AlignRight | Qt::AlignVCenter, replies);

        painter->setFont(small);
        painter->setPen(colors.color(QStringLiteral("text-muted")));
        const QString when = row.pinned ? text("label.pinned") : lastActivityText(row.lastActivity);
        painter->drawText(QRect(column.left(), column.center().y() + 3, column.width(), sm.height()),
                          Qt::AlignRight | Qt::AlignVCenter, when);

        painter->restore();
    }

private:
    ForumListModel* model_;
};

ForumView::ForumView(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("forumView"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(16, 14, 10, 0);
    column->setSpacing(10);

    // Search, the tags, the order: one line, wrapping the tags when narrow.
    auto* tools = new QHBoxLayout;
    tools->setSpacing(8);

    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("forumSearch"));
    search_->setClearButtonEnabled(true);
    search_->setMaxLength(200);
    search_->setMinimumWidth(180);
    search_->addAction(QIcon(tinted(QStringLiteral(":/icons/assets/icons/search.svg"), 15,
                                    synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")),
                                    devicePixelRatioF())), QLineEdit::LeadingPosition);

    tools->addWidget(search_, 1);

    tagRow_ = new QWidget(this);
    tagRow_->setObjectName(QStringLiteral("forumTags"));
    tagLayout_ = new QHBoxLayout(tagRow_);
    tagLayout_->setContentsMargins(0, 0, 0, 0);
    tagLayout_->setSpacing(6);

    tagGroup_ = new QButtonGroup(this);
    tagGroup_->setExclusive(true);

    tools->addWidget(tagRow_);

    sortButton_ = new QToolButton(this);
    sortButton_->setObjectName(QStringLiteral("forumSort"));
    sortButton_->setPopupMode(QToolButton::InstantPopup);
    sortButton_->setCursor(Qt::PointingHandCursor);

    auto* sortMenu = new QMenu(sortButton_);
    for (const forum::Sort s : { forum::Sort::Activity, forum::Sort::Newest, forum::Sort::Unanswered }) {
        QAction* a = sortMenu->addAction(QString());
        a->setData(static_cast<int>(s));

        connect(a, &QAction::triggered, this, [this, s] {
            if (sort_ == s) return;

            sort_ = s;
            showSortText();
            emit filtersChanged();
        });
    }

    sortButton_->setMenu(sortMenu);
    tools->addWidget(sortButton_);
    column->addLayout(tools);

    // The posts, or a word on why there are none.
    body_ = new QStackedWidget(this);
    model_ = new ForumListModel(this);

    list_ = new QListView(body_);
    list_->setObjectName(QStringLiteral("forumList"));
    list_->setModel(model_);
    list_->setItemDelegate(new ForumRowDelegate(model_, list_));
    list_->setUniformItemSizes(true);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->verticalScrollBar()->setSingleStep(24);
    list_->setSelectionMode(QAbstractItemView::NoSelection);
    list_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list_->setMouseTracking(true);
    list_->viewport()->setAttribute(Qt::WA_Hover, true);
    list_->viewport()->setCursor(Qt::PointingHandCursor);
    list_->setFrameShape(QFrame::NoFrame);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);

    connect(list_, &QListView::clicked, this, [this](const QModelIndex& index) {
        if (index.isValid()) emit postActivated(model_->row(index.row()).id);
    });

    connect(list_, &QListView::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QModelIndex index = list_->indexAt(pos);
        if (index.isValid()) emit postMenuRequested(model_->row(index.row()).id, list_->viewport()->mapToGlobal(pos));
    });

    connect(list_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (!more_ || askedMore_ || value < list_->verticalScrollBar()->maximum() - synapsys::theme::DisplayPrefs::textPx(kRowHeight) * 2) return;
        askedMore_ = true;
        emit moreWanted();
    });

    note_ = new QLabel(body_);
    note_->setObjectName(QStringLiteral("forumNote"));
    note_->setAlignment(Qt::AlignCenter);
    note_->setWordWrap(true);
    note_->setTextFormat(Qt::PlainText);

    body_->addWidget(list_);
    body_->addWidget(note_);
    column->addWidget(body_, 1);

    // Typed words searched for once the typing stops.
    typing_ = new QTimer(this);
    typing_->setSingleShot(true);
    typing_->setInterval(350);

    connect(typing_, &QTimer::timeout, this, &ForumView::filtersChanged);
    connect(search_, &QLineEdit::textChanged, typing_, qOverload<>(&QTimer::start));

    retranslate();
    setTags({});
}

void ForumView::setTags(const QVector<QPair<QString, QString>>& tags) {
    tags_ = tags;
    for (QAbstractButton* b : tagGroup_->buttons()) {
        tagGroup_->removeButton(b);
        b->deleteLater();
    }

    // "All", then each; the one chosen stays, if it is still one of them.
    const bool stillThere = std::any_of(tags.cbegin(), tags.cend(), [this](const auto& t) { return t.first == tag_; });
    if (!stillThere) tag_.clear();

    auto chip = [this](const QString& id, const QString& name) {
        auto* b = new QPushButton(name, tagRow_);
        b->setObjectName(QStringLiteral("forumTag"));
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setChecked(id == tag_);
        tagGroup_->addButton(b);
        tagLayout_->addWidget(b);

        connect(b, &QPushButton::clicked, this, [this, id] {
            if (tag_ == id) return;

            tag_ = id;
            emit filtersChanged();
        });
    };

    chip(QString(), text("button.allTags"));
    // A tag's name is a moderator's text: every '&' in it shown, none a shortcut.
    for (const auto& t : tags) chip(t.first, synapsys::ui::literalMnemonic(t.second));
    tagRow_->setVisible(!tags.isEmpty());
}

QString ForumView::query() const {
    return search_->text().simplified();
}

void ForumView::resetFilters() {
    const QSignalBlocker hold(search_);
    search_->clear();
    typing_->stop();
    tag_.clear();
    for (QAbstractButton* b : tagGroup_->buttons()) b->setChecked(tagGroup_->buttons().indexOf(b) == 0);

    sort_ = forum::Sort::Activity;
    showSortText();
}

void ForumView::setAnswers(bool on) {
    if (on == model_->answers) return;
    model_->answers = on;
    list_->viewport()->update();
}

void ForumView::setRows(const QVector<Row>& rows, bool more) {
    model_->set(rows);
    more_ = more;
    askedMore_ = false;
    list_->scrollToTop();

    if (rows.isEmpty()) {
        const bool filtered = !query().isEmpty() || !tag_.isEmpty() || sort_ == forum::Sort::Unanswered;
        setProblem(filtered ? text("label.nothingMatches") : text("label.noPostsYet"));
        return;
    }

    body_->setCurrentWidget(list_);
}

void ForumView::appendRows(const QVector<Row>& rows, bool more) {
    model_->append(rows);
    more_ = more;
    askedMore_ = false;
}

void ForumView::updateRow(const Row& row) {
    model_->replace(row);
}

void ForumView::setLoading() {
    if (model_->rowCount() > 0) return;

    note_->setText(text("label.loadingPosts"));
    body_->setCurrentWidget(note_);
}

void ForumView::setProblem(const QString& words) {
    note_->setText(words);
    body_->setCurrentWidget(note_);
}

int ForumView::shownCount() const {
    return model_->rowCount();
}

QString ForumView::postAt(const QPoint& viewportPos) const {
    const QModelIndex index = list_->indexAt(viewportPos);
    return index.isValid() ? model_->row(index.row()).id : QString();
}

void ForumView::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QFrame::changeEvent(event);
}

void ForumView::retranslate() {
    search_->setPlaceholderText(text("placeholder.searchPosts"));
    search_->setAccessibleName(text("placeholder.searchPosts"));

    const char* names[] = { "menu.sortActivity", "menu.sortNewest", "menu.sortUnanswered" };
    const QList<QAction*> actions = sortButton_->menu()->actions();
    for (int i = 0; i < actions.size() && i < 3; ++i) actions[i]->setText(text(names[i]));

    if (!tagGroup_->buttons().isEmpty()) tagGroup_->buttons().first()->setText(text("button.allTags"));
    showSortText();
}

void ForumView::showSortText() {
    const char* key = sort_ == forum::Sort::Newest     ? "menu.sortNewest"
                    : sort_ == forum::Sort::Unanswered ? "menu.sortUnanswered" : "menu.sortActivity";
    sortButton_->setText(text("button.sortBy").arg(text(key)) + QStringLiteral(" ▾"));
}
