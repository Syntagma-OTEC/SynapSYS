/**
 * @file tst_sealedstores.cpp
 * @brief The SealedStores registry: a rotation reaches every store, another account opens none of the first one's, and a file that does not open is never written over.
 * @author SashexSRB
 */
#include <QtTest>
#include <QFile>
#include <QJsonObject>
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

        // The same format again: it opens, with what it held.
        envelope.remove(QStringLiteral("format"));
        SealedFiles::writeJsonAtomically(path, envelope);
        SealedStores::openAll(kFirst, key);
        QCOMPARE(MemberNotes::instance().note(20), QStringLiteral("kept"));
        SealedStores::closeAll();
    }
};

QTEST_GUILESS_MAIN(TestSealedStores)
#include "tst_sealedstores.moc"
