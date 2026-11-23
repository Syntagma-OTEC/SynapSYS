/**
 * @file FriendsView.cpp
 * @brief Implementation of FriendsView.h.
 * @author SashexSRB
 */

#include "FriendsView.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/Icons.h"

#include <QCollator>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QScrollBar>
#include <QVBoxLayout>

#include <algorithm>

using synapsys::ui::friends::Presence;
using synapsys::ui::friends::text;

namespace {
    /** @return Whether @p f matches what is searched: its shown name, username, nickname or server, any case. */
    bool matches(const QString& needle, const QString& shown, const QString& username, const QString& alias) {
        if (needle.isEmpty()) return true;
        return shown.contains(needle, Qt::CaseInsensitive) || username.contains(needle, Qt::CaseInsensitive)
            || alias.contains(needle, Qt::CaseInsensitive);
    }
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
