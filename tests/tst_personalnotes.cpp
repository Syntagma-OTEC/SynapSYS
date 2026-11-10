/**
 * @file tst_personalnotes.cpp
 * @brief Personal notebooks: made, kept sealed, opened from every account, bounded, deleted for good.
 * @author SashexSRB
 */

#include <QtTest>
#include <QDir>
#include <QFile>

#include <sodium.h>

#include "src/network/LocalVault.h"
#include "src/network/PersonalNotes.h"
#include "src/utils/CredentialStore.h"

using synapsys::network::DmHistoryStore;
using synapsys::network::LocalVault;
using synapsys::network::PersonalNotes;

// The keyring, in memory, with a switch: a real one is never touched here.
namespace {
    bool& keyringOn() { static bool on = true; return on; }
    QHash<QString, QByteArray>& keyring() { static QHash<QString, QByteArray> k; return k; }
}
namespace synapsys::utils {
    bool CredentialStore::available() { return keyringOn(); }
    bool CredentialStore::hasBackend() { return keyringOn(); }
    bool CredentialStore::store(const QString& key, const QByteArray& secret, const QString&) { keyring().insert(key, secret); return true; }
    bool CredentialStore::load(const QString& key, QByteArray& out) {
        if (!keyring().contains(key)) return false;
        out = keyring().value(key);
        return true;
    }
    bool CredentialStore::remove(const QString& key) { keyring().remove(key); return true; }
}

namespace {
    /** @brief A test instance, apart from the app's one. */
    class Notes : public PersonalNotes {
    public:
        Notes() : PersonalNotes(nullptr) {}
    };

    QByteArray key(char fill) { return QByteArray(32, fill); }
    const QString kA = QStringLiteral("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA");
    const QString kB = QStringLiteral("BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB");
    const QString kC = QStringLiteral("CCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCC");

    QStringList notesFiles() {
        return QDir(LocalVault::dataDir()).entryList({ QStringLiteral("notes_*") }, QDir::Files);
    }
}

class TestPersonalNotes : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_personalnotes"));
        QVERIFY(LocalVault::dataDir().contains(QStringLiteral("qttest")));
        QDir().mkpath(LocalVault::dataDir());
    }

    void init() {
        // Every case from nothing.
        Notes wipe;
        wipe.deleteAll();
        for (const QString& f : notesFiles()) QFile::remove(LocalVault::dataDir() + QLatin1Char('/') + f);
        keyring().clear();
        keyringOn() = true;
    }

    void theFirstUnlockMakesThemAndNamesAreCleaned() {
        Notes n;
        QVERIFY(!n.isOpen());
        QCOMPARE(n.createNotebook(QStringLiteral("ideas")), PersonalNotes::Result::Locked);
        QVERIFY(n.unlock(kA, key('a')));
        QVERIFY(n.isOpen());
        QVERIFY(n.notebooks().isEmpty());

        QString id;
        QCOMPARE(n.createNotebook(QStringLiteral("  big‮\nideas  "), &id), PersonalNotes::Result::Ok);
        QVERIFY(LocalVault::isPeerId(id));
        QCOMPARE(n.notebook(id)->name, QStringLiteral("big ideas"));
        QCOMPARE(n.createNotebook(QStringLiteral("   ")), PersonalNotes::Result::NameInvalid);
        QCOMPARE(n.createNotebook(QString(PersonalNotes::kMaxNameChars + 1, QLatin1Char('n'))), PersonalNotes::Result::NameInvalid);
        QCOMPARE(n.renameNotebook(id, QStringLiteral("reading")), PersonalNotes::Result::Ok);
        QCOMPARE(n.notebook(id)->name, QStringLiteral("reading"));

        for (int i = 1; i < PersonalNotes::kMaxNotebooks; ++i) QCOMPARE(n.createNotebook(QStringLiteral("n%1").arg(i)), PersonalNotes::Result::Ok);
        QCOMPARE(n.createNotebook(QStringLiteral("one too many")), PersonalNotes::Result::TooMany);
    }

    void notesAreAddedEditedPinnedAndDeleted() {
        Notes n;
        QVERIFY(n.unlock(kA, key('a')));
        QString id;
        QCOMPARE(n.createNotebook(QStringLiteral("ideas"), &id), PersonalNotes::Result::Ok);

        DmHistoryStore::MessageRecord added;
        QCOMPARE(n.addNote(id, QStringLiteral("**first** note  \n"), &added), PersonalNotes::Result::Ok);
        QCOMPARE(added.plaintext, QStringLiteral("**first** note"));
        QCOMPARE(n.addNote(id, QStringLiteral("   \n ")), PersonalNotes::Result::Empty);
        QCOMPARE(n.addNote(id, QString(PersonalNotes::kMaxNoteChars + 1, QLatin1Char('x'))), PersonalNotes::Result::TooLong);
        QCOMPARE(n.addNote(QStringLiteral("123"), QStringLiteral("nowhere")), PersonalNotes::Result::NoSuchNotebook);
        QCOMPARE(n.addNote(id, QStringLiteral("second")), PersonalNotes::Result::Ok);
        QCOMPARE(n.notebook(id)->count, 2);

        QCOMPARE(n.editNote(id, added.id, QStringLiteral("first, changed")), PersonalNotes::Result::Ok);
        QCOMPARE(n.editNote(id, QStringLiteral("nope"), QStringLiteral("x")), PersonalNotes::Result::NoSuchNote);
        QCOMPARE(n.setPinned(id, added.id, true), PersonalNotes::Result::Ok);

        QVector<DmHistoryStore::MessageRecord> all = n.notes(id);
        QCOMPARE(all.size(), 2);
        QCOMPARE(all.first().plaintext, QStringLiteral("first, changed"));
        QVERIFY(all.first().edited);
        QVERIFY(all.first().pinnedAtMs > 0);

        QCOMPARE(n.deleteNote(id, added.id), PersonalNotes::Result::Ok);
        QCOMPARE(n.notes(id).size(), 1);
        QCOMPARE(n.notebook(id)->count, 1);

        QCOMPARE(n.deleteNotebook(id), PersonalNotes::Result::Ok);
        QVERIFY(n.notebooks().isEmpty());
        PersonalNotes::flush();
        QVERIFY(notesFiles().filter(id).isEmpty());
    }

    void theyAreSealedOnDiskAndComeBack() {
        QString id;
        {
            Notes n;
            QVERIFY(n.unlock(kA, key('a')));
            QCOMPARE(n.createNotebook(QStringLiteral("secret plans"), &id), PersonalNotes::Result::Ok);
            QCOMPARE(n.addNote(id, QStringLiteral("a very private sentence")), PersonalNotes::Result::Ok);
            n.lock();
            QVERIFY(!n.isOpen());
            QVERIFY(n.notes(id).isEmpty());
        }

        // Nothing readable on disk: not the words, not the notebook's name.
        for (const QString& f : notesFiles()) {
            QFile file(LocalVault::dataDir() + QLatin1Char('/') + f);
            QVERIFY(file.open(QIODevice::ReadOnly));
            const QByteArray bytes = file.readAll();
            QVERIFY2(!bytes.contains("private sentence") && !bytes.contains("secret plans"), qPrintable(f));
        }

        // Back, with the keyring gone: through this account's own wrap.
        keyring().clear();
        keyringOn() = false;
        Notes again;
        QVERIFY(again.unlock(kA, key('a')));
        QCOMPARE(again.notebooks().size(), 1);
        QCOMPARE(again.notes(id).size(), 1);
        QCOMPARE(again.notes(id).first().plaintext, QStringLiteral("a very private sentence"));
    }

    void everyAccountOnTheDeviceOpensThem() {
        QString id;
        {
            Notes n;
            QVERIFY(n.unlock(kA, key('a')));
            QCOMPARE(n.createNotebook(QStringLiteral("shared"), &id), PersonalNotes::Result::Ok);
            QCOMPARE(n.addNote(id, QStringLiteral("hello")), PersonalNotes::Result::Ok);
            n.lock();
        }

        // Another account, through the keyring; it gets a wrap of its own then.
        {
            Notes n;
            QVERIFY(n.unlock(kB, key('b')));
            QCOMPARE(n.notes(id).size(), 1);
            n.lock();
        }
        keyringOn() = false;
        {
            Notes n;
            QVERIFY(n.unlock(kB, key('b')));
            QCOMPARE(n.notes(id).size(), 1);
            n.lock();
        }

        // One that never opened them, with no keyring: locked, and says so; nothing is made over them.
        Notes n;
        QVERIFY(!n.unlock(kC, key('c')));
        QVERIFY(n.lockedElsewhere());
        QVERIFY(!n.isOpen());
        QVERIFY(n.unlock(kA, key('a')));
        QCOMPARE(n.notes(id).size(), 1);
    }

    void aWrongKeyOpensNothing() {
        {
            Notes n;
            QVERIFY(n.unlock(kA, key('a')));
            QVERIFY(n.createNotebook(QStringLiteral("ideas")) == PersonalNotes::Result::Ok);
            n.lock();
        }
        keyring().clear();
        keyringOn() = false;
        Notes n;
        QVERIFY(!n.unlock(kA, key('z')));
        QVERIFY(!n.isOpen());
    }

    void deleteAllLeavesNothing() {
        Notes n;
        QVERIFY(n.unlock(kA, key('a')));
        QString id;
        QCOMPARE(n.createNotebook(QStringLiteral("ideas"), &id), PersonalNotes::Result::Ok);
        QCOMPARE(n.addNote(id, QStringLiteral("gone soon")), PersonalNotes::Result::Ok);
        PersonalNotes::flush();
        QVERIFY(!notesFiles().isEmpty());

        n.deleteAll();
        QVERIFY(!n.isOpen());
        QVERIFY(notesFiles().isEmpty());
        QVERIFY(keyring().isEmpty());

        // A fresh start, under any account.
        QVERIFY(n.unlock(kC, key('c')));
        QVERIFY(n.notebooks().isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestPersonalNotes)
#include "tst_personalnotes.moc"
