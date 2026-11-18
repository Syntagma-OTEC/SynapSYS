/**
 * @file tst_masterkeyholders.cpp
 * @brief Every store that keeps a copy of the master key gets the rotated key.
 * @author SashexSRB
 */
#include <QtTest>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QStandardPaths>
#include <sodium.h>

#include "src/network/BlockedUsers.h"
#include "src/network/LocalVault.h"
#include "src/network/MasterKeyHolders.h"
#include "src/network/MemberNotes.h"
#include "src/network/PeerRef.h"
#include "src/network/PlexusPeersStore.h"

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
        return LocalVault::openedCopy(path, key).has_value();
    }

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(LocalVault::dataDir().contains(QStringLiteral("qttest")));
        QDir().mkpath(LocalVault::dataDir());
        QFile::remove(BlockedUsers::localPathFor(kAccount));
        QFile::remove(PlexusPeersStore::pathFor(kAccount));
        QFile::remove(MemberNotes::pathFor(kAccount));
    }

    // Opened under the old key, rotated, then written: each file opens under the new key only.
    void aRotatedKeyReachesEveryHolder() {
        const QByteArray oldKey = randomKey(), newKey = randomKey();

        auto& blocks = BlockedUsers::instance();
        auto& peers = PlexusPeersStore::instance();
        auto& notes = MemberNotes::instance();
        blocks.openLocal(kAccount, oldKey);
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
        QVERIFY(notes.setNote(QStringLiteral("20"), QStringLiteral("met at the workshop")));

        blocks.closeLocal();
        peers.close();
        notes.close();

        for (const QString& path : { BlockedUsers::localPathFor(kAccount), PlexusPeersStore::pathFor(kAccount), MemberNotes::pathFor(kAccount) }) {
            QVERIFY2(QFile::exists(path), qPrintable(path));
            QVERIFY2(opensUnder(path, newKey), qPrintable(path + QStringLiteral(" does not open under the new key")));
            QVERIFY2(!opensUnder(path, oldKey), qPrintable(path + QStringLiteral(" still opens under the old key")));
        }
    }

    // A store that keeps the key (a replaceKey(newKey) member) and is missing from the list would keep sealing
    // under the old key: the list in MasterKeyHolders.cpp names every one of them.
    void everyHolderIsOnTheList() {
        const QString src = QStringLiteral(SYNAPSYS_CLIENT_SOURCE_DIR) + QStringLiteral("/src/network");
        QFile list(src + QStringLiteral("/MasterKeyHolders.cpp"));
        QVERIFY(list.open(QIODevice::ReadOnly));
        const QString listed = QString::fromUtf8(list.readAll());

        static const QRegularExpression holder(QStringLiteral("void\\s+replaceKey\\s*\\(\\s*const QByteArray&\\s*newKey\\s*\\)"));
        int holders = 0;
        for (const QFileInfo& header : QDir(src).entryInfoList({ QStringLiteral("*.h") }, QDir::Files)) {
            QFile f(header.absoluteFilePath());
            if (!f.open(QIODevice::ReadOnly) || !holder.match(QString::fromUtf8(f.readAll())).hasMatch()) continue;
            ++holders;
            const QString name = header.completeBaseName();
            QVERIFY2(listed.contains(name + QStringLiteral("::instance().replaceKey(newKey)")),
                     qPrintable(name + QStringLiteral(" keeps the master key but is not in MasterKeyHolders.cpp")));
        }
        QVERIFY(holders >= 9);
    }
};

QTEST_GUILESS_MAIN(TestMasterKeyHolders)
#include "tst_masterkeyholders.moc"
