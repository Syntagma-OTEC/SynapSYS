#include "ThreadListPopup.h"
#include "src/theme/DisplayPrefs.h"

#include "src/ui/PopupArea.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"
#include "src/utils/DateTimeFormat.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScreen>
#include <QScrollBar>
#include <QSet>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    constexpr int kWidth = 380;
    constexpr int kRowHeight = 52;
    constexpr int kRadius = 10;
    constexpr int kGlyph = 16;
}

/**
 * @class ThreadRowDelegate
 * @brief The glyph, the name and whether it is followed on top; how much was said and when under them.
 */
class ThreadRowDelegate : public QStyledItemDelegate {
public:
    explicit ThreadRowDelegate(ThreadListPopup* popup) : QStyledItemDelegate(popup), popup_(popup) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
        return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(kRowHeight));
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.row();
        if (i < 0 || i >= popup_->threads_.size()) return;

        const ThreadListPopup::Entry& e = popup_->threads_.at(i);
        const auto& colors = synapsys::theme::ThemeColors::instance();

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
        small.setPointSizeF(std::max(7.0, option.font.pointSizeF() - 1.5));
        const QFontMetrics sfm(small);
        const QString following = e.following ? QCoreApplication::translate("ThreadListPopup", "label.threadFollowing") : QString();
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
        const QString under = QCoreApplication::translate("ThreadListPopup", "label.threadSummary")
            .arg(e.messages).arg(DateTimeFormat::instance().messageTimestamp(e.lastActivity.toLocalTime()));
        p->drawText(QRect(x, r.top() + nfm.height() + 2, std::max(0, r.right() - x), sfm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                    sfm.elidedText(under, Qt::ElideRight, std::max(0, r.right() - x)));
        p->restore();
    }

    bool editorEvent(QEvent* event, QAbstractItemModel*, const QStyleOptionViewItem&, const QModelIndex& index) override {
        if (event->type() != QEvent::MouseButtonRelease) return false;

        const auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() != Qt::LeftButton || index.row() < 0 || index.row() >= popup_->threads_.size()) return false;

        const QString id = popup_->threads_.at(index.row()).threadId;
        popup_->hide();
        emit popup_->openRequested(id);
        return true;
    }

private:
    ThreadListPopup* popup_;
};

ThreadListPopup::ThreadListPopup(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("threadListPopup"));
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setFixedWidth(kWidth);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(6, 12, 6, 8);
    column->setSpacing(6);

    auto* head = new QHBoxLayout;
    head->setContentsMargins(10, 0, 10, 0);

    title_ = new QLabel(QCoreApplication::translate("ThreadListPopup", "label.threads"), this);
    QFont bold = title_->font();
    bold.setBold(true);
    title_->setFont(bold);

    start_ = new QPushButton(QCoreApplication::translate("ThreadListPopup", "button.newThread"), this);
    start_->setObjectName(QStringLiteral("threadListNew"));
    start_->setCursor(Qt::PointingHandCursor);
    connect(start_, &QPushButton::clicked, this, [this] { hide(); emit startRequested(); });

    head->addWidget(title_);
    head->addStretch(1);
    head->addWidget(start_, 0, Qt::AlignVCenter);
    column->addLayout(head);

    empty_ = new QWidget(this);
    empty_->setObjectName(QStringLiteral("threadListEmpty"));
    auto* emptyColumn = new QVBoxLayout(empty_);
    emptyColumn->setContentsMargins(10, 10, 10, 12);
    emptyColumn->setSpacing(3);
    emptyTitle_ = new QLabel(empty_);
    emptyTitle_->setWordWrap(true);
    emptyHint_ = new QLabel(empty_);
    emptyHint_->setWordWrap(true);
    emptyColumn->addWidget(emptyTitle_);
    emptyColumn->addWidget(emptyHint_);
    column->addWidget(empty_);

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

    setStyleSheet(QStringLiteral("#threadListPopup QLabel, #threadListEmpty { background: transparent; border: none; }"
                                 "#threadListList { background: transparent; border: none; }"));
    column->addWidget(list_, 1);

    connect(list_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (!more_ || loadingMore_ || value < list_->verticalScrollBar()->maximum() - synapsys::theme::DisplayPrefs::textPx(kRowHeight)) return;
        loadingMore_ = true;
        emit moreWanted();
    });

    setLoading();
}

void ThreadListPopup::setLoading() {
    threads_.clear();
    more_ = false;
    loadingMore_ = false;

    list_->clear();
    list_->hide();

    emptyTitle_->setText(QCoreApplication::translate("ThreadListPopup", "label.threadsLoading"));
    emptyHint_->hide();
    empty_->show();
    adjustSize();
}

void ThreadListPopup::setThreads(const QVector<Entry>& threads, bool more, bool mayStart) {
    threads_.clear();
    list_->clear();
    start_->setVisible(mayStart);
    appendThreads(threads, more);
}

void ThreadListPopup::appendThreads(const QVector<Entry>& threads, bool more) {
    more_ = more;
    loadingMore_ = false;

    // A page asked for by place may repeat one that moved up meanwhile.
    QSet<QString> shown;
    for (const Entry& e : threads_) shown.insert(e.threadId);
    for (const Entry& e : threads) {
        if (e.threadId.isEmpty() || shown.contains(e.threadId)) continue;

        shown.insert(e.threadId);
        threads_.append(e);
        list_->addItem(QString());
    }

    refresh();
}

void ThreadListPopup::refresh() {
    emptyTitle_->setText(QCoreApplication::translate("ThreadListPopup", "label.noThreadsTitle"));
    emptyHint_->setText(QCoreApplication::translate("ThreadListPopup", "label.noThreadsHint"));
    emptyHint_->show();
    empty_->setVisible(threads_.isEmpty());
    list_->setVisible(!threads_.isEmpty());
    list_->setFixedHeight(std::min<int>(int(threads_.size()), 8) * synapsys::theme::DisplayPrefs::textPx(kRowHeight) + 2);
    adjustSize();
}

void ThreadListPopup::popUp(const QRect& anchor) {
    adjustSize();
    QPoint pos(anchor.right() - width(), anchor.bottom() + 6);

    {
        // Inside the window it opens over, and no larger than it.
        const QRect avail = synapsys::ui::popupArea(this, anchor.center());
        synapsys::ui::fitInto(this, avail);
        pos.setX(std::clamp(pos.x(), avail.left(), std::max(avail.left(), avail.right() - width())));
        pos.setY(std::clamp(pos.y(), avail.top(), std::max(avail.top(), avail.bottom() - height())));
    }

    move(pos);
    show();
    raise();
}

void ThreadListPopup::paintEvent(QPaintEvent* event) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const auto& colors = synapsys::theme::ThemeColors::instance();

    QPainterPath card;
    card.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), kRadius, kRadius);
    p.fillPath(card, colors.color(QStringLiteral("bg-panel")));
    p.setPen(QPen(colors.color(QStringLiteral("border"))));
    p.drawPath(card);
    QFrame::paintEvent(event);
}
