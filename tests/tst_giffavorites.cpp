/**
 * @file tst_giffavorites.cpp
 * @brief Starred GIFs: kept, ordered, sealed, and gone with the vault.
 */

#include <QtTest>
#include <QSignalSpy>
#include <sodium.h>

#include "src/store/GifFavorites.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/LocalVault.h"

using synapsys::network::GifFavorites;
using synapsys::network::AccountFiles;
using synapsys::network::LocalVault;

namespace {
    const QString kAccount = QStringLiteral("ACC0000000000000000000000000000A");

    QByteArray gif(const QByteArray& tag) {
        return QByteArray("GIF89a\x01\0\x01\0\x80\0\0\0\0\0\xFF\xFF\xFF", 19)
             + QByteArray("\x21\xFE", 2) + char(tag.size()) + tag + '\0'
             + QByteArray("\x2C\0\0\0\0\x01\0\x01\0\0\x02\x02\x44\x01\0\x3B", 16);
    }

    QByteArray key(char fill) { return QByteArray(32, fill); }
}

class TestGifFavorites : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_giffavorites"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() {
        GifFavorites::instance().close();
        QDir(GifFavorites::dirFor(kAccount)).removeRecursively();
    }

    void cleanupTestCase() {
        GifFavorites::instance().close();
        QDir(GifFavorites::dirFor(kAccount)).removeRecursively();
    }

    void nothingIsKeptWithoutAnAccount() {
        QVERIFY(!GifFavorites::instance().add(gif("a"), "a.gif", QSize(1, 1)));
        QVERIFY(GifFavorites::instance().entries().isEmpty());
    }

    void theNewestIsFirstAndTheSameGifIsKeptOnce() {
        auto& fav = GifFavorites::instance();
        fav.open(kAccount, key('k'));
        QSignalSpy changed(&fav, &GifFavorites::changed);

        QVERIFY(fav.add(gif("one"), "one.gif", QSize(10, 20)));
        QVERIFY(fav.add(gif("two"), "two.gif", QSize(30, 40)));
        QCOMPARE(fav.entries().size(), 2);
        QCOMPARE(fav.entries()[0].name, QStringLiteral("two.gif"));

        // Starred again from somewhere else: one copy, back at the front.
        QVERIFY(fav.add(gif("one"), "other-name.gif", QSize(10, 20)));
        QCOMPARE(fav.entries().size(), 2);
        QCOMPARE(fav.entries()[0].name, QStringLiteral("one.gif"));
        QVERIFY(fav.contains(GifFavorites::hashOf(gif("one"))));
        QCOMPARE(changed.size(), 3);

        QVERIFY(!fav.add(QByteArray("\x89PNG\r\n\x1a\n", 8), "not.gif", QSize(1, 1)));
    }

    void theyAreThereAfterALogoutAndSealedOnDisk() {
        auto& fav = GifFavorites::instance();
        fav.open(kAccount, key('k'));
        QVERIFY(fav.add(gif("keep-me"), "keep.gif", QSize(5, 5)));

        fav.close();
        QVERIFY(fav.entries().isEmpty());

        // Neither the index nor the file reads as what it holds.
        QDir dir(GifFavorites::dirFor(kAccount));
        for (const QString& name : dir.entryList(QDir::Files)) {
            QFile f(dir.absoluteFilePath(name));
            QVERIFY(f.open(QIODevice::ReadOnly));
            const QByteArray raw = f.readAll();
            QVERIFY2(!raw.contains("keep") && !raw.contains("GIF8"), qPrintable(name));
        }

        fav.open(kAccount, key('k'));
        QCOMPARE(fav.entries().size(), 1);
        QCOMPARE(fav.file(fav.entries()[0].hash), gif("keep-me"));
    }

    void aWrongKeyOpensNothingAndBreaksNothing() {
        auto& fav = GifFavorites::instance();
        fav.open(kAccount, key('k'));
        QVERIFY(fav.add(gif("x"), "x.gif", QSize(1, 1)));
        fav.close();

        fav.open(kAccount, key('w'));
        QVERIFY(fav.entries().isEmpty());
        QVERIFY(fav.file(GifFavorites::hashOf(gif("x"))).isEmpty());
    }

    void aSearchResultIsKnownByWhereItCameFrom() {
        auto& fav = GifFavorites::instance();
        fav.open(kAccount, key('k'));
        QVERIFY(fav.add(gif("klipy"), "k.gif", QSize(1, 1), "cat-dance"));
        QCOMPARE(fav.hashForSource("cat-dance"), GifFavorites::hashOf(gif("klipy")));
        QVERIFY(fav.hashForSource("other").isEmpty());

        fav.close();
        fav.open(kAccount, key('k'));
        QCOMPARE(fav.hashForSource("cat-dance"), GifFavorites::hashOf(gif("klipy")));
    }

    void unstarringDeletesTheCopy() {
        auto& fav = GifFavorites::instance();
        fav.open(kAccount, key('k'));
        QVERIFY(fav.add(gif("gone"), "gone.gif", QSize(1, 1)));

        const QString hash = GifFavorites::hashOf(gif("gone"));
        fav.remove(hash);
        QVERIFY(!fav.contains(hash));
        QVERIFY(!QFile::exists(GifFavorites::dirFor(kAccount) + "/" + hash + ".json"));
    }

    void theOldestGoesPastTheLimit() {
        auto& fav = GifFavorites::instance();
        fav.open(kAccount, key('k'));
        for (int i = 0; i <= GifFavorites::kMaxEntries; ++i)
            QVERIFY(fav.add(gif(QByteArray::number(i)), "g.gif", QSize(1, 1)));

        QCOMPARE(fav.entries().size(), GifFavorites::kMaxEntries);
        QVERIFY(!fav.contains(GifFavorites::hashOf(gif("0"))));
        QVERIFY(fav.contains(GifFavorites::hashOf(gif(QByteArray::number(GifFavorites::kMaxEntries)))));
    }

    void aPurgedVaultTakesThemAlong() {
        auto& fav = GifFavorites::instance();
        fav.open(kAccount, key('k'));
        QVERIFY(fav.add(gif("p"), "p.gif", QSize(1, 1)));
        fav.close();

        QVERIFY(QDir(GifFavorites::dirFor(kAccount)).exists());
        LocalVault::purge(kAccount);
        QVERIFY(!QDir(GifFavorites::dirFor(kAccount)).exists());
    }
};

QTEST_GUILESS_MAIN(TestGifFavorites)
#include "tst_giffavorites.moc"
