/**
 * @file HubList.cpp
 * @brief Implementation of HubList.h.
 * @author SashexSRB
 */

#include "HubList.h"

#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/ChosenRow.h"
#include "src/ui/Icons.h"
#include "src/ui/Avatars.h"
#include "src/ui/Menu.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/ui/components/elements/Hub/HubBadgeIcon.h"
#include "src/ui/components/elements/Plexus/PlexusBadge.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/AvatarStore.h"

#include <QAbstractButton>
#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    using synapsys::theme::Text;

    QString wordsOf(const char* key) { return QCoreApplication::translate("HubList", key); }

    /**
     * @brief A hub's header row: 8 px over it, then the channel list's category header (17h-fix: the name, the chevron
     *        after it, ChannelItemDelegate::paintCategoryHeader), its name as far in as the headings over it; the host's
     *        badge 16 px at the right.
     */
    class HubHeaderRow : public QAbstractButton {
    public:
        HubHeaderRow(const HubList::Hub& hub, bool folded, QWidget* parent)
            : QAbstractButton(parent), hub_(hub), folded_(folded) {
            setObjectName(QStringLiteral("hubListHeader"));
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::TabFocus);
            setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            setAccessibleName(hub.name);
            setAttribute(Qt::WA_Hover, true);
            // Its badge is the host's icon: drawn once it is held.
            connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this] { update(); });
        }

        QSize sizeHint() const override {
            return QSize(160, kAbove + synapsys::theme::DisplayPrefs::textPx(ChannelItemDelegate::kCategoryRowHeight));
        }
        QSize minimumSizeHint() const override { return QSize(0, sizeHint().height()); }

    protected:
        bool event(QEvent* e) override {
            // "Hosted on <host>" over the badge only.
            if (e->type() == QEvent::ToolTip) {
                auto* help = static_cast<QHelpEvent*>(e);
                if (badgeRect().contains(help->pos())) {
                    // One call: a name holding "%2" stays a name.
                    QToolTip::showText(help->globalPos(), synapsys::ui::plainToolTip(wordsOf("tooltip.hubHostedOn").arg(hub_.host)), this);
                } else {
                    QToolTip::hideText();
                }
                return true;
            }
            return QAbstractButton::event(e);
        }

        void paintEvent(QPaintEvent*) override {
            const auto& theme = synapsys::theme::ThemeColors::instance();
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            const QColor ink = theme.color(underMouse() ? QStringLiteral("text-primary") : QStringLiteral("text-muted"));

            const QRect badge = badgeRect();
            synapsys::ui::plexus::paintHubBadge(&p, QRectF(badge), hub_.host, hub_.hostKey, hub_.hostIcon, 4);
            ChannelItemDelegate::paintCategoryHeader(&p, header(), kInset, hub_.name.toUpper(), !folded_, ink, font(),
                                                     width() - badge.left() + 6 - 8);
        }

    private:
        static constexpr int kAbove = 8;  ///< Between a hub and the one before it.
        static constexpr int kInset = 4;  ///< The name under the headings' words (their 4 px in).

        QRect header() const { return QRect(0, kAbove, width(), height() - kAbove); }
        QRect badgeRect() const {
            const QRect h = header();
            return QRect(width() - 4 - 16, h.top() + (h.height() - 16) / 2, 16, 16);
        }

        HubList::Hub hub_;
        bool folded_;
    };

    /** @brief A hub channel's row (board: 32 px, 8 px in, its glyph 16 px, 8 px gaps, the unread count at the right). */
    class ChannelRow : public QAbstractButton {
    public:
        ChannelRow(const HubList::Channel& channel, bool chosen, QWidget* parent)
            : QAbstractButton(parent), channel_(channel), chosen_(chosen) {
            setObjectName(QStringLiteral("hubListChannel"));
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::TabFocus);
            setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            setAttribute(Qt::WA_Hover, true);
            setAccessibleName(channel.name);
            if (channel.unread > 0) setAccessibleDescription(QString::number(channel.unread));

            // A call that cannot be joined from here: off, and its tooltip says why (17g-6c).
            if (channel.isCall() && channel.callBlocked) {
                setCursor(Qt::ArrowCursor);
                setToolTip(synapsys::ui::plainToolTip(channel.callTip));
                setAccessibleDescription(channel.callTip);
            }
        }

        /** @return Whether a click does anything: not on a call that cannot be joined from here. */
        bool clickable() const { return !(channel_.isCall() && channel_.callBlocked); }

        /** @param people Who is in its call now; repainted (the count) when it changed. */
        void setPeople(const QVector<HubList::CallPerson>& people) {
            channel_.people = people;
            update();
        }

        /** @param count The unread posts now; repainted when it changed. */
        void setUnread(int count) {
            if (count == channel_.unread) return;
            channel_.unread = count;
            setAccessibleDescription(count > 0 ? QString::number(count) : QString());
            update();
        }

        QSize sizeHint() const override { return QSize(160, synapsys::theme::DisplayPrefs::textPx(ChannelItemDelegate::kChannelRowHeight)); }
        QSize minimumSizeHint() const override { return QSize(0, sizeHint().height()); }

    protected:
        void paintEvent(QPaintEvent*) override {
            const auto& theme = synapsys::theme::ThemeColors::instance();
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            const QRect r = rect();
            const bool off = !clickable();
            if (chosen_) {
                synapsys::ui::paintChosenRow(&p, QRectF(r));
            } else if (!off && (underMouse() || hasFocus())) {
                p.setPen(Qt::NoPen);
                p.setBrush(theme.surface(QStringLiteral("hover-surface")));
                p.drawRoundedRect(QRectF(r), 6, 6);
            }

            const bool bright = chosen_ || channel_.unread > 0;
            const QColor ink = theme.color(off ? QStringLiteral("text-disabled") : bright ? QStringLiteral("text-bright")
                                           : underMouse() ? QStringLiteral("text-primary") : QStringLiteral("text-muted"));
            // The home tree's glyphs, where the row draws them (ChannelItemDelegate::paintChannelRow, 17h-fix).
            using synapsys::model::ChannelType;
            const ChannelType type = channel_.kind == HubList::Kind::Voice ? ChannelType::Voice
                                   : channel_.kind == HubList::Kind::Streaming ? ChannelType::Streaming
                                   : channel_.announcement ? ChannelType::Announcements : ChannelType::Text;
            const QRect glyph = ChannelItemDelegate::channelGlyphBox(r);

            int right = r.right() - 8;

            // A call with people in it: "3 in voice" in the online green at the right (board HubSidebar); a streaming
            // channel's watchers after it ("· 2 watching") where the row has room, else the voices alone. An off row
            // still says how many are in its call, in its own grey.
            if (channel_.isCall() && !channel_.people.isEmpty()) {
                const QFont small = synapsys::theme::textFont(Text::FinePrint, font());
                const QFontMetrics fm(small);
                int voices = 0;
                for (const HubList::CallPerson& person : channel_.people)
                    if (person.voice) ++voices;
                const int watchers = int(channel_.people.size()) - voices;
                const QString inVoice = wordsOf("label.hubInVoice").arg(voices);
                const QString watching = wordsOf("label.hubWatching").arg(watchers);
                QString count = voices > 0 ? inVoice : watching;
                if (voices > 0 && watchers > 0) {
                    const QString both = inVoice + QStringLiteral(" · ") + watching;
                    const int nameRoom = right - (glyph.right() + 1 + 8) - fm.horizontalAdvance(both) - 8;
                    // The name keeps at least six characters' room, else the watchers stay off the row.
                    if (nameRoom >= QFontMetrics(synapsys::theme::textFont(Text::Body, font())).averageCharWidth() * 6) count = both;
                }
                const int w = fm.horizontalAdvance(count);
                p.setFont(small);
                p.setPen(theme.color(off ? QStringLiteral("text-disabled") : QStringLiteral("status-online")));
                p.drawText(QRect(right - w, r.top(), w + 1, r.height()), Qt::AlignVCenter | Qt::AlignRight, count);
                right -= w + 8;
            }
            if (channel_.unread > 0) {
                const QFont badge = synapsys::theme::textFont(Text::Badge, font());
                const QString count = channel_.unread > 99 ? QStringLiteral("99+") : QString::number(channel_.unread);
                const int w = QFontMetrics(badge).horizontalAdvance(count);
                p.setFont(badge);
                p.setPen(theme.color(QStringLiteral("text-bright")));
                p.drawText(QRect(right - w, r.top(), w + 1, r.height()), Qt::AlignVCenter | Qt::AlignRight, count);
                right -= w + 8;
            }

            ChannelItemDelegate::paintChannelRow(&p, r, ChannelItemDelegate::typeGlyph(type, ChannelItemDelegate::kChannelGlyphSize, ink,
                                                                                       devicePixelRatioF()),
                                                 channel_.name, synapsys::theme::textFont(Text::Body, font()), ink, r.right() - 8 - right);
        }

    private:
        HubList::Channel channel_;
        bool chosen_;
    };

    /**
     * @brief Who is in a call channel's call, under its row (board HubSidebar): 2 px over, 4 under, 32 px in from the left,
     *        8 from the right; one line each, the picture 18 px, 6 px to the name, 4 px between lines.
     */
    class CallPeopleRows : public QWidget {
    public:
        CallPeopleRows(const QVector<HubList::CallPerson>& people, QWidget* parent) : QWidget(parent), people_(people) {
            setObjectName(QStringLiteral("hubListCallPeople"));
            setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            setAttribute(Qt::WA_TransparentForMouseEvents, true);
            QStringList names;
            for (const HubList::CallPerson& person : people) names << person.name;
            setAccessibleName(names.join(QStringLiteral(", ")));
            connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this] { update(); });
        }

        void setPeople(const QVector<HubList::CallPerson>& people) {
            const bool taller = people.size() != people_.size();
            people_ = people;
            if (taller) updateGeometry();
            update();
        }

        int lineHeight() const { return std::max(18, QFontMetrics(words()).height()); }
        QSize sizeHint() const override {
            const int n = int(people_.size());
            return QSize(160, n == 0 ? 0 : 2 + n * lineHeight() + (n - 1) * 4 + 4);
        }
        QSize minimumSizeHint() const override { return QSize(0, sizeHint().height()); }

        const QVector<HubList::CallPerson>& people() const { return people_; }

    protected:
        void paintEvent(QPaintEvent*) override {
            const auto& theme = synapsys::theme::ThemeColors::instance();
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            const QFont f = words();
            const QFontMetrics fm(f);
            p.setFont(f);
            p.setPen(theme.color(QStringLiteral("text-muted")));
            int y = 2;
            const int line = lineHeight();
            for (const HubList::CallPerson& person : std::as_const(people_)) {
                const QRect picture(32, y + (line - 18) / 2, 18, 18);
                const QString b64 = person.pictureHash.isEmpty() ? QString() : synapsys::utils::AvatarStore::instance().get(person.pictureHash);
                p.drawPixmap(picture, synapsys::ui::avatar::of(person.letter, b64, 18, true,
                                                               b64.isEmpty() ? QString() : synapsys::ui::plexus::pictureKey(person.pictureHash)));
                const QRect text(picture.right() + 1 + 6, y, std::max(0, width() - 8 - picture.right() - 7), line);
                p.drawText(text, Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(person.name, Qt::ElideRight, text.width()));
                y += line + 4;
            }
        }

    private:
        QFont words() const { return synapsys::theme::textFont(Text::FinePrint, font()); }

        QVector<HubList::CallPerson> people_;
    };

    QLabel* heading(const QString& text, int top, QWidget* parent) {
        auto* l = new ElidedLabel(parent);
        l->setFullText(text);
        l->setObjectName(QStringLiteral("hubListHeading"));
        l->setContentsMargins(4, top, 4, top == 12 ? 2 : 4);
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        return l;
    }
}

HubList::HubList(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("hubList"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    // The board's nav: 4 px over, 8 px to the sides and under; the rows scroll, the note stays at the foot.
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 4, 8, 8);
    v->setSpacing(0);

    scroll_ = new QScrollArea(this);
    scroll_->setObjectName(QStringLiteral("hubListScroll"));
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rows_ = new QWidget(scroll_);
    rows_->setObjectName(QStringLiteral("hubListRows"));
    rowsLayout_ = new QVBoxLayout(rows_);
    rowsLayout_->setContentsMargins(0, 0, 0, 0);
    rowsLayout_->setSpacing(0);
    scroll_->setWidget(rows_);
    v->addWidget(scroll_, 1);

    // The note: the triquetra 14 px and the words, 10 px 6 px 2 px in, a line over it.
    auto* foot = new QFrame(this);
    foot->setObjectName(QStringLiteral("hubListFoot"));
    auto* footRow = new QHBoxLayout(foot);
    footRow->setContentsMargins(6, 10, 6, 2);
    footRow->setSpacing(8);
    noteIcon_ = new QLabel(foot);
    noteIcon_->setFixedSize(14, 16);
    noteIcon_->setAlignment(Qt::AlignHCenter | Qt::AlignBottom);
    note_ = synapsys::ui::plainLabel(new QLabel(foot));
    note_->setObjectName(QStringLiteral("hubListNote"));
    note_->setWordWrap(true);
    note_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    footRow->addWidget(noteIcon_, 0, Qt::AlignTop);
    footRow->addWidget(note_, 1);
    v->addWidget(foot);

    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, &HubList::rebuild);
    rebuild();
}

void HubList::setHubs(const QString& serverName, const QVector<Hub>& joined, const QVector<Hub>& others) {
    serverName_ = serverName;
    joined_ = joined;
    others_ = others;
    rebuild();
}

void HubList::setChosen(const QString& hubKey, const QString& channelId) {
    if (hubKey == chosenHub_ && channelId == chosenChannel_) return;
    chosenHub_ = hubKey;
    chosenChannel_ = channelId;
    rebuild();
}

void HubList::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) rebuild();
    QFrame::changeEvent(event);
}

void HubList::rebuild() {
    const int scrolled = scroll_->verticalScrollBar() ? scroll_->verticalScrollBar()->value() : 0;
    channelRows_.clear();
    callRows_.clear();
    while (QLayoutItem* item = rowsLayout_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    const QLocale locale;

    // JOINED · n, then each joined hub: its header, the host's state, its channels.
    if (!joined_.isEmpty()) {
        rowsLayout_->addWidget(heading(wordsOf("label.hubsJoined").arg(joined_.size()), 12, rows_));
        for (const Hub& hub : std::as_const(joined_)) {
            const bool folded = folded_.contains(hub.key);
            auto* header = new HubHeaderRow(hub, folded, rows_);
            const QString key = hub.key;
            connect(header, &QAbstractButton::clicked, this, [this, key] {
                if (folded_.contains(key)) folded_.remove(key);
                else folded_.insert(key);
                QMetaObject::invokeMethod(this, &HubList::rebuild, Qt::QueuedConnection);
            });
            header->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(header, &QWidget::customContextMenuRequested, this, [this, key, header](const QPoint& pos) {
                openHeaderMenu(key, header->mapToGlobal(pos));
            });
            rowsLayout_->addWidget(header);
            if (hub.offline) {
                auto* offline = new ElidedLabel(rows_);
                offline->setFullText(wordsOf("label.hubHostOffline"));
                offline->setObjectName(QStringLiteral("hubListOffline"));
                offline->setContentsMargins(22, 0, 4, 4);
                offline->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
                rowsLayout_->addWidget(offline);
            }
            if (folded) continue;
            for (const Channel& c : hub.channels) {
                // Folded hubs still show the open channel and those with something new, as a category does.
                auto* row = new ChannelRow(c, hub.key == chosenHub_ && c.id == chosenChannel_, rows_);
                const QString channelId = c.id;
                connect(row, &QAbstractButton::clicked, this, [this, key, channelId, row] {
                    if (row->clickable()) emit channelClicked(key, channelId);
                });
                channelRows_.insert(key + QLatin1Char('|') + channelId, row);
                rowsLayout_->addWidget(row);

                // Who is in its call, under it (17g-6c).
                if (c.isCall()) {
                    auto* people = new CallPeopleRows(c.people, rows_);
                    people->setVisible(!c.people.isEmpty());
                    callRows_.insert(key + QLatin1Char('|') + channelId, people);
                    rowsLayout_->addWidget(people);
                }
            }
        }
    }

    // ON <SERVER> · NOT JOINED · n: a card each with Join hub.
    if (!others_.isEmpty()) {
        const QString server = serverName_.toUpper();
        // One call: a name holding "%2" stays a name.
        rowsLayout_->addWidget(heading(wordsOf("label.hubsNotJoined").arg(server, QString::number(others_.size())), joined_.isEmpty() ? 12 : 18, rows_));
        for (const Hub& hub : std::as_const(others_)) {
            auto* card = new QFrame(rows_);
            card->setObjectName(QStringLiteral("hubJoinCard"));
            card->setAttribute(Qt::WA_StyledBackground, true);
            auto* v = new QVBoxLayout(card);
            v->setContentsMargins(8, 8, 8, 8);
            v->setSpacing(6);
            auto* top = new QHBoxLayout;
            top->setSpacing(6);
            auto* name = new ElidedLabel(card);
            name->setFullText(hub.name);
            name->setObjectName(QStringLiteral("hubJoinCardName"));
            name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            auto* badge = new HubBadgeIcon(16, 4, card);
            badge->setServer(hub.host, hub.hostKey, hub.hostIcon);
            badge->setToolTip(synapsys::ui::plainToolTip(wordsOf("tooltip.hubHostedOn").arg(hub.host)));
            top->addWidget(name, 1);
            top->addWidget(badge, 0, Qt::AlignVCenter);
            v->addLayout(top);
            auto* line = synapsys::ui::plainLabel(new QLabel(card));
            line->setObjectName(QStringLiteral("hubJoinCardLine"));
            line->setWordWrap(true);
            line->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            // One server or n, one member or n (17h-fix); one call: a host's name holding "%2" stays a name.
            const QString servers = hub.servers == 1 ? wordsOf("label.hubServersOne") : wordsOf("label.hubServersMany").arg(locale.toString(hub.servers));
            const QString members = hub.members == 1 ? wordsOf("label.hubMembersOne") : wordsOf("label.hubMembersMany").arg(locale.toString(hub.members));
            line->setText(wordsOf("label.hubCardLine").arg(hub.host, servers, members));
            v->addWidget(line);
            auto* join = new QPushButton(hub.joining ? wordsOf("button.hubJoining") : wordsOf("button.joinHub"), card);
            join->setObjectName(QStringLiteral("hubJoinButton"));
            join->setCursor(Qt::PointingHandCursor);
            join->setEnabled(!hub.joining && hub.mayJoin);
            if (!hub.mayJoin) join->setToolTip(wordsOf("tooltip.hubJoinsStopped"));
            const QString key = hub.key;
            connect(join, &QPushButton::clicked, this, [this, key] { emit joinClicked(key); });
            v->addWidget(join);
            rowsLayout_->addWidget(card);
        }
    }
    rowsLayout_->addStretch(1);

    noteIcon_->setPixmap(synapsys::ui::iconPixmap(u"plexus", 14, synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")),
                                                  devicePixelRatioF()));
    // One call: a server name holding "%2" stays a name.
    note_->setText(wordsOf("label.hubsNote").arg(serverName_));
    if (scroll_->verticalScrollBar()) scroll_->verticalScrollBar()->setValue(scrolled);
}

void HubList::setUnread(const QString& hubKey, const QString& channelId, int count) {
    for (Hub& hub : joined_)
        if (hub.key == hubKey)
            for (Channel& c : hub.channels)
                if (c.id == channelId) c.unread = count;
    if (auto* row = dynamic_cast<ChannelRow*>(channelRows_.value(hubKey + QLatin1Char('|') + channelId).data())) row->setUnread(count);
}

bool HubList::setCallPeople(const QString& hubKey, const QString& channelId, const QVector<CallPerson>& people) {
    bool listed = false;
    for (Hub& hub : joined_)
        if (hub.key == hubKey)
            for (Channel& c : hub.channels)
                if (c.id == channelId && c.isCall()) {
                    c.people = people;
                    listed = true;
                }
    if (!listed) return false;
    const QString key = hubKey + QLatin1Char('|') + channelId;
    if (auto* row = dynamic_cast<ChannelRow*>(channelRows_.value(key).data())) row->setPeople(people);
    if (auto* rows = dynamic_cast<CallPeopleRows*>(callRows_.value(key).data())) {
        rows->setPeople(people);
        rows->setVisible(!people.isEmpty());
    }
    return true;
}

void HubList::openHeaderMenu(const QString& hubKey, const QPoint& at) {
    emit headerMenuOpened(hubKey);
    auto* menu = new synapsys::ui::Menu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    for (const Hub& hub : std::as_const(joined_)) {
        if (hub.key != hubKey || !hub.mayEditChannels) continue;
        QAction* edit = menu->addAction(wordsOf("action.hubEditChannels"));
        edit->setIcon(synapsys::ui::themedIcon(u"edit"));
        connect(edit, &QAction::triggered, this, [this, hubKey] { emit editChannelsRequested(hubKey); });
        menu->addSeparator();
    }
    // Its owner moves it to another of its servers, or cancels the move until the switch (17g-6d).
    for (const Hub& hub : std::as_const(joined_)) {
        if (hub.key != hubKey || (!hub.mayMove && !hub.mayCancelMove)) continue;
        if (hub.mayMove) {
            QAction* move = menu->addAction(wordsOf("action.hubMove"));
            move->setIcon(synapsys::ui::themedIcon(u"plexus"));
            connect(move, &QAction::triggered, this, [this, hubKey] { emit moveRequested(hubKey); });
        } else {
            QAction* cancel = menu->addAction(wordsOf("action.hubCancelMove"));
            cancel->setIcon(synapsys::ui::themedIcon(u"close"));
            connect(cancel, &QAction::triggered, this, [this, hubKey] { emit cancelMoveRequested(hubKey); });
        }
        menu->addSeparator();
    }
    QAction* leave = synapsys::ui::Menu::markDanger(menu->addAction(wordsOf("action.hubLeave")), u"leave");
    connect(leave, &QAction::triggered, this, [this, hubKey] { emit leaveRequested(hubKey); });
    menu->popup(at);
}

QStringList HubList::texts() const {
    QStringList out;
    for (QWidget* w : rows_->findChildren<QWidget*>()) {
        if (auto* e = dynamic_cast<ElidedLabel*>(w)) out << e->fullText();
        else if (auto* l = qobject_cast<QLabel*>(w)) out << l->text();
        else if (auto* b = qobject_cast<QAbstractButton*>(w)) out << (b->text().isEmpty() ? b->accessibleName() : b->text());
    }
    for (const auto& rows : callRows_)
        if (auto* people = dynamic_cast<CallPeopleRows*>(rows.data()); people && people->isVisible())
            for (const CallPerson& person : people->people()) out << person.name;
    out << note_->text();
    return out;
}
