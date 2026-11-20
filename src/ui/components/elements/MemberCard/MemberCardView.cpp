#include "MemberCardView.h"
#include "src/ui/components/elements/Friends/FriendMenu.h"
#include "src/theme/Typography.h"
#include "src/ui/Menu.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"

#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/delegates/MemberItemDelegate.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/MemberCard/RolePicker.h"
#include "src/ui/components/elements/MemberCard/RolePill.h"
#include "src/ui/components/elements/Sidebar/PresenceMenu.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/AvatarStore.h"
#include "src/utils/DateTimeFormat.h"
#include "src/utils/PictureMovie.h"
#include "src/ui/ModerationGlyphs.h"
#include "src/network/BlockedUsers.h"
#include "src/network/MemberNotes.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDateTime>
#include <QFrame>
#include <QTimer>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QAbstractTextDocumentLayout>
#include <cmath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextLayout>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

using namespace synapsys::model;

namespace {
    constexpr int kAvatar  = 80;
    constexpr int kRing    = 6;
    constexpr int kDot     = 16;
    constexpr int kPad     = 14;
    constexpr int kRadius  = 10;

    /** @brief The copy button: its glyph, and the area that takes the click. */
    constexpr int kCopyGlyph = 16;
    constexpr int kCopyHit   = 22;

    /**
     * @brief Two sheets, one over the other: the copy glyph.
     * @param colour The lines' colour.
     * @return The icon, kCopyGlyph square.
     */
    QIcon copyIcon(const QColor& colour) {
        const qreal dpr = qApp ? qApp->devicePixelRatio() : 1.0;
        QPixmap pixmap(QSize(kCopyGlyph, kCopyGlyph) * dpr);
        pixmap.setDevicePixelRatio(dpr);
        pixmap.fill(Qt::transparent);

        QPainter p(&pixmap);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(colour, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);

        // The sheet in front, then what shows of the one behind it.
        p.drawRoundedRect(QRectF(6, 6, 8, 8), 1.5, 1.5);
        QPainterPath behind;
        behind.moveTo(3, 10);
        behind.lineTo(3, 3.5);
        behind.quadTo(3, 2, 4.5, 2);
        behind.lineTo(10, 2);
        p.drawPath(behind);
        return QIcon(pixmap);
    }

    /** @brief The status bubble: its left edge, padding, and the most lines it shows. */
    constexpr int kBubbleX     = kPad + kAvatar + 14;
    constexpr int kBubblePadX  = 9;
    constexpr int kBubblePadY  = 6;
    constexpr int kBubbleLines = 3;

    QColor mix(const QColor& a, const QColor& b, qreal t) {
        return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t, a.greenF() * (1 - t) + b.greenF() * t,
                                a.blueF() * (1 - t) + b.blueF() * t);
    }

    /**
     * @brief Text wrapped to a width, cut after a number of lines with an ellipsis.
     * @param text The text.
     * @param font Its font.
     * @param width The width to wrap at.
     * @param maxLines The most lines kept.
     * @param widest Set to the width of the widest line kept.
     * @return The lines, joined by line breaks.
     */
    QString wrapLines(const QString& text, const QFont& font, int width, int maxLines, int* widest) {
        QTextLayout layout(text, font);
        QTextOption option;
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        layout.setTextOption(option);

        const QFontMetrics fm(font);
        QStringList lines;
        qreal most = 0;

        layout.beginLayout();
        for (;;) {
            QTextLine line = layout.createLine();
            if (!line.isValid()) break;
            line.setLineWidth(width);

            QString piece = text.mid(line.textStart(), line.textLength());
            if (lines.size() == maxLines - 1 && line.textStart() + line.textLength() < text.size()) {
                // The last line kept takes the rest of the text, cut to fit.
                piece = fm.elidedText(text.mid(line.textStart()), Qt::ElideRight, width);
                lines << piece;
                most = std::max<qreal>(most, fm.horizontalAdvance(piece));
                break;
            }

            piece = piece.trimmed();
            lines << piece;
            most = std::max<qreal>(most, fm.horizontalAdvance(piece));
        }

        layout.endLayout();
        if (widest) *widest = int(std::ceil(most));
        return lines.join(QLatin1Char('\n'));
    }
}

MemberCardView::MemberCardView(synapsys::session::ClientSession* session, QWidget* parent)
    : QFrame(parent), session_(session)
{
    setObjectName("memberCard");
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed,
            this, qOverload<>(&QWidget::update));

    // Someone else's animated avatar is played by AvatarCache.
    connect(&AvatarCache::instance(), &AvatarCache::framesAdvanced, this, [this] { if (isVisible()) update(); });
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this](const QString&) { if (isVisible()) update(); });

    setFixedWidth(kWidth);

    // Placed by hand beside the avatar, over what is painted; layoutStatus()
    // works out where the text below it starts.
    // Whatever these say came from another account by way of the server:
    // shown as text, never read as markup.
    status_ = new QLabel(this);
    status_->setObjectName("memberCardStatus");
    status_->setTextFormat(Qt::PlainText);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    // Set here, not in the theme: the bubble is measured with it before it is shown.
    QFont statusFont = status_->font();
    statusFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, statusFont);
    status_->setFont(statusFont);
    status_->hide();

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(kPad, kBannerHeight + kAvatar / 2 + 12, kPad, kPad);
    v->setSpacing(8);

    name_ = new QLabel(this);
    name_->setObjectName("memberCardName");
    name_->setTextFormat(Qt::PlainText);
    name_->setWordWrap(true);
    name_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QFont nameFont = name_->font();
    nameFont = synapsys::theme::textFont(synapsys::theme::Text::Title, nameFont);
    nameFont.setBold(true);
    name_->setFont(nameFont);

    // The username under a display name: the one name nobody else can have.
    handle_ = new QLabel(this);
    handle_->setObjectName("memberCardHandle");
    handle_->setTextFormat(Qt::PlainText);
    handle_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    // For moderators, the member's id one click away; showNames() puts it
    // after whichever line shows the username.
    copyId_ = new QToolButton(this);
    copyId_->setObjectName("memberCardCopyId");
    copyId_->setCursor(Qt::PointingHandCursor);
    copyId_->setIconSize(QSize(kCopyGlyph, kCopyGlyph));
    copyId_->setFixedSize(kCopyHit, kCopyHit);
    copyId_->setToolTip(tr("action.copyUserId"));
    copyId_->setAccessibleName(tr("action.copyUserId"));
    copyId_->hide();
    connect(copyId_, &QToolButton::clicked, this, [this] { QApplication::clipboard()->setText(QString::number(info_.userId)); });

    // The glyph in the muted text colour, kept to the theme.
    auto paintCopy = [this] { copyId_->setIcon(copyIcon(synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")))); };
    paintCopy();
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, copyId_, paintCopy);

    // A long name wraps short of the button; the stretch after takes what a short one leaves.
    nameRow_ = new QHBoxLayout;
    nameRow_->setSpacing(4);
    nameRow_->addWidget(name_);
    nameRow_->addStretch(1);

    handleRow_ = new QHBoxLayout;
    handleRow_->setSpacing(4);
    handleRow_->addWidget(handle_);
    handleRow_->addWidget(copyId_, 0, Qt::AlignVCenter);
    handleRow_->addStretch(1);

    auto* names = new QVBoxLayout;
    names->setSpacing(0);
    names->addLayout(nameRow_);
    names->addLayout(handleRow_);
    v->addLayout(names);

    // A time-out in force, under the names, for everyone to see.
    timeout_ = new QFrame(this);
    timeout_->setObjectName("memberCardTimeout");
    auto* timeoutRow = new QHBoxLayout(timeout_);
    timeoutRow->setContentsMargins(10, 6, 6, 6);
    timeoutRow->setSpacing(8);
    timeoutIcon_ = new QLabel(timeout_);
    timeoutText_ = new QLabel(timeout_);
    timeoutText_->setObjectName("memberCardTimeoutText");
    timeoutText_->setTextFormat(Qt::PlainText);
    endTimeout_ = new QPushButton(tr("button.endTimeout"), timeout_);
    endTimeout_->setObjectName("memberCardTimeoutEnd");
    endTimeout_->setCursor(Qt::PointingHandCursor);
    timeoutRow->addWidget(timeoutIcon_);
    timeoutRow->addWidget(timeoutText_, 1);
    timeoutRow->addWidget(endTimeout_);
    timeout_->hide();
    v->addWidget(timeout_);

    connect(endTimeout_, &QPushButton::clicked, this, [this] { emit endTimeoutRequested(info_.userId); });
    timeoutTick_ = new QTimer(this);
    timeoutTick_->setInterval(30 * 1000);
    connect(timeoutTick_, &QTimer::timeout, this, &MemberCardView::refreshTimeout);

    bio_ = new QLabel(this);
    bio_->setObjectName("memberCardBio");
    bio_->setTextFormat(Qt::PlainText);
    bio_->setWordWrap(true);
    bio_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(bio_);

    // A note only this account sees, about whoever's card it is.
    noteHeading_ = new QLabel(tr("label.memberNote"), this);
    noteHeading_->setObjectName("memberCardNoteHeading");
    noteHeading_->setTextFormat(Qt::PlainText);
    v->addWidget(noteHeading_);

    note_ = new QPlainTextEdit(this);
    note_->setObjectName("memberCardNote");
    note_->setPlaceholderText(tr("placeholder.memberNote"));
    note_->setTabChangesFocus(true);
    // As tall as what is written, from two lines to five; a scroll bar only past that.
    note_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    const auto fitNote = [this] {
        // The field's styled padding (8) and border (1) each side, and room for the last line's descent.
        constexpr int kChrome = 2 * 8 + 2 * 1 + 6;
        const int line = note_->fontMetrics().lineSpacing();
        // A plain text document measures its height in lines, wrapped ones included.
        const int lines = std::clamp(static_cast<int>(std::ceil(note_->document()->size().height())), 2, 5);
        note_->setFixedHeight(lines * line + kChrome + 2 * static_cast<int>(note_->document()->documentMargin()));
    };
    connect(note_->document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged, this, fitNote);
    fitNote();
    noteHeading_->setBuddy(note_);
    v->addWidget(note_);

    noteSave_ = new QTimer(this);
    noteSave_->setSingleShot(true);
    noteSave_->setInterval(600);
    connect(noteSave_, &QTimer::timeout, this, &MemberCardView::saveNote);
    connect(note_, &QPlainTextEdit::textChanged, this, [this] {
        // No more than is kept: past it, what was typed last goes.
        const QString text = note_->toPlainText();
        if (text.size() > synapsys::network::MemberNotes::kMaxLength) {
            QTextCursor at = note_->textCursor();
            const int position = std::min(at.position(), static_cast<int>(synapsys::network::MemberNotes::kMaxLength));
            QSignalBlocker quiet(note_);
            note_->setPlainText(text.left(synapsys::network::MemberNotes::kMaxLength));
            at = note_->textCursor();
            at.setPosition(position);
            note_->setTextCursor(at);
        }
        noteSave_->start();
    });

    // The roles: a group to each divider, each group a heading over chips that wrap.
    pills_ = new QWidget(this);
    pills_->setObjectName("memberCardPills");
    auto* groups = new QVBoxLayout(pills_);
    groups->setContentsMargins(0, 0, 0, 0);
    groups->setSpacing(8);
    v->addWidget(pills_);

    since_ = new QLabel(this);
    since_->setObjectName("memberCardMeta");
    since_->setTextFormat(Qt::PlainText);
    v->addWidget(since_);

    message_ = new QPushButton(tr("button.sendDirectMessage"), this);
    message_->setProperty("class", "primary");
    message_->setCursor(Qt::PointingHandCursor);

    edit_ = new QPushButton(tr("button.editProfile"), this);
    edit_->setProperty("class", "primary");
    edit_->setCursor(Qt::PointingHandCursor);


    block_ = new QPushButton(this);
    block_->setCursor(Qt::PointingHandCursor);

    // Message and Block side by side, as wide as the card together.
    auto* actions = new QWidget(this);
    actions->setObjectName("memberCardActions");
    auto* actionsRow = new QHBoxLayout(actions);
    actionsRow->setContentsMargins(0, 0, 0, 0);
    actionsRow->setSpacing(6);
    actionsRow->addWidget(message_, 1);
    actionsRow->addWidget(block_, 1);

    v->addSpacing(2);
    v->addWidget(actions);
    v->addWidget(edit_);
    setMouseTracking(true);
    connect(session_, &synapsys::session::ClientSession::presenceChanged, this, &MemberCardView::refreshOwnPresence);

    connect(message_, &QPushButton::clicked, this, [this] {
        if (info_.remote) emit sendMessageRequested(info_.remote->peer, info_.remote->username);
        else emit sendMessageRequested(QString::number(info_.userId), info_.username);
    });
    connect(edit_, &QPushButton::clicked, this, &MemberCardView::editProfileRequested);
    connect(block_, &QPushButton::clicked, this, [this] {
        const bool blocked = synapsys::network::BlockedUsers::instance().contains(blockKey());
        if (info_.remote) emit blockKeyRequested(blockKey(), !blocked);
        else emit blockRequested(info_.userId, !blocked);
    });
    connect(&synapsys::network::BlockedUsers::instance(), &synapsys::network::BlockedUsers::changed, this,
            [this](const QString& userId) { if (userId.isEmpty() || userId == blockKey()) refreshBlock(); });

    connect(session_, &synapsys::session::ClientSession::rolesChanged, this, [this] { if (isVisible()) rebuildPills(); });
}

QColor MemberCardView::roleColour() const {
    const bool owner = info_.roles.contains(kOwnerRoleId);
    int bestPosition = -1;
    QColor best;

    for (const RoleDef& r : session_->roles()) {
        if (r.color == 0) continue;
        if (!(info_.roles.contains(r.id) || (owner && r.isOwner()))) continue;
        if (r.position > bestPosition) { bestPosition = r.position; best = QColor::fromRgb(r.color); }
    }
    return best;
}

void MemberCardView::rebuildPills() {
    // Taken out at once and deleted later: this may run from a click on one of them.
    QLayout* groups = pills_->layout();
    while (QLayoutItem* item = groups->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    QVector<RoleDef> roles = session_->roles();
    std::sort(roles.begin(), roles.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });

    // Each divider heads the roles below it, down to the next one; the
    // roles above the first divider have no heading.
    struct Group {
        QString heading;
        QVector<RoleDef> roles;
    };
    QVector<Group> all{ Group{} };
    QVector<quint64> offered;

    const bool mayChange = actionsEnabled_ && info_.userId != 0 && !info_.remote && session_->mayChangeRolesOf(info_.userId, info_.roles);
    for (const RoleDef& r : roles) {
        if (r.divider) {
            all.append(Group{ r.name, {} });
            continue;
        }
        if (r.isEveryone()) continue;

        if (info_.roles.contains(r.id)) all.last().roles.append(r);
        else if (mayChange && session_->mayGive(r)) offered.append(r.id);
    }
    all.erase(std::remove_if(all.begin(), all.end(), [](const Group& g) { return g.roles.isEmpty(); }), all.end());

    // Folded, the first group shows and the rest are counted.
    int hidden = 0;
    for (int i = 1; i < all.size(); ++i) hidden += all.at(i).roles.size();
    const int shown = expanded_ || hidden == 0 ? int(all.size()) : std::min<int>(1, int(all.size()));

    const quint64 member = info_.userId;
    QWidget* lastFlow = nullptr;

    for (int i = 0; i < shown; ++i) {
        const Group& group = all.at(i);
        if (!group.heading.isEmpty()) groups->addWidget(RolePill::dividerHeading(group.heading, pills_));

        auto* flow = new QWidget(pills_);
        flow->setObjectName("memberCardPills");
        new FlowLayout(flow, 6);

        for (const RoleDef& r : group.roles) {
            std::function<void()> remove;
            if (mayChange && session_->mayTake(r)) {
                const quint64 roleId = r.id;
                remove = [this, member, roleId] { emit roleRemoveRequested(member, roleId); };
            }
            flow->layout()->addWidget(new RolePill(r.name, r.color ? QColor::fromRgb(r.color) : QColor(), remove, flow));
        }

        groups->addWidget(flow);
        lastFlow = flow;
    }

    // "+N" or "Show less", and the "+", after the last chip shown.
    const bool fold = hidden > 0;
    const bool add = mayChange && !offered.isEmpty();
    if ((fold || add) && !lastFlow) {
        lastFlow = new QWidget(pills_);
        lastFlow->setObjectName("memberCardPills");
        new FlowLayout(lastFlow, 6);
        groups->addWidget(lastFlow);
    }

    if (fold) {
        auto* more = new QPushButton(expanded_ ? tr("button.showFewerRoles") : tr("button.moreRoles").arg(hidden), lastFlow);
        more->setObjectName("memberCardMore");
        more->setCursor(Qt::PointingHandCursor);
        connect(more, &QPushButton::clicked, this, [this] {
            expanded_ = !expanded_;
            rebuildPills();
        });
        lastFlow->layout()->addWidget(more);
    }

    if (add) {
        auto* plus = new QPushButton(QStringLiteral("+"), lastFlow);
        plus->setObjectName("memberCardAdd");
        plus->setCursor(Qt::PointingHandCursor);
        plus->setToolTip(tr("tooltip.addRole"));
        plus->setAccessibleName(tr("tooltip.addRole"));
        connect(plus, &QPushButton::clicked, this, [this, plus] { openPicker(plus); });
        lastFlow->layout()->addWidget(plus);
    }

    pills_->setVisible(groups->count() > 0);

    // Added to a card already on screen, the new chips are only shown at the
    // next turn of the event loop, and until then the layout leaves them out:
    // shown now, so the card is measured with them in it.
    if (isVisible())
        for (QWidget* w : pills_->findChildren<QWidget*>())
            if (!w->testAttribute(Qt::WA_WState_ExplicitShowHide)) w->show();

    fitToContents();
}

void MemberCardView::fitToContents() {
    // Measured now, not at the next event, and the window sized to it: a
    // window grows with what is in it by itself, but never shrinks.
    pills_->layout()->activate();
    layout()->activate();
    adjustSize();

    QWidget* top = window();
    if (top == this) return;

    if (top->layout()) top->layout()->activate();
    top->adjustSize();
}

void MemberCardView::openPicker(QWidget* anchor) {
    if (!picker_) {
        picker_ = new RolePicker(this);

        // One request to the server for each role ticked, one after another.
        connect(picker_, &RolePicker::picked, this, [this](const QVector<quint64>& roleIds) {
            const quint64 member = info_.userId;
            for (quint64 roleId : roleIds) emit roleAddRequested(member, roleId);
        });
    }

    // Worked out again on each opening: roles and rights may have changed since the card was filled.
    QVector<quint64> offered;
    if (info_.userId != 0 && session_->mayChangeRolesOf(info_.userId, info_.roles))
        for (const RoleDef& r : session_->roles())
            if (!r.isEveryone() && !info_.roles.contains(r.id) && session_->mayGive(r)) offered.append(r.id);

    picker_->popUp(session_->roles(), offered, QRect(anchor->mapToGlobal(QPoint(0, 0)), anchor->size()));
}

void MemberCardView::setRoles(const QVector<quint64>& roles) {
    if (roles == info_.roles) return;

    info_.roles = roles;
    rebuildPills();
    update();
}

void MemberCardView::replaceMovie(PictureMovie*& movie, const QByteArray& gif) {
    delete movie;
    movie = nullptr;
    if (gif.isEmpty() || !PictureMovie::playable(gif)) return;

    movie = new PictureMovie(gif, this);
    connect(movie, &PictureMovie::frameChanged, this, qOverload<>(&QWidget::update));
    if (isVisible() && moving()) movie->start();
}

void MemberCardView::refreshImages() {
    banner_ = bannerOverride_;
    QByteArray bannerBytes = bannerOverrideGif_;

    if (banner_.isNull() && !info_.bannerHash.isEmpty()) {
        const QString stored = synapsys::utils::AvatarStore::instance().get(info_.bannerHash);
        if (!stored.isEmpty()) {
            // Through the one strict decoder, like every picture from the roster.
            bannerBytes = QByteArray::fromBase64(stored.toLatin1());
            const QImage decoded = AvatarCache::decodeUntrusted(bannerBytes);
            if (!decoded.isNull()) banner_ = QPixmap::fromImage(decoded);
            else bannerBytes.clear();
        }
    }

    replaceMovie(bannerMovie_, banner_.isNull() ? QByteArray() : bannerBytes);
    update();
}

void MemberCardView::showEvent(QShowEvent* event) {
    QFrame::showEvent(event);
    if (moving()) {
        if (bannerMovie_) bannerMovie_->start();
        if (avatarMovie_) avatarMovie_->start();
    }
    refreshTimeout();
}

void MemberCardView::hideEvent(QHideEvent* event) {
    QFrame::hideEvent(event);
    saveNote();
    if (bannerMovie_) bannerMovie_->stop();
    if (avatarMovie_) avatarMovie_->stop();
    timeoutTick_->stop();

    // Closed open, it opens again folded.
    if (expanded_) {
        expanded_ = false;
        rebuildPills();
    }
}

void MemberCardView::setInfo(const Info& info) {
    // What was typed about the last member goes to them, before the card is someone else's.
    saveNote();

    // Every card opens folded.
    expanded_ = false;
    info_ = info;

    // Notes are kept by this server's user ids: none for someone it does not hold.
    noteFor_ = info_.remote ? 0 : info_.userId;
    {
        QSignalBlocker quiet(note_);
        note_->setPlainText(synapsys::network::MemberNotes::instance().note(QString::number(info_.userId)));
    }

    showNames();
    rebuildPills();

    setBio(info_.bio);
    setCustomStatus(info_.customStatus);
    since_->setText(info_.createdAt.isValid()
        ? tr("label.memberSince").arg(DateTimeFormat::instance().formatDate(info_.createdAt.toLocalTime().date()))
        : QString());
    since_->setVisible(info_.createdAt.isValid());

    updateButtons();
    refreshTimeout();
    refreshOwnPresence();
    refreshImages();
    adjustSize();
}

void MemberCardView::setTimedOutUntil(qint64 untilMs) {
    if (untilMs == info_.timedOutUntil) return;
    info_.timedOutUntil = untilMs;
    refreshTimeout();
    fitToContents();
}

void MemberCardView::refreshTimeout() {
    using namespace synapsys::model;
    const qint64 left = info_.timedOutUntil - QDateTime::currentMSecsSinceEpoch();
    const bool timedOut = info_.userId != 0 && !info_.banned && left > 0;
    timeout_->setVisible(timedOut);
    if (!timedOut) {
        timeoutTick_->stop();
        return;
    }

    const qint64 minutes = std::max<qint64>(1, (left + 59999) / 60000);
    const QString length = minutes < 60 ? tr("label.leftMinutes").arg(minutes)
                         : minutes < 48 * 60 ? tr("label.leftHours").arg((minutes + 59) / 60)
                         : tr("label.leftDays").arg((minutes + 1439) / 1440);
    timeoutText_->setText(tr("label.cardTimedOut").arg(length));

    const QColor amber = synapsys::theme::ThemeColors::instance().color(QStringLiteral("status-idle"));
    timeoutIcon_->setPixmap(synapsys::ui::clockGlyph(15, amber, devicePixelRatioF()));

    // Ended early by whoever may time them out, as the server checks it.
    const bool self = static_cast<qint64>(info_.userId) == session_->user().userId();
    endTimeout_->setVisible(actionsEnabled_ && !self && !info_.remote && session_->can(TimeoutMembers) && session_->outranks(info_.roles));

    if (!timeoutTick_->isActive() && isVisible()) timeoutTick_->start();
}

QRectF MemberCardView::presenceDot() const {
    // Set into the avatar's corner, where a 45 degree line leaves the circle; with the ring around it.
    const QRect avatarRect(kPad, kBannerHeight - kAvatar / 2, kAvatar, kAvatar);
    const qreal corner = kAvatar * 0.853;
    return QRectF(avatarRect.left() + corner - kDot / 2.0 - 4, avatarRect.top() + corner - kDot / 2.0 - 4, kDot + 8, kDot + 8);
}

bool MemberCardView::presenceClickable() const {
    return actionsEnabled_ && info_.userId != 0 && static_cast<qint64>(info_.userId) == session_->user().userId();
}

void MemberCardView::mouseReleaseEvent(QMouseEvent* event) {
    // One's own dot: the menu the sidebar gives on a right click, under it.
    if (event->button() == Qt::LeftButton && presenceClickable() && presenceDot().contains(event->position())) {
        const QPoint under = mapToGlobal(presenceDot().bottomLeft().toPoint());
        PresenceMenu::popUp(this, under, session_->presenceChoice(), [this](synapsys::model::Presence p) { emit presenceChosen(p); });
        return;
    }
    QFrame::mouseReleaseEvent(event);
}

void MemberCardView::mouseMoveEvent(QMouseEvent* event) {
    const bool over = presenceClickable() && presenceDot().contains(event->position());
    if (over) setCursor(Qt::PointingHandCursor);
    else unsetCursor();
    QFrame::mouseMoveEvent(event);
}

bool MemberCardView::event(QEvent* event) {
    if (event->type() == QEvent::ToolTip && presenceClickable()) {
        auto* help = static_cast<QHelpEvent*>(event);
        if (presenceDot().contains(help->pos())) {
            QToolTip::showText(help->globalPos(), PresenceMenu::description(session_->presenceChoice()) + QStringLiteral("\n")
                                                      + tr("tooltip.changePresence"), this);
            return true;
        }
    }
    return QFrame::event(event);
}

void MemberCardView::refreshOwnPresence() {
    const bool self = info_.userId != 0 && static_cast<qint64>(info_.userId) == session_->user().userId();
    if (!self) return;

    const synapsys::model::Presence shown = session_->shownPresence();
    info_.mark = PresenceMenu::markFor(shown);
    update();
}

void MemberCardView::setBannerOverride(const QPixmap& banner, const QByteArray& gif) {
    bannerOverride_ = banner;
    bannerOverrideGif_ = banner.isNull() ? QByteArray() : gif;
    refreshImages();
}

void MemberCardView::setAvatarOverride(const QPixmap& avatar, const QByteArray& gif) {
    avatarOverride_ = avatar;
    replaceMovie(avatarMovie_, avatar.isNull() ? QByteArray() : gif);
    update();
}

void MemberCardView::showNames() {
    name_->setText(info_.displayName.isEmpty() ? info_.username : info_.displayName);
    handle_->setText(info_.username);
    handle_->setVisible(!info_.displayName.isEmpty());

    // The copy button follows the username: under a display name, or the name itself.
    QHBoxLayout* row = info_.displayName.isEmpty() ? nameRow_ : handleRow_;
    if (row->indexOf(copyId_) < 0) {
        (row == nameRow_ ? handleRow_ : nameRow_)->removeWidget(copyId_);
        row->insertWidget(1, copyId_, 0, Qt::AlignVCenter);
    }
}

void MemberCardView::setDisplayName(const QString& displayName) {
    info_.displayName = displayName;
    showNames();
    adjustSize();
    update();
}

void MemberCardView::setUsername(const QString& username) {
    info_.username = username;
    showNames();
    adjustSize();
    update();
}

void MemberCardView::setBio(const QString& bio) {
    info_.bio = bio;
    bio_->setText(bio);
    bio_->setVisible(!bio.isEmpty());
    adjustSize();
}

void MemberCardView::setCustomStatus(const QString& status) {
    info_.customStatus = status;
    layoutStatus();
    adjustSize();
    update();
}

void MemberCardView::layoutStatus() {
    auto* v = static_cast<QVBoxLayout*>(layout());
    const int avatarBottom = kBannerHeight + kAvatar / 2;
    const QString text = info_.customStatus.trimmed();

    if (text.isEmpty()) {
        bubble_ = QRect();
        status_->hide();
        v->setContentsMargins(kPad, avatarBottom + 12, kPad, kPad);
        return;
    }

    // As wide as the text needs, up to the card's edge; a few lines at most.
    const int maxText = kWidth - kPad - kBubbleX - 2 * kBubblePadX;
    int widest = 0;
    const QString wrapped = wrapLines(text, status_->font(), maxText, kBubbleLines, &widest);
    const int lines = int(wrapped.count(QLatin1Char('\n'))) + 1;
    const QFontMetrics fm(status_->font());
    const QSize textSize(std::min(maxText, widest + 1), lines * fm.lineSpacing());

    // Just under the banner's edge, level with the avatar's upper half.
    bubble_ = QRect(kBubbleX, kBannerHeight + 6, textSize.width() + 2 * kBubblePadX, textSize.height() + 2 * kBubblePadY);
    status_->setText(wrapped);

    // A tooltip decides for itself whether it is rich text; escaped, it never is.
    status_->setToolTip(QStringLiteral("<p style=\"white-space:pre-wrap\">%1</p>").arg(text.toHtmlEscaped()));
    status_->setGeometry(bubble_.adjusted(kBubblePadX, kBubblePadY, -kBubblePadX, -kBubblePadY));
    status_->show();
    status_->raise();
    v->setContentsMargins(kPad, std::max(avatarBottom, bubble_.bottom()) + 12, kPad, kPad);
}

void MemberCardView::setActionsEnabled(bool enabled) {
    actionsEnabled_ = enabled;
    updateButtons();
    rebuildPills();
}

void MemberCardView::updateButtons() {
    // Nobody messages themselves, or someone who is banned; one's own card
    // offers the profile instead.
    const bool self = static_cast<qint64>(info_.userId) == session_->user().userId();

    const bool message = actionsEnabled_ && !self && !info_.banned && info_.userId != 0 && (!info_.remote || info_.remote->message);
    const bool block = actionsEnabled_ && !self && info_.userId != 0;
    message_->setVisible(message);
    block_->setVisible(block);
    block_->parentWidget()->setVisible(message || block);
    refreshBlock();

    // Notes are about other people, and there is nowhere to keep one until the account's key is known.
    const bool notes = actionsEnabled_ && !self && info_.userId != 0 && !info_.remote && synapsys::network::MemberNotes::instance().isOpen();
    noteHeading_->setVisible(notes);
    note_->setVisible(notes);
    edit_->setVisible(actionsEnabled_ && self && info_.userId != 0);

    copyId_->setVisible(mayCopyId());
}

bool MemberCardView::mayCopyId() const {
    // A moderator's, on every card, their own included; never on a preview.
    return actionsEnabled_ && info_.userId != 0 && !info_.remote && session_->mayOpenMembersPage();
}

QString MemberCardView::blockKey() const {
    return info_.remote ? info_.remote->blockKey : QString::number(info_.userId);
}

void MemberCardView::contextMenuEvent(QContextMenuEvent* event) {
    // Read now: the menu runs its own loop, and the card may be refilled before it closes.
    const QString userId = QString::number(info_.userId);

    synapsys::ui::Menu menu(this);
    const QAction* copy = mayCopyId() ? menu.addAction(synapsys::ui::menuIcon(u"id"), tr("action.copyUserId")) : nullptr;
    // Add friend (17h): hidden for a friend, for oneself and when friends are not wired.
    if (info_.remote) synapsys::ui::friends::addEntry(menu, info_.remote->fp, info_.remote->userId, info_.remote->username, info_.remote->alias);
    else if (info_.userId != 0) synapsys::ui::friends::addEntry(menu, QString(), userId, QString(), QString());
    if (extendMenu_ && actionsEnabled_ && info_.userId != 0 && !info_.remote) extendMenu_(menu, info_.userId);
    if (menu.isEmpty()) {
        QFrame::contextMenuEvent(event);
        return;
    }
    if (const QAction* picked = menu.exec(event->globalPos()); picked && picked == copy) QApplication::clipboard()->setText(userId);
}

bool MemberCardView::moving() const {
    return !synapsys::theme::DisplayPrefs::instance().reduceMotion() || underMouse();
}

void MemberCardView::enterEvent(QEnterEvent* event) {
    QFrame::enterEvent(event);
    if (bannerMovie_) bannerMovie_->start();
    if (avatarMovie_) avatarMovie_->start();
    update();
}

void MemberCardView::leaveEvent(QEvent* event) {
    QFrame::leaveEvent(event);
    if (!moving()) {
        if (bannerMovie_) bannerMovie_->stop();
        if (avatarMovie_) avatarMovie_->stop();
    }
    update();
}

void MemberCardView::paintEvent(QPaintEvent* event) {
    // With reduce motion on, the card's pictures move while the pointer is over it.
    const synapsys::theme::DisplayPrefs::Play play(underMouse());
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // From the theme, not from a stylesheet background: that would be a
    // rectangle, and show square in the rounded corners.
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QColor cardColour = colors.color(QStringLiteral("bg-panel"));
    const QColor text = palette().text().color();

    // The card itself: rounded, in the panel colour the theme gives it.
    QPainterPath card;
    card.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), kRadius, kRadius);
    p.fillPath(card, cardColour);

    // The banner, clipped to the top corners: the image, or a band of the
    // role colour, or a hue from the name for someone with neither.
    p.save();
    p.setClipPath(card);
    const QRect bannerRect(0, 0, width(), kBannerHeight);
    if (!banner_.isNull()) {
        const QImage frame = bannerMovie_ && moving() ? bannerMovie_->currentImage() : QImage();
        const QPixmap source = frame.isNull() ? banner_ : QPixmap::fromImage(frame);
        const QPixmap scaled = source.scaled(bannerRect.size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        p.drawPixmap(bannerRect.topLeft() + QPoint((bannerRect.width() - scaled.width()) / 2, (bannerRect.height() - scaled.height()) / 2), scaled);
    } else {
        QColor band = roleColour();
        if (!band.isValid()) {
            static const QColor hues[] = { QColor(0x7f, 0x77, 0xdd), QColor(0x1d, 0x9e, 0x75), QColor(0xd8, 0x5a, 0x30),
                                           QColor(0xd4, 0x53, 0x7e), QColor(0x37, 0x8a, 0xdd), QColor(0xba, 0x75, 0x17) };
            band = hues[qHash(info_.username) % (sizeof(hues) / sizeof(hues[0]))];
        }
        p.fillRect(bannerRect, band.darker(115));
    }
    p.restore();

    // The avatar straddles the banner's bottom edge, ringed with the card colour.
    const QRect avatarRect(kPad, kBannerHeight - kAvatar / 2, kAvatar, kAvatar);
    p.setPen(Qt::NoPen);
    p.setBrush(cardColour);
    p.drawEllipse(avatarRect.adjusted(-kRing, -kRing, kRing, kRing));

    if (avatarOverride_.isNull()) {
        p.drawPixmap(avatarRect, MemberItemDelegate::avatarFor(info_.username, info_.avatarBase64, kAvatar, QColor(), cardColour));
    } else {
        // A picture chosen but not yet uploaded: clipped round, like the real one will be.
        p.save();
        QPainterPath clip;
        clip.addEllipse(avatarRect);
        p.setClipPath(clip);
        const QImage frame = avatarMovie_ && moving() ? avatarMovie_->currentImage() : QImage();
        const QPixmap source = frame.isNull() ? avatarOverride_ : QPixmap::fromImage(frame);
        p.drawPixmap(avatarRect, source.scaled(avatarRect.size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
        p.restore();
    }

    // Presence, set into the avatar's corner on a ring of the card colour;
    // grey for someone not connected. None for someone this server does not hold: it is not known here (17h-fix).
    const PresenceAvatar::Mark mark = info_.banned ? PresenceAvatar::Mark::Banned : info_.mark;
    const QRectF dot = presenceDot().adjusted(4, 4, -4, -4);
    if (!info_.remote) {
        p.setBrush(cardColour);
        p.drawEllipse(dot.adjusted(-4, -4, 4, 4));
        if (mark == PresenceAvatar::Mark::None) {
            p.setBrush(PresenceAvatar::offline());
            p.drawEllipse(dot);
        } else {
            PresenceAvatar::drawMark(&p, dot, mark, false, cardColour);
        }
    }

    // The status as a thought bubble: two small circles rising from the
    // avatar, then the bubble with the text in it.
    if (!bubble_.isEmpty()) {
        const QColor fill = mix(cardColour, text, 0.07);
        const QColor edge = mix(cardColour, text, 0.16);
        p.setPen(QPen(edge, 1));
        p.setBrush(fill);
        p.drawEllipse(QPointF(bubble_.left() - 5, bubble_.top() - 13), 3, 3);
        p.drawEllipse(QPointF(bubble_.left() + 4, bubble_.top() - 5), 5.5, 5.5);
        p.drawRoundedRect(QRectF(bubble_).adjusted(0.5, 0.5, -0.5, -0.5), 9, 9);
    }

    QPen border(colors.color(QStringLiteral("border")));
    p.setPen(border);
    p.setBrush(Qt::NoBrush);
    p.drawPath(card);

    QFrame::paintEvent(event);
}

void MemberCardView::saveNote() {
    if (!noteSave_->isActive() || noteFor_ == 0) return;
    noteSave_->stop();
    synapsys::network::MemberNotes::instance().setNote(QString::number(noteFor_), note_->toPlainText());
}

void MemberCardView::refreshBlock() {
    // Blocking is a warning's red; unblocking is plain.
    const bool blocked = synapsys::network::BlockedUsers::instance().contains(blockKey());
    block_->setText(blocked ? tr("button.unblockMember") : tr("button.blockMember"));

    const char* style = blocked ? "secondary" : "destructive";
    if (block_->property("class").toString() != QLatin1String(style)) {
        block_->setProperty("class", style);
        block_->style()->unpolish(block_);
        block_->style()->polish(block_);
    }
}
