/**
 * @file tst_videosniff.cpp
 * @brief Which received files the video player is given, and what it is told they are.
 *
 * The bytes come from whoever sent the video, and so does its name. Only the
 * three containers videos travel in are played; a playlist, which the media
 * backend would follow to addresses and files of the sender's choosing, is
 * refused whatever it is called, and the name the backend hears is never
 * the sender's.
 */

#include <QtTest>
#include "src/utils/VideoSniff.h"

using namespace synapsys::utils;

class TestVideoSniff : public QObject {
    Q_OBJECT

private slots:
    void theThreeContainersAreKnown_data() {
        QTest::addColumn<QByteArray>("head");
        QTest::addColumn<int>("container");
        QTest::addColumn<QString>("hint");

        QTest::newRow("mp4")  << QByteArray("\x00\x00\x00\x20" "ftypisom\x00\x00\x02\x00", 16)
                              << int(VideoSniff::Container::IsoBmff) << QStringLiteral("file:///video.mp4");
        QTest::newRow("mov")  << QByteArray("\x00\x00\x00\x14" "ftypqt  ", 12)
                              << int(VideoSniff::Container::IsoBmff) << QStringLiteral("file:///video.mp4");
        QTest::newRow("large box") << QByteArray("\x00\x00\x00\x01" "ftypmp42", 12)
                              << int(VideoSniff::Container::IsoBmff) << QStringLiteral("file:///video.mp4");
        QTest::newRow("webm") << QByteArray("\x1A\x45\xDF\xA3\x9F\x42\x86\x81", 8)
                              << int(VideoSniff::Container::Ebml) << QStringLiteral("file:///video.webm");
        QTest::newRow("ogg")  << QByteArray("OggS\x00\x02\x00\x00", 8)
                              << int(VideoSniff::Container::Ogg) << QStringLiteral("file:///video.ogg");
    }
    void theThreeContainersAreKnown() {
        QFETCH(QByteArray, head);
        QFETCH(int, container);
        QFETCH(QString, hint);

        const VideoSniff::Container c = VideoSniff::container(head.left(VideoSniff::kHeadBytes));
        QCOMPARE(int(c), container);
        QCOMPARE(VideoSniff::formatHint(c), hint);
    }

    void playlistsAndEverythingElseAreRefused_data() {
        QTest::addColumn<QByteArray>("head");

        QTest::newRow("m3u")       << QByteArray("#EXTM3U\n#EXT-X-VERSION:3\nhttp://x/a.ts\n");
        QTest::newRow("ffconcat")  << QByteArray("ffconcat version 1.0\nfile '/etc/passwd'\n");
        QTest::newRow("hls in mp4 name") << QByteArray("#EXTM3U\n");
        QTest::newRow("sdp")       << QByteArray("v=0\no=- 0 0 IN IP4 10.0.0.1\n");
        QTest::newRow("html")      << QByteArray("<html><video src=x>");
        QTest::newRow("empty")     << QByteArray();
        QTest::newRow("short")     << QByteArray("\x00\x00\x00", 3);
        QTest::newRow("ftyp late") << QByteArray("xxxxxxftyp", 10);
        QTest::newRow("ftyp tiny box") << QByteArray("\x00\x00\x00\x04" "ftypisom", 12);
        QTest::newRow("riff avi")  << QByteArray("RIFF\x00\x00\x00\x00" "AVI ", 12);
        QTest::newRow("mpeg-ts")   << QByteArray("\x47\x40\x00\x10\x00\x00\xB0\x0D", 8);
    }
    void playlistsAndEverythingElseAreRefused() {
        QFETCH(QByteArray, head);

        const VideoSniff::Container c = VideoSniff::container(head.left(VideoSniff::kHeadBytes));
        QCOMPARE(int(c), int(VideoSniff::Container::Unknown));
        QVERIFY(VideoSniff::formatHint(c).isEmpty());
    }

    void theHintNeverCarriesAName() {
        for (auto c : { VideoSniff::Container::IsoBmff, VideoSniff::Container::Ebml, VideoSniff::Container::Ogg }) {
            const QUrl url(VideoSniff::formatHint(c));
            QCOMPARE(url.scheme(), QStringLiteral("file"));
            QVERIFY(url.path().startsWith(QStringLiteral("/video.")));
            QVERIFY(url.host().isEmpty());
        }
    }
};

QTEST_APPLESS_MAIN(TestVideoSniff)
#include "tst_videosniff.moc"
