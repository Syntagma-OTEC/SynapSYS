#include "ThreadListPanel.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Icons.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"
#include "src/utils/DateTimeFormat.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QSet>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    constexpr int kRowHeight = 52;
    constexpr int kHeadingHeight = 30;
    constexpr int kGlyph = 16;
}

/**
 * @class ThreadRowDelegate
 * @brief The glyph, the name and whether it is followed on top; how much was said and when under them.
 */
class ThreadRowDelegate : public QStyledItemDelegate {
public:
    explicit ThreadRowDelegate(ThreadListPanel* panel) : QStyledItemDelegate(panel), panel_(panel) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const bool heading = index.row() >= 0 && index.row() < panel_->threads_.size() && panel_->threads_.at(index.row()).threadId.isEmpty();
        return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(heading ? kHeadingHeight : kRowHeight));
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.row();
        if (i < 0 || i >= panel_->threads_.size()) return;

        const ThreadListPanel::Entry& e = panel_->threads_.at(i);
        const auto& colors = synapsys::theme::ThemeColors::instance();

        // The archived ones' heading.
        if (e.threadId.isEmpty()) {
            p->save();
            p->setFont(synapsys::theme::textFont(synapsys::theme::Text::Label, option.font));
            p->setPen(colors.color(QStringLiteral("text-muted")));
            p->drawText(option.rect.adjusted(14, 0, -14, -4), Qt::AlignLeft | Qt::AlignBottom,
                        QCoreApplication::translate("ThreadListPanel", "label.threadsArchived").toUpper());
            p->restore();
            return;
        }

        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        if (option.state & QStyle::State_MouseOver) {
            p->setPen(Qt::NoPen);
            p->setBrush(colors.color(QStringLiteral("hover-surface")));
            p->drawRoundedRect(QRectF(option.rect).adjusted(4, 2, -4, -2), 6, 6);
        }

        const QRect r = option.rect.adjusted(14, 8, -14, -8);
        QColor muted = colors.color(QStringLiteral("text-muted"));
        p->drawPixmap(QRect(r.left(), r.top() + 1, kGlyph, kGlyph),
                      ChannelItemDelegate::threadGlyph(kGlyph, muted, p->device() ? p->device()->devicePixelRatioF() : 1.0));
        const int x = r.left() + kGlyph + 8;

        QFont small = option.font;
        small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
        const QFontMetrics sfm(small);
        const QString following = e.following ? QCoreApplication::translate("ThreadListPanel", "label.threadFollowing") : QString();
        const int followingWidth = following.isEmpty() ? 0 : sfm.horizontalAdvance(following) + 8;

        QFont name = option.font;
        name.setBold(true);
        const QFontMetrics nfm(name);
        p->setFont(name);
        p->setPen(colors.color(QStringLiteral("text-bright")));
        p->drawText(QRect(x, r.top(), std::max(0, r.right() - x - followingWidth), nfm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                    nfm.elidedText(e.name, Qt::ElideRight, std::max(0, r.right() - x - followingWidth)));

        p->setFont(small);
        if (!following.isEmpty()) {
            p->setPen(colors.color(QStringLiteral("accent")));
            p->drawText(QRect(r.right() - followingWidth, r.top(), followingWidth, nfm.height()), Qt::AlignRight | Qt::AlignVCenter,
                        following);
        }

        p->setPen(colors.color(QStringLiteral("text-faint")));
        QString under = !e.summary.isEmpty() ? e.summary
            : QCoreApplication::translate("ThreadListPanel", "label.threadSummary")
                  .arg(e.messages).arg(DateTimeFormat::instance().messageTimestamp(e.lastActivity.toLocalTime()));
        if (e.locked && !e.archived)
            under = QCoreApplication::translate("ThreadListPanel", "label.threadLockedSummary").arg(under);
        if (e.isPrivate)
            under = QCoreApplication::translate("ThreadListPanel", "label.threadPrivateSummary").arg(under);
        p->drawText(QRect(x, r.top() + nfm.height() + 2, std::max(0, r.right() - x), sfm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                    sfm.elidedText(under, Qt::ElideRight, std::max(0, r.right() - x)));
        p->restore();
    }

    bool editorEvent(QEvent* event, QAbstractItemModel*, const QStyleOptionViewItem&, const QModelIndex& index) override {
        if (event->type() != QEvent::MouseButtonRelease) return false;

        const auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() != Qt::LeftButton || index.row() < 0 || index.row() >= panel_->threads_.size()) return false;
        if (panel_->threads_.at(index.row()).threadId.isEmpty()) return true;

        emit panel_->openRequested(panel_->threads_.at(index.row()).threadId);
        return true;
    }

private:
    ThreadListPanel* panel_;
};

ThreadListPanel::ThreadListPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("threadListPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(12, 10, 12, 10);
    column->setSpacing(8);

    // Threads, New thread, close.
    auto* head = new QHBoxLayout;
    head->setSpacing(6);

    title_ = new QLabel(QCoreApplication::translate("ThreadListPanel", "label.threads"), this);
    title_->setObjectName(QStringLiteral("panelTitle"));

    close_ = new QToolButton(this);
    close_->setObjectName(QStringLiteral("searchPanelClose"));
    close_->setIcon(synapsys::ui::themedIcon(u"close"));
    close_->setAutoRaise(true);
    close_->setCursor(Qt::PointingHandCursor);
    close_->setToolTip(QCoreApplication::translate("ThreadListPanel", "tooltip.closeThreads"));
    close_->setAccessibleName(close_->toolTip());
    connect(close_, &QToolButton::clicked, this, &ThreadListPanel::closeRequested);

    start_ = new QPushButton(QCoreApplication::translate("ThreadListPanel", "button.newThread"), this);
    start_->setObjectName(QStringLiteral("threadListNew"));
    start_->setCursor(Qt::PointingHandCursor);
    connect(start_, &QPushButton::clicked, this, &ThreadListPanel::startRequested);

    head->addWidget(title_);
    head->addStretch(1);
    head->addWidget(start_, 0, Qt::AlignVCenter);
    head->addWidget(close_);
    column->addLayout(head);

    empty_ = new QWidget(this);
    empty_->setObjectName(QStringLiteral("threadListEmpty"));
    auto* emptyColumn = new QVBoxLayout(empty_);
    emptyColumn->setContentsMargins(16, 24, 16, 24);
    emptyColumn->setSpacing(3);
    emptyTitle_ = new QLabel(empty_);
    emptyTitle_->setWordWrap(true);
    emptyHint_ = new QLabel(empty_);
    emptyHint_->setWordWrap(true);
    // Centred in the panel, as the inbox's words are.
    for (QLabel* l : { emptyTitle_, emptyHint_ }) l->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    emptyColumn->addStretch(1);
    emptyColumn->addWidget(emptyTitle_);
    emptyColumn->addWidget(emptyHint_);
    emptyColumn->addStretch(1);
    column->addWidget(empty_, 1);

    auto restyle = [this] {
        const auto& colors = synapsys::theme::ThemeColors::instance();
        emptyTitle_->setStyleSheet(QStringLiteral("color: %1;").arg(colors.color(QStringLiteral("text-primary")).name()));
        emptyHint_->setStyleSheet(QStringLiteral("color: %1;").arg(colors.color(QStringLiteral("text-muted")).name()));
    };
    restyle();
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, restyle);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("threadListList"));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMouseTracking(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setUniformItemSizes(true);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    // Rows fit the card's width; nothing to scroll across to.
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setCursor(Qt::PointingHandCursor);
    list_->setItemDelegate(new ThreadRowDelegate(this));

    setStyleSheet(QStringLiteral("#threadListPanel QLabel, #threadListEmpty { background: transparent; border: none; }"
                                 "#threadListList { background: transparent; border: none; }"));
    column->addWidget(list_, 1);

    connect(list_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (!more_ || loadingMore_ || value < list_->verticalScrollBar()->maximum() - synapsys::theme::DisplayPrefs::textPx(kRowHeight)) return;
        loadingMore_ = true;
        emit moreWanted();
    });

    setLoading();
}

void ThreadListPanel::setLoading() {
    threads_.clear();
    more_ = false;
    loadingMore_ = false;

    list_->clear();
    list_->hide();

    emptyTitle_->setText(QCoreApplication::translate("ThreadListPanel", "label.threadsLoading"));
    emptyHint_->hide();
    empty_->show();
}

void ThreadListPanel::setHubMode(bool hub) {
    hubMode_ = hub;
    if (hub) start_->hide();
}

void ThreadListPanel::setThreads(const QVector<Entry>& threads, bool more, bool mayStart) {
    threads_.clear();
    list_->clear();
    start_->setVisible(mayStart && !hubMode_);
    appendThreads(threads, more);
}

void ThreadListPanel::appendThreads(const QVector<Entry>& threads, bool more) {
    more_ = more;
    loadingMore_ = false;

    // A page asked for by place may repeat one that moved up meanwhile.
    QSet<QString> shown;
    QVector<Entry> active, archived;
    for (const Entry& e : std::as_const(threads_)) {
        if (e.threadId.isEmpty()) continue;
        shown.insert(e.threadId);
        (e.archived ? archived : active).append(e);
    }
    for (const Entry& e : threads) {
        if (e.threadId.isEmpty() || shown.contains(e.threadId)) continue;
        shown.insert(e.threadId);
        (e.archived ? archived : active).append(e);
    }

    // The others first, as they came; the archived ones after their heading, an empty id.
    threads_ = active;
    if (!archived.isEmpty()) {
        threads_.append(Entry{});
        threads_ += archived;
    }
    const int scrolled = list_->verticalScrollBar()->value();
    list_->clear();
    for (int i = 0; i < threads_.size(); ++i) list_->addItem(QString());
    list_->verticalScrollBar()->setValue(scrolled);

    refresh();
}

void ThreadListPanel::refresh() {
    emptyTitle_->setText(QCoreApplication::translate("ThreadListPanel", "label.noThreadsTitle"));
    emptyHint_->setText(QCoreApplication::translate("ThreadListPanel", hubMode_ ? "label.hubNoThreadsHint" : "label.noThreadsHint"));
    emptyHint_->show();
    empty_->setVisible(threads_.isEmpty());
    list_->setVisible(!threads_.isEmpty());
}
