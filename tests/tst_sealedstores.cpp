/**
 * @file tst_sealedstores.cpp
 * @brief The SealedStores registry: a rotation reaches every store, and another account opens none of the first one's.
 * @author SashexSRB
 */
#include <QtTest>
#include <QFile>
#include <QStandardPaths>
#include <sodium.h>

#define protected public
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
#include "src/vault/LocalVault.h"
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

    static void saveAll() {
        FavouriteChannels::instance().save();
        MemberNotes::instance().save();
        NotifySettings::instance().save();
        SavedMessages::instance().save();
        FirstContactStore::instance().save();
        KeyLogStore::instance().save();
        PlexusPeersStore::instance().save();
        GifFavorites::instance().save();
        LocalBlocks::instance().save();
    }

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(LocalVault::dataDir().contains(QStringLiteral("qttest")));
        QDir().mkpath(LocalVault::dataDir());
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
            QVERIFY2(LocalVault::openedCopy(path, newKey).has_value(), qPrintable(path + QStringLiteral(" does not open under the new key")));
            QVERIFY2(!LocalVault::openedCopy(path, oldKey).has_value(), qPrintable(path + QStringLiteral(" still opens under the old key")));
        }
    }

    // Signed out and in as someone else: nothing of the first account shows, and its files stay as they were.
    void anotherAccountOpensNothingOfTheFirst() {
        const QByteArray firstKey = randomKey(), secondKey = randomKey();
        SealedStores::openAll(kFirst, firstKey);
        QVERIFY(MemberNotes::instance().setNote(QStringLiteral("20"), QStringLiteral("met at the workshop")));
        QVERIFY(FavouriteChannels::instance().add(QStringLiteral("101")));
        SealedStores::closeAll();

        SealedStores::openAll(kSecond, secondKey);
        QVERIFY(MemberNotes::instance().note(QStringLiteral("20")).isEmpty());
        QVERIFY(!FavouriteChannels::instance().contains(QStringLiteral("101")));
        SealedStores::closeAll();
        QVERIFY(!MemberNotes::instance().isOpen());

        SealedStores::openAll(kFirst, firstKey);
        QCOMPARE(MemberNotes::instance().note(QStringLiteral("20")), QStringLiteral("met at the workshop"));
        QVERIFY(FavouriteChannels::instance().contains(QStringLiteral("101")));
        SealedStores::closeAll();
    }
};

QTEST_GUILESS_MAIN(TestSealedStores)
#include "tst_sealedstores.moc"
