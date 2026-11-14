/**
 * @file RequestsView.cpp
 * @brief Implementation of RequestsView.h.
 * @author SashexSRB
 */

#include "RequestsView.h"

#include "PlexusBadge.h"
#include "src/utils/AvatarCache.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"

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

    empty_ = synapsys::ui::plainLabel(new QLabel(cards_));
    empty_->setObjectName(QStringLiteral("requestsEmpty"));
    empty_->setWordWrap(true);
    empty_->setAlignment(Qt::AlignHCenter | Qt::AlignTop);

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

void RequestsView::retranslate() {
    empty_->setText(text("label.noRequests"));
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
        if (QWidget* w = item->widget(); w && w != empty_ && w != settings_) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    for (const RequestRow& row : std::as_const(rows_)) list_->addWidget(card(row));
    empty_->setVisible(rows_.isEmpty());
    list_->addWidget(empty_);
    list_->addWidget(settings_, 0, Qt::AlignLeft);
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
