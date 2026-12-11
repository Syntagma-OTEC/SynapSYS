/**
 * @file tst_linkpreview.cpp
 * @brief What a link preview reads out of a page, and which hosts it will not ask.
 *
 * The page is someone else's and may be hostile, so what is read is kept to a
 * few tags, taken as plain text, and an image is only ever an https address
 * on a public host.
 */

#include <QElapsedTimer>
#include <QtTest>
#include "src/network/LinkPreviewFetcher.h"

#include <QHostAddress>

using synapsys::network::LinkPreviewFetcher;

class TestLinkPreview : public QObject {
    Q_OBJECT

private slots:
    void openGraphTagsWinAndEntitiesAreDecoded() {
        const QByteArray html = R"x(<html><head>
            <title>Page title</title>
            <meta property="og:title" content="Fish &amp; Chips &#8212; &quot;best&quot;">
            <meta content='A &lt;b&gt;bold&lt;/b&gt; claim' property='og:description'>
            <meta name="description" content="ignored, og wins">
            <meta property="og:site_name" content="The Chippy">
            <meta property="og:image" content="/img/fish.png">
            </head><body><script>alert(1)</script></body></html>)x";

        QUrl image;
        const auto p = LinkPreviewFetcher::parse(html, QUrl(QStringLiteral("https://www.chippy.example/menu")), &image);

        QCOMPARE(p.title, QString::fromUtf8("Fish & Chips — \"best\""));
        // Tags in the text stay text; nothing is ever rendered.
        QCOMPARE(p.description, QStringLiteral("A <b>bold</b> claim"));
        QCOMPARE(p.site, QStringLiteral("The Chippy"));
        QCOMPARE(image, QUrl(QStringLiteral("https://www.chippy.example/img/fish.png")));
    }

    void fallsBackToTheTitleTagAndTheHost() {
        const QByteArray html = "<head><TITLE>\n  Just a title \n</TITLE><meta name=description content=plain></head>";
        QUrl image;
        const auto p = LinkPreviewFetcher::parse(html, QUrl(QStringLiteral("https://www.example.org/x")), &image);

        QCOMPARE(p.title, QStringLiteral("Just a title"));
        QCOMPARE(p.description, QStringLiteral("plain"));
        QCOMPARE(p.site, QStringLiteral("example.org"));
        QVERIFY(image.isEmpty());
    }

    void anImageMustBeHttpsOnAPublicHost() {
        QUrl image;

        LinkPreviewFetcher::parse(R"(<meta property="og:image" content="http://cdn.example.org/a.png">)",
                                  QUrl(QStringLiteral("https://example.org")), &image);
        QVERIFY(image.isEmpty());

        LinkPreviewFetcher::parse(R"(<meta property="og:image" content="https://192.168.1.1/a.png">)",
                                  QUrl(QStringLiteral("https://example.org")), &image);
        QVERIFY(image.isEmpty());

        LinkPreviewFetcher::parse(R"x(<meta property="og:image" content="javascript:alert(1)">)x",
                                  QUrl(QStringLiteral("https://example.org")), &image);
        QVERIFY(image.isEmpty());
    }

    void controlCharactersAndHugeFieldsAreTamed() {
        const QByteArray html = "<meta property=\"og:title\" content=\"a&#0;b&#x1;c&#xD800;d\"><meta property=\"og:description\" content=\""
                                + QByteArray(5000, 'x') + "\">";
        const auto p = LinkPreviewFetcher::parse(html, QUrl(QStringLiteral("https://example.org")), nullptr);

        QCOMPARE(p.title, QStringLiteral("abcd"));
        QCOMPARE(p.description.size(), synapsys::utils::MessageMarkup::kPreviewDescriptionMax);
    }

    void aPageOfTagsIsReadOnlyToItsHeadAndItsFirstBytes() {
        const QUrl page(QStringLiteral("https://example.org"));

        // What comes after the head is not read.
        const QByteArray late = "<head><title>Head title</title></head><body><meta property=\"og:title\" content=\"Body title\"></body>";
        QCOMPARE(LinkPreviewFetcher::parse(late, page, nullptr).title, QStringLiteral("Head title"));

        // Nor is anything past the first bytes.
        const QByteArray oversized = QByteArray(LinkPreviewFetcher::kMaxParseBytes + 10, ' ') + "<title>Far title</title>";
        QVERIFY(LinkPreviewFetcher::parse(oversized, page, nullptr).title.isEmpty());

        // Openers that never close, in the most a page may be, cost next to nothing.
        QElapsedTimer clock;
        clock.start();
        const QByteArray hostile = QByteArray("<meta ").repeated(60000) + QByteArray("<title ").repeated(60000);
        LinkPreviewFetcher::parse(hostile, page, nullptr);
        QVERIFY2(clock.elapsed() < 2000, "parsing a page of unclosed tags took too long");
    }

    void tagsDeepInALargeHeadAreFound() {
        const QUrl page(QStringLiteral("https://example.org/watch"));

        // A head of a megabyte of script before its preview's tags, as some sites send.
        const QByteArray script = "<script>" + QByteArray(1024 * 1024, 'x') + "</script>";
        const QByteArray html = "<html><head><title>Plain</title>" + script
                              + "<meta property=\"og:title\" content=\"Deep title\">"
                                "<meta property=\"og:image\" content=\"https://example.org/thumb.jpg\"></head><body></body></html>";
        QUrl image;
        const auto preview = LinkPreviewFetcher::parse(html, page, &image);
        QCOMPARE(preview.title, QStringLiteral("Deep title"));
        QCOMPARE(image, QUrl(QStringLiteral("https://example.org/thumb.jpg")));

        // A head of nothing but tags is read only so far, and quickly.
        QElapsedTimer clock;
        clock.start();
        const QByteArray crowded = "<head>" + QByteArray("<meta name=\"x\" content=\"y\">").repeated(60000)
                                 + "<meta property=\"og:title\" content=\"Too late\"></head>";
        QVERIFY(LinkPreviewFetcher::parse(crowded, page, nullptr).title != QStringLiteral("Too late"));
        QVERIFY2(clock.elapsed() < 2000, "parsing a head of many tags took too long");
    }

    void localHostsAreNeverAsked() {
        for (const char* host : { "localhost", "127.0.0.1", "10.1.2.3", "172.20.0.1", "192.168.0.10", "169.254.1.1",
                                  "100.64.0.1", "0.0.0.0", "[::1]", "fe80::1", "fd00::1", "router", "nas.local",
                                  "printer.lan", "box.home.arpa", "intra.corp" })
            QVERIFY2(!LinkPreviewFetcher::isPublicHost(QString::fromLatin1(host)), host);

        for (const char* host : { "example.org", "www.youtube.com", "8.8.8.8", "2606:4700::1111", "sub.domain.co.uk" })
            QVERIFY2(LinkPreviewFetcher::isPublicHost(QString::fromLatin1(host)), host);
    }

    void aResolvedAddressIsJudgedAsWhatItIs() {
        // What a public name resolves to is held to the same rule, IPv4 written as IPv6 too.
        for (const char* address : { "127.0.0.1", "10.0.0.1", "::1", "::ffff:127.0.0.1", "::ffff:10.0.0.1",
                                     "::ffff:192.168.1.1", "fc00::1", "100.100.0.1" })
            QVERIFY2(!LinkPreviewFetcher::isPublicAddress(QHostAddress(QString::fromLatin1(address))), address);

        for (const char* address : { "8.8.8.8", "::ffff:8.8.8.8", "2606:4700::1111" })
            QVERIFY2(LinkPreviewFetcher::isPublicAddress(QHostAddress(QString::fromLatin1(address))), address);
    }
};

QTEST_GUILESS_MAIN(TestLinkPreview)
#include "tst_linkpreview.moc"
