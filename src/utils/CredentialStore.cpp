#include "CredentialStore.h"

#include <QDebug>
#include <QSettings>

#if defined(Q_OS_WIN)
#include <windows.h>
#include <wincrypt.h>
#elif defined(SYNAPSYS_HAVE_QTDBUS)
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QDBusVariant>
#include <QEventLoop>
#include <QMap>
#include <QObject>
#include <QTimer>
#include <QVariantMap>
#endif

#if defined(SYNAPSYS_HAVE_QTDBUS) && !defined(Q_OS_WIN)
namespace synapsys::utils::dbus {

    /** @brief The Secret struct the service uses: (oayays). */
    struct Secret {
        QDBusObjectPath session;
        QByteArray      parameters;
        QByteArray      value;
        QString         contentType;
    };

    inline QDBusArgument& operator<<(QDBusArgument& arg, const Secret& s) {
        arg.beginStructure();
        arg << s.session << s.parameters << s.value << s.contentType;
        arg.endStructure();
        return arg;
    }

    inline const QDBusArgument& operator>>(const QDBusArgument& arg, Secret& s) {
        arg.beginStructure();
        arg >> s.session >> s.parameters >> s.value >> s.contentType;
        arg.endStructure();
        return arg;
    }

    /**
     * @class PromptWaiter
     * @brief Receives a Prompt's Completed signal, which QtDBus can only deliver to a slot.
     */
    class PromptWaiter : public QObject {
        Q_OBJECT
    public:
        bool dismissed = true;
    public slots:
        void completed(bool wasDismissed, const QDBusVariant&) {
            dismissed = wasDismissed;
            emit done();
        }
    signals:
        void done();
    };

}
Q_DECLARE_METATYPE(synapsys::utils::dbus::Secret)
#endif

namespace synapsys::utils {

// ---------------------------------------------------------------------------
// Windows: DPAPI. The blob is bound to the user account and the machine, and
// only ever decrypts for that user. It is kept in the settings file, which is
// fine: without the user's login session the bytes are noise.
// ---------------------------------------------------------------------------
#if defined(Q_OS_WIN)

namespace {
    QString settingsKeyFor(const QString& key) { return QStringLiteral("credentials/") + key; }
}

bool CredentialStore::available() { return true; }

bool CredentialStore::hasBackend() { return true; }

bool CredentialStore::store(const QString& key, const QByteArray& secret, const QString& label) {
    Q_UNUSED(label);
    DATA_BLOB in;
    in.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(secret.constData()));
    in.cbData = static_cast<DWORD>(secret.size());
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"SynapSYS", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return false;
    const QByteArray blob(reinterpret_cast<const char*>(out.pbData), static_cast<int>(out.cbData));
    LocalFree(out.pbData);

    QSettings settings;
    settings.setValue(settingsKeyFor(key), blob.toBase64());
    return true;
}

bool CredentialStore::load(const QString& key, QByteArray& out) {
    QSettings settings;
    const QByteArray blob = QByteArray::fromBase64(settings.value(settingsKeyFor(key)).toByteArray());
    if (blob.isEmpty()) return false;

    DATA_BLOB in;
    in.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(blob.constData()));
    in.cbData = static_cast<DWORD>(blob.size());
    DATA_BLOB plain{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &plain))
        return false;
    out = QByteArray(reinterpret_cast<const char*>(plain.pbData), static_cast<int>(plain.cbData));
    SecureZeroMemory(plain.pbData, plain.cbData);
    LocalFree(plain.pbData);
    return true;
}

bool CredentialStore::remove(const QString& key) {
    QSettings settings;
    settings.remove(settingsKeyFor(key));
    return true;
}

// ---------------------------------------------------------------------------
// Linux: the freedesktop Secret Service, spoken directly over QtDBus. A plain
// (unencrypted) session is used: D-Bus on the session bus is already private
// to the user, which is the same trust the keyring daemon itself relies on.
// ---------------------------------------------------------------------------
#elif defined(SYNAPSYS_HAVE_QTDBUS)

namespace {
    using dbus::Secret;
    using dbus::PromptWaiter;
    using Attributes = QMap<QString, QString>;

    constexpr auto kService      = "org.freedesktop.secrets";
    constexpr auto kServicePath  = "/org/freedesktop/secrets";
    constexpr auto kServiceIf    = "org.freedesktop.Secret.Service";
    constexpr auto kCollectionIf = "org.freedesktop.Secret.Collection";
    constexpr auto kItemIf       = "org.freedesktop.Secret.Item";
    constexpr auto kPromptIf     = "org.freedesktop.Secret.Prompt";
    constexpr auto kSessionIf    = "org.freedesktop.Secret.Session";
    constexpr auto kDefaultCollection = "/org/freedesktop/secrets/aliases/default";
    constexpr auto kAppAttribute = "synapsys-application";
    constexpr auto kKeyAttribute = "synapsys-key";

    void registerTypes() {
        static const bool once = [] {
            qDBusRegisterMetaType<Secret>();
            qDBusRegisterMetaType<Attributes>();
            qDBusRegisterMetaType<QList<QDBusObjectPath>>();
            return true;
        }();
        Q_UNUSED(once);
    }

    Attributes attributesFor(const QString& key) {
        Attributes attrs;
        attrs.insert(QLatin1String(kAppAttribute), QStringLiteral("SynapSYS"));
        attrs.insert(QLatin1String(kKeyAttribute), key);
        return attrs;
    }

    /**
     * @brief Runs a prompt the service handed back and waits for it to finish.
     * @return true if there was no prompt, or it completed without being dismissed.
     */
    bool completePrompt(const QDBusObjectPath& prompt) {
        if (prompt.path().isEmpty() || prompt.path() == QLatin1String("/")) return true;

        PromptWaiter waiter;
        QEventLoop loop;
        QObject::connect(&waiter, &PromptWaiter::done, &loop, &QEventLoop::quit);
        QDBusConnection::sessionBus().connect(kService, prompt.path(), kPromptIf, QStringLiteral("Completed"),
                                              &waiter, SLOT(completed(bool,QDBusVariant)));
        QTimer::singleShot(60000, &loop, &QEventLoop::quit);

        QDBusInterface promptIf(kService, prompt.path(), kPromptIf, QDBusConnection::sessionBus());
        promptIf.call(QStringLiteral("Prompt"), QString());
        loop.exec();
        return !waiter.dismissed;
    }

    /** @brief Opens a plain session. Empty path on failure. */
    QDBusObjectPath openSession() {
        QDBusInterface service(kService, kServicePath, kServiceIf, QDBusConnection::sessionBus());
        if (!service.isValid()) return QDBusObjectPath();

        QDBusMessage reply = service.call(QStringLiteral("OpenSession"), QStringLiteral("plain"),
                                          QVariant::fromValue(QDBusVariant(QString())));
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() < 2) return QDBusObjectPath();
        return qdbus_cast<QDBusObjectPath>(reply.arguments().at(1));
    }

    void closeSession(const QDBusObjectPath& session) {
        if (session.path().isEmpty()) return;
        QDBusInterface s(kService, session.path(), kSessionIf, QDBusConnection::sessionBus());
        s.call(QStringLiteral("Close"));
    }

    /** @brief Makes sure the default collection is unlocked. */
    bool unlockDefaultCollection() {
        QDBusInterface service(kService, kServicePath, kServiceIf, QDBusConnection::sessionBus());
        QList<QDBusObjectPath> paths{ QDBusObjectPath(QLatin1String(kDefaultCollection)) };
        QDBusMessage reply = service.call(QStringLiteral("Unlock"), QVariant::fromValue(paths));
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() < 2) return false;
        return completePrompt(qdbus_cast<QDBusObjectPath>(reply.arguments().at(1)));
    }

    /** @brief Item paths matching our key, unlocking them if needed. */
    QList<QDBusObjectPath> findItems(const QString& key) {
        QDBusInterface service(kService, kServicePath, kServiceIf, QDBusConnection::sessionBus());
        QDBusMessage reply = service.call(QStringLiteral("SearchItems"), QVariant::fromValue(attributesFor(key)));
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() < 2) return {};

        QList<QDBusObjectPath> unlocked = qdbus_cast<QList<QDBusObjectPath>>(reply.arguments().at(0));
        QList<QDBusObjectPath> locked   = qdbus_cast<QList<QDBusObjectPath>>(reply.arguments().at(1));
        if (!locked.isEmpty()) {
            QDBusMessage unlock = service.call(QStringLiteral("Unlock"), QVariant::fromValue(locked));
            if (unlock.type() == QDBusMessage::ReplyMessage && unlock.arguments().size() >= 2
                && completePrompt(qdbus_cast<QDBusObjectPath>(unlock.arguments().at(1)))) {
                unlocked += qdbus_cast<QList<QDBusObjectPath>>(unlock.arguments().at(0));
            }
        }
        return unlocked;
    }
}

bool CredentialStore::hasBackend() { return true; }

bool CredentialStore::available() {
    registerTypes();
    if (!QDBusConnection::sessionBus().isConnected()) return false;
    QDBusInterface service(kService, kServicePath, kServiceIf, QDBusConnection::sessionBus());
    if (!service.isValid()) return false;
    QDBusReply<QDBusObjectPath> alias = service.call(QStringLiteral("ReadAlias"), QStringLiteral("default"));
    return alias.isValid() && alias.value().path() != QLatin1String("/");
}

bool CredentialStore::store(const QString& key, const QByteArray& secret, const QString& label) {
    registerTypes();
    if (!available()) return false;
    if (!unlockDefaultCollection()) return false;

    const QDBusObjectPath session = openSession();
    if (session.path().isEmpty()) return false;

    QVariantMap properties;
    properties.insert(QStringLiteral("org.freedesktop.Secret.Item.Label"), label);
    properties.insert(QStringLiteral("org.freedesktop.Secret.Item.Attributes"), QVariant::fromValue(attributesFor(key)));

    Secret payload;
    payload.session     = session;
    payload.value       = secret;
    payload.contentType = QStringLiteral("text/plain");

    QDBusInterface collection(kService, QLatin1String(kDefaultCollection), kCollectionIf, QDBusConnection::sessionBus());
    QDBusMessage reply = collection.call(QStringLiteral("CreateItem"), properties,
                                         QVariant::fromValue(payload), true);
    closeSession(session);

    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() < 2) {
        qWarning() << "CredentialStore: CreateItem failed:" << reply.errorMessage();
        return false;
    }
    return completePrompt(qdbus_cast<QDBusObjectPath>(reply.arguments().at(1)));
}

bool CredentialStore::load(const QString& key, QByteArray& out) {
    registerTypes();
    if (!available()) return false;

    const QList<QDBusObjectPath> items = findItems(key);
    if (items.isEmpty()) return false;

    const QDBusObjectPath session = openSession();
    if (session.path().isEmpty()) return false;

    QDBusInterface item(kService, items.first().path(), kItemIf, QDBusConnection::sessionBus());
    QDBusMessage reply = item.call(QStringLiteral("GetSecret"), QVariant::fromValue(session));
    closeSession(session);

    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) return false;
    const Secret secret = qdbus_cast<Secret>(reply.arguments().at(0));
    out = secret.value;
    return !out.isEmpty();
}

bool CredentialStore::remove(const QString& key) {
    registerTypes();
    if (!available()) return false;

    bool ok = true;
    for (const QDBusObjectPath& path : findItems(key)) {
        QDBusInterface item(kService, path.path(), kItemIf, QDBusConnection::sessionBus());
        QDBusReply<QDBusObjectPath> reply = item.call(QStringLiteral("Delete"));
        ok = ok && reply.isValid() && completePrompt(reply.value());
    }
    return ok;
}

// ---------------------------------------------------------------------------
// Nothing platform-specific was built in: the settings file, as before.
// ---------------------------------------------------------------------------
#else

// ---------------------------------------------------------------------------
// No credential store in this build. Nothing is kept: the settings file is
// readable by anything running as the user, and by anyone who copies it.
// What an older build left there is wiped whenever it is looked for.
// ---------------------------------------------------------------------------
namespace {
    QString settingsKeyFor(const QString& key) { return QStringLiteral("credentials/") + key; }
}

bool CredentialStore::available() { return false; }

bool CredentialStore::hasBackend() { return false; }

bool CredentialStore::store(const QString& key, const QByteArray& secret, const QString& label) {
    Q_UNUSED(secret);
    Q_UNUSED(label);
    qWarning() << "CredentialStore: no credential store in this build; not keeping" << key;
    QSettings().remove(settingsKeyFor(key));
    return false;
}

bool CredentialStore::load(const QString& key, QByteArray& out) {
    out.clear();
    QSettings().remove(settingsKeyFor(key));
    return false;
}

bool CredentialStore::remove(const QString& key) {
    QSettings().remove(settingsKeyFor(key));
    return true;
}

#endif

} // namespace synapsys::utils

#if defined(SYNAPSYS_HAVE_QTDBUS) && !defined(Q_OS_WIN)
#include "CredentialStore.moc"
#endif
