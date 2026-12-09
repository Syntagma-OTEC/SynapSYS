#include "KnownAccounts.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/SealedFiles.h"
#include "src/platform/DevicePrivateFile.h"

#include <QJsonObject>
#include <QDebug>
#include <QRegularExpression>
#include <stdexcept>

namespace synapsys::network {

namespace {
    constexpr int kVersion = 1;

    /** @brief Names compare as the server compares them: without regard to case. */
    QString nameKey(const QString& username) {
        return username.trimmed().toLower();
    }

    bool isServerTag(const QString& tag) {
        static const QRegularExpression shape(QStringLiteral("\\A[0-9a-f]{32}\\z"));
        return shape.match(tag).hasMatch();
    }

    void save(const QJsonObject& servers) {
        QJsonObject root;
        root["v"] = kVersion;
        root["servers"] = servers;

        try {
            SealedFiles::writeJsonAtomically(KnownAccounts::path(), root);
        } catch (const std::exception& e) {
            qWarning() << "KnownAccounts: could not be written:" << e.what();
        }
    }

    QJsonObject load() {
        const QJsonObject root = SealedFiles::readJson(KnownAccounts::path());
        if (root.value("v").toInt() == kVersion) return root.value("servers").toObject();
        if (!root.isEmpty()) synapsys::utils::DevicePrivateFile::hold(KnownAccounts::path());
        return {};
    }
}

KnownAccounts::Verdict KnownAccounts::check(const QString& serverTag, quint64 userId,
                                            const QString& username, const QString& accountId)
{
    if (!isServerTag(serverTag)) return Verdict::New;

    const QJsonObject server = load().value(serverTag).toObject();
    const QString byId   = server.value("ids").toObject().value(QString::number(userId)).toString();
    const QString byName = server.value("names").toObject().value(nameKey(username)).toString();

    // Kept in lower case, as they always were.
    const QString id = accountId.toLower();
    if ((!byId.isEmpty() && byId != id) || (!byName.isEmpty() && byName != id)) return Verdict::Changed;

    // Nor may the id be another user's: that user's vault would be set aside.
    if (byId.isEmpty() && byName.isEmpty()) {
        if (heldByAnother(serverTag, userId, username, accountId)) return Verdict::Changed;
        return Verdict::New;
    }

    return Verdict::Same;
}

bool KnownAccounts::sameName(const QString& a, const QString& b) {
    return nameKey(a) == nameKey(b);
}

bool KnownAccounts::heldByAnother(const QString& serverTag, quint64 userId, const QString& username, const QString& accountId)
{
    if (!isServerTag(serverTag)) return false;

    const QJsonObject server = load().value(serverTag).toObject();
    const QString id = accountId.toLower();

    const QJsonObject ids = server.value("ids").toObject();
    for (auto it = ids.constBegin(); it != ids.constEnd(); ++it)
        if (it.value().toString() == id && it.key() != QString::number(userId)) return true;

    const QJsonObject names = server.value("names").toObject();
    for (auto it = names.constBegin(); it != names.constEnd(); ++it)
        if (it.value().toString() == id && it.key() != nameKey(username)) return true;

    return false;
}

void KnownAccounts::remember(const QString& serverTag, quint64 userId, const QString& username, const QString& accountId)
{
    if (!isServerTag(serverTag) || !userId || username.trimmed().isEmpty() || !AccountFiles::isAccountId(accountId)) return;

    QJsonObject servers = load();
    const QJsonObject before = servers.value(serverTag).toObject();
    QJsonObject ids = before.value("ids").toObject();
    QJsonObject names = before.value("names").toObject();
    const QString id = accountId.toLower();

    // The name the account had before is no longer its: after a rename it
    // may be somebody else's, and must not stand in their way.
    for (auto it = names.begin(); it != names.end(); ) {
        if (it.value().toString() == id) it = names.erase(it);
        else ++it;
    }

    ids[QString::number(userId)] = id;
    names[nameKey(username)] = id;

    QJsonObject server;
    server["ids"] = ids;
    server["names"] = names;

    // Written only when something changed: this runs at every login.
    if (server == before) return;

    servers[serverTag] = server;
    save(servers);
}

void KnownAccounts::forgetAccount(const QString& serverTag, const QString& accountId) {
    QJsonObject servers = load();
    if (!servers.contains(serverTag)) return;

    const QString id = accountId.toLower();
    QJsonObject server = servers.value(serverTag).toObject();
    for (const char* key : { "ids", "names" }) {
        QJsonObject map = server.value(QLatin1String(key)).toObject();
        for (auto it = map.begin(); it != map.end(); ) {
            if (it.value().toString() == id) it = map.erase(it);
            else ++it;
        }
        server[QLatin1String(key)] = map;
    }

    servers[serverTag] = server;
    save(servers);
}

void KnownAccounts::forgetServer(const QString& serverTag) {
    QJsonObject servers = load();
    if (!servers.contains(serverTag)) return;

    servers.remove(serverTag);
    save(servers);
}

QString KnownAccounts::path() {
    return AccountFiles::dataDir() + QStringLiteral("/known_accounts.json");
}

} // namespace synapsys::network
