/**
 * @file tst_avatarstore.cpp
 * @brief What the avatar store takes in, and what it keeps on disk.
 *
 * The pictures come from the server, named by their hash. A picture that
 * does not hash to its name, or is larger than anyone could have uploaded,
 * is not kept; what is kept is the owner's alone.
 */

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QStandardPaths>

#include "src/model/User.h"
#include "src/utils/AppPaths.h"
#include "src/utils/AvatarStore.h"

using synapsys::model::User;
using synapsys::utils::AvatarStore;

class TestAvatarStore : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        QDir(synapsys::utils::appDataDir() + QStringLiteral("/avatars")).removeRecursively();
    }

    void cleanupTestCase() {
        QDir(synapsys::utils::appDataDir() + QStringLiteral("/avatars")).removeRecursively();
    }

    void aPictureIsKeptUnderItsHashAndNoOneElsesToRead() {
        const QString picture = QStringLiteral("aGVsbG8gd29ybGQ=");
        const QString hash = User::avatarHashOf(picture);

        QVERIFY(AvatarStore::instance().put(hash, picture));
        QCOMPARE(AvatarStore::instance().get(hash), picture);

        const QString path = synapsys::utils::appDataDir() + QStringLiteral("/avatars/") + hash;
        QVERIFY(QFile::exists(path));
#ifndef Q_OS_WIN
        QCOMPARE(QFile::permissions(path) & (QFileDevice::ReadGroup | QFileDevice::ReadOther
                                             | QFileDevice::WriteGroup | QFileDevice::WriteOther), QFileDevice::Permissions());
        QCOMPARE(QFile::permissions(QFileInfo(path).absolutePath())
                     & (QFileDevice::ReadOther | QFileDevice::ExeOther | QFileDevice::ReadGroup | QFileDevice::ExeGroup),
                 QFileDevice::Permissions());
#endif
    }

    void aPictureUnderAnotherNameIsRefused() {
        const QString picture = QStringLiteral("c29tZXRoaW5nIGVsc2U=");

        QVERIFY(!AvatarStore::instance().put(QString(64, QLatin1Char('a')), picture));
        QVERIFY(!AvatarStore::instance().put(QStringLiteral("../../etc/passwd"), picture));
    }

    void aPictureLargerThanAnyUploadIsRefused() {
        const QString huge(AvatarStore::kMaxEntryBase64 + 4, QLatin1Char('A'));

        const QString hash = User::avatarHashOf(huge);
        QVERIFY(!AvatarStore::instance().put(hash, huge));
        QVERIFY(AvatarStore::instance().get(hash).isEmpty());

        const QString fits(AvatarStore::kMaxEntryBase64, QLatin1Char('B'));
        QVERIFY(AvatarStore::instance().put(User::avatarHashOf(fits), fits));
    }
};

QTEST_GUILESS_MAIN(TestAvatarStore)
#include "tst_avatarstore.moc"
