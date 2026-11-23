#include "LoginHints.h"

#include <sodium.h>

#include <QSettings>

namespace synapsys::auth {

namespace {
    /** @brief The settings group every hint is kept under. */
    const QString kGroup = QStringLiteral("loginHints");

    /** @brief The longest cookie kept; the server's are well under it. */
    constexpr int kMaxDevice = 128;

    /** @brief A name for one account on one server that names neither. */
    QString keyFor(const QByteArray& serverIdentityKey, const QString& username) {
        const QByteArray name = username.trimmed().toCaseFolded().toUtf8();
        QByteArray in = QByteArrayLiteral("synapsys-login-hints-v1");
        in.append(serverIdentityKey).append('\0').append(name);
        unsigned char digest[16];
        crypto_generichash(digest, sizeof(digest), reinterpret_cast<const unsigned char*>(in.constData()),
                           static_cast<unsigned long long>(in.size()), nullptr, 0);
        return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(digest), sizeof(digest)).toHex());
    }
}

LoginHints LoginHints::load(const QByteArray& serverIdentityKey, const QString& username) {
    LoginHints hints;
    if (serverIdentityKey.isEmpty() || username.trimmed().isEmpty()) return hints;

    QSettings settings;
    settings.beginGroup(kGroup + QLatin1Char('/') + keyFor(serverIdentityKey, username));
    const QString device = settings.value(QStringLiteral("device")).toString();
    if (device.size() <= kMaxDevice) hints.device = device;
    hints.modern = settings.value(QStringLiteral("modern"), false).toBool();
    return hints;
}

void LoginHints::save(const QByteArray& serverIdentityKey, const QString& username) const {
    if (serverIdentityKey.isEmpty() || username.trimmed().isEmpty()) return;

    QSettings settings;
    settings.beginGroup(kGroup + QLatin1Char('/') + keyFor(serverIdentityKey, username));
    if (device.isEmpty() || device.size() > kMaxDevice) settings.remove(QStringLiteral("device"));
    else settings.setValue(QStringLiteral("device"), device);
    settings.setValue(QStringLiteral("modern"), modern);
}

void LoginHints::forget(const QByteArray& serverIdentityKey, const QString& username) {
    if (serverIdentityKey.isEmpty() || username.trimmed().isEmpty()) return;
    QSettings settings;
    settings.remove(kGroup + QLatin1Char('/') + keyFor(serverIdentityKey, username));
}

} // namespace synapsys::auth
