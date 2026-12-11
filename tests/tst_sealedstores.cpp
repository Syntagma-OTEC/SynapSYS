/**
 * @file tst_sealedstores.cpp
 * @brief The SealedStores registry: a rotation reaches every store, another account opens none of the first one's, and a file that does not open is never written over.
 * @author SashexSRB
 */
#include <QtTest>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <sodium.h>

#include "support/StoreSave.h"
#include "src/store/FavouriteChannels.h"
#include "src/store/FirstContactStore.h"
#include "src/store/GifFavorites.h"
#include "src/store/KeyLogStore.h"
#include "src/store/LocalBlocks.h"
#include "src/store/MemberNotes.h"
#include "src/store/NotifySettings.h"
#include "src/store/PlexusPeersStore.h"
#include "src/store/SavedMessages.h"
#undef protected
#include "src/store/SealedAccountStore.h"
#include "src/store/KnownAccounts.h"
#include "src/store/ReadStateStore.h"
#include "src/store/ServerManager.h"
#include "src/store/ServerTrustStore.h"
#include "src/platform/DevicePrivateFile.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/SealedFiles.h"
#include "src/vault/MasterKeyHolders.h"

using namespace synapsys::network;

class TestSealedStores : public QObject {
    Q_OBJECT

    const QString kFirst = QStringLiteral("ACC0000000000000000000000000000D");
    const QString kSecond = QStringLiteral("ACC0000000000000000000000000000C");

    static QByteArray randomKey() {
        QByteArray key(32, '\0');
        randombytes_buf(key.data(), static_cast<size_t>(key.size()));
        return key;
    }

    static QStringList paths(const QString& account) {
        return { FavouriteChannels::pathFor(account), MemberNotes::pathFor(account), NotifySettings::pathFor(account),
                 SavedMessages::pathFor(account), FirstContactStore::pathFor(account), KeyLogStore::pathFor(account),
                 PlexusPeersStore::pathFor(account), GifFavorites::pathFor(account), LocalBlocks::pathFor(account) };
    }

    static QByteArray readAll(const QString& path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }

    static void writeAs(const QString& path, const QByteArray& bytes) {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(bytes);
    }

    static void saveAll() {
        synapsys::test::saveStore(FavouriteChannels::instance());
        synapsys::test::saveStore(MemberNotes::instance());
        synapsys::test::saveStore(NotifySettings::instance());
        synapsys::test::saveStore(SavedMessages::instance());
        synapsys::test::saveStore(FirstContactStore::instance());
        synapsys::test::saveStore(KeyLogStore::instance());
        synapsys::test::saveStore(PlexusPeersStore::instance());
        synapsys::test::saveStore(GifFavorites::instance());
        synapsys::test::saveStore(LocalBlocks::instance());
    }

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
        QDir().mkpath(AccountFiles::dataDir());
        for (const QString& path : paths(kFirst) + paths(kSecond)) QFile::remove(path);
    }

    // Opened under the old key, rotated, then written: every registered store's file opens under the new key only.
    void aRotationReachesEveryStore() {
        const QByteArray oldKey = randomKey(), newKey = randomKey();
        SealedStores::openAll(kFirst, oldKey);
        masterkeys::replace(oldKey, newKey);
        saveAll();
        SealedStores::closeAll();

        for (const QString& path : paths(kFirst)) {
            QVERIFY2(SealedFiles::openedCopy(path, newKey).has_value(), qPrintable(path + QStringLiteral(" does not open under the new key")));
            QVERIFY2(!SealedFiles::openedCopy(path, oldKey).has_value(), qPrintable(path + QStringLiteral(" still opens under the old key")));
        }
    }

    // Signed out and in as someone else: nothing of the first account shows, and its files stay as they were.
    void anotherAccountOpensNothingOfTheFirst() {
        for (const QString& path : paths(kFirst) + paths(kSecond)) QFile::remove(path);
        const QByteArray firstKey = randomKey(), secondKey = randomKey();
        SealedStores::openAll(kFirst, firstKey);
        QVERIFY(MemberNotes::instance().setNote(20, QStringLiteral("met at the workshop")));
        QVERIFY(FavouriteChannels::instance().add(QStringLiteral("101")));
        SealedStores::closeAll();

        SealedStores::openAll(kSecond, secondKey);
        QVERIFY(MemberNotes::instance().note(20).isEmpty());
        QVERIFY(!FavouriteChannels::instance().contains(QStringLiteral("101")));
        SealedStores::closeAll();
        QVERIFY(!MemberNotes::instance().isOpen());

        SealedStores::openAll(kFirst, firstKey);
        QCOMPARE(MemberNotes::instance().note(20), QStringLiteral("met at the workshop"));
        QVERIFY(FavouriteChannels::instance().contains(QStringLiteral("101")));
        SealedStores::closeAll();
    }

    // Under another key, or in a later client's format: read as empty, and every save leaves the file as it was.
    void aFileThatDoesNotOpenIsLeftAsItIs() {
        for (const QString& path : paths(kFirst)) QFile::remove(path);
        const QByteArray key = randomKey();
        const QString path = MemberNotes::pathFor(kFirst);
        SealedStores::openAll(kFirst, key);
        QVERIFY(MemberNotes::instance().setNote(20, QStringLiteral("kept")));
        SealedStores::closeAll();

        QJsonObject envelope = SealedFiles::readJson(path);
        envelope[QStringLiteral("format")] = SealedFiles::kSealedFormat + 1;
        SealedFiles::writeJsonAtomically(path, envelope);

        for (const QByteArray& opener : { key, randomKey() }) {
            const QByteArray before = readAll(path);
            SealedStores::openAll(kFirst, opener);
            QVERIFY(MemberNotes::instance().note(20).isEmpty());
            MemberNotes::instance().setNote(21, QStringLiteral("not written"));
            saveAll();
            SealedStores::closeAll();
            QCOMPARE(readAll(path), before);
        }

        // The same format again, as another program writes it: it opens, with what it held.
        envelope.remove(QStringLiteral("format"));
        writeAs(path, QJsonDocument(envelope).toJson());
        SealedStores::openAll(kFirst, key);
        QCOMPARE(MemberNotes::instance().note(20), QStringLiteral("kept"));
        SealedStores::closeAll();
    }

    // A plain file of a shape this client does not know, or no JSON at all: read as empty, and never written over.
    void aPlainFileItDoesNotKnowIsLeftAsItIs() {
        const QString tag = QStringLiteral("0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a");
        const QString servers = AccountFiles::dataDir() + QStringLiteral("/saved_servers.json");
        const QString pins = AccountFiles::dataDir() + QStringLiteral("/known_servers.json");
        const QList<std::pair<QString, QByteArray>> files = {
            { KnownAccounts::path(), R"({"v":2,"servers":{}})" },
            { servers, R"({"servers":[]})" },
            { pins, R"({"srv1":{"key":"x"}})" },
            { ReadStateStore::pathFor(kFirst), R"({"version":2,"channels":{}})" },
        };
        for (const auto& [path, bytes] : files) {
            writeAs(path, bytes);
            KnownAccounts::remember(tag, 1, QStringLiteral("alice"), kFirst);
            ServerManager(servers).add(QStringLiteral("Friends"), QStringLiteral("chat.example.org"), 7000);
            ServerTrustStore(pins).trust(QStringLiteral("srv2"), QByteArray(32, '\x09'));
            ReadStateStore rs(kFirst);
            rs.setLastRead(QStringLiteral("101"), QStringLiteral("777"));
            rs.save();
            QCOMPARE(readAll(path), bytes);
            QFile::remove(path);
        }

        // No JSON: held as it is; once it is gone, written again.
        const QString path = KnownAccounts::path();
        writeAs(path, "not json");
        QVERIFY(synapsys::utils::DevicePrivateFile::read(path).isNull());
        QVERIFY(!synapsys::utils::DevicePrivateFile::write(path, QJsonDocument(QJsonObject{ { "v", 1 } })));
        QCOMPARE(readAll(path), QByteArray("not json"));
        QFile::remove(path);
        QVERIFY(synapsys::utils::DevicePrivateFile::write(path, QJsonDocument(QJsonObject{ { "v", 1 } })));
        QFile::remove(path);
    }
};

QTEST_GUILESS_MAIN(TestSealedStores)
#include "tst_sealedstores.moc"
