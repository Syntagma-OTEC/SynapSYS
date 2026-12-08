/**
 * @file tst_masterkeyholders.cpp
 * @brief Every store that keeps a copy of the master key gets the rotated key.
 * @author SashexSRB
 */
#include <QtTest>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QStandardPaths>
#include <sodium.h>

#include "src/store/BlockedUsers.h"
#include "src/store/LocalBlocks.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/SealedFiles.h"
#include "src/vault/MasterKeyHolders.h"
#include "src/store/MemberNotes.h"
#include "src/model/PeerRef.h"
#include "src/store/PlexusPeersStore.h"

using namespace synapsys::network;

class TestMasterKeyHolders : public QObject {
    Q_OBJECT

    const QString kAccount = QStringLiteral("ACC0000000000000000000000000000F");

    static QByteArray randomKey() {
        QByteArray key(32, '\0');
        randombytes_buf(key.data(), static_cast<size_t>(key.size()));
        return key;
    }

    // The file opens under @p key alone: no key ring is held in this process.
    static bool opensUnder(const QString& path, const QByteArray& key) {
        return SealedFiles::openedCopy(path, key).has_value();
    }

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
        QDir().mkpath(AccountFiles::dataDir());
        QFile::remove(LocalBlocks::pathFor(kAccount));
        QFile::remove(PlexusPeersStore::pathFor(kAccount));
        QFile::remove(MemberNotes::pathFor(kAccount));
    }

    // Opened under the old key, rotated, then written: each file opens under the new key only.
    void aRotatedKeyReachesEveryHolder() {
        const QByteArray oldKey = randomKey(), newKey = randomKey();

        auto& blocks = BlockedUsers::instance();
        auto& peers = PlexusPeersStore::instance();
        auto& notes = MemberNotes::instance();
        LocalBlocks::instance().open(kAccount, oldKey);
        peers.open(kAccount, oldKey);
        notes.open(kAccount, oldKey);

        masterkeys::replace(oldKey, newKey);

        const QByteArray serverKey = randomKey();
        const QString tag = peer::tagOfServerKey(serverKey);
        blocks.apply(peer::unansweredKey(tag, QStringLiteral("someone")), true, 1234);
        PlexusPeersStore::Server server;
        server.tag = tag;
        server.key = serverKey;
        server.alias = QStringLiteral("kestrel");
        server.linked = true;
        peers.applyPeers({ server });
        QVERIFY(notes.setNote(20, QStringLiteral("met at the workshop")));

        LocalBlocks::instance().close();
        peers.close();
        notes.close();

        for (const QString& path : { LocalBlocks::pathFor(kAccount), PlexusPeersStore::pathFor(kAccount), MemberNotes::pathFor(kAccount) }) {
            QVERIFY2(QFile::exists(path), qPrintable(path));
            QVERIFY2(opensUnder(path, newKey), qPrintable(path + QStringLiteral(" does not open under the new key")));
            QVERIFY2(!opensUnder(path, oldKey), qPrintable(path + QStringLiteral(" still opens under the old key")));
        }
    }

    // A store that keeps the key either derives SealedAccountStore and adds itself to SealedStores in its own file,
    // or keeps its own replaceKey(newKey) and is named in MasterKeyHolders.cpp: none keeps sealing under the old key.
    void everyHolderIsReached() {
        const QString src = QStringLiteral(SYNAPSYS_CLIENT_SOURCE_DIR) + QStringLiteral("/src");
        QFile list(src + QStringLiteral("/vault/MasterKeyHolders.cpp"));
        QVERIFY(list.open(QIODevice::ReadOnly));
        const QString listed = QString::fromUtf8(list.readAll());

        static const QRegularExpression holder(QStringLiteral("void\\s+replaceKey\\s*\\(\\s*const QByteArray&\\s*newKey\\s*\\)"));
        int sealed = 0;
        for (QDirIterator it(src, { QStringLiteral("*.h") }, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
            const QFileInfo header(it.next());
            QFile f(header.absoluteFilePath());
            if (!f.open(QIODevice::ReadOnly)) continue;
            const QString text = QString::fromUtf8(f.readAll());
            const QString name = header.completeBaseName();
            if (text.contains(QStringLiteral(": public SealedAccountStore"))) {
                QFile impl(header.absolutePath() + QLatin1Char('/') + name + QStringLiteral(".cpp"));
                QVERIFY(impl.open(QIODevice::ReadOnly));
                QVERIFY2(QString::fromUtf8(impl.readAll()).contains(QStringLiteral("SealedStores::add(")),
                         qPrintable(name + QStringLiteral(" is a SealedAccountStore that does not add itself to SealedStores")));
                ++sealed;
            } else if (holder.match(text).hasMatch() && name != QStringLiteral("SealedAccountStore")) {
                QVERIFY2(listed.contains(name + QStringLiteral("::instance().replaceKey(newKey)")),
                         qPrintable(name + QStringLiteral(" keeps the master key but is not in MasterKeyHolders.cpp")));
            }
        }
        QVERIFY(sealed >= 9);
        QVERIFY(listed.contains(QStringLiteral("SealedStores::replaceKeyAll(newKey)")));
    }
};

QTEST_GUILESS_MAIN(TestMasterKeyHolders)
#include "tst_masterkeyholders.moc"
