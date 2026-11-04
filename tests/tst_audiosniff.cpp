/**
 * @file tst_audiosniff.cpp
 * @brief Which received sounds the player is given, what it is told they are, and what of them it sees.
 *
 * The bytes come from whoever sent the sound. Only the formats sounds are
 * played in are handed on; a playlist or anything else is refused whatever
 * it is called; ID3 tags at either end are cut off before the decoder sees
 * the file. The fuzz cases feed random and mangled heads through every
 * function, which must never read out of bounds or hand out a stretch that
 * is not inside the file.
 */

#include <QtTest>
#include <QBuffer>
#include <QRandomGenerator>

#include "src/utils/AudioSniff.h"
#include "src/utils/AudioSource.h"

using namespace synapsys::utils;
using AudioSniff::Format;

namespace {
    QByteArray padded(QByteArray b) {
        b.resize(AudioSniff::kHeadBytes, '\0');
        return b;
    }

    QByteArray oggHead(const QByteArray& packet) {
        // A first page with one segment holding the packet.
        QByteArray b("OggS", 4);
        b += QByteArray(22, '\0');
        b += char(1);
        b += char(packet.size());
        b += packet;
        return b;
    }

    QByteArray id3(qint64 bodySize) {
        QByteArray b("ID3\x04\x00\x00", 6);
        for (int shift = 21; shift >= 0; shift -= 7) b += char((bodySize >> shift) & 0x7F);
        return b + QByteArray(bodySize, 'x');
    }

    const QByteArray kMp3Frame("\xFF\xFB\x90\x64", 4);

    /** @return What AudioSource shows the player of @p file, or a null array if it is refused. */
    QByteArray shown(const QByteArray& file, QString* hint = nullptr) {
        QByteArray copy = file;
        QBuffer reader(&copy);
        reader.open(QIODevice::ReadOnly);
        QObject owner;
        const AudioSource::Opened o = AudioSource::open(&reader, &owner);
        if (!o.device) return QByteArray();
        if (hint) *hint = o.hint;
        return o.device->readAll();
    }
}

class TestAudioSniff : public QObject {
    Q_OBJECT

private slots:
    void theFormatsAreKnown_data() {
        QTest::addColumn<QByteArray>("head");
        QTest::addColumn<int>("format");
        QTest::addColumn<QString>("hint");

        QTest::newRow("opus") << oggHead("OpusHead\x01\x02") << int(Format::Ogg) << QStringLiteral("file:///sound.ogg");
        QTest::newRow("vorbis") << oggHead(QByteArray("\x01vorbis\x00\x00", 9)) << int(Format::Ogg) << QStringLiteral("file:///sound.ogg");
        QTest::newRow("flac") << QByteArray("fLaC\x00\x00\x00\x22", 8) << int(Format::Flac) << QStringLiteral("file:///sound.flac");
        QTest::newRow("mp3") << kMp3Frame << int(Format::Mp3) << QStringLiteral("file:///sound.mp3");
        QTest::newRow("wav pcm") << QByteArray("RIFF\x24\x00\x00\x00WAVEfmt \x10\x00\x00\x00\x01\x00", 22) << int(Format::Wav)
                                 << QStringLiteral("file:///sound.wav");
        QTest::newRow("wav float") << QByteArray("RIFF\x24\x00\x00\x00WAVEfmt \x10\x00\x00\x00\x03\x00", 22) << int(Format::Wav)
                                   << QStringLiteral("file:///sound.wav");
        QTest::newRow("m4a") << QByteArray("\x00\x00\x00\x20" "ftypM4A \x00\x00\x00\x00", 16) << int(Format::M4a)
                             << QStringLiteral("file:///sound.m4a");
    }
    void theFormatsAreKnown() {
        QFETCH(QByteArray, head);
        QFETCH(int, format);
        QFETCH(QString, hint);

        QCOMPARE(int(AudioSniff::format(padded(head), false)), format);
        QCOMPARE(AudioSniff::formatHint(Format(format)), hint);
    }

    void everythingElseIsRefused_data() {
        QTest::addColumn<QByteArray>("head");

        QTest::newRow("empty") << QByteArray();
        QTest::newRow("playlist") << QByteArray("#EXTM3U\nhttp://example.com/a.mp3\n");
        QTest::newRow("ffconcat") << QByteArray("ffconcat version 1.0\nfile /etc/passwd\n");
        QTest::newRow("ogg theora") << oggHead(QByteArray("\x80theora\x03\x02", 9));
        QTest::newRow("ogg cut short") << QByteArray("OggS\x00\x02", 6);
        QTest::newRow("ogg segments past the end") << QByteArray("OggS", 4) + QByteArray(22, '\0') + QByteArray(1, char(0xFF));
        QTest::newRow("wav adpcm") << QByteArray("RIFF\x24\x00\x00\x00WAVEfmt \x10\x00\x00\x00\x02\x00", 22);
        QTest::newRow("riff avi") << QByteArray("RIFF\x24\x00\x00\x00" "AVI LIST", 16);
        QTest::newRow("mp4 of a video brand") << QByteArray("\x00\x00\x00\x20" "ftypqt  ", 12);
        QTest::newRow("ftyp box too small") << QByteArray("\x00\x00\x00\x08" "ftypM4A ", 12);
        QTest::newRow("layer ii") << QByteArray("\xFF\xFD\x90\x64", 4);
        QTest::newRow("adts aac") << QByteArray("\xFF\xF1\x50\x80", 4);
        QTest::newRow("bad bitrate") << QByteArray("\xFF\xFB\xF0\x64", 4);
        QTest::newRow("bad rate") << QByteArray("\xFF\xFB\x9C\x64", 4);
        QTest::newRow("html") << QByteArray("<!doctype html><audio src=x>");
    }
    void everythingElseIsRefused() {
        QFETCH(QByteArray, head);
        QCOMPARE(int(AudioSniff::format(head, false)), int(Format::Unknown));
        QCOMPARE(int(AudioSniff::format(padded(head), false)), int(Format::Unknown));
        QVERIFY(shown(head).isNull());
    }

    void anId3TagIsMeasured() {
        QCOMPARE(AudioSniff::leadingTag(id3(100)), qint64(110));
        QCOMPARE(AudioSniff::leadingTag(kMp3Frame), qint64(0));

        // A footer counts, in version 4 only.
        QByteArray footed = id3(20);
        footed[5] = char(0x10);
        QCOMPARE(AudioSniff::leadingTag(footed), qint64(40));

        // A size byte with its top bit, a version that is not one, or a tag too long: not played.
        QByteArray bad = id3(20);
        bad[7] = char(0x80);
        QCOMPARE(AudioSniff::leadingTag(bad), qint64(-1));
        bad = id3(20);
        bad[3] = char(9);
        QCOMPARE(AudioSniff::leadingTag(bad), qint64(-1));
        QCOMPARE(AudioSniff::leadingTag(QByteArray("ID3\x04\x00\x00\x7F\x7F\x7F\x7F", 10)), qint64(-1));
    }

    void onlyMp3AndFlacComeAfterATag() {
        QCOMPARE(int(AudioSniff::format(padded(kMp3Frame), true)), int(Format::Mp3));
        QCOMPARE(int(AudioSniff::format(padded("fLaC"), true)), int(Format::Flac));
        QCOMPARE(int(AudioSniff::format(padded(oggHead("OpusHead\x01\x02")), true)), int(Format::Unknown));
        QCOMPARE(int(AudioSniff::format(padded(QByteArray("\x00\x00\x00\x20" "ftypM4A ", 12)), true)), int(Format::Unknown));
    }

    void thePlayerSeesNoTags() {
        // A tag at the start, the sound, a tag at the end: only the sound is shown.
        const QByteArray sound = kMp3Frame + QByteArray(1000, 's');
        QByteArray tail("TAG", 3);
        tail += QByteArray(AudioSniff::kTailTagBytes - 3, 't');
        QString hint;
        QCOMPARE(shown(id3(300) + sound + tail, &hint), sound);
        QCOMPARE(hint, QStringLiteral("file:///sound.mp3"));

        // Untagged, it is the whole file.
        QCOMPARE(shown(sound), sound);

        // A tag that says it is longer than the file, or is the whole file, is refused.
        QVERIFY(shown(id3(300).left(100) + sound).isNull());
        QVERIFY(shown(id3(300)).isNull());

        // FLAC keeps its end: it has no tag there.
        const QByteArray flac = QByteArray("fLaC") + QByteArray(500, 'f') + tail;
        QCOMPARE(shown(id3(50) + flac), flac);
    }

    void theStretchSeeksInsideItself() {
        QByteArray file = id3(64) + kMp3Frame + QByteArray("0123456789");
        QBuffer reader(&file);
        reader.open(QIODevice::ReadOnly);
        QObject owner;
        const AudioSource::Opened o = AudioSource::open(&reader, &owner);
        QVERIFY(o.device);
        QCOMPARE(o.device->size(), qint64(14));
        QVERIFY(o.device->seek(10));
        QCOMPARE(o.device->read(2), QByteArray("67"));
        QVERIFY(!o.device->seek(15));
        QVERIFY(!o.device->seek(-1));
        QVERIFY(o.device->seek(14));
        QCOMPARE(o.device->read(4), QByteArray());
    }

    void randomHeadsNeverBreakIt() {
        // Random bytes, and real heads with bytes flipped and cut short.
        QRandomGenerator rng(0x15d);
        const QList<QByteArray> seeds = { oggHead("OpusHead\x01\x02"), QByteArray("fLaC\x00\x00\x00\x22", 8), kMp3Frame,
                                          QByteArray("RIFF\x24\x00\x00\x00WAVEfmt \x10\x00\x00\x00\x01\x00", 22),
                                          QByteArray("\x00\x00\x00\x20" "ftypM4A ", 12), id3(40) + kMp3Frame };
        for (int round = 0; round < 200000; ++round) {
            QByteArray head;
            if (round % 2 == 0) {
                head.resize(int(rng.bounded(AudioSniff::kHeadBytes + 1)));
                for (char& c : head) c = char(rng.bounded(256));
            } else {
                head = seeds.at(int(rng.bounded(int(seeds.size()))));
                const int flips = int(rng.bounded(4));
                for (int i = 0; i < flips && !head.isEmpty(); ++i) head[int(rng.bounded(int(head.size())))] = char(rng.bounded(256));
                head.truncate(int(rng.bounded(int(head.size()) + 1)));
            }

            const qint64 tag = AudioSniff::leadingTag(head);
            QVERIFY(tag == -1 || tag == 0 || (tag >= 10 && tag <= AudioSniff::kMaxLeadingTag));
            const Format f = AudioSniff::format(head, round % 3 == 0);
            QCOMPARE(AudioSniff::formatHint(f).isEmpty(), f == Format::Unknown);
            AudioSniff::trailingTag(head);

            // What is shown is always inside the file.
            if (round % 50 == 0) {
                const QByteArray s = shown(head);
                QVERIFY(s.size() <= head.size());
                if (!s.isNull()) QVERIFY(head.contains(s));
            }
        }
    }
};

QTEST_GUILESS_MAIN(TestAudioSniff)
#include "tst_audiosniff.moc"
