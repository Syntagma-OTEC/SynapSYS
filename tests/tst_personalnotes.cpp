/**
 * @file tst_personalnotes.cpp
 * @brief Personal notebooks: made, kept sealed, opened from every account, bounded, deleted for good.
 * @author SashexSRB
 */

#include <QSignalSpy>
#include <QImage>
#include <QtTest>
#include <QDir>
#include <QFile>

#include <sodium.h>

#include "src/vault/AccountFiles.h"
#include "src/vault/SealedFiles.h"
#include "src/store/PersonalNotes.h"
#include "src/store/PersonalCalendar.h"
#include "src/content/IcsExport.h"
#include "src/content/IcsImport.h"
#include "src/platform/CredentialStore.h"
#include "src/content/NotebookMarkdown.h"
#include "src/store/NoteFiles.h"
#include "src/platform/AppPaths.h"

#include <QBuffer>

using synapsys::network::DmHistoryStore;
using synapsys::network::AccountFiles;
using synapsys::network::SealedFiles;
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

    /** @return A real 16 by 16 PNG, as a source's picture is. */
    QString smallPng() {
        QImage img(16, 16, QImage::Format_ARGB32);
        img.fill(Qt::green);
        QByteArray out;
        QBuffer b(&out);
        b.open(QIODevice::WriteOnly);
        img.save(&b, "PNG");
        return QString::fromLatin1(out.toBase64());
    }

    QStringList notesFiles() {
        return QDir(AccountFiles::dataDir()).entryList({ QStringLiteral("notes_*") }, QDir::Files);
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
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
        QDir().mkpath(AccountFiles::dataDir());
    }

    void init() {
        // Every case from nothing. The app's own locked first: what it holds is written under the old key before that goes.
        PersonalNotes::instance().lock();
        Notes wipe;
        wipe.deleteAll();
        for (const QString& f : notesFiles()) QFile::remove(AccountFiles::dataDir() + QLatin1Char('/') + f);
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
        QCOMPARE(n.createNotebook(QStringLiteral("  big\u202e\nideas  "), &id), PersonalNotes::Result::Ok);
        QVERIFY(AccountFiles::isPeerId(id));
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
            QFile file(AccountFiles::dataDir() + QLatin1Char('/') + f);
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

    void aSavedNoteKeepsOnlyWhatItMay() {
        Notes n;
        QVERIFY(n.unlock(kA, key('a')));
        QString id;
        QCOMPARE(n.createNotebook(QStringLiteral("saved"), &id), PersonalNotes::Result::Ok);

        const QJsonObject source{
            { "server", QStringLiteral("Test\u202e\nServer") }, { "place", QStringLiteral("#general") },
            { "author", QString(500, QLatin1Char('a')) }, { "authorId", QStringLiteral("12x") }, { "placeId", QStringLiteral("42") },
            { "messageId", QStringLiteral("99") }, { "serverId", QStringLiteral("a b") }, { "sentMs", QStringLiteral("1700000000000") },
            { "dm", false }, { "extra", QStringLiteral("dropped") }, { "avatar", smallPng() },
            { "serverIcon", QStringLiteral("<script>") } };
        DmHistoryStore::MessageRecord added;
        QCOMPARE(n.addNote(id, QStringLiteral("kept words"), &added, source), PersonalNotes::Result::Ok);
        QCOMPARE(added.source.value("server").toString(), QStringLiteral("Test Server"));
        QCOMPARE(added.source.value("author").toString().size(), PersonalNotes::kMaxSourceChars);
        QVERIFY(!added.source.contains("authorId"));
        QVERIFY(!added.source.contains("serverId"));
        QVERIFY(!added.source.contains("extra"));
        QVERIFY(!added.source.contains("dm"));
        QCOMPARE(added.source.value("placeId").toString(), QStringLiteral("42"));
        QCOMPARE(added.source.value("avatar").toString(), smallPng());
        QVERIFY(!added.source.contains("serverIcon"));
        const QJsonObject huge{ { "avatar", QString(PersonalNotes::kMaxSourcePictureChars + 4, QLatin1Char('A')) } };
        QVERIFY(!PersonalNotes::cleanSource(huge).contains("avatar"));

        // And on disk, back the same.
        PersonalNotes::flush();
        Notes again;
        QVERIFY(again.unlock(kA, key('a')));
        QCOMPARE(again.notes(id).first().source, added.source);
    }

    void aMovedNoteKeepsItsTimeAndPin() {
        Notes n;
        QVERIFY(n.unlock(kA, key('a')));
        QString from, to;
        QCOMPARE(n.createNotebook(QStringLiteral("from"), &from), PersonalNotes::Result::Ok);
        QCOMPARE(n.createNotebook(QStringLiteral("to"), &to), PersonalNotes::Result::Ok);

        DmHistoryStore::MessageRecord old;
        QCOMPARE(n.addNote(from, QStringLiteral("old"), &old, { { "place", QStringLiteral("#x") } }), PersonalNotes::Result::Ok);
        QCOMPARE(n.setPinned(from, old.id, true), PersonalNotes::Result::Ok);
        QTest::qWait(5);
        QCOMPARE(n.addNote(to, QStringLiteral("newer")), PersonalNotes::Result::Ok);

        QCOMPARE(n.moveNote(from, old.id, to), PersonalNotes::Result::Ok);
        QCOMPARE(n.moveNote(from, old.id, to), PersonalNotes::Result::NoSuchNote);
        QVERIFY(n.notes(from).isEmpty());
        const auto moved = n.notes(to);
        QCOMPARE(moved.size(), 2);
        QCOMPARE(moved.first().plaintext, QStringLiteral("old"));
        QCOMPARE(moved.first().timestampMs, old.timestampMs);
        QVERIFY(moved.first().pinnedAtMs > 0);
        QCOMPARE(moved.first().source.value("place").toString(), QStringLiteral("#x"));
        QCOMPARE(n.notebook(from)->count, 0);
        QCOMPARE(n.notebook(to)->count, 2);
    }

    void importsGoInByTimeAndWithinLimits() {
        Notes n;
        QVERIFY(n.unlock(kA, key('a')));
        QString id;
        QCOMPARE(n.createNotebook(QStringLiteral("journal"), &id), PersonalNotes::Result::Ok);
        QCOMPARE(n.addNote(id, QStringLiteral("today")), PersonalNotes::Result::Ok);

        QVector<PersonalNotes::Incoming> in;
        in.append({ QStringLiteral("long ago"), 1000, true, {} });
        in.append({ QStringLiteral("  "), 2000, false, {} });
        in.append({ QString(PersonalNotes::kMaxNoteChars + 1, QLatin1Char('x')), 3000, false, {} });
        in.append({ QStringLiteral("from the future"), QDateTime::currentMSecsSinceEpoch() + 86400000LL, false, {} });
        int kept = -1;
        QCOMPARE(n.importNotes(id, in, &kept), PersonalNotes::Result::Ok);
        QCOMPARE(kept, 2);

        const auto all = n.notes(id);
        QCOMPARE(all.size(), 3);
        QCOMPARE(all.at(0).plaintext, QStringLiteral("long ago"));
        QVERIFY(all.at(0).pinnedAtMs > 0);
        QCOMPARE(all.at(1).plaintext, QStringLiteral("today"));
        QCOMPARE(all.at(2).plaintext, QStringLiteral("from the future"));
        QVERIFY(all.at(2).timestampMs <= QDateTime::currentMSecsSinceEpoch());
        QCOMPARE(n.notebook(id)->count, 3);

        QCOMPARE(n.importNotes(id, { { QStringLiteral(" "), 0, false, {} } }, &kept), PersonalNotes::Result::Empty);
        QCOMPARE(kept, 0);
    }

    void markdownGoesOutAndComesBackAsItWas() {
        namespace md = synapsys::utils::notebookmd;
        QVector<md::Note> notes;
        notes.append({ QStringLiteral("**first**\n\nsecond paragraph"), 1700000000123LL, true, {}, {}, {} });
        notes.append({ QStringLiteral("<!-- synapsys-note {} -->\n\\<!-- synapsys-note x -->\n---\nend"), 1700000001000LL, false,
                       { { "place", QStringLiteral("#general --> x") }, { "server", QStringLiteral("S") } }, QStringLiteral("Saved from #general"), {} });
        const QString file = md::write(QStringLiteral("ideas\nmore"), notes);
        QVERIFY(file.startsWith(QStringLiteral("# ideas more\n")));

        const md::Read back = md::read(file.toUtf8());
        QCOMPARE(back.title, QStringLiteral("ideas more"));
        QCOMPARE(back.notes.size(), 2);
        QCOMPARE(back.skipped, 0);
        for (int i = 0; i < 2; ++i) {
            QCOMPARE(back.notes.at(i).text, notes.at(i).text);
            QCOMPARE(back.notes.at(i).timestampMs, notes.at(i).timestampMs);
            QCOMPARE(back.notes.at(i).pinned, notes.at(i).pinned);
            QCOMPARE(back.notes.at(i).source, notes.at(i).source);
        }

        // Written elsewhere: notes between lines of "---", a long one cut at its paragraphs.
        const QString para(3000, QLatin1Char('p'));
        // The byte order mark as a QChar: MSVC refuses \xFEFF in a string literal.
        const md::Read plain = md::read((QChar(0xFEFF) + QStringLiteral("one\r\n---\r\n\r\n%1\n\n%1\n---\n\n").arg(para)).toUtf8());
        QVERIFY(plain.title.isEmpty());
        QCOMPARE(plain.notes.size(), 3);
        QCOMPARE(plain.notes.at(0).text, QStringLiteral("one"));
        QCOMPARE(plain.notes.at(1).text, para);
        QCOMPARE(plain.notes.at(0).timestampMs, 0);

        QVERIFY(md::read(QByteArray(md::kMaxFileBytes + 1, 'x')).tooLarge);
    }

    void noteFilesAreSealedAndComeBack() {
        namespace nf = synapsys::utils::notefiles;
        using synapsys::utils::MessageMarkup::Attachment;
        using synapsys::utils::MessageMarkup::FileAttachment;
        QDir(synapsys::utils::noteFilesDir()).removeRecursively();

        // A picture, sealed as it is, under a key and id of its own.
        const QByteArray picture("\x89PNG not really, but bytes all the same", 38);
        Attachment like;
        like.type = QStringLiteral("png");
        like.width = 4;
        like.height = 3;
        like.name = QStringLiteral("p.png");
        Attachment kept;
        QVERIFY(nf::keepImage(picture, like, &kept));
        QCOMPARE(kept.id.size(), 32);
        QCOMPARE(kept.key.size(), 32);
        QCOMPARE(kept.bytes, qint64(picture.size()));
        QFile sealed(nf::pathOf(kept.id));
        QVERIFY(sealed.open(QIODevice::ReadOnly));
        QVERIFY(!sealed.readAll().contains("not really"));
        sealed.close();

        // A file, larger than a segment, read through.
        QByteArray big(200 * 1024, 'f');
        big[12345] = 'x';
        QBuffer in(&big);
        QVERIFY(in.open(QIODevice::ReadOnly));
        FileAttachment fileLike;
        fileLike.name = QStringLiteral("big.bin");
        FileAttachment file;
        QVERIFY(nf::keepFile(in, big.size(), fileLike, &file));
        QVERIFY(file.id != kept.id);
        QCOMPARE(nf::usedBytes(), QFileInfo(nf::pathOf(kept.id)).size() + QFileInfo(nf::pathOf(file.id)).size());

        // Back out, opened.
        const QString out = QDir::temp().filePath(QStringLiteral("tst_notefiles_%1").arg(QCoreApplication::applicationPid()));
        QDir().mkpath(out);
        QVERIFY(nf::writeImage(kept, out + QStringLiteral("/p.png")));
        QVERIFY(nf::writeFile(file, out + QStringLiteral("/big.bin")));
        QFile p(out + QStringLiteral("/p.png")), b(out + QStringLiteral("/big.bin"));
        QVERIFY(p.open(QIODevice::ReadOnly) && b.open(QIODevice::ReadOnly));
        QCOMPARE(p.readAll(), picture);
        QCOMPARE(b.readAll(), big);
        Attachment wrongKey = kept;
        wrongKey.key = QByteArray(32, 'k');
        QVERIFY(!nf::writeImage(wrongKey, out + QStringLiteral("/wrong.png")));
        QDir(out).removeRecursively();

        // Named in a note, and gone with it.
        const QString text = synapsys::utils::MessageMarkup::withAttachments({ kept },
                                 synapsys::utils::MessageMarkup::withFiles({ file }, QStringLiteral("words")));
        QCOMPARE(nf::idsIn(text), (QStringList{ kept.id, file.id }));
        QCOMPARE(PersonalNotes::wordsLength(text), qsizetype(5));
        nf::remove(text);
        QVERIFY(!QFile::exists(nf::pathOf(kept.id)));
        QVERIFY(!QFile::exists(nf::pathOf(file.id)));
    }

    void markdownCarriesFilesAsLinksBesideIt() {
        namespace md = synapsys::utils::notebookmd;
        md::Note note;
        note.text = QStringLiteral("banner ideas");
        note.timestampMs = 1700000000000LL;
        note.files = { { QStringLiteral("a [draft].png"), QStringLiteral("files/a [draft].png"), true },
                       { QStringLiteral("notes.pdf"), QStringLiteral("files/notes.pdf"), false } };
        md::Note only;
        only.timestampMs = 1700000001000LL;
        only.files = { { QStringLiteral("x.zip"), QStringLiteral("files/x.zip"), false } };
        const QString file = md::write(QStringLiteral("n"), { note, only });
        QVERIFY(file.contains(QStringLiteral("![a \\[draft\\].png](<files/a [draft].png>)")));

        const md::Read back = md::read(file.toUtf8());
        QCOMPARE(back.notes.size(), 2);
        QCOMPARE(back.notes.at(0).text, note.text);
        QCOMPARE(back.notes.at(0).files, note.files);
        QVERIFY(back.notes.at(1).text.isEmpty());
        QCOMPARE(back.notes.at(1).files, only.files);

        // Never out of its folder.
        for (const QString& bad : { QStringLiteral("files/../secret"), QStringLiteral("/etc/passwd"), QStringLiteral("files/a\\b"),
                                    QStringLiteral("files//x"), QStringLiteral("other/x"), QStringLiteral("files/C:x") })
            QVERIFY2(!md::isSafeLinkPath(bad), qPrintable(bad));
        QVERIFY(md::isSafeLinkPath(QStringLiteral("files/sub/x y.png")));
        const md::Read escaped = md::read(QStringLiteral("words\n\n[s](<files/../../secret>)\n").toUtf8());
        QCOMPARE(escaped.notes.size(), 1);
        QVERIFY(escaped.notes.at(0).files.isEmpty());
        QVERIFY(escaped.notes.at(0).text.contains(QStringLiteral("secret")));
    }

    void myCalendarKeepsItsEventsSealed() {
        using synapsys::network::PersonalCalendar;
        namespace ev = synapsys::model::events;
        QFile::remove(PersonalCalendar::path());
        auto& notes = PersonalNotes::instance();
        notes.lock();
        auto& calendar = PersonalCalendar::instance();
        QVERIFY(!calendar.isOpen());
        QCOMPARE(calendar.add({}), PersonalCalendar::Result::Locked);
        QVERIFY(notes.unlock(kA, key('a')));
        QVERIFY(calendar.isOpen());
        QVERIFY(calendar.events().isEmpty());

        // Cleaned: names one line and cut, a reminder only of the known ones, no end to a repeat that is none.
        const qint64 start = QDateTime(QDate(2026, 11, 3), QTime(18, 0)).toMSecsSinceEpoch();
        PersonalCalendar::Event e;
        e.title = QStringLiteral("Dentist\u202e\n") + QString(300, QLatin1Char('d'));
        e.place = QStringLiteral("Market\nStreet 12");
        e.startMs = start;
        e.endMs = start + 45 * 60 * 1000;
        e.reminder = 61;
        e.untilMs = start + 1000;
        e.colour = 99;
        QString id;
        QCOMPARE(calendar.add(e, &id), PersonalCalendar::Result::Ok);
        const PersonalCalendar::Event* kept = calendar.event(id);
        QVERIFY(kept);
        QCOMPARE(kept->title.size(), ev::kMaxTitleChars);
        QVERIFY(!kept->title.contains(QChar(0x202e)));
        QCOMPARE(kept->place, QStringLiteral("Market Street 12"));
        QCOMPARE(kept->reminder, -1);
        QCOMPARE(kept->untilMs, qint64(0));
        QVERIFY(kept->colour < 8);
        QVERIFY(ev::isZone(kept->zone));

        // A zone this side does not know becomes this device's; no zone reads as UTC, as occurrences() counts it.
        PersonalCalendar::Event odd = e;
        odd.zone = QStringLiteral("Not/AZone");
        const auto cleaned = PersonalCalendar::clean(odd);
        QVERIFY(cleaned && cleaned->zone == ev::deviceZone() && ev::isZone(cleaned->zone));
        QCOMPARE(ev::zoneOf(ev::EventInfo{}), QTimeZone(QTimeZone::UTC));

        // Refused: no title, an end before the start, longer than a fortnight.
        PersonalCalendar::Event bad = e;
        bad.title = QStringLiteral("  ");
        QCOMPARE(calendar.add(bad), PersonalCalendar::Result::Invalid);
        bad = e;
        bad.endMs = start - 1;
        QCOMPARE(calendar.add(bad), PersonalCalendar::Result::Invalid);
        bad = e;
        bad.endMs = start + ev::kMaxDurationMs + 1;
        QCOMPARE(calendar.add(bad), PersonalCalendar::Result::Invalid);

        PersonalCalendar::Event changed = *kept;
        changed.title = QStringLiteral("Dentist");
        changed.reminder = 60;
        changed.repeat = ev::Repeat::Yearly;
        QCOMPARE(calendar.update(changed), PersonalCalendar::Result::Ok);
        calendar.setRemindedUntil(start);

        // Sealed on disk, and back the same after a lock.
        notes.lock();
        QVERIFY(!calendar.isOpen());
        QFile file(PersonalCalendar::path());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("Dentist"));
        file.close();
        QVERIFY(notes.unlock(kA, key('a')));
        QCOMPARE(calendar.events().size(), 1);
        QCOMPARE(calendar.events().first().title, QStringLiteral("Dentist"));
        QCOMPARE(calendar.events().first().repeat, ev::Repeat::Yearly);
        QCOMPARE(calendar.remindedUntil(), start);

        QCOMPARE(calendar.remove(id), PersonalCalendar::Result::Ok);
        QCOMPARE(calendar.remove(id), PersonalCalendar::Result::NoSuchEvent);

        // A file that does not read is put aside; the calendar starts empty beside it.
        notes.lock();
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{\"version\": 1, \"sealed\": {\"cipher\": \"nonsense\"}}");
        file.close();
        QVERIFY(notes.unlock(kA, key('a')));
        QVERIFY(calendar.events().isEmpty());
        const QStringList aside = QDir(AccountFiles::dataDir()).entryList({ QStringLiteral("calendar.json.broken-*") }, QDir::Files);
        QCOMPARE(aside.size(), 1);
        QFile::remove(AccountFiles::dataDir() + QLatin1Char('/') + aside.first());

        // A later client's calendar: shut, and left as it is.
        const QByteArray later = "{\"version\": 99, \"sealed\": {}}";
        notes.lock();
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(later);
        file.close();
        QVERIFY(notes.unlock(kA, key('a')));
        QVERIFY(!calendar.isOpen());
        QCOMPARE(calendar.add({}), PersonalCalendar::Result::Locked);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), later);
        file.close();
        QVERIFY(QDir(AccountFiles::dataDir()).entryList({ QStringLiteral("calendar.json.broken-*") }, QDir::Files).isEmpty());
        QFile::remove(PersonalCalendar::path());
    }

    void yearlyComesOnItsDayOnly() {
        namespace ev = synapsys::model::events;
        ev::EventInfo leap;
        leap.zone = QStringLiteral("UTC");
        leap.startMs = QDateTime(QDate(2024, 2, 29), QTime(9, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        leap.endMs = leap.startMs + 3600 * 1000;
        leap.repeat = ev::Repeat::Yearly;
        const qint64 from = QDateTime(QDate(2025, 1, 1), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        const qint64 to = QDateTime(QDate(2033, 1, 1), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        const QVector<qint64> found = ev::occurrences(leap, from, to);
        QCOMPARE(found.size(), 2);
        QCOMPARE(QDateTime::fromMSecsSinceEpoch(found.at(0), QTimeZone::UTC).date(), QDate(2028, 2, 29));
        QCOMPARE(QDateTime::fromMSecsSinceEpoch(found.at(1), QTimeZone::UTC).date(), QDate(2032, 2, 29));

        ev::EventInfo birthday = leap;
        birthday.startMs = QDateTime(QDate(2020, 11, 14), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        birthday.endMs = birthday.startMs + 24 * 3600 * 1000;
        birthday.untilMs = QDateTime(QDate(2027, 12, 31), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        QCOMPARE(ev::occurrences(birthday, from, to).size(), 3);
        QCOMPARE(ev::repeatFromKey(QStringLiteral("yearly")), std::optional<ev::Repeat>(ev::Repeat::Yearly));
    }

    void aCopyOfAServersEventLearnsWhatChangedThere() {
        using synapsys::network::PersonalCalendar;
        namespace ev = synapsys::model::events;
        QFile::remove(PersonalCalendar::path());
        auto& notes = PersonalNotes::instance();
        notes.lock();
        QVERIFY(notes.unlock(kA, key('a')));
        auto& calendar = PersonalCalendar::instance();
        for (const auto& e : calendar.events()) calendar.remove(e.id);

        ev::EventInfo info;
        info.startMs = QDateTime(QDate(2026, 11, 20), QTime(19, 0)).toMSecsSinceEpoch();
        info.endMs = info.startMs + 3 * 3600 * 1000;
        info.repeat = ev::Repeat::Monthly;
        info.zone = QStringLiteral("Europe/Berlin");
        PersonalCalendar::Event copy;
        copy.title = QStringLiteral("Game night");
        copy.startMs = info.startMs;
        copy.endMs = info.endMs;
        copy.repeat = info.repeat;
        copy.zone = info.zone;
        copy.source = QJsonObject{ { "kind", "server" }, { "server", QStringLiteral("Test Server") }, { "serverId", QStringLiteral("srv-1") },
                                   { "channelId", QStringLiteral("42") }, { "eventId", QStringLiteral("7") }, { "channel", QStringLiteral("events") },
                                   { "organiser", QStringLiteral("sam") }, { "savedMs", QStringLiteral("1700000000000") },
                                   { "snap", PersonalCalendar::snapshotOf(info, QStringLiteral("Game night")) }, { "rsvp", QStringLiteral("dropped") } };
        QString id;
        QCOMPARE(calendar.add(copy, &id), PersonalCalendar::Result::Ok);
        QVERIFY(!calendar.event(id)->source.contains("rsvp"));
        QVERIFY(calendar.savedFrom(QStringLiteral("srv-1"), QStringLiteral("7")));

        // Seen as it was: nothing to say. Moved half an hour: said once, until decided.
        calendar.noteServerEvent(QStringLiteral("srv-1"), QStringLiteral("7"), PersonalCalendar::snapshotOf(info, QStringLiteral("Game night")));
        QVERIFY(!calendar.event(id)->source.contains("pending"));
        ev::EventInfo moved = info;
        moved.startMs += 30 * 60 * 1000;
        moved.endMs += 30 * 60 * 1000;
        calendar.noteServerEvent(QStringLiteral("srv-1"), QStringLiteral("7"), PersonalCalendar::snapshotOf(moved, QStringLiteral("Game night")));
        QVERIFY(calendar.event(id)->source.contains("pending"));
        calendar.noteServerEvent(QStringLiteral("other"), QStringLiteral("7"), PersonalCalendar::snapshotOf(info, QStringLiteral("x")));
        QVERIFY(calendar.event(id)->source.contains("pending"));

        // Keep mine: the copy as it was, the change not asked about again.
        QCOMPARE(calendar.resolveChange(id, false), PersonalCalendar::Result::Ok);
        QCOMPARE(calendar.event(id)->startMs, info.startMs);
        QVERIFY(!calendar.event(id)->source.contains("pending"));
        calendar.noteServerEvent(QStringLiteral("srv-1"), QStringLiteral("7"), PersonalCalendar::snapshotOf(moved, QStringLiteral("Game night")));
        QVERIFY(!calendar.event(id)->source.contains("pending"));

        // Update: the copy as the server's, renamed too.
        ev::EventInfo again = moved;
        again.startMs += 3600 * 1000;
        again.endMs += 3600 * 1000;
        calendar.noteServerEvent(QStringLiteral("srv-1"), QStringLiteral("7"), PersonalCalendar::snapshotOf(again, QStringLiteral("Game night II")));
        QCOMPARE(calendar.resolveChange(id, true), PersonalCalendar::Result::Ok);
        QCOMPARE(calendar.event(id)->startMs, again.startMs);
        QCOMPARE(calendar.event(id)->title, QStringLiteral("Game night II"));

        // A stretch shown without it, where it would be: deleted there. Kept here once told.
        const qint64 from = QDateTime(QDate(2026, 12, 1), QTime(0, 0)).toMSecsSinceEpoch();
        const qint64 to = QDateTime(QDate(2027, 1, 1), QTime(0, 0)).toMSecsSinceEpoch();
        calendar.noteServerSpan(QStringLiteral("srv-1"), QStringLiteral("99"), from, to, {});
        QVERIFY(!calendar.event(id)->source.value("gone").toBool());
        calendar.noteServerSpan(QStringLiteral("srv-1"), QStringLiteral("42"), from, to, { QStringLiteral("7") });
        QVERIFY(!calendar.event(id)->source.value("gone").toBool());
        calendar.noteServerSpan(QStringLiteral("srv-1"), QStringLiteral("42"), from, to, {});
        QVERIFY(calendar.event(id)->source.value("gone").toBool());
        QCOMPARE(calendar.resolveChange(id, false), PersonalCalendar::Result::Ok);
        QVERIFY(calendar.event(id)->source.value("kept").toBool());

        QCOMPARE(calendar.removeFromServer(QStringLiteral("srv-1")), 1);
        QVERIFY(calendar.events().isEmpty());
    }

    void aCalendarFileComesBackWithItsYearly() {
        namespace ics = synapsys::utils::ics;
        namespace ev = synapsys::model::events;
        ics::Event birthday;
        birthday.uid = QStringLiteral("a@test");
        birthday.title = QStringLiteral("Birthday: Robin");
        birthday.zone = QStringLiteral("Europe/Berlin");
        const QTimeZone berlin("Europe/Berlin");
        birthday.startMs = QDateTime(QDate(2026, 11, 14), QTime(0, 0), berlin).toMSecsSinceEpoch();
        birthday.endMs = QDateTime(QDate(2026, 11, 15), QTime(0, 0), berlin).toMSecsSinceEpoch();
        birthday.allDay = true;
        birthday.repeat = ev::Repeat::Yearly;
        ics::Event dentist;
        dentist.uid = QStringLiteral("b@test");
        dentist.title = QStringLiteral("Dentist");
        dentist.startMs = QDateTime(QDate(2026, 11, 3), QTime(17, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        dentist.endMs = dentist.startMs + 45 * 60 * 1000;
        const QByteArray file = ics::write(QVector<ics::Event>{ birthday, dentist });
        QCOMPARE(file.count("BEGIN:VEVENT"), 2);
        QVERIFY(file.contains("RRULE:FREQ=YEARLY"));

        // A server's reader drops every-year; My calendar's keeps it, and a month named for it.
        const ics::Parsed server = ics::read(file);
        QCOMPARE(server.events.size(), 2);
        QCOMPARE(server.events.at(0).repeat, ev::Repeat::NoRepeat);
        QVERIFY(server.events.at(0).notes & ics::NoteRepeatDropped);
        ics::Options mine;
        mine.yearly = true;
        mine.maxBytes = 5 * 1024 * 1024;
        const ics::Parsed personal = ics::read(file, mine);
        QCOMPARE(personal.events.at(0).repeat, ev::Repeat::Yearly);
        QCOMPARE(personal.events.at(0).title, QStringLiteral("Birthday: Robin"));
        QByteArray named = file;
        named.replace("RRULE:FREQ=YEARLY", "RRULE:FREQ=YEARLY;BYMONTH=11");
        QCOMPARE(ics::read(named, mine).events.at(0).repeat, ev::Repeat::Yearly);
        named.replace("BYMONTH=11", "BYMONTH=12");
        QCOMPARE(ics::read(named, mine).events.at(0).repeat, ev::Repeat::NoRepeat);
        named.replace("FREQ=YEARLY;BYMONTH=12", "FREQ=MONTHLY;BYMONTH=11");
        QCOMPARE(ics::read(named, mine).events.at(0).repeat, ev::Repeat::NoRepeat);
    }

    // 16f audit: a notebook that does not read is refused, never written over; nothing throws out of the store.
    void anUnreadableNotebookIsNeverWrittenOver() {
        auto& notes = PersonalNotes::instance();
        QVERIFY(notes.unlock(kA, key('a')));
        QString id;
        QCOMPARE(notes.createNotebook(QStringLiteral("kept"), &id), PersonalNotes::Result::Ok);
        QString other;
        QCOMPARE(notes.createNotebook(QStringLiteral("other"), &other), PersonalNotes::Result::Ok);
        QCOMPARE(notes.addNote(id, QStringLiteral("one")), PersonalNotes::Result::Ok);
        QCOMPARE(notes.addNote(other, QStringLiteral("two")), PersonalNotes::Result::Ok);
        DmHistoryStore::flushWrites();
        DmHistoryStore::closeAll();

        // Sealed under some other key now: as a file from another install, or a key gone wrong.
        const QString path = AccountFiles::dataDir() + QStringLiteral("/notes_") + QLatin1String(PersonalNotes::kNotesOwner) + QLatin1Char('_') + id + QStringLiteral(".json");
        QVERIFY(QFile::exists(path));
        SealedFiles::writeJsonAtomically(path, SealedFiles::seal(key('z'), QByteArrayLiteral("[]")));
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray before = f.readAll();
        f.close();

        QCOMPARE(notes.addNote(id, QStringLiteral("three")), PersonalNotes::Result::Unreadable);
        QCOMPARE(notes.editNote(id, QStringLiteral("x"), QStringLiteral("y")), PersonalNotes::Result::Unreadable);
        QCOMPARE(notes.deleteNote(id, QStringLiteral("x")), PersonalNotes::Result::Unreadable);
        QCOMPARE(notes.setPinned(id, QStringLiteral("x"), true), PersonalNotes::Result::Unreadable);
        const QString moving = notes.notes(other).first().id;
        QCOMPARE(notes.moveNote(other, moving, id), PersonalNotes::Result::Unreadable);
        QCOMPARE(notes.importNotes(id, QVector<PersonalNotes::Incoming>{ { QStringLiteral("old"), 1000, false, {} } }, nullptr), PersonalNotes::Result::Unreadable);
        DmHistoryStore::flushWrites();
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), before);
        f.close();
        QCOMPARE(notes.notes(other).size(), 1);
    }

    // 16f audit: an index that does not read is set aside, and the notebooks it named found again on disk.
    void aBrokenIndexIsSetAsideAndItsNotebooksFoundAgain() {
        auto& notes = PersonalNotes::instance();
        QVERIFY(notes.unlock(kA, key('a')));
        QString first;
        QString second;
        QCOMPARE(notes.createNotebook(QStringLiteral("first"), &first), PersonalNotes::Result::Ok);
        QCOMPARE(notes.createNotebook(QStringLiteral("second"), &second), PersonalNotes::Result::Ok);
        QCOMPARE(notes.addNote(first, QStringLiteral("a")), PersonalNotes::Result::Ok);
        QCOMPARE(notes.addNote(second, QStringLiteral("b")), PersonalNotes::Result::Ok);
        QCOMPARE(notes.addNote(second, QStringLiteral("c")), PersonalNotes::Result::Ok);
        notes.lock();

        QFile index(AccountFiles::dataDir() + QStringLiteral("/notes_index.json"));
        QVERIFY(index.open(QIODevice::WriteOnly));
        index.write("{ not json");
        index.close();

        QVERIFY(notes.unlock(kA, key('a')));
        QCOMPARE(notes.notebooks().size(), 2);
        int found = 0;
        for (const auto& n : notes.notebooks()) {
            if (n.id == second) QCOMPARE(n.count, 2);
            found += n.name.startsWith(QStringLiteral("label.recoveredNotebook")) || n.name.startsWith(QStringLiteral("Recovered")) ? 1 : 0;
        }
        QCOMPARE(found, 2);
        QCOMPARE(QDir(AccountFiles::dataDir()).entryList({ QStringLiteral("notes_index.json.broken-*") }, QDir::Files).size(), 1);
        QCOMPARE(notes.notes(second).size(), 2);

        // A sealed index no key opens is kept as it is, and the notes stay locked.
        notes.lock();
        keyring().clear();
        SealedFiles::writeJsonAtomically(index.fileName(), SealedFiles::seal(key('q'), QByteArrayLiteral("{}")));
        QFile wraps(AccountFiles::dataDir() + QStringLiteral("/notes_keys.json"));
        wraps.remove();
        QVERIFY(!notes.unlock(kA, key('a')));
        QVERIFY(QFile::exists(index.fileName()));
        for (const QString& name : QDir(AccountFiles::dataDir()).entryList({ QStringLiteral("notes_index.json.broken-*") }, QDir::Files))
            QFile::remove(AccountFiles::dataDir() + QLatin1Char('/') + name);
    }

    // 16f audit: the notes' owner is no account a server can hand out.
    void theNotesOwnerIsNoAccount() {
        QVERIFY(!AccountFiles::isAccountId(QLatin1String(PersonalNotes::kNotesOwner)));
        QVERIFY(AccountFiles::isAccountId(kA));
        QVERIFY(AccountFiles::accountFile(QStringLiteral("dm_history_"), QLatin1String(PersonalNotes::kNotesOwner), QStringLiteral("1")).isEmpty());
    }

    // 16f audit: a source's picture is a small PNG, by what its header claims.
    void aSourcePictureIsASmallPng() {
        auto png = [](int w, int h) {
            QImage img(w, h, QImage::Format_ARGB32);
            img.fill(Qt::red);
            QByteArray out;
            QBuffer b(&out);
            b.open(QIODevice::WriteOnly);
            img.save(&b, "PNG");
            return QString::fromLatin1(out.toBase64());
        };
        QVERIFY(PersonalNotes::sourcePicture(png(64, 64)));
        QVERIFY(!PersonalNotes::sourcePicture(png(300, 20)));
        QVERIFY(!PersonalNotes::sourcePicture(QStringLiteral("R0lGODlhAQABAAAAACw=")));
        QVERIFY(!PersonalNotes::sourcePicture(QStringLiteral("not base64!")));
        QVERIFY(!PersonalNotes::sourcePicture(QString()));
    }

    // 16f audit: an import is one change and one write; a server's picture is kept once in the file.
    void anImportIsOneChangeAndAPictureIsKeptOnce() {
        using synapsys::network::PersonalCalendar;
        QFile::remove(PersonalCalendar::path());
        auto& notes = PersonalNotes::instance();
        QVERIFY(notes.unlock(kA, key('a')));
        auto& calendar = PersonalCalendar::instance();
        while (!calendar.events().isEmpty()) calendar.remove(calendar.events().first().id);

        QVector<PersonalCalendar::Event> many;
        const qint64 start = QDateTime(QDate(2027, 1, 4), QTime(9, 0)).toMSecsSinceEpoch();
        for (int i = 0; i < 300; ++i) {
            PersonalCalendar::Event e;
            e.title = QStringLiteral("Item %1").arg(i);
            e.startMs = start + qint64(i) * 3600 * 1000;
            e.endMs = e.startMs + 1800 * 1000;
            many.append(e);
        }
        QSignalSpy changed(&calendar, &PersonalCalendar::changed);
        QCOMPARE(calendar.addMany(many), 300);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(calendar.events().size(), 300);
        while (!calendar.events().isEmpty()) calendar.remove(calendar.events().first().id);

        // Three copies from one server, its picture once in the file, back on each after a lock. A picture that
        // does not squeeze, so the file's size says how often it is in it.
        QImage img(64, 64, QImage::Format_ARGB32);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) img.setPixel(x, y, qRgb((x * 97 + y * 31) % 256, (x * y * 13) % 256, (x + y * 57) % 256));
        QByteArray raw;
        QBuffer b(&raw);
        b.open(QIODevice::WriteOnly);
        img.save(&b, "PNG");
        const QString icon = QString::fromLatin1(raw.toBase64());
        for (int i = 0; i < 3; ++i) {
            PersonalCalendar::Event copy = many.at(i);
            copy.source = QJsonObject{ { "kind", "server" }, { "server", "Test" }, { "serverId", "srv-1" }, { "serverIcon", icon },
                                       { "channelId", "42" }, { "eventId", QString::number(i + 1) },
                                       { "snap", QJsonObject{ { "start", QString::number(copy.startMs) }, { "end", QString::number(copy.endMs) },
                                                              { "title", copy.title } } } };
            QCOMPARE(calendar.add(copy), PersonalCalendar::Result::Ok);
        }
        calendar.flush();
        QFile file(PersonalCalendar::path());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const qint64 size = file.size();
        file.close();
        QVERIFY2(size < icon.size() * 2, qPrintable(QStringLiteral("%1 bytes for a picture of %2").arg(size).arg(icon.size())));
        notes.lock();
        QVERIFY(notes.unlock(kA, key('a')));
        QCOMPARE(calendar.events().size(), 3);
        for (const auto& e : calendar.events()) QCOMPARE(e.source.value("serverIcon").toString(), icon);
    }
};

QTEST_GUILESS_MAIN(TestPersonalNotes)
#include "tst_personalnotes.moc"
