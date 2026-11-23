/**
 * @file FriendsView.cpp
 * @brief Implementation of FriendsView.h.
 * @author SashexSRB
 */

#include "FriendsView.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Avatars.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/elements/Plexus/PlexusBadge.h"
#include "src/media/AvatarCache.h"

#include <QCollator>
#include <QContextMenuEvent>
#include <QEvent>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QCursor>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>

using synapsys::ui::friends::Presence;
using synapsys::ui::friends::text;

namespace {
    /** @brief The board's rows: 52 px, 8 px in, 10 px between their parts, 2 px apart; the picture 34 px. */
    constexpr int kRowHeight = 52;
    constexpr int kRowInset = 8;
    constexpr int kRowGap = 10;
    constexpr int kRowsApart = 2;
    constexpr int kPicture = 34;

    /** @brief A heading's room over and under its words, and how far in it starts (the board's 10 px 6 px 4 px). */
    constexpr int kHeadingTop = 10;
    constexpr int kHeadingBottom = 4;
    constexpr int kHeadingInset = 6;

    /** @brief A row's buttons: 32 px square for Message and More; the pending ones 12 px in, 6 px apart. */
    constexpr int kButton = 32;
    constexpr int kButtonPad = 12;
    constexpr int kButtonsApart = 6;

    /** @brief The presence dot (11 px with a 2 px ring) and the server's badge (15 px, 2 px ring) on a row's picture. */
    constexpr int kDot = 11;
    constexpr int kBadge = 15;

    const synapsys::theme::ThemeColors& colors() {
        return synapsys::theme::ThemeColors::instance();
    }

    QColor presenceColor(Presence presence) {
        switch (presence) {
            case Presence::Online: return colors().color(QStringLiteral("status-online"));
            case Presence::Away:   return colors().color(QStringLiteral("status-idle"));
            default:               return colors().color(QStringLiteral("status-offline"));
        }
    }

    /** @return Whether @p f matches what is searched: its shown name, username, nickname or server, any case. */
    bool matches(const QString& needle, const QString& shown, const QString& username, const QString& alias) {
        if (needle.isEmpty()) return true;
        return shown.contains(needle, Qt::CaseInsensitive) || username.contains(needle, Qt::CaseInsensitive)
            || alias.contains(needle, Qt::CaseInsensitive);
    }
}

// --- FriendsList -----------------------------------------------------------------------------------------------------

FriendsList::FriendsList(QWidget* parent) : QAbstractScrollArea(parent) {
    setObjectName(QStringLiteral("friendsList"));
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setMouseTracking(true);
    viewport()->setAutoFillBackground(false);
    viewport()->setAttribute(Qt::WA_TranslucentBackground, true);
    verticalScrollBar()->setSingleStep(kRowHeight / 2);

    // Pictures are decoded off the paint, then drawn again; a theme's colors too.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, viewport(), [this] { viewport()->update(); });
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, viewport(), [this] { viewport()->update(); });
}

void FriendsList::setLookSource(std::function<Look(const QString&, const QString&)> lookOf) {
    lookOf_ = std::move(lookOf);
    viewport()->update();
}

void FriendsList::setRows(const QVector<Friend>& friends, const QVector<Pending>& pending, const QVector<Row>& rows) {
    friends_ = friends;
    pending_ = pending;
    rows_ = rows;

    // Each row's place: headings as tall as their words and the board's padding, the others 52 px; 2 px between.
    const QFontMetrics heading(synapsys::theme::textFont(synapsys::theme::Text::Label, font()));
    int y = 0;
    for (Row& row : rows_) {
        row.top = y;
        row.height = row.kind == Row::Kind::Heading ? kHeadingTop + heading.height() + kHeadingBottom : kRowHeight;
        y += row.height + kRowsApart;
    }
    contentHeight_ = std::max(0, y - kRowsApart);

    hoverRow_ = -1;
    hoverPart_ = Part::None;
    pressRow_ = -1;
    refitScroll();
    viewport()->update();
}

void FriendsList::setEmptyText(const QString& title, const QString& line) {
    emptyTitle_ = title;
    emptyLine_ = line;
    viewport()->update();
}

void FriendsList::setSelectedKey(const QString& key) {
    if (key == selected_) return;
    selected_ = key;
    viewport()->update();
}

void FriendsList::refitScroll() {
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, std::max(0, contentHeight_ - viewport()->height()));
}

void FriendsList::resizeEvent(QResizeEvent* event) {
    QAbstractScrollArea::resizeEvent(event);
    refitScroll();
}

void FriendsList::changeEvent(QEvent* event) {
    // A new text size: the headings' height with it.
    if (event->type() == QEvent::FontChange) setRows(friends_, pending_, rows_);
    QAbstractScrollArea::changeEvent(event);
}

QRect FriendsList::rowRect(const Row& row) const {
    return QRect(0, row.top - verticalScrollBar()->value(), viewport()->width(), row.height);
}

int FriendsList::rowAt(int y) const {
    const int at = y + verticalScrollBar()->value();
    // The rows are in order: the first that ends below the point, if it starts above it.
    const auto it = std::lower_bound(rows_.cbegin(), rows_.cend(), at, [](const Row& r, int v) { return r.top + r.height <= v; });
    if (it == rows_.cend() || it->top > at) return -1;
    return int(it - rows_.cbegin());
}

QPair<QString, QString> FriendsList::personOf(const Row& row) const {
    if (row.kind == Row::Kind::Friend && row.index >= 0 && row.index < friends_.size())
        return { friends_[row.index].fp, friends_[row.index].userId };
    if ((row.kind == Row::Kind::Incoming || row.kind == Row::Kind::Outgoing) && row.index >= 0 && row.index < pending_.size())
        return { pending_[row.index].fp, pending_[row.index].userId };
    return {};
}

QVector<FriendsList::Button> FriendsList::buttonsOf(const Row& row, const QRect& rect) const {
    QVector<Button> out;
    const int top = rect.center().y() - kButton / 2 + 1;
    int right = rect.right() - kRowInset + 1;

    if (row.kind == Row::Kind::Friend) {
        // More at the right end, Message 10 px before it; none for an account that is gone.
        out.append({ Part::More, QRect(right - kButton, top, kButton, kButton), QString() });
        right -= kButton + kRowGap;
        if (row.index >= 0 && row.index < friends_.size() && friends_[row.index].reach != synapsys::ui::friends::Reach::Gone)
            out.append({ Part::Message, QRect(right - kButton, top, kButton, kButton), QString() });
        return out;
    }
    if (row.kind == Row::Kind::Heading) return out;

    // Pending: Accept, Ignore and Block coming in; Cancel going out. Each as wide as its words and 12 px either side.
    const QFont words = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
    QFont bold = words;
    bold.setWeight(QFont::DemiBold);
    QVector<QPair<Part, QString>> wanted;
    if (row.kind == Row::Kind::Incoming)
        wanted = { { Part::Block, text("button.block") }, { Part::Ignore, text("button.ignore") }, { Part::Accept, text("button.accept") } };
    else
        wanted = { { Part::Cancel, text("button.cancelRequest") } };
    for (const auto& [part, label] : std::as_const(wanted)) {
        const int w = QFontMetrics(part == Part::Accept ? bold : words).horizontalAdvance(label) + 2 * kButtonPad;
        out.append({ part, QRect(right - w, top, w, kButton), label });
        right -= w + kButtonsApart;
    }
    return out;
}

QPair<int, FriendsList::Part> FriendsList::hit(const QPoint& pos) const {
    const int row = rowAt(pos.y());
    if (row < 0 || rows_[row].kind == Row::Kind::Heading) return { row, Part::None };
    for (const Button& b : buttonsOf(rows_[row], rowRect(rows_[row])))
        if (b.rect.contains(pos)) return { row, b.part };
    return { row, Part::Body };
}

QRect FriendsList::partRect(int row, Part part) const {
    if (row < 0 || row >= rows_.size()) return {};
    if (part == Part::Body) return rowRect(rows_[row]);
    for (const Button& b : buttonsOf(rows_[row], rowRect(rows_[row])))
        if (b.part == part) return b.rect;
    return {};
}

QString FriendsList::keyAt(int row) const {
    if (row < 0 || row >= rows_.size() || rows_[row].kind == Row::Kind::Heading) return {};
    const auto [fp, userId] = personOf(rows_[row]);
    return fp + QLatin1Char('/') + userId;
}

QStringList FriendsList::rowTexts(int row) const {
    if (row < 0 || row >= rows_.size()) return {};
    const Row& r = rows_[row];
    if (r.kind == Row::Kind::Heading) return { r.heading };
    if (r.kind == Row::Kind::Friend) {
        const Friend& f = friends_[r.index];
        const Look look = lookOf_ ? lookOf_(f.fp, f.userId) : Look{};
        QStringList out{ synapsys::ui::friends::shownName(f, look), synapsys::ui::friends::address(f) };
        if (f.verified) out << text("label.verified");
        out << synapsys::ui::friends::subLine(f);
        return out;
    }
    const Pending& p = pending_[r.index];
    const QString addr = synapsys::ui::friends::address(p.username, p.alias);
    QStringList out{ p.username, r.kind == Row::Kind::Incoming ? text("label.wantsToBeFriends").arg(addr) : text("label.requestSent").arg(addr) };
    for (const Button& b : buttonsOf(r, rowRect(r))) out << b.text;
    return out;
}

void FriendsList::paintPicture(QPainter& p, const QRect& box, const QString& name, const QString& alias, const Look& look, bool dot,
                               Presence presence) const {
    p.drawPixmap(box, synapsys::ui::avatar::of(name, look.picture, box.width(), false, look.pictureKey));
    const QColor ring = colors().color(QStringLiteral("bg-panel"));

    // A linked server's person: their server's badge out past the corner (the board's -3 px).
    if (!alias.isEmpty()) {
        const QRectF badge(box.right() + 1 + 3 - kBadge, box.bottom() + 1 + 3 - kBadge, kBadge, kBadge);
        synapsys::ui::plexus::paintBadge(&p, badge, alias, 4, ring, 2);
        return;
    }
    if (!dot) return;

    // Someone here: their presence, 11 px with a 2 px ring of the panel (the board's -2 px).
    const QRectF mark(box.right() + 1 + 2 - kDot, box.bottom() + 1 + 2 - kDot, kDot, kDot);
    p.setPen(Qt::NoPen);
    p.setBrush(ring);
    p.drawEllipse(mark);
    p.setBrush(presenceColor(presence));
    p.drawEllipse(mark.adjusted(2, 2, -2, -2));
}

void FriendsList::paintEvent(QPaintEvent*) {
    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal ratio = devicePixelRatioF();

    // Nothing to show: a title and a line in the middle.
    if (rows_.isEmpty()) {
        if (emptyTitle_.isEmpty()) return;
        const QRect area = viewport()->rect().adjusted(24, 0, -24, 0);
        const QFont title = synapsys::theme::textFont(synapsys::theme::Text::Heading, font());
        const QFont line = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
        const QFontMetrics tm(title), lm(line);
        const QRect lineBox = lm.boundingRect(QRect(0, 0, area.width(), 10000), Qt::AlignHCenter | Qt::TextWordWrap, emptyLine_);
        const int total = tm.height() + 8 + lineBox.height();
        int y = area.center().y() - total / 2;
        p.setFont(title);
        p.setPen(colors().color(QStringLiteral("text-bright")));
        p.drawText(QRect(area.left(), y, area.width(), tm.height()), Qt::AlignHCenter | Qt::AlignVCenter,
                   tm.elidedText(emptyTitle_, Qt::ElideRight, area.width()));
        y += tm.height() + 8;
        p.setFont(line);
        p.setPen(colors().color(QStringLiteral("text-muted")));
        p.drawText(QRect(area.left(), y, area.width(), lineBox.height()), Qt::AlignHCenter | Qt::TextWordWrap, emptyLine_);
        return;
    }

    const QFont headingFont = synapsys::theme::textFont(synapsys::theme::Text::Label, font());
    QFont nameFont = synapsys::theme::textFont(synapsys::theme::Text::Body, font());
    nameFont.setWeight(QFont::DemiBold);
    const QFont smallFont = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, font());
    const QFont chipFont = synapsys::theme::textFont(synapsys::theme::Text::Badge, font());
    const QFont buttonFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
    const QFontMetrics nm(nameFont), sm(smallFont), cm(chipFont);

    const int first = std::max(0, rowAt(0));
    for (int i = first; i < rows_.size(); ++i) {
        const Row& row = rows_[i];
        const QRect r = rowRect(row);
        if (r.top() > viewport()->height()) break;
        if (r.bottom() < 0) continue;

        if (row.kind == Row::Kind::Heading) {
            p.setFont(headingFont);
            p.setPen(colors().color(QStringLiteral("text-muted")));
            const QRect words(r.left() + kHeadingInset, r.top() + kHeadingTop, r.width() - 2 * kHeadingInset, QFontMetrics(headingFont).height());
            p.drawText(words, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(headingFont).elidedText(row.heading, Qt::ElideRight, words.width()));
            continue;
        }

        // Who, and whether it is the one picked or pointed at: the raised surface, 8 px corners; a hairline over it.
        const auto [fp, userId] = personOf(row);
        const bool picked = row.kind == Row::Kind::Friend && !selected_.isEmpty() && selected_ == fp + QLatin1Char('/') + userId;
        if (picked || i == hoverRow_) {
            QColor surface = colors().color(QStringLiteral("bg-elevated"));
            if (!picked) surface.setAlphaF(0.6);
            p.setPen(Qt::NoPen);
            p.setBrush(surface);
            p.drawRoundedRect(QRectF(r), 8, 8);
        }
        p.fillRect(QRect(r.left() + 8, r.top(), r.width() - 16, 1), colors().color(QStringLiteral("border-subtle")));

        // The picture, then the words, then the buttons.
        QString name, addr, sub, alias;
        bool verified = false, dot = false;
        Presence presence = Presence::Unknown;
        Look look;
        if (row.kind == Row::Kind::Friend) {
            const Friend& f = friends_[row.index];
            look = lookOf_ ? lookOf_(f.fp, f.userId) : Look{};
            name = synapsys::ui::friends::shownName(f, look);
            addr = synapsys::ui::friends::address(f);
            sub = synapsys::ui::friends::subLine(f);
            alias = synapsys::ui::friends::isLocal(f) ? QString() : (f.alias.isEmpty() ? QStringLiteral("?") : f.alias);
            verified = f.verified;
            dot = synapsys::ui::friends::isLocal(f);
            presence = f.presence == Presence::Unknown ? Presence::Offline : f.presence;
        } else {
            const Pending& pend = pending_[row.index];
            look = lookOf_ ? lookOf_(pend.fp, pend.userId) : Look{};
            name = look.displayName.isEmpty() ? pend.username : look.displayName;
            addr = synapsys::ui::friends::address(pend.username, pend.alias);
            sub = row.kind == Row::Kind::Incoming ? text("label.wantsToBeFriends").arg(addr) : text("label.requestSent").arg(addr);
            alias = pend.fp.isEmpty() ? QString() : (pend.alias.isEmpty() ? QStringLiteral("?") : pend.alias);
            addr.clear();
        }
        const QRect picture(r.left() + kRowInset, r.center().y() - kPicture / 2 + 1, kPicture, kPicture);
        paintPicture(p, picture, name.isEmpty() ? addr : name, alias, look, dot, presence);

        const QVector<Button> buttons = buttonsOf(row, r);
        const int textLeft = picture.right() + 1 + kRowGap;
        const int textRight = (buttons.isEmpty() ? r.right() - kRowInset : buttons.last().rect.left() - kRowGap);
        const int room = std::max(0, textRight - textLeft);
        const int block = nm.height() + 1 + sm.height();
        const int lineTop = r.center().y() - block / 2 + 1;

        // Line one: the name, the address after it (6 px), the Verified chip after that; the address gives way first.
        const int chipW = verified ? 12 + 3 + cm.horizontalAdvance(text("label.verified")) : 0;
        const int addrNeed = addr.isEmpty() ? 0 : sm.horizontalAdvance(addr) + 6;
        const int nameRoom = std::max(std::min(nm.horizontalAdvance(name), room - (chipW ? chipW + 6 : 0)), std::min(room, 40));
        // Whole when it fits (elidedText cuts a name exactly as wide as its room), else cut short.
        const int nameWidth = std::max(0, std::min(nameRoom, room));
        const QString nameShown = nm.horizontalAdvance(name) <= nameWidth ? name : nm.elidedText(name, Qt::ElideRight, nameWidth);
        int x = textLeft;
        p.setFont(nameFont);
        p.setPen(colors().color(QStringLiteral("text-bright")));
        p.drawText(QRect(x, lineTop, nm.horizontalAdvance(nameShown), nm.height()), Qt::AlignLeft | Qt::AlignVCenter, nameShown);
        x += nm.horizontalAdvance(nameShown);
        if (addrNeed) {
            const int addrRoom = std::max(0, textLeft + room - x - 6 - (chipW ? chipW + 6 : 0));
            const QString addrShown = sm.elidedText(addr, Qt::ElideRight, addrRoom);
            if (!addrShown.isEmpty()) {
                p.setFont(smallFont);
                p.setPen(colors().color(QStringLiteral("text-muted")));
                p.drawText(QRect(x + 6, lineTop, sm.horizontalAdvance(addrShown), nm.height()), Qt::AlignLeft | Qt::AlignVCenter, addrShown);
                x += 6 + sm.horizontalAdvance(addrShown);
            }
        }
        if (chipW && x + 6 + chipW <= textLeft + room) {
            x += 6;
            const QColor green = colors().color(QStringLiteral("success-text"));
            p.drawPixmap(QRect(x, lineTop + (nm.height() - 12) / 2, 12, 12), synapsys::ui::iconPixmap(u"shield-check", 12, green, ratio));
            p.setFont(chipFont);
            p.setPen(green);
            p.drawText(QRect(x + 15, lineTop, chipW - 15, nm.height()), Qt::AlignLeft | Qt::AlignVCenter, text("label.verified"));
        }

        // Line two: presence, sharing or what keeps them out of reach, faint as the board has every one of them.
        p.setFont(smallFont);
        p.setPen(colors().color(QStringLiteral("text-faint")));
        p.drawText(QRect(textLeft, lineTop + nm.height() + 1, room, sm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                   sm.elidedText(sub, Qt::ElideRight, room));

        // The buttons: Message on the raised surface, More bare; Accept primary, Ignore and Cancel outlined, Block in red.
        for (const Button& b : buttons) {
            const bool hot = i == hoverRow_ && b.part == hoverPart_;
            const QRectF box = QRectF(b.rect).adjusted(0.5, 0.5, -0.5, -0.5);
            switch (b.part) {
                case Part::Message:
                    p.setPen(Qt::NoPen);
                    p.setBrush(colors().color(hot ? QStringLiteral("border-hover") : QStringLiteral("hover-surface")));
                    p.drawRoundedRect(QRectF(b.rect), 8, 8);
                    p.drawPixmap(QRect(b.rect.center().x() - 7, b.rect.center().y() - 7, 16, 16),
                                 synapsys::ui::iconPixmap(u"dm", 16, colors().color(QStringLiteral("text-primary")), ratio));
                    break;
                case Part::More:
                    if (hot) {
                        p.setPen(Qt::NoPen);
                        p.setBrush(colors().color(QStringLiteral("hover-surface")));
                        p.drawRoundedRect(QRectF(b.rect), 8, 8);
                    }
                    p.drawPixmap(QRect(b.rect.center().x() - 7, b.rect.center().y() - 7, 16, 16),
                                 synapsys::ui::iconPixmap(u"more-vertical", 16,
                                                          colors().color(hot ? QStringLiteral("text-primary") : QStringLiteral("text-muted")), ratio));
                    break;
                case Part::Accept: {
                    p.setPen(Qt::NoPen);
                    p.setBrush(colors().color(hot ? QStringLiteral("accent-hover") : QStringLiteral("accent")));
                    p.drawRoundedRect(QRectF(b.rect), 8, 8);
                    QFont bold = buttonFont;
                    bold.setWeight(QFont::DemiBold);
                    p.setFont(bold);
                    p.setPen(colors().color(QStringLiteral("selected-text")));
                    p.drawText(b.rect, Qt::AlignCenter, b.text);
                    break;
                }
                case Part::Ignore:
                case Part::Cancel:
                    p.setPen(QPen(colors().color(hot ? QStringLiteral("border-hover") : QStringLiteral("border")), 1));
                    p.setBrush(hot ? colors().color(QStringLiteral("hover-surface")) : QColor(Qt::transparent));
                    p.drawRoundedRect(box, 8, 8);
                    p.setFont(buttonFont);
                    p.setPen(colors().color(QStringLiteral("text-primary")));
                    p.drawText(b.rect, Qt::AlignCenter, b.text);
                    break;
                case Part::Block:
                    if (hot) {
                        p.setPen(Qt::NoPen);
                        p.setBrush(colors().color(QStringLiteral("chip-danger-surface")));
                        p.drawRoundedRect(QRectF(b.rect), 8, 8);
                    }
                    p.setFont(buttonFont);
                    p.setPen(colors().color(QStringLiteral("danger")));
                    p.drawText(b.rect, Qt::AlignCenter, b.text);
                    break;
                default:
                    break;
            }
        }
    }
}

void FriendsList::mouseMoveEvent(QMouseEvent* event) {
    const auto [row, part] = hit(event->position().toPoint());
    if (row != hoverRow_ || part != hoverPart_) {
        hoverRow_ = row;
        hoverPart_ = part;
        viewport()->setCursor(part != Part::None ? Qt::PointingHandCursor : Qt::ArrowCursor);
        viewport()->update();
    }
    QAbstractScrollArea::mouseMoveEvent(event);
}

void FriendsList::leaveEvent(QEvent* event) {
    hoverRow_ = -1;
    hoverPart_ = Part::None;
    viewport()->update();
    QAbstractScrollArea::leaveEvent(event);
}

void FriendsList::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return QAbstractScrollArea::mousePressEvent(event);
    const auto [row, part] = hit(event->position().toPoint());
    pressRow_ = row;
    pressPart_ = part;
    event->accept();
}

void FriendsList::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return QAbstractScrollArea::mouseReleaseEvent(event);
    const auto [row, part] = hit(event->position().toPoint());

    // Only where it was pressed: a drag off a button does nothing.
    if (row >= 0 && row == pressRow_ && part == pressPart_ && part != Part::None) act(row, part, event->globalPosition().toPoint());
    pressRow_ = -1;
    pressPart_ = Part::None;
    event->accept();
}

void FriendsList::mouseDoubleClickEvent(QMouseEvent* event) {
    const auto [row, part] = hit(event->position().toPoint());
    if (row >= 0 && part == Part::Body && rows_[row].kind == Row::Kind::Friend) {
        const auto [fp, userId] = personOf(rows_[row]);
        emit messageRequested(fp, userId);
    }
    event->accept();
}

void FriendsList::contextMenuEvent(QContextMenuEvent* event) {
    const int row = rowAt(event->pos().y());
    if (row < 0 || rows_[row].kind != Row::Kind::Friend) return;
    const auto [fp, userId] = personOf(rows_[row]);
    selected_ = fp + QLatin1Char('/') + userId;
    emit friendSelected(fp, userId);
    emit moreRequested(fp, userId, event->globalPos());
}

void FriendsList::act(int row, Part part, const QPoint& globalPos) {
    if (row < 0 || row >= rows_.size()) return;
    const auto [fp, userId] = personOf(rows_[row]);
    if (fp.isEmpty() && userId.isEmpty()) return;

    switch (part) {
        case Part::Body:
            if (rows_[row].kind != Row::Kind::Friend) return;
            selected_ = fp + QLatin1Char('/') + userId;
            viewport()->update();
            emit friendSelected(fp, userId);
            return;
        case Part::Message: emit messageRequested(fp, userId); return;
        case Part::More: {
            // Under the button, as a menu button opens it.
            const QRect b = partRect(row, Part::More);
            emit moreRequested(fp, userId, b.isValid() ? viewport()->mapToGlobal(b.bottomLeft()) : globalPos);
            return;
        }
        case Part::Accept: emit acceptRequested(fp, userId); return;
        case Part::Ignore: emit ignoreRequested(fp, userId); return;
        case Part::Block:  emit blockRequested(fp, userId); return;
        case Part::Cancel: emit cancelRequested(fp, userId); return;
        case Part::None:   return;
    }
}

void FriendsList::step(int by) {
    // The friend rows only; from the picked one, or from the top.
    QVector<int> friendsAt;
    int at = -1;
    for (int i = 0; i < rows_.size(); ++i) {
        if (rows_[i].kind != Row::Kind::Friend) continue;
        const auto [fp, userId] = personOf(rows_[i]);
        if (fp + QLatin1Char('/') + userId == selected_) at = int(friendsAt.size());
        friendsAt << i;
    }
    if (friendsAt.isEmpty()) return;
    const int next = std::clamp(at < 0 ? 0 : at + by, 0, int(friendsAt.size()) - 1);
    const Row& row = rows_[friendsAt[next]];
    const auto [fp, userId] = personOf(row);
    selected_ = fp + QLatin1Char('/') + userId;

    // Into view.
    const int v = verticalScrollBar()->value();
    if (row.top < v) verticalScrollBar()->setValue(row.top);
    else if (row.top + row.height > v + viewport()->height()) verticalScrollBar()->setValue(row.top + row.height - viewport()->height());
    viewport()->update();
    emit friendSelected(fp, userId);
}

void FriendsList::keyPressEvent(QKeyEvent* event) {
    switch (event->key()) {
        case Qt::Key_Down: step(1); return;
        case Qt::Key_Up: step(-1); return;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (!selected_.isEmpty()) {
                const int slash = int(selected_.indexOf(QLatin1Char('/')));
                emit messageRequested(selected_.left(slash), selected_.mid(slash + 1));
            }
            return;
        case Qt::Key_Menu:
            for (int i = 0; i < rows_.size(); ++i) {
                const auto [fp, userId] = personOf(rows_[i]);
                if (rows_[i].kind == Row::Kind::Friend && fp + QLatin1Char('/') + userId == selected_) {
                    act(i, Part::More, QCursor::pos());
                    return;
                }
            }
            return;
        default:
            QAbstractScrollArea::keyPressEvent(event);
    }
}

bool FriendsList::viewportEvent(QEvent* event) {
    if (event->type() == QEvent::ToolTip) {
        auto* help = static_cast<QHelpEvent*>(event);
        const auto [row, part] = hit(help->pos());
        QString tip;
        if (row >= 0 && rows_[row].kind == Row::Kind::Friend) {
            const Friend& f = friends_[rows_[row].index];
            const QString addr = synapsys::ui::friends::address(f);
            // One call each: names stay names.
            if (part == Part::Message) tip = text("tooltip.message").arg(addr);
            else if (part == Part::More) tip = text("tooltip.more").arg(addr);
            else if (part == Part::Body)
                tip = synapsys::ui::friends::shownName(f, lookOf_ ? lookOf_(f.fp, f.userId) : Look{}) + QLatin1Char('\n') + addr
                    + QLatin1Char('\n') + synapsys::ui::friends::subLine(f);
        } else if (row >= 0 && rows_[row].kind != Row::Kind::Heading && part == Part::Body) {
            const Pending& pend = pending_[rows_[row].index];
            tip = synapsys::ui::friends::address(pend.username, pend.alias);
        }
        if (tip.isEmpty()) QToolTip::hideText();
        else QToolTip::showText(help->globalPos(), synapsys::ui::plainToolTip(tip), viewport());
        return true;
    }
    return QAbstractScrollArea::viewportEvent(event);
}

// --- FriendsView -----------------------------------------------------------------------------------------------------

FriendsView::FriendsView(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("friendsView"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    // The board's panel: 12 px in; the search field 36 px with 6 px under it, then the rows.
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(12, 12, 12, 12);
    v->setSpacing(6);

    searchBox_ = new QFrame(this);
    searchBox_->setObjectName(QStringLiteral("friendsSearch"));
    searchBox_->setAttribute(Qt::WA_StyledBackground, true);
    searchBox_->setFixedHeight(36);
    auto* h = new QHBoxLayout(searchBox_);
    h->setContentsMargins(10, 0, 10, 0);
    h->setSpacing(8);
    searchIcon_ = new QLabel(searchBox_);
    searchIcon_->setObjectName(QStringLiteral("friendsSearchIcon"));
    searchIcon_->setFixedSize(15, 15);
    search_ = new QLineEdit(searchBox_);
    search_->setObjectName(QStringLiteral("friendsSearchField"));
    search_->setClearButtonEnabled(true);
    search_->setMaxLength(64);
    h->addWidget(searchIcon_, 0, Qt::AlignVCenter);
    h->addWidget(search_, 1);
    v->addWidget(searchBox_);

    list_ = new FriendsList(this);
    v->addWidget(list_, 1);

    connect(search_, &QLineEdit::textChanged, this, &FriendsView::rebuild);
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, &FriendsView::retranslate);
    retranslate();
}

void FriendsView::setHome(const QString& home) {
    if (home == home_) return;
    home_ = home;
    rebuild();
}

void FriendsView::setLookSource(std::function<Look(const QString&, const QString&)> lookOf) {
    lookOf_ = lookOf;
    list_->setLookSource(std::move(lookOf));
    rebuild();
}

void FriendsView::setNameSource(std::function<QString(const QString&, const QString&)> nameOf) {
    nameOf_ = std::move(nameOf);
    rebuild();
}

void FriendsView::setPeople(const QVector<Friend>& friends, const QVector<Pending>& pending) {
    friends_ = friends;
    pending_ = pending;
    rebuild();
}

void FriendsView::setTab(Tab tab) {
    if (tab == tab_) return;
    tab_ = tab;
    list_->verticalScrollBar()->setValue(0);
    rebuild();
}

int FriendsView::onlineCount() const {
    return int(std::count_if(friends_.cbegin(), friends_.cend(), [](const Friend& f) { return synapsys::ui::friends::isPresent(f); }));
}

void FriendsView::retranslate() {
    search_->setPlaceholderText(text("placeholder.searchFriends"));
    search_->setAccessibleName(text("placeholder.searchFriends"));
    searchIcon_->setPixmap(synapsys::ui::iconPixmap(u"search", 15, synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-faint")),
                                                    devicePixelRatioF()));
    rebuild();
}

void FriendsView::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QFrame::changeEvent(event);
}

void FriendsView::rebuild() {
    using Row = FriendsList::Row;
    const QString needle = search_->text().trimmed();
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    QVector<Row> rows;

    if (tab_ == Tab::Pending) {
        // Coming in first, newest first; then those this account sent.
        QVector<int> in, out;
        for (int i = 0; i < pending_.size(); ++i) {
            const Pending& p = pending_[i];
            if (!matches(needle, p.username, p.username, p.alias)) continue;
            (p.incoming ? in : out) << i;
        }
        auto newest = [this](int a, int b) { return pending_[a].at > pending_[b].at; };
        std::sort(in.begin(), in.end(), newest);
        std::sort(out.begin(), out.end(), newest);
        // One call each: the count as the language writes it.
        if (!in.isEmpty()) {
            rows.append({ Row::Kind::Heading, text("label.incomingHeading").arg(QLocale().toString(int(in.size()))).toUpper(), -1, 0, 0 });
            for (int i : std::as_const(in)) rows.append({ Row::Kind::Incoming, {}, i, 0, 0 });
        }
        if (!out.isEmpty()) {
            rows.append({ Row::Kind::Heading, text("label.sentHeading").arg(QLocale().toString(int(out.size()))).toUpper(), -1, 0, 0 });
            for (int i : std::as_const(out)) rows.append({ Row::Kind::Outgoing, {}, i, 0, 0 });
        }
        list_->setRows(friends_, pending_, rows);
        if (!needle.isEmpty()) list_->setEmptyText(text("label.noMatchTitle"), text("label.noMatch").arg(needle));
        else list_->setEmptyText(text("label.noPendingTitle"), text("label.noPending"));
        return;
    }

    // Friends: here first, then on other servers; by the name shown, as a person reads it.
    QVector<int> here, elsewhere;
    QVector<QString> names(friends_.size());
    for (int i = 0; i < friends_.size(); ++i) {
        const Friend& f = friends_[i];
        Look look;
        if (nameOf_) look.displayName = nameOf_(f.fp, f.userId);
        else if (lookOf_) look = lookOf_(f.fp, f.userId);
        names[i] = synapsys::ui::friends::shownName(f, look);
        if (tab_ == Tab::Online && !synapsys::ui::friends::isPresent(f)) continue;
        if (!matches(needle, names[i], f.username, f.alias)) continue;
        (synapsys::ui::friends::isLocal(f) ? here : elsewhere) << i;
    }
    auto byName = [&names, &collator](int a, int b) { return collator.compare(names[a], names[b]) < 0; };
    std::sort(here.begin(), here.end(), byName);
    std::sort(elsewhere.begin(), elsewhere.end(), byName);

    // One call each: a server name holding "%2" stays a name.
    const QString home = home_.isEmpty() ? text("label.thisServer") : home_;
    if (!here.isEmpty()) {
        rows.append({ Row::Kind::Heading, text("label.onServerHeading").arg(home, QLocale().toString(int(here.size()))).toUpper(), -1, 0, 0 });
        for (int i : std::as_const(here)) rows.append({ Row::Kind::Friend, {}, i, 0, 0 });
    }
    if (!elsewhere.isEmpty()) {
        rows.append({ Row::Kind::Heading, text("label.otherServersHeading").arg(QLocale().toString(int(elsewhere.size()))).toUpper(), -1, 0, 0 });
        for (int i : std::as_const(elsewhere)) rows.append({ Row::Kind::Friend, {}, i, 0, 0 });
    }
    list_->setRows(friends_, pending_, rows);

    if (!needle.isEmpty()) list_->setEmptyText(text("label.noMatchTitle"), text("label.noMatch").arg(needle));
    else if (tab_ == Tab::Online && !friends_.isEmpty()) list_->setEmptyText(text("label.noneOnlineTitle"), text("label.noneOnline"));
    else list_->setEmptyText(text("label.noFriendsTitle"), text("label.noFriends"));
}
