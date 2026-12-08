/**
 * @file AppLockSettings.cpp
 * @brief Implementation of AppLockSettings.h.
 * @author SashexSRB
 */

#include "AppLockSettings.h"

#include "src/vault/AccountFiles.h"

#include <QSettings>

#include <algorithm>

namespace synapsys::utils::appLock {

namespace {
    QString group(const QString& accountId) {
        return QStringLiteral("appLock/") + accountId;
    }

    bool offered(int minutes) {
        return std::find(std::begin(kIdleChoices), std::end(kIdleChoices), minutes) != std::end(kIdleChoices);
    }
}

bool enabled(const QString& accountId) {
    if (!network::AccountFiles::isAccountId(accountId)) return false;
    return QSettings().value(group(accountId) + QStringLiteral("/on"), false).toBool();
}

int idleMinutes(const QString& accountId) {
    if (!network::AccountFiles::isAccountId(accountId)) return kDefaultIdleMinutes;

    // A value edited by hand, or from a later version, is read as the default.
    const int minutes = QSettings().value(group(accountId) + QStringLiteral("/idleMinutes"), kDefaultIdleMinutes).toInt();
    return offered(minutes) ? minutes : kDefaultIdleMinutes;
}

void store(const QString& accountId, bool on, int minutes) {
    if (!network::AccountFiles::isAccountId(accountId)) return;

    QSettings settings;
    settings.setValue(group(accountId) + QStringLiteral("/on"), on);
    settings.setValue(group(accountId) + QStringLiteral("/idleMinutes"), offered(minutes) ? minutes : kDefaultIdleMinutes);
}

void forget(const QString& accountId) {
    if (!network::AccountFiles::isAccountId(accountId)) return;
    QSettings().remove(group(accountId));
}
}
