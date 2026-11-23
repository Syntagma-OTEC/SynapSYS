/**
 * @file RequestsView.cpp
 * @brief Implementation of RequestsView.h.
 * @author SashexSRB
 */

#include "RequestsView.h"

#include "PlexusBadge.h"
#include "src/media/AvatarCache.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"

#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

using synapsys::controller::plexusui::Age;
using synapsys::controller::plexusui::RequestRow;

namespace {
    /** @brief The board's card: 560 px at most, 20 px in, 14 px between its parts; 16 px between cards. */
    constexpr int kCardWidth = 560;
    constexpr int kCardPadding = 20;
    constexpr int kCardGap = 14;
    constexpr int kCardsGap = 16;

    QString text(const char* key) {
        return QCoreApplication::translate("RequestsView", key);
    }
}

// --- PersonPicture ------------------------------------------------------------------------------

PersonPicture::PersonPicture(int side, int badge, const QString& ringRole, QWidget* parent)
    : QWidget(parent), side_(side), badge_(badge), ringRole_(ringRole) {
    setFixedSize(sizeHint());
    setAttribute(Qt::WA_TranslucentBackground, true);

    // A picture is decoded off the paint, then drawn again (17g-3).
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this] {
        if (!pictureHash_.isEmpty()) update();
    });
}

void PersonPicture::setPerson(const QString& name, const QString& server, const QString& pictureHash) {
    name_ = name;
    server_ = server;
    pictureHash_ = pictureHash;
    update();
}

QSize PersonPicture::sizeHint() const {
    // Room for the badge where it reaches past the picture.
    const int out = std::max(2, (badge_ + 2) / 5);
    return QSize(side_ + out, side_ + out);
}

void PersonPicture::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    synapsys::ui::plexus::paintPersonWithBadge(&p, QRect(0, 0, side_, side_), name_, server_, badge_,
                                               synapsys::theme::ThemeColors::instance().color(ringRole_), pictureHash_);
}

// --- RequestsView -------------------------------------------------------------------------------

RequestsView::RequestsView(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("requestsView"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    // The cards scroll; centered, 24 px in, at most the board's width.
    scroll_ = new QScrollArea(this);
    scroll_->setObjectName(QStringLiteral("requestsScroll"));
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* page = new QWidget(scroll_);
    page->setObjectName(QStringLiteral("requestsPage"));
    auto* across = new QHBoxLayout(page);
    across->setContentsMargins(24, 24, 24, 24);
    across->setSpacing(0);
    cards_ = new QWidget(page);
    cards_->setObjectName(QStringLiteral("requestsCards"));
    cards_->setMaximumWidth(kCardWidth);
    cards_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    list_ = new QVBoxLayout(cards_);
    list_->setContentsMargins(0, 0, 0, 0);
    list_->setSpacing(kCardsGap);
    across->addStretch(1);
    across->addWidget(cards_, 1000);
    across->addStretch(1);
    scroll_->setWidget(page);
    v->addWidget(scroll_, 1);

    // No requests: centered in the middle, the envelope muted, a title, one line, and the settings link (the user's
    // design over the board's bare line, 17g-3b). Transparent all through: nothing paints a band of its own.
    emptyState_ = new QWidget(cards_);
    emptyState_->setObjectName(QStringLiteral("requestsEmptyState"));
    emptyLayout_ = new QVBoxLayout(emptyState_);
    emptyLayout_->setContentsMargins(0, 0, 0, 0);
    emptyLayout_->setSpacing(8);
    emptyIcon_ = new QLabel(emptyState_);
    emptyIcon_->setObjectName(QStringLiteral("requestsEmptyIcon"));
    emptyIcon_->setFixedSize(40, 40);
    emptyIcon_->setAlignment(Qt::AlignCenter);
    emptyTitle_ = synapsys::ui::plainLabel(new QLabel(emptyState_));
    emptyTitle_->setObjectName(QStringLiteral("requestsEmptyTitle"));
    emptyTitle_->setAlignment(Qt::AlignHCenter);
    empty_ = synapsys::ui::plainLabel(new QLabel(emptyState_));
    empty_->setObjectName(QStringLiteral("requestsEmpty"));
    empty_->setWordWrap(true);
    empty_->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    empty_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    emptyLayout_->addWidget(emptyIcon_, 0, Qt::AlignHCenter);
    emptyLayout_->addSpacing(4);
    emptyLayout_->addWidget(emptyTitle_);
    emptyLayout_->addWidget(empty_);

    settings_ = new QPushButton(cards_);
    settings_->setObjectName(QStringLiteral("requestsSettings"));
    settings_->setCursor(Qt::PointingHandCursor);
    settings_->setFlat(true);
    connect(settings_, &QPushButton::clicked, this, &RequestsView::settingsRequested);

    retranslate();
    rebuild();
}

QString RequestsView::ageText(const Age& age) {
    switch (age.unit) {
        case Age::Unit::JustNow: return text("label.ageJustNow");
        case Age::Unit::Minutes: return text("label.ageMinutes").arg(age.count);
        case Age::Unit::Hours:   return text("label.ageHours").arg(age.count);
        case Age::Unit::Days:    return text("label.ageDays").arg(age.count);
    }
    return {};
}

void RequestsView::setRows(const QList<RequestRow>& rows, qint64 nowMs) {
    // The same cards with the same ages: nothing is made again, so focus and scrolling stay where they are.
    QStringList signature;
    for (const RequestRow& r : rows)
        signature << r.peer << r.name << r.address << r.alias << r.pictureHash << r.preview << QString::number(int(r.body))
                  << ageText(synapsys::controller::plexusui::ageOf(r.receivedMs, nowMs));
    if (built_ && signature == signature_) return;
    signature_ = signature;
    built_ = true;
    rows_ = rows;
    nowMs_ = nowMs;
    rebuild();
}

void RequestsView::setHome(const QString& home) {
    if (home_ == home) return;
    home_ = home;
    signature_.clear();
}

void RequestsView::retranslate() {
    emptyTitle_->setText(text("label.noRequestsTitle"));
    empty_->setText(text("label.noRequests"));
    emptyIcon_->setPixmap(synapsys::ui::iconPixmap(u"mail", 32, synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")),
                                                   devicePixelRatioF()));
    settings_->setText(text("button.requestSettings"));
}

void RequestsView::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        retranslate();
        signature_.clear();
        rebuild();
    }
    QFrame::changeEvent(event);
}

void RequestsView::rebuild() {
    // Out of the layout at once, deleted later: a click on one of them may be what asked for this.
    while (QLayoutItem* item = list_->takeAt(0)) {
        if (QWidget* w = item->widget(); w && w != emptyState_ && w != settings_) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    emptyLayout_->removeWidget(settings_);

    // None: the empty state in the middle, the settings link under its line.
    if (rows_.isEmpty()) {
        list_->addStretch(1);
        list_->addWidget(emptyState_);
        emptyLayout_->addWidget(settings_, 0, Qt::AlignHCenter);
        list_->addStretch(1);
        emptyState_->show();
        settings_->show();
        return;
    }

    // The cards, a linked server's with the note on blocking under it; the settings link after them.
    emptyState_->hide();
    for (const RequestRow& row : std::as_const(rows_)) {
        list_->addWidget(card(row));
        if (!row.remote) continue;
        // One call: names holding "%2" stay names.
        auto* note = synapsys::ui::plainLabel(new QLabel(text("label.blockNote").arg(row.alias, row.address, home_), cards_));
        note->setObjectName(QStringLiteral("requestBlockNote"));
        note->setWordWrap(true);
        note->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        list_->addWidget(note);
    }
    list_->addWidget(settings_, 0, Qt::AlignLeft);
    settings_->show();
    list_->addStretch(1);
}

QWidget* RequestsView::card(const RequestRow& row) {
    auto* card = new QFrame(cards_);
    card->setObjectName(QStringLiteral("requestCard"));
    card->setAttribute(Qt::WA_StyledBackground, true);
    card->setProperty("peer", row.peer);
    auto* v = new QVBoxLayout(card);
    v->setContentsMargins(kCardPadding, kCardPadding, kCardPadding, kCardPadding);
    v->setSpacing(kCardGap);

    // Who: the picture with their server's badge, the name, where from and when.
    auto* head = new QHBoxLayout;
    head->setSpacing(12);
    auto* picture = new PersonPicture(44, 18, QStringLiteral("bg-elevated"), card);
    picture->setPerson(row.name, row.alias, row.pictureHash);
    head->addWidget(picture, 0, Qt::AlignVCenter);
    auto* who = new QVBoxLayout;
    who->setSpacing(2);
    auto* name = synapsys::ui::plainLabel(new QLabel(row.name, card));
    name->setObjectName(QStringLiteral("requestName"));
    name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    // One call each: a name holding "%2" stays a name.
    const QString age = ageText(synapsys::controller::plexusui::ageOf(row.receivedMs, nowMs_));
    const QString whereText = row.remote ? text("label.requestFromLinked").arg(row.address, age)
                                         : text("label.requestFromHere").arg(row.address, age);
    auto* where = synapsys::ui::plainLabel(new QLabel(whereText, card));
    where->setObjectName(QStringLiteral("requestWhere"));
    where->setWordWrap(true);
    where->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    who->addWidget(name);
    who->addWidget(where);
    head->addLayout(who, 1);
    v->addLayout(head);

    // What they wrote, as opened for the preview: plain, one paragraph.
    QString body;
    switch (row.body) {
        case RequestRow::Body::Text:         body = row.preview; break;
        case RequestRow::Body::Opening:      body = text("label.previewOpening"); break;
        case RequestRow::Body::TooLarge:     body = text("label.previewTooLarge"); break;
        case RequestRow::Body::AcceptFailed: body = text("label.acceptFailed"); break;
        case RequestRow::Body::VerifyFirst:  break;
    }
    if (!body.isEmpty()) {
        auto* preview = synapsys::ui::plainLabel(new QLabel(body, card));
        preview->setObjectName(QStringLiteral("requestPreview"));
        preview->setProperty("muted", row.body != RequestRow::Body::Text);
        preview->setWordWrap(true);
        preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        v->addWidget(preview);
    }

    // What accepting changes, and that nobody is told it was read.
    auto* noteRow = new QHBoxLayout;
    noteRow->setSpacing(8);
    auto* shield = new QLabel(card);
    shield->setObjectName(QStringLiteral("requestNoteIcon"));
    shield->setPixmap(synapsys::ui::iconPixmap(u"shield", 14, synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")),
                                               devicePixelRatioF()));
    shield->setFixedSize(14, 16);
    shield->setAlignment(Qt::AlignBottom);
    auto* note = synapsys::ui::plainLabel(new QLabel(row.remote ? text("label.requestNoteLinked").arg(row.name)
                                                                : text("label.requestNoteHere").arg(row.name), card));
    note->setObjectName(QStringLiteral("requestNote"));
    note->setWordWrap(true);
    note->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    noteRow->addWidget(shield, 0, Qt::AlignTop);
    noteRow->addWidget(note, 1);
    v->addLayout(noteRow);

    // Accept and Delete; for one from here, Verify to accept and Decline.
    auto* actions = new QHBoxLayout;
    actions->setSpacing(8);
    auto* yes = new QPushButton(row.remote ? text("button.accept") : text("button.verifyToAccept"), card);
    yes->setObjectName(QStringLiteral("requestAccept"));
    yes->setCursor(Qt::PointingHandCursor);
    auto* no = new QPushButton(row.remote ? text("button.delete") : text("button.decline"), card);
    no->setObjectName(QStringLiteral("requestDelete"));
    no->setProperty("class", "secondary");
    no->setCursor(Qt::PointingHandCursor);
    actions->addWidget(yes);
    actions->addWidget(no);
    actions->addStretch(1);

    // A linked server's person: Block at the right end, in the danger style (17g-3b); silent, as the note says.
    if (row.remote) {
        auto* block = new QPushButton(text("button.blockAddress").arg(row.address), card);
        block->setObjectName(QStringLiteral("requestBlock"));
        block->setProperty("class", "destructive");
        block->setCursor(Qt::PointingHandCursor);
        block->setToolTip(synapsys::ui::plainToolTip(block->text()));
        const QString blockPeer = row.peer;
        connect(block, &QPushButton::clicked, this, [this, blockPeer] { emit blockRequested(blockPeer); });
        actions->addWidget(block);
    }
    v->addLayout(actions);

    const QString peer = row.peer;
    const bool remote = row.remote;
    connect(yes, &QPushButton::clicked, this, [this, peer, remote] {
        if (remote) emit acceptRequested(peer);
        else emit verifyRequested(peer);
    });
    connect(no, &QPushButton::clicked, this, [this, peer, remote] {
        if (remote) emit deleteRequested(peer);
        else emit declineRequested(peer);
    });
    return card;
}
