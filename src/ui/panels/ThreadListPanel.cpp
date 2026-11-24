#include "ThreadListPanel.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/sidebar/ChannelItemDelegate.h"
#include "src/prefs/DateTimeFormat.h"

#include <QCoreApplication>
#include <QLabel>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QSet>
#include <QStyledItemDelegate>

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
        const bool heading = index.row() >= 0 && index.row() < panel_->threads().size() && panel_->threads().at(index.row()).threadId.isEmpty();
        return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(heading ? kHeadingHeight : kRowHeight));
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.row();
        if (i < 0 || i >= panel_->threads().size()) return;

        const ThreadListPanel::Entry& e = panel_->threads().at(i);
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
        if (me->button() != Qt::LeftButton || index.row() < 0 || index.row() >= panel_->threads().size()) return false;
        if (panel_->threads().at(index.row()).threadId.isEmpty()) return true;

        emit panel_->openRequested(panel_->threads().at(index.row()).threadId);
        return true;
    }

private:
    ThreadListPanel* panel_;
};

ThreadListPanel::ThreadListPanel(QWidget* parent)
    : PagedListPanel(QStringLiteral("threadListPanel"), QCoreApplication::translate("ThreadListPanel", "label.threads"),
                     QCoreApplication::translate("ThreadListPanel", "tooltip.closeThreads"), parent) {
    start_ = new QPushButton(QCoreApplication::translate("ThreadListPanel", "button.newThread"), this);
    start_->setObjectName(QStringLiteral("threadListNew"));
    start_->setCursor(Qt::PointingHandCursor);
    connect(start_, &QPushButton::clicked, this, &ThreadListPanel::startRequested);
    addHeaderWidget(start_);

    model_ = new synapsys::ui::RowsModel<Entry>(this);
    list()->setModel(model_);
    list()->setUniformItemSizes(true);
    list()->setCursor(Qt::PointingHandCursor);
    list()->setItemDelegate(new ThreadRowDelegate(this));
    setRowStep(synapsys::theme::DisplayPrefs::textPx(kRowHeight));

    setLoading();
}

void ThreadListPanel::setLoading() {
    model_->set({});
    setMore(false);
    showEmpty(QCoreApplication::translate("ThreadListPanel", "label.threadsLoading"));
}

void ThreadListPanel::setThreads(const QVector<Entry>& threads, bool more, bool mayStart) {
    model_->set({});
    start_->setVisible(mayStart);
    appendThreads(threads, more);
}

void ThreadListPanel::appendThreads(const QVector<Entry>& threads, bool more) {
    setMore(more);

    // A page asked for by place may repeat one that moved up meanwhile.
    QSet<QString> shown;
    QVector<Entry> active, archived;
    for (const QVector<Entry>* from : { &model_->rows(), &threads })
        for (const Entry& e : *from) {
            if (e.threadId.isEmpty() || shown.contains(e.threadId)) continue;
            shown.insert(e.threadId);
            (e.archived ? archived : active).append(e);
        }

    // The others first, as they came; the archived ones after their heading, an empty id.
    if (!archived.isEmpty()) active.append(Entry{});
    active += archived;
    const int scrolled = list()->verticalScrollBar()->value();
    model_->set(active);
    list()->verticalScrollBar()->setValue(scrolled);

    refresh();
}

void ThreadListPanel::refresh() {
    if (!threads().isEmpty()) showRows();
    else showEmpty(QCoreApplication::translate("ThreadListPanel", "label.noThreadsTitle"),
                   QCoreApplication::translate("ThreadListPanel", emptyHintKey_));
}
