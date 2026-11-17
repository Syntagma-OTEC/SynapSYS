/**
 * @file HubSidePanel.cpp
 * @brief Implementation of HubSidePanel.h.
 * @author SashexSRB
 */

#include "HubSidePanel.h"

#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Avatars.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/ui/components/delegates/UsersItemDelegate.h"
#include "src/ui/components/elements/Plexus/PlexusBadge.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/AvatarStore.h"

#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QEvent>
#include <QHelpEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QStackedWidget>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <optional>

using synapsys::theme::Text;

namespace {
    /** @brief See HubSidePanel::setLocalLooks(). */
    std::function<std::optional<HubSidePanel::LocalLook>(const QString&)>& lookSource() {
        static std::function<std::optional<HubSidePanel::LocalLook>(const QString&)> source;
        return source;
    }
}

/**
 * @class HubPeopleView
 * @brief The members, painted: a group's head (10 px 4 px 4 px in, its badge 14 px) and its rows (34 px), only those
 *        in sight drawn, so a hub of thousands costs a screenful.
 */
class HubPeopleView : public QWidget {
public:
    explicit HubPeopleView(QWidget* parent) : QWidget(parent) {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        // The pointing hand over a member's row: a click opens their card (17h-fix).
        setMouseTracking(true);
        connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this] { update(); });
        all().insert(this);
    }

    ~HubPeopleView() override { all().remove(this); }

    /** @brief Every people view alive, to repaint when this server's members change (HubSidePanel::localLooksChanged()). */
    static QSet<HubPeopleView*>& all() {
        static QSet<HubPeopleView*> views;
        return views;
    }

    void setGroups(const QVector<HubSidePanel::Group>& groups) {
        groups_ = groups;
        int h = 0;
        for (const auto& g : groups_) h += headHeight() + rowHeight() * int(g.people.size());
        setFixedHeight(h);
        update();
    }

    const QVector<HubSidePanel::Group>& groups() const { return groups_; }

    /** @brief Where a right click on a member goes (17g-6a). */
    std::function<void(const HubSidePanel::Person&, const QPoint&)> onMenu;

    /** @brief Where a left click on a member goes, with their row on the screen (17h-fix). */
    std::function<void(const HubSidePanel::Person&, const QRect&)> onClick;

    /** @return The member whose row holds @p y, and the row; nullptr between rows or on a group's head. */
    const HubSidePanel::Person* personAt(int y, QRect* row = nullptr) const {
        int top = 0;
        for (const auto& g : groups_) {
            top += headHeight();
            for (const auto& person : g.people) {
                if (y >= top && y < top + rowHeight()) {
                    if (row) *row = QRect(0, top, width(), rowHeight());
                    return &person;
                }
                top += rowHeight();
            }
        }
        return nullptr;
    }

    /** @return A member's row; empty when not listed. */
    QRect rowOf(const QString& fp, const QString& userId) const {
        int top = 0;
        for (const auto& g : groups_) {
            top += headHeight();
            for (const auto& person : g.people) {
                if (person.fp == fp && person.userId == userId) return QRect(0, top, width(), rowHeight());
                top += rowHeight();
            }
        }
        return {};
    }

    void menuAt(const QPoint& pos, const QPoint& global) {
        const HubSidePanel::Person* person = personAt(pos.y());
        if (person && person->menu && onMenu) onMenu(*person, global);
    }

    void clickAt(const QPoint& pos) {
        QRect row;
        const HubSidePanel::Person* person = personAt(pos.y(), &row);
        if (person && onClick) onClick(*person, QRect(mapToGlobal(row.topLeft()), row.size()));
    }

protected:
    void contextMenuEvent(QContextMenuEvent* event) override {
        menuAt(event->pos(), event->globalPos());
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        const int y = event->position().toPoint().y();
        QRect row;
        const bool over = personAt(y, &row) != nullptr;
        if (over != (cursor().shape() == Qt::PointingHandCursor)) setCursor(over ? Qt::PointingHandCursor : Qt::ArrowCursor);
        // The row under the pointer lit, as the home list lights its own.
        const int was = hoverY_;
        hoverY_ = over ? row.top() : -1;
        if (was != hoverY_) update();
        QWidget::mouseMoveEvent(event);
    }

    void leaveEvent(QEvent* event) override {
        if (hoverY_ >= 0) {
            hoverY_ = -1;
            update();
        }
        QWidget::leaveEvent(event);
    }

    bool event(QEvent* e) override {
        // Where their own status line stands in the hub's detail's place, the detail on hover.
        if (e->type() == QEvent::ToolTip) {
            auto* help = static_cast<QHelpEvent*>(e);
            const HubSidePanel::Person* person = personAt(help->pos().y());
            const std::optional<HubSidePanel::LocalLook> look = person ? lookOf(*person) : std::nullopt;
            if (person && look && !look->customStatus.isEmpty() && !person->sub.isEmpty())
                QToolTip::showText(help->globalPos(), synapsys::ui::plainToolTip(person->sub), this);
            else
                QToolTip::hideText();
            return true;
        }
        return QWidget::event(e);
    }

    void mousePressEvent(QMouseEvent* event) override {
        pressedY_ = event->button() == Qt::LeftButton ? event->position().toPoint().y() : -1;
        QWidget::mousePressEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        // A click: pressed and let go on the same member's row.
        const int y = event->position().toPoint().y();
        const bool same = pressedY_ >= 0 && personAt(pressedY_) != nullptr && personAt(pressedY_) == personAt(y);
        pressedY_ = -1;
        if (event->button() == Qt::LeftButton && same) {
            clickAt(event->position().toPoint());
            event->accept();
            return;
        }
        QWidget::mouseReleaseEvent(event);
    }

    void paintEvent(QPaintEvent* event) override {
        const auto& colors = synapsys::theme::ThemeColors::instance();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRect dirty = event->rect();
        const QFont headFont = [&] {
            QFont f = synapsys::theme::textFont(Text::Badge, font());
            f.setLetterSpacing(QFont::PercentageSpacing, 105);
            return f;
        }();
        int y = 0;
        for (const auto& g : std::as_const(groups_)) {
            const int head = headHeight();
            if (QRect(0, y, width(), head).intersects(dirty)) {
                const QRect badge(8, y + 10 + (head - 14 - 14) / 2, 14, 14);
                synapsys::ui::plexus::paintHubBadge(&p, QRectF(badge), g.server, g.serverKey, g.serverIcon, 3);
                p.setFont(headFont);
                p.setPen(colors.color(QStringLiteral("text-muted")));
                const QRect text(badge.right() + 7, y + 10, std::max(0, width() - badge.right() - 15), head - 14);
                p.drawText(text, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(headFont).elidedText(g.head, Qt::ElideRight, text.width()));
            }
            y += head;
            for (const auto& person : g.people) {
                const int row = rowHeight();
                if (y + row >= dirty.top() && y <= dirty.bottom()) paintPerson(p, QRect(0, y, width(), row), person);
                y += row;
            }
        }
    }

private:
    int headHeight() const { return 10 + QFontMetrics(synapsys::theme::textFont(Text::Badge, font())).height() + 4; }
    /** @brief As tall as a row of the home members list (UsersItemDelegate, 17h-fix). */
    int rowHeight() const { return synapsys::theme::DisplayPrefs::textPx(UsersItemDelegate::kRowHeight); }

    /**
     * @brief One member as the home members list draws one (UsersItemDelegate, 17h-fix): the hover as its stylesheet
     *        insets it, the picture 32 px 10 px in with the presence mark where it is known (this server's members),
     *        faded while away; the name, and under it their own status line where they set one, else the hub's detail.
     */
    void paintPerson(QPainter& p, const QRect& r, const HubSidePanel::Person& person) const {
        const auto& colors = synapsys::theme::ThemeColors::instance();
        const bool hovered = hoverY_ >= r.top() && hoverY_ <= r.bottom();
        p.save();
        if (hovered) {
            p.setPen(Qt::NoPen);
            p.setBrush(colors.surface(QStringLiteral("hover-surface")));
            p.drawRoundedRect(QRectF(r).adjusted(2, 1, -2, -1), 6, 6);
        }

        // The home members list's row (UsersItemDelegate::paintMember): this server's members with their presence, role
        // color and own status line from the roster; the hub's detail under the name otherwise.
        const std::optional<HubSidePanel::LocalLook> local = lookOf(person);
        const bool known = local && local->status >= 0;
        const auto status = known ? static_cast<UsersTreeModel::UserStatus>(local->status) : UsersTreeModel::UserStatus::Online;
        const QString b64 = person.pictureHash.isEmpty() ? QString() : synapsys::utils::AvatarStore::instance().get(person.pictureHash);
        UsersItemDelegate::MemberLook look;
        look.picture = synapsys::ui::avatar::of(person.letter, b64, UsersItemDelegate::kAvatar, true,
                                                b64.isEmpty() ? QString() : synapsys::ui::plexus::pictureKey(person.pictureHash));
        look.mark = known ? UsersTreeModel::markFor(status) : PresenceAvatar::Mark::None;
        look.faded = known && !UsersTreeModel::isPresent(status) && !hovered;
        look.name = person.name;
        look.nameColor = local ? local->nameColor : QColor();
        look.second = local && !local->customStatus.isEmpty() ? local->customStatus : person.sub;
        UsersItemDelegate::paintMember(&p, r, look, font(), palette(), devicePixelRatioF());
        p.restore();
    }

    /** @return How this server's roster shows a member of this server; nothing for one of another server. */
    static std::optional<HubSidePanel::LocalLook> lookOf(const HubSidePanel::Person& person) {
        if (!person.fp.isEmpty() || !lookSource()) return std::nullopt;
        return lookSource()(person.userId);
    }

    QVector<HubSidePanel::Group> groups_;
    int pressedY_ = -1;   ///< Where the left button went down, -1 when it is up.
    int hoverY_ = -1;     ///< The top of the row under the pointer, -1 for none.
};

void HubSidePanel::setLocalLooks(std::function<std::optional<LocalLook>(const QString& userId)> source) {
    lookSource() = std::move(source);
}

void HubSidePanel::localLooksChanged() {
    for (HubPeopleView* view : std::as_const(HubPeopleView::all())) view->update();
}

HubSidePanel::HubSidePanel(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("hubSidePanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    // The head: "Members" and how many, 12 px in, 44 px high, a line under it.
    auto* head = new QWidget(this);
    head->setObjectName(QStringLiteral("hubSideHead"));
    head->setFixedHeight(44);
    auto* h = new QHBoxLayout(head);
    h->setContentsMargins(12, 0, 12, 0);
    h->setSpacing(8);
    title_ = new ElidedLabel(head);
    title_->setObjectName(QStringLiteral("hubSideTitle"));
    title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    count_ = synapsys::ui::plainLabel(new QLabel(head));
    count_->setObjectName(QStringLiteral("hubSideCount"));
    h->addWidget(title_, 1);
    h->addWidget(count_, 0);
    v->addWidget(head);

    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("hubSidePages"));
    v->addWidget(pages_, 1);

    // Members: the groups, then the note at the foot, scrolling together (10 px 8 px in), so neither holds the
    // window taller than it is.
    scroll_ = new QScrollArea(pages_);
    scroll_->setObjectName(QStringLiteral("hubSideScroll"));
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    membersPage_ = new QWidget(scroll_);
    membersPage_->setObjectName(QStringLiteral("hubSideMembers"));
    // The people 4 px in, where the home members list's rows start (17h-fix); the note and Leave hub 8 px in.
    auto* m = new QVBoxLayout(membersPage_);
    m->setContentsMargins(4, 0, 4, 10);
    m->setSpacing(8);
    auto* foot = new QVBoxLayout;
    foot->setContentsMargins(4, 0, 4, 0);
    foot->setSpacing(8);
    people_ = new HubPeopleView(membersPage_);
    people_->setObjectName(QStringLiteral("hubPeople"));
    people_->onMenu = [this](const Person& person, const QPoint& global) { emit personMenuRequested(person.fp, person.userId, global); };
    // Copies: a slot may list the members again, and the row's person with them.
    people_->onClick = [this](const Person& person, const QRect& row) {
        const QString fp = person.fp, userId = person.userId;
        emit personClicked(fp, userId, row);
    };
    m->addWidget(people_);
    m->addStretch(1);
    auto* noteBox = new QFrame(membersPage_);
    noteBox->setObjectName(QStringLiteral("hubSideNote"));
    noteBox->setAttribute(Qt::WA_StyledBackground, true);
    auto* n = new QHBoxLayout(noteBox);
    n->setContentsMargins(10, 10, 10, 10);
    n->setSpacing(8);
    noteIcon_ = new QLabel(noteBox);
    noteIcon_->setFixedSize(16, 16);
    note_ = synapsys::ui::plainLabel(new QLabel(noteBox));
    note_->setObjectName(QStringLiteral("hubSideNoteText"));
    note_->setWordWrap(true);
    note_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    n->addWidget(noteIcon_, 0, Qt::AlignTop);
    n->addWidget(note_, 1);
    foot->addWidget(noteBox);

    // Leave hub, a text button under the note (finding 11).
    leave_ = new QPushButton(membersPage_);
    leave_->setObjectName(QStringLiteral("hubSideLeave"));
    leave_->setCursor(Qt::PointingHandCursor);
    leave_->setAutoDefault(false);
    connect(leave_, &QPushButton::clicked, this, &HubSidePanel::leaveClicked);
    foot->addWidget(leave_, 0, Qt::AlignLeft);
    m->addLayout(foot);
    scroll_->setWidget(membersPage_);
    pages_->addWidget(scroll_);

    // While the host is offline: the facts, 14 px 12 px in, 10 px apart.
    // In a scroll area of its own, so its wrapped lines never hold the window taller than it is.
    factsScroll_ = new QScrollArea(pages_);
    factsScroll_->setObjectName(QStringLiteral("hubSideFactsScroll"));
    factsScroll_->setFrameShape(QFrame::NoFrame);
    factsScroll_->setWidgetResizable(true);
    factsScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    factsPage_ = new QWidget(factsScroll_);
    factsPage_->setObjectName(QStringLiteral("hubSideFacts"));
    factsLayout_ = new QVBoxLayout(factsPage_);
    factsLayout_->setContentsMargins(12, 14, 12, 14);
    factsLayout_->setSpacing(10);
    factsScroll_->setWidget(factsPage_);
    pages_->addWidget(factsScroll_);

    changeEvent(nullptr);
}

void HubSidePanel::setMembers(const QString& count, const QVector<Group>& groups, const QString& note) {
    static_cast<ElidedLabel*>(title_)->setFullText(QCoreApplication::translate("HubSidePanel", "label.hubMembers"));
    count_->setText(count);
    count_->show();
    people_->setGroups(groups);
    note_->setText(note);
    pages_->setCurrentWidget(scroll_);
}

void HubSidePanel::requestMenuAt(const QPoint& pos) {
    people_->menuAt(pos, people_->mapToGlobal(pos));
}

void HubSidePanel::requestClickAt(const QPoint& pos) {
    people_->clickAt(pos);
}

QRect HubSidePanel::personRect(const QString& fp, const QString& userId) const {
    return people_->rowOf(fp, userId);
}

void HubSidePanel::setOffline(const QString& title, const QVector<Fact>& facts) {
    static_cast<ElidedLabel*>(title_)->setFullText(title);
    count_->hide();
    facts_ = facts;
    while (QLayoutItem* item = factsLayout_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    const auto& colors = synapsys::theme::ThemeColors::instance();
    for (const Fact& f : facts) {
        auto* row = new QWidget(factsPage_);
        row->setObjectName(QStringLiteral("hubSideFact"));
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(8);
        auto* dot = new QLabel(row);
        dot->setFixedSize(6, 18);
        QPixmap pm(QSize(6, 6) * devicePixelRatioF());
        pm.setDevicePixelRatio(devicePixelRatioF());
        pm.fill(Qt::transparent);
        {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(Qt::NoPen);
            p.setBrush(colors.color(f.works ? QStringLiteral("success") : QStringLiteral("warning-icon")));
            p.drawEllipse(QRectF(0, 0, 6, 6));
        }
        dot->setPixmap(pm);
        dot->setAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
        auto* text = synapsys::ui::plainLabel(new QLabel(f.text, row));
        text->setObjectName(QStringLiteral("hubSideFactText"));
        text->setWordWrap(true);
        text->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        h->addWidget(dot, 0, Qt::AlignTop);
        h->addWidget(text, 1);
        factsLayout_->addWidget(row);
    }
    factsLayout_->addStretch(1);
    pages_->setCurrentWidget(factsScroll_);
}

bool HubSidePanel::showsOffline() const {
    return pages_->currentWidget() == factsScroll_;
}

QStringList HubSidePanel::texts() const {
    QStringList out{ static_cast<ElidedLabel*>(title_)->fullText() };
    if (!showsOffline()) {
        out << count_->text();
        for (const auto& g : people_->groups()) {
            out << g.head;
            for (const auto& person : g.people) out << person.name + QStringLiteral(" / ") + person.sub;
        }
        out << note_->text();
    } else {
        for (const Fact& f : facts_) out << f.text;
    }
    return out;
}

void HubSidePanel::changeEvent(QEvent* event) {
    leave_->setText(QCoreApplication::translate("HubSidePanel", "button.hubLeave"));
    noteIcon_->setPixmap(synapsys::ui::iconPixmap(u"info", 16, synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")),
                                                  devicePixelRatioF()));
    if (event) QFrame::changeEvent(event);
}
