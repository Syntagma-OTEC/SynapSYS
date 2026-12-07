/**
 * @file PlexusFormat.cpp
 * @brief Reads the server's links answer as Server Settings › Plexus shows it.
 * @author SashexSRB
 */
#include "PlexusFormat.h"

#include "src/content/TextSanitize.h"
#include "src/model/Ids.h"

#include <QHash>
#include <QJsonArray>

#include <algorithm>

namespace synapsys::ui::plexus {

namespace {
    // What is kept of the server's words, and the most rows: the server's hard cap on links.
    constexpr qsizetype kErrorMax = 200;
    constexpr qsizetype kFeatureMax = 32;
    constexpr qsizetype kNameMax = 32;
    constexpr int kFeaturesMax = 16;
    constexpr int kLinksShown = 256;

    // Every text the server sends is someone's typing or the network's: no controls, at most max code points.
    QString clean(const QJsonValue& value, qsizetype max) {
        return synapsys::text::leftCodePoints(synapsys::text::withoutControls(value.toString()), max).trimmed();
    }

    qint64 atLeastZero(const QJsonValue& value) {
        return std::max<qint64>(0, static_cast<qint64>(value.toDouble()));
    }

    // The names PlexusLinks::shownState() gives; anything else is still connecting.
    LinkState stateNamed(const QString& name) {
        static const QHash<QString, LinkState> states{
            { QStringLiteral("up"), LinkState::Up }, { QStringLiteral("unreachable"), LinkState::Unreachable },
            { QStringLiteral("keyChanged"), LinkState::KeyChanged }, { QStringLiteral("paused"), LinkState::Paused },
            { QStringLiteral("blocked"), LinkState::Blocked }, { QStringLiteral("waiting"), LinkState::Waiting } };
        return states.value(name, LinkState::Connecting);
    }
}

LinkList readLinkList(const QJsonObject& answer) {
    LinkList list;
    list.ownFingerprint = fingerprintWire(answer.value("ownFingerprint").toString());
    list.max = std::clamp(answer.value("max").toInt(), 0, kLinksShown);

    for (const QJsonValue& value : answer.value("links").toArray()) {
        if (list.links.size() >= kLinksShown) break;
        const QJsonObject o = value.toObject();

        Link link;
        link.alias = clean(o.value("alias"), kAliasMaxLength);
        if (link.alias.isEmpty()) continue;
        link.address = clean(o.value("address"), kAddressMaxLength);
        link.fingerprint = o.value("fingerprint").toString();
        link.pendingFingerprint = o.value("pendingFingerprint").toString();
        link.lastError = clean(o.value("lastError"), kErrorMax);
        for (const QJsonValue& f : o.value("features").toArray()) {
            const QString feature = clean(f, kFeatureMax);
            if (!feature.isEmpty() && link.features.size() < kFeaturesMax) link.features.append(feature);
        }
        link.sinceMs = atLeastZero(o.value("since"));
        link.queued = atLeastZero(o.value("queued"));
        link.oldestQueuedMs = atLeastZero(o.value("oldestQueuedMs"));

        // Blocked and a changed key say the most; then paused, by hand or by the limits; then the connection.
        link.state = stateNamed(o.value("state").toString());
        link.autoPaused = o.value("autoPaused").toBool();
        if (link.state != LinkState::Blocked && link.state != LinkState::KeyChanged && (o.value("paused").toBool() || link.autoPaused))
            link.state = LinkState::Paused;
        list.links.append(link);
    }

    for (const QJsonValue& value : answer.value("blockedServers").toArray()) {
        if (list.blockedServers.size() >= kLinksShown) break;
        const QJsonObject o = value.toObject();
        const BlockedServer server{ o.value("fingerprint").toString(), clean(o.value("alias"), kAliasMaxLength), atLeastZero(o.value("since")) };
        if (!fingerprintHex(server.fingerprint).isEmpty()) list.blockedServers.append(server);
    }

    for (const QJsonValue& value : answer.value("blockedUsers").toArray()) {
        if (list.blockedUsers.size() >= kLinksShown * 4) break;
        const QJsonObject o = value.toObject();
        const BlockedUser user{ o.value("fingerprint").toString(), clean(o.value("alias"), kAliasMaxLength), o.value("userId").toString(),
                                clean(o.value("name"), kNameMax), atLeastZero(o.value("since")) };
        if (!fingerprintHex(user.fingerprint).isEmpty() && synapsys::model::ids::isUserId(user.userId)) list.blockedUsers.append(user);
    }
    return list;
}

}
