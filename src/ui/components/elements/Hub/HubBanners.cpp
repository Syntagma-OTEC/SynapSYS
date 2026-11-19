/**
 * @file HubBanners.cpp
 * @brief Implementation of HubBanners.h.
 * @author SashexSRB
 */

#include "HubBanners.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/views/UiMessageView.h"
#include "src/utils/DateTimeFormat.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    QString wordsOf(const char* key) { return QCoreApplication::translate("HubBanners", key); }

    QLabel* words(const char* name, QWidget* parent, bool wrap = true) {
        auto* l = synapsys::ui::plainLabel(new QLabel(parent));
        l->setObjectName(QLatin1String(name));
        l->setWordWrap(wrap);
        if (wrap) l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        return l;
    }

    /** @brief Styles @p w again after a property its rules read changed. */
    void repolish(QWidget* w) {
        w->style()->unpolish(w);
        w->style()->polish(w);
    }
}

HubBanners::HubBanners(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("hubBanners"));

    // Cards 8 px apart, as the rest of the middle.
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

    // A voice or streaming channel (17g-6c): why it cannot be joined from here when it cannot, over its call panels.
    callNote_ = words("hubCallNote", this);
    callNote_->setContentsMargins(14, 10, 14, 10);
    callNote_->hide();
    v->addWidget(callNote_);

    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, [this] { changeEvent(nullptr); });
    refreshShown();
}

void HubBanners::setList(UiMessageView* list) {
    if (list_ || !list) return;
    list_ = list;

    // The empty history lies over the list's room above its rows, the words centered in it.
    empty_ = new QWidget(list_);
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
    list_->installEventFilter(this);
    changeEvent(nullptr);
}

void HubBanners::refreshShown() {
    setVisible(!banner_->isHidden() || !move_->isHidden() || !callNote_->isHidden());
}

void HubBanners::clear() {
    banner_->hide();
    move_->hide();
    callNote_->hide();
    emptyWanted_ = false;
    if (empty_) empty_->hide();
    refreshShown();
}

void HubBanners::setCallNote(const QString& note) {
    callNote_->setText(note);
    callNote_->setVisible(!note.isEmpty());
    refreshShown();
}

QString HubBanners::callNote() const {
    return callNote_->isHidden() ? QString() : callNote_->text();
}

void HubBanners::setOffline(bool offline, const QString& host, const QString& hub, qint64 since) {
    banner_->setVisible(offline);
    refreshShown();
    if (!offline) return;

    // One call each: names holding "%2" stay names.
    bannerTitle_->setText(wordsOf("label.hubHostOffline").arg(host));
    bannerLine_->setText(wordsOf("label.hubHostOfflineLine").arg(hub, host));
    bannerSince_->setText(since > 0 ? wordsOf("label.hubOfflineSince").arg(
                                          DateTimeFormat::instance().formatTime(QDateTime::fromMSecsSinceEpoch(since).time()))
                                    : QString());
    bannerSince_->setVisible(since > 0);
}

void HubBanners::setMoving(const QString& title, const QString& line, qint64 done, qint64 total) {
    if (move_->property("moved").toBool()) {
        move_->setProperty("moved", false);
        repolish(move_);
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
    refreshShown();
}

void HubBanners::setMovedNotice(const QString& title) {
    if (!move_->property("moved").toBool()) {
        move_->setProperty("moved", true);
        repolish(move_);
        changeEvent(nullptr);
    }
    moveTitle_->setText(title);
    moveLine_->hide();
    moveBar_->hide();
    moveClose_->show();
    move_->show();
    refreshShown();
}

void HubBanners::hideMoveBanner() {
    move_->hide();
    refreshShown();
}

QString HubBanners::moveBannerText() const {
    if (move_->isHidden()) return {};
    return moveLine_->isHidden() ? moveTitle_->text() : moveTitle_->text() + QLatin1Char('\n') + moveLine_->text();
}

void HubBanners::setHistoryMissing(bool shown, const QString& host, const QString& homeName) {
    emptyWanted_ = shown;
    if (shown && empty_) {
        emptyTitle_->setText(wordsOf("label.hubHistoryOn").arg(host));
        emptyLine_->setText(wordsOf("label.hubHistoryOnLine").arg(homeName, host));
    }
    fitList();
}

void HubBanners::fitList() {
    if (!empty_) return;

    // Over the list's room above its rows (the waiting ones, held to the bottom); with too little room for its words it
    // stays away, the rows say enough.
    if (!emptyWanted_) {
        empty_->hide();
        return;
    }
    int rows = 0;
    if (QAbstractItemModel* model = list_->model())
        for (int r = 0; r < model->rowCount(); ++r) rows += list_->sizeHintForRow(r);
    const QRect room(0, 0, list_->width(), std::max(0, list_->height() - rows - 16));

    // The words at most 420 px wide, centered: the room's sides take the rest.
    const int side = std::max(16, (room.width() - 420) / 2);
    empty_->layout()->setContentsMargins(side, 16, side, 16);
    empty_->setGeometry(room);
    const bool fits = empty_->layout()->totalHeightForWidth(room.width()) <= room.height();
    empty_->setVisible(fits);
    if (fits) empty_->raise();
}

void HubBanners::changeEvent(QEvent* event) {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    bannerIcon_->setPixmap(synapsys::ui::iconPixmap(u"cloud-off", 18, colors.color(QStringLiteral("warning-icon")), devicePixelRatioF()));

    // The move's banner in the offline banner's colors, its notice in the chips' (17g-6d).
    const bool moved = move_->property("moved").toBool();
    moveIcon_->setPixmap(synapsys::ui::iconPixmap(u"plexus", 18, colors.color(moved ? QStringLiteral("chip-on-text") : QStringLiteral("warning-icon")),
                                                  devicePixelRatioF()));
    moveClose_->setIcon(synapsys::ui::themedIcon(u"close"));
    if (emptyIcon_)
        emptyIcon_->setPixmap(synapsys::ui::iconPixmap(u"dm", 28, colors.color(QStringLiteral("text-muted")), devicePixelRatioF()));
    if (event) QWidget::changeEvent(event);
}

bool HubBanners::eventFilter(QObject* watched, QEvent* event) {
    if (watched == list_ && event->type() == QEvent::Resize) fitList();
    return QWidget::eventFilter(watched, event);
}
