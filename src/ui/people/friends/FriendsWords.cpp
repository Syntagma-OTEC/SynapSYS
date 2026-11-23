/**
 * @file FriendsWords.cpp
 * @brief Implementation of FriendsWords.h.
 * @author SashexSRB
 */

#include "FriendsWords.h"

#include "src/controllers/plexus/PlexusUi.h"

#include <QCoreApplication>

namespace synapsys::ui::friends {

QString text(const char* key) {
    return QCoreApplication::translate("FriendsView", key);
}

QString address(const QString& username, const QString& alias) {
    return alias.isEmpty() ? username : username + QLatin1Char('@') + alias;
}

QString address(const Friend& f) {
    return address(f.username, f.alias);
}

QString shownName(const Friend& f, const Look& look) {
    if (!f.nickname.isEmpty()) return f.nickname;
    if (!look.displayName.isEmpty()) return look.displayName;
    return f.username;
}

QString presenceWord(Presence presence, bool local) {
    switch (presence) {
        case Presence::Online:  return text("label.presenceOnline");
        case Presence::Away:    return text(local ? "label.presenceIdle" : "label.presenceAway");
        case Presence::Offline: return text("label.presenceOffline");
        case Presence::Unknown: break;
    }
    return {};
}

QString subLine(const Friend& f) {
    // Out of reach first: that is what the person needs to know before anything else. One call each: names stay names.
    switch (f.reach) {
        case Reach::Unlinked: return text("label.reachUnlinked").arg(f.alias);
        case Reach::KeyHeld:  return text("label.reachKeyHeld").arg(f.alias);
        case Reach::Gone:     return text("label.reachGone");
        case Reach::Ok:       break;
    }

    // Here: the presence the server shares. A linked server's friend: theirs only when they share it with this account.
    if (isLocal(f)) return presenceWord(f.presence == Presence::Unknown ? Presence::Offline : f.presence, true);
    if (!f.sharesStatus) return text("label.statusNotShared").arg(f.alias);
    return text("label.sharesStatus").arg(presenceWord(f.presence == Presence::Unknown ? Presence::Offline : f.presence, false));
}

QString requestError(const QString& error, const QString& who) {
    // F1's words (lower case, hyphens: "not-found"), the server's (upper case, underscores) the same; any other one in
    // brackets after a plain "could not be sent". One call each: what was typed stays text.
    const QString word = error.toUpper().replace(QLatin1Char('-'), QLatin1Char('_'));
    if (word == QLatin1String("NOT_FOUND")) return text("error.notFound").arg(who);
    if (word == QLatin1String("LIMIT")) return text("error.limit");
    if (word == QLatin1String("LIMIT_PENDING") || word == QLatin1String("PENDING_LIMIT")) return text("error.pendingLimit");
    if (word == QLatin1String("ALREADY")) return text("error.already").arg(who);
    if (word == QLatin1String("PENDING")) return text("error.pending").arg(who);
    if (word == QLatin1String("UNREACHABLE")) return text("error.unreachable").arg(who);
    if (word == QLatin1String("NOT_LINKED")) return text("error.notLinked").arg(who);
    if (word == QLatin1String("NO_FRIENDS") || word == QLatin1String("NOT_SUPPORTED")) return text("error.notSupported").arg(who);
    if (word == QLatin1String("BLOCKED")) return text("error.blocked").arg(who);
    if (word == QLatin1String("RATE_LIMITED")) return text("error.rateLimited");
    if (word == QLatin1String("SELF")) return text("error.self");
    if (word == QLatin1String("INVALID")) return text("error.invalid");
    if (word == QLatin1String("OFFLINE")) return text("error.offline");
    if (word == QLatin1String("KEY_HELD")) return text("error.keyHeld").arg(who);
    if (word == QLatin1String("KEY_MISMATCH")) return text("error.keyMismatch").arg(who);
    if (word == QLatin1String("FAILED")) return text("error.failed");
    return text("error.other").arg(error.left(32));
}

bool readsAsAddress(const QString& who) {
    using synapsys::controller::plexusui::To;
    const To to = synapsys::controller::plexusui::readTo(who, {}, false);
    return to.kind == To::Kind::Local || to.kind == To::Kind::Remote || to.kind == To::Kind::ContactLink;
}

}
