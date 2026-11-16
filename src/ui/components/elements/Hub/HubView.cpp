/**
 * @file HubView.cpp
 * @brief Implementation of HubView.h.
 * @author SashexSRB
 */

#include "HubView.h"

#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/ui/components/elements/Voice/RoomSharePanel.h"
#include "src/ui/components/elements/Voice/StreamPanel.h"
#include "src/ui/components/elements/Voice/VoiceRoomsPanel.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/views/UiMessageView.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/DateTimeFormat.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QProgressBar>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    QString wordsOf(const char* key) { return QCoreApplication::translate("HubView", key); }

    QLabel* words(const char* name, QWidget* parent, bool wrap = true) {
        auto* l = synapsys::ui::plainLabel(new QLabel(parent));
        l->setObjectName(QLatin1String(name));
        l->setWordWrap(wrap);
        if (wrap) l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        return l;
    }
}

HubView::HubView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("hubView"));

    // The banner, the posts and the composer as cards, 8 px apart like the rest of the middle.
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);

    // While the host is away (board HubOffline): 10 px 14 px in, the cloud 18 px, the words, "since HH:mm".
    banner_ = new QFrame(this);
    banner_->setObjectName(QStringLiteral("hubOfflineBanner"));
    banner_->setAttribute(Qt::WA_StyledBackground, true);
    banner_->setAccessibleName(QStringLiteral("status"));
    auto* b = new QHBoxLayout(banner_);
    b->setContentsMargins(14, 10, 14, 10);
    b->setSpacing(10);
    bannerIcon_ = new QLabel(banner_);
    bannerIcon_->setFixedSize(18, 18);
    auto* bannerWords = new QVBoxLayout;
    bannerWords->setContentsMargins(0, 0, 0, 0);
    bannerWords->setSpacing(2);
    bannerTitle_ = words("hubOfflineTitle", banner_);
    bannerLine_ = words("hubOfflineLine", banner_);
    bannerWords->addWidget(bannerTitle_);
    bannerWords->addWidget(bannerLine_);
    bannerSince_ = words("hubOfflineSince", banner_, false);
    b->addWidget(bannerIcon_, 0, Qt::AlignVCenter);
    b->addLayout(bannerWords, 1);
    b->addWidget(bannerSince_, 0, Qt::AlignVCenter);
    banner_->hide();
    v->addWidget(banner_);

    // A move (17g-6d), as the offline banner: the triquetra, the words, the bar while it copies; once moved, a notice the
    // cross closes. Both name the hub's name and servers' names: plain text only.
    move_ = new QFrame(this);
    move_->setObjectName(QStringLiteral("hubMoveBanner"));
    move_->setAttribute(Qt::WA_StyledBackground, true);
    move_->setAccessibleName(QStringLiteral("status"));
    auto* m = new QHBoxLayout(move_);
    m->setContentsMargins(14, 10, 10, 10);
    m->setSpacing(10);
    moveIcon_ = new QLabel(move_);
    moveIcon_->setFixedSize(18, 18);
    auto* moveWords = new QVBoxLayout;
    moveWords->setContentsMargins(0, 0, 0, 0);
    moveWords->setSpacing(4);
    moveTitle_ = words("hubMoveTitle", move_);
    moveLine_ = words("hubMoveLine", move_);
    moveBar_ = new QProgressBar(move_);
    moveBar_->setObjectName(QStringLiteral("hubMoveProgress"));
    moveBar_->setTextVisible(false);
    moveBar_->setFixedHeight(4);
    moveBar_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    moveWords->addWidget(moveTitle_);
    moveWords->addWidget(moveLine_);
    moveWords->addWidget(moveBar_);
    moveClose_ = new QPushButton(move_);
    moveClose_->setObjectName(QStringLiteral("hubMoveClose"));
    moveClose_->setFixedSize(32, 32);
    moveClose_->setIconSize(QSize(16, 16));
    moveClose_->setCursor(Qt::PointingHandCursor);
    moveClose_->setToolTip(wordsOf("button.hubMoveNoticeClose"));
    moveClose_->setAccessibleName(moveClose_->toolTip());
    connect(moveClose_, &QPushButton::clicked, this, [this] {
        hideMoveBanner();
        emit movedNoticeClosed();
    });
    m->addWidget(moveIcon_, 0, Qt::AlignTop);
    m->addLayout(moveWords, 1);
    m->addWidget(moveClose_, 0, Qt::AlignVCenter);
    move_->hide();
    v->addWidget(move_);

    // The posts' card: the empty history over the list while the host cannot be asked.
    posts_ = new QFrame(this);
    posts_->setObjectName(QStringLiteral("hubPosts"));
    posts_->setAttribute(Qt::WA_StyledBackground, true);
    posts_->setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    auto* p = new QVBoxLayout(posts_);
    p->setContentsMargins(0, 0, 0, 0);
    p->setSpacing(0);

    empty_ = new QWidget(posts_);
    empty_->setObjectName(QStringLiteral("hubEmpty"));
    auto* e = new QVBoxLayout(empty_);
    e->setContentsMargins(16, 16, 16, 16);
    e->setSpacing(8);
    e->addStretch(1);
    emptyIcon_ = new QLabel(empty_);
    emptyIcon_->setFixedSize(28, 28);
    emptyTitle_ = words("hubEmptyTitle", empty_, false);
    emptyTitle_->setAlignment(Qt::AlignHCenter);
    emptyLine_ = words("hubEmptyLine", empty_);
    emptyLine_->setAlignment(Qt::AlignHCenter);
    e->addWidget(emptyIcon_, 0, Qt::AlignHCenter);
    e->addWidget(emptyTitle_, 0, Qt::AlignHCenter);
    e->addWidget(emptyLine_);
    e->addStretch(1);
    empty_->hide();
    posts_->installEventFilter(this);

    view_ = new UiMessageView(posts_);
    view_->setObjectName(QStringLiteral("hubMessages"));
    view_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    model_ = new UiMessageModel(this);
    delegate_ = new UiMessageDelegate(view_);
    view_->setModel(model_);
    view_->setItemDelegate(delegate_);
    view_->setMouseTracking(true);
    view_->viewport()->setMouseTracking(true);
    view_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view_->setSelectionMode(QAbstractItemView::NoSelection);
    new HubListHover(view_, delegate_, this);
    p->addWidget(view_, 1);
    v->addWidget(posts_, 1);

    // A voice or streaming channel's call over its posts (17g-6c), as a local one has its chat under it: why it cannot
    // be joined from here when it cannot, then the local channel's own panels, 8 px apart like the rest of the middle.
    call_ = new QFrame(this);
    call_->setObjectName(QStringLiteral("hubCall"));
    auto* c = new QVBoxLayout(call_);
    c->setContentsMargins(0, 0, 0, 0);
    c->setSpacing(8);
    callNote_ = words("hubCallNote", call_);
    callNote_->setContentsMargins(14, 10, 14, 10);
    callNote_->hide();
    c->addWidget(callNote_);
    callRooms_ = new VoiceRoomsPanel(call_);
    callRooms_->hide();
    c->addWidget(callRooms_);
    callShare_ = new RoomSharePanel(call_);
    callShare_->hide();
    c->addWidget(callShare_, 3);
    callStreams_ = new StreamPanel(call_);
    callStreams_->hide();
    c->addWidget(callStreams_, 1);
    call_->hide();
    v->insertWidget(v->indexOf(posts_), call_);

    // Cozy or compact, as the display settings say.
    using synapsys::theme::DisplayPrefs;
    delegate_->setCompact(DisplayPrefs::instance().density() == DisplayPrefs::Density::Compact);
    connect(&DisplayPrefs::instance(), &DisplayPrefs::densityChanged, this, [this](DisplayPrefs::Density density) {
        delegate_->setCompact(density == DisplayPrefs::Density::Compact);
        view_->scheduleRelayout();
        view_->viewport()->update();
    });

    // Pictures decode off the paint: the rows again once they are there.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, view_, [this] { view_->viewport()->update(); });
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, [this] {
        changeEvent(nullptr);
        view_->viewport()->update();
    });

    // The composer: files while the host's cap allows them (17g-6b), no GIFs in a hub; the cap and the host's name at
    // its right end.
    composer_ = new DynQTextEdit(this);
    composer_->setObjectName(QStringLiteral("hubComposer"));
    composer_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    composer_->setAttachmentsEnabled(false);
    composer_->setGifEnabled(false);
    composer_->setMinimumHeight(32);
    composer_->setMaximumHeight(200);
    capLine_ = composer_->findChild<QLabel*>(QStringLiteral("composerCapLine"));
    // Words alone, or files with none: whoever sends decides (an empty one with nothing attached does nothing).
    connect(composer_, &DynQTextEdit::enterPressed, this, [this] { emit sendRequested(composer_->toPlainText()); });
    connect(composer_, &DynQTextEdit::escapePressed, this, &HubView::escapePressed);
    v->addWidget(composer_);

    changeEvent(nullptr);
}

void HubView::setMode(Mode mode) {
    mode_ = mode;
    call_->setVisible(mode != Mode::Posts);
    callRooms_->setVisible(mode == Mode::Voice);
    callStreams_->setVisible(mode == Mode::Streaming);
    if (mode != Mode::Voice) callShare_->hide();
    fitCall();
}

void HubView::fitCall() {
    // The rooms take what they need and the posts the rest; the streams, or the screen watched, most of the height.
    auto* box = static_cast<QVBoxLayout*>(layout());
    const bool tall = mode_ == Mode::Streaming || (mode_ == Mode::Voice && callShare_->isVisibleTo(call_));
    box->setStretchFactor(call_, tall ? 3 : 0);
    box->setStretchFactor(posts_, tall ? 2 : 1);
}

void HubView::setWatching(bool watching) {
    if (mode_ != Mode::Voice) return;
    callRooms_->setVisible(!watching);
    callShare_->setVisible(watching);
    fitCall();
}

void HubView::setCallNote(const QString& note) {
    callNote_->setText(note);
    callNote_->setVisible(!note.isEmpty());
}

QString HubView::callNote() const {
    return callNote_->isVisible() ? callNote_->text() : QString();
}

void HubView::setOffline(bool offline, const QString& host, const QString& hub, qint64 since) {
    banner_->setVisible(offline);
    if (!offline) return;
    // One call each: names holding "%2" stay names.
    bannerTitle_->setText(wordsOf("label.hubHostOffline").arg(host));
    bannerLine_->setText(wordsOf("label.hubHostOfflineLine").arg(hub, host));
    bannerSince_->setText(since > 0 ? wordsOf("label.hubOfflineSince").arg(
                                          DateTimeFormat::instance().formatTime(QDateTime::fromMSecsSinceEpoch(since).time()))
                                    : QString());
    bannerSince_->setVisible(since > 0);
}

void HubView::setMoving(const QString& title, const QString& line, qint64 done, qint64 total) {
    if (move_->property("moved").toBool()) {
        move_->setProperty("moved", false);
        move_->style()->unpolish(move_);
        move_->style()->polish(move_);
        changeEvent(nullptr);
    }
    moveTitle_->setText(title);
    moveLine_->setText(line);
    moveLine_->setVisible(!line.isEmpty());

    // The bar in thousandths: counts may pass what an int holds.
    moveBar_->setVisible(total > 0);
    moveBar_->setRange(0, 1000);
    moveBar_->setValue(total > 0 ? int(std::clamp<qint64>(done * 1000 / total, 0, 1000)) : 0);
    moveClose_->hide();
    move_->show();
}

void HubView::setMovedNotice(const QString& title) {
    if (!move_->property("moved").toBool()) {
        move_->setProperty("moved", true);
        move_->style()->unpolish(move_);
        move_->style()->polish(move_);
        changeEvent(nullptr);
    }
    moveTitle_->setText(title);
    moveLine_->hide();
    moveBar_->hide();
    moveClose_->show();
    move_->show();
}

void HubView::hideMoveBanner() {
    move_->hide();
}

QString HubView::moveBannerText() const {
    if (!move_->isVisible()) return {};
    return moveLine_->isVisible() ? moveTitle_->text() + QLatin1Char('\n') + moveLine_->text() : moveTitle_->text();
}

void HubView::setHistoryMissing(bool shown, const QString& host, const QString& homeName) {
    emptyWanted_ = shown;
    if (shown) {
        emptyTitle_->setText(wordsOf("label.hubHistoryOn").arg(host));
        emptyLine_->setText(wordsOf("label.hubHistoryOnLine").arg(homeName, host));
    }
    fitList();
}

void HubView::setComposer(const QString& placeholder, const QString& right, bool warn, bool enabled) {
    composer_->setPlaceholderText(placeholder);
    composer_->setCapLine(right);
    if (capLine_ && capLine_->property("warn").toBool() != warn) {
        capLine_->setProperty("warn", warn);
        capLine_->style()->unpolish(capLine_);
        capLine_->style()->polish(capLine_);
    }
    composer_->setEnabled(enabled);
}

void HubView::setFilesEnabled(bool enabled) {
    composer_->setAttachmentsEnabled(enabled);
}

void HubView::fitList() {
    // The empty history lies over the list's room above its rows (the waiting ones, held to the bottom); with too
    // little room for its words it stays away, the rows say enough.
    if (!emptyWanted_) {
        empty_->hide();
        return;
    }
    int rows = 0;
    for (int r = 0; r < model_->rowCount(); ++r) rows += view_->sizeHintForRow(r);
    const QRect room(0, 0, posts_->width(), std::max(0, posts_->height() - rows - 16));
    // The words at most 420 px wide, centered: the room's sides take the rest.
    const int side = std::max(16, (room.width() - 420) / 2);
    empty_->layout()->setContentsMargins(side, 16, side, 16);
    empty_->setGeometry(room);
    const bool fits = empty_->layout()->totalHeightForWidth(room.width()) <= room.height();
    empty_->setVisible(fits);
    if (fits) empty_->raise();
}

void HubView::changeEvent(QEvent* event) {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    bannerIcon_->setPixmap(synapsys::ui::iconPixmap(u"cloud-off", 18, colors.color(QStringLiteral("warning-icon")), devicePixelRatioF()));
    // The move's banner in the offline banner's colors, its notice in the chips' (17g-6d).
    const bool moved = move_->property("moved").toBool();
    moveIcon_->setPixmap(synapsys::ui::iconPixmap(u"plexus", 18, colors.color(moved ? QStringLiteral("chip-on-text") : QStringLiteral("warning-icon")),
                                                  devicePixelRatioF()));
    moveClose_->setIcon(synapsys::ui::themedIcon(u"close"));
    emptyIcon_->setPixmap(synapsys::ui::iconPixmap(u"dm", 28, colors.color(QStringLiteral("text-muted")), devicePixelRatioF()));
    if (event) QWidget::changeEvent(event);
}

bool HubView::eventFilter(QObject* watched, QEvent* event) {
    if (watched == posts_ && event->type() == QEvent::Resize) fitList();
    return QWidget::eventFilter(watched, event);
}

// --- HubListHover --------------------------------------------------------------------------------------------

HubListHover::HubListHover(UiMessageView* view, UiMessageDelegate* delegate, QObject* parent)
    : QObject(parent), view_(view), delegate_(delegate) {
    view_->setMouseTracking(true);
    view_->viewport()->setMouseTracking(true);
    view_->viewport()->installEventFilter(this);
}

void HubListHover::hoverAt(const QPoint& pos) {
    // As the channel's list does: the row under the pointer, its bar standing partly over the row above.
    const QModelIndex hovered = delegate_->hoveredIndex();
    if (hovered.isValid() && delegate_->hoverBarRect(view_->visualRect(hovered), hovered).contains(pos)) return;

    QModelIndex under = view_->indexAt(pos);
    if (under.isValid() && !delegate_->isOnMessage(view_->visualRect(under), under, pos)) under = QModelIndex();
    if (under == hovered) return;
    delegate_->setHoveredIndex(under);
    const int reach = UiMessageDelegate::hoverBarReach() + 1;
    if (hovered.isValid()) view_->viewport()->update(view_->visualRect(hovered).adjusted(0, -reach, 0, 0));
    if (under.isValid()) view_->viewport()->update(view_->visualRect(under).adjusted(0, -reach, 0, 0));
}

bool HubListHover::eventFilter(QObject* watched, QEvent* event) {
    if (watched != view_->viewport()) return QObject::eventFilter(watched, event);

    const QEvent::Type type = event->type();
    if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonRelease || type == QEvent::MouseButtonDblClick
        || type == QEvent::ToolTip) {
        // A click or a tooltip on the bar's half over the row above is the bar's.
        const QPoint pos = type == QEvent::ToolTip ? static_cast<QHelpEvent*>(event)->pos() : static_cast<QMouseEvent*>(event)->pos();
        const QModelIndex hovered = delegate_->hoveredIndex();
        if (hovered.isValid() && delegate_->hoverBarRect(view_->visualRect(hovered), hovered).contains(pos)
            && view_->indexAt(pos) != hovered) {
            QStyleOptionViewItem option;
            option.rect = view_->visualRect(hovered);
            option.font = view_->font();
            option.widget = view_;
            QAbstractItemDelegate* rows = delegate_;
            if (type == QEvent::ToolTip) rows->helpEvent(static_cast<QHelpEvent*>(event), view_, option, hovered);
            else if (type == QEvent::MouseButtonRelease) rows->editorEvent(event, view_->model(), option, hovered);
            return true;
        }
    }
    if (type == QEvent::MouseMove) {
        const QPoint pos = static_cast<QMouseEvent*>(event)->pos();
        delegate_->setHoveredPos(pos);
        hoverAt(pos);
        const QModelIndex hovered = delegate_->hoveredIndex();
        const QModelIndex under = view_->indexAt(pos);
        const bool clickable = (hovered.isValid() && delegate_->hoverBarRect(view_->visualRect(hovered), hovered).contains(pos))
            || (under.isValid() && delegate_->isClickableAt(view_->visualRect(under), under, pos));
        view_->viewport()->setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
        if (hovered.isValid() && delegate_->hoverChanged(view_->visualRect(hovered), hovered, pos))
            view_->viewport()->update(view_->visualRect(hovered).adjusted(0, -UiMessageDelegate::hoverBarReach() - 1, 0, 0));
        if (under.isValid() && UiMessageDelegate::isHubQuietRow(under)) view_->viewport()->update(view_->visualRect(under));
    }
    if (type == QEvent::Leave) {
        const QModelIndex previous = delegate_->hoveredIndex();
        delegate_->setHoveredIndex(QModelIndex());
        delegate_->setHoveredPos(QPoint(-1, -1));
        if (previous.isValid()) view_->viewport()->update(view_->visualRect(previous).adjusted(0, -UiMessageDelegate::hoverBarReach() - 1, 0, 0));
    }
    return QObject::eventFilter(watched, event);
}
