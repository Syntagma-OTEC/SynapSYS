/**
 * @file tst_storegolden.cpp
 * @brief Each account store opens a file in today's format and saves back the same bytes; it builds on older trees too.
 * @author SashexSRB
 */
#include <QtTest>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <QStandardPaths>
#include <sodium.h>

#include "support/StoreSave.h"
#include "src/store/BlockedUsers.h"
#include "src/store/FavouriteChannels.h"
#include "src/store/FirstContactStore.h"
#include "src/store/GifFavorites.h"
#include "src/store/KeyLogStore.h"
#include "src/store/MemberNotes.h"
#include "src/store/NotifySettings.h"
#include "src/store/PlexusPeersStore.h"
#include "src/store/SavedMessages.h"
#include "src/store/ServerManager.h"
#include "src/store/ServerTrustStore.h"
#if __has_include("src/store/LocalBlocks.h")
#include "src/store/LocalBlocks.h"
#endif
#undef protected
#undef private
#include "src/model/PeerRef.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/SealedFiles.h"

using namespace synapsys::network;

#if __has_include("src/store/LocalBlocks.h")
using GifStore = GifFavorites;
#else
// The older tree: the same steps under their old names.
struct GifStore {
    static GifStore& instance() { static GifStore one; return one; }
    static QString pathFor(const QString& accountId) { return GifFavorites::dirFor(accountId) + QStringLiteral("/index.json"); }
    void open(const QString& accountId, const QByteArray& key) { GifFavorites::instance().open(accountId, key); }
    bool isOpen() const { return GifFavorites::instance().isOpen(); }
    void save() { GifFavorites::instance().saveIndex(); }
    void close() { GifFavorites::instance().close(); }
};
struct LocalBlocks {
    static LocalBlocks& instance() { static LocalBlocks one; return one; }
    static QString pathFor(const QString& accountId) { return BlockedUsers::localPathFor(accountId); }
    void open(const QString& accountId, const QByteArray& key) { BlockedUsers::instance().openLocal(accountId, key); }
    bool isOpen() const { return !BlockedUsers::instance().localAccount_.isEmpty(); }
    void save() { BlockedUsers::instance().saveLocal(); }
    void close() { BlockedUsers::instance().closeLocal(); }
};
#endif

class TestStoreGolden : public QObject {
    Q_OBJECT

    const QString kAccount = QStringLiteral("ACC0000000000000000000000000000E");
    QByteArray key_;

    // Sealed as today's code seals it, opened and saved by the store under test: the plaintext comes back byte for byte.
    template <class Store, class Json> void roundTrip(Store& store, const QString& path, const Json& today) {
        QFile::remove(path);
        SealedFiles::writeJsonAtomically(path, SealedFiles::seal(key_, QJsonDocument(today).toJson(QJsonDocument::Compact)));
        store.open(kAccount, key_);
        QVERIFY(store.isOpen());
        if constexpr (std::is_base_of_v<SealedAccountStore, Store>) synapsys::test::saveStore(store);
        else store.save();
        const QByteArray saved = SealedFiles::open(key_, SealedFiles::readJson(path));
        QCOMPARE(QString::fromUtf8(saved), QString::fromUtf8(QJsonDocument(today).toJson(QJsonDocument::Compact)));
        store.close();
        QFile::remove(path);
    }

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
        QDir().mkpath(AccountFiles::dataDir());
        key_ = QByteArray(32, '\0');
        randombytes_buf(key_.data(), static_cast<size_t>(key_.size()));
        QSettings().remove(QStringLiteral("announcements/notify"));
    }

    void favouriteChannels() {
        roundTrip(FavouriteChannels::instance(), FavouriteChannels::pathFor(kAccount),
                  QJsonObject{ { "channels", QJsonArray{ "101", "202" } } });
    }

    void memberNotes() {
        roundTrip(MemberNotes::instance(), MemberNotes::pathFor(kAccount),
                  QJsonObject{ { "notes", QJsonObject{ { "20", "met at the workshop" }, { "21", "plays bass" } } } });
    }

    void notifySettings() {
        roundTrip(NotifySettings::instance(), NotifySettings::pathFor(kAccount),
                  QJsonObject{ { "places", QJsonArray{ QJsonObject{ { "k", "c101" }, { "l", 3 }, { "e", true } } } } });
    }

    void savedMessages() {
        const QJsonObject entry{ { "dm", false }, { "place", "101" }, { "message", "5001" }, { "authorId", "20" },
                                 { "author", "Ana" }, { "where", "general" }, { "text", "hello" },
                                 { "sent", "1700000000000" }, { "saved", "1700000001000" }, { "remind", "0" }, { "reminded", false } };
        roundTrip(SavedMessages::instance(), SavedMessages::pathFor(kAccount), QJsonObject{ { "saved", QJsonArray{ entry } } });
    }

    void firstContact() {
        roundTrip(FirstContactStore::instance(), FirstContactStore::pathFor(kAccount),
                  QJsonObject{ { "hints", QJsonArray{ "20", "21" } }, { "verifiedOnly", true }, { "held", QJsonArray{} } });
    }

    void keyLog() {
        roundTrip(KeyLogStore::instance(), KeyLogStore::pathFor(kAccount),
                  QJsonObject{ { "contradictions", QJsonArray{} }, { "gossip", QJsonArray{} }, { "unproven", QJsonArray{} },
                               { "resolved", QJsonArray{} } });
    }

    void plexusPeers() {
        QByteArray serverKey(32, '\0');
        randombytes_buf(serverKey.data(), static_cast<size_t>(serverKey.size()));
        const QJsonObject server{ { "key", QString::fromLatin1(serverKey.toBase64()) }, { "alias", "kestrel" } };
        roundTrip(PlexusPeersStore::instance(), PlexusPeersStore::pathFor(kAccount),
                  QJsonObject{ { "servers", QJsonArray{ server } }, { "names", QJsonArray{} }, { "superseded", QJsonArray{} } });
    }

    void gifIndex() {
        const QJsonObject entry{ { "hash", QString(64, QLatin1Char('a')) }, { "name", "wave" }, { "width", 120 },
                                 { "height", 80 }, { "added", qint64(1700000000000) }, { "source", "" } };
        roundTrip(GifStore::instance(), GifStore::pathFor(kAccount), QJsonArray{ entry });
    }

    // The plain files kept before sign-in: read and written back byte for byte, and the owner's alone.
    void plainServerFiles() {
        const QString pins = AccountFiles::dataDir() + QStringLiteral("/golden_known_servers.json");
        const QString saved = AccountFiles::dataDir() + QStringLiteral("/golden_saved_servers.json");
        const QByteArray pinsToday = QJsonDocument(QJsonObject{ { "srv1", QString::fromLatin1(QByteArray(32, '\x07').toBase64()) } })
                                         .toJson(QJsonDocument::Compact);
        const QJsonObject server{ { "id", "s1" }, { "name", "Home" }, { "host", "chat.example.org" }, { "port", 7777 },
                                  { "icon", "" }, { "apoptosis", true } };
        const QByteArray savedToday = QJsonDocument(QJsonArray{ server }).toJson(QJsonDocument::Compact);
        for (const auto& [path, today] : { std::pair{ pins, pinsToday }, std::pair{ saved, savedToday } }) {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(today) == today.size());
        }

        ServerTrustStore(pins).forget(QStringLiteral("none"));
        ServerManager(saved).remove(QStringLiteral("none"));

        for (const auto& [path, today] : { std::pair{ pins, pinsToday }, std::pair{ saved, savedToday } }) {
            QFile f(path);
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(f.readAll(), today);
#ifndef Q_OS_WIN
            QCOMPARE(QFile::permissions(path) & ~(QFile::ReadUser | QFile::WriteUser), QFile::ReadOwner | QFile::WriteOwner);
#endif
            QFile::remove(path);
        }
    }

    void localBlocks() {
        const QString nobody = peer::unansweredKey(QStringLiteral("a1b2c3d4e5f60718293a4b5c6d7e8f90"), QStringLiteral("someone"));
        roundTrip(LocalBlocks::instance(), LocalBlocks::pathFor(kAccount),
                  QJsonObject{ { "blocks", QJsonArray{ QJsonObject{ { "id", nobody }, { "at", "1234" } } } } });
    }
};

QTEST_GUILESS_MAIN(TestStoreGolden)
#include "tst_storegolden.moc"
