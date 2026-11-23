#include <QtTest>

#include "src/model/Docs.h"
#include "src/content/DocsText.h"
#include "src/content/LineDiff.h"

#include <random>

using namespace synapsys::utils;
using Kind = docs::Block::Kind;

class TestDocsText : public QObject {
    Q_OBJECT

    static MessageMarkup::Attachment picture(const QString& id) {
        MessageMarkup::Attachment a;
        a.id = id;
        a.key = QByteArray(32, 'k');
        a.type = QStringLiteral("png");
        a.width = 640;
        a.height = 480;
        a.bytes = 1234;
        a.name = QStringLiteral("shot.png");
        return a;
    }

    static MessageMarkup::FileAttachment video(const QString& id, const QString& posterId) {
        MessageMarkup::FileAttachment f;
        f.kind = MessageMarkup::FileAttachment::Kind::Video;
        f.id = id;
        f.key = QByteArray(32, 'v');
        f.bytes = 99999;
        f.name = QStringLiteral("clip.mp4");
        f.width = 1280;
        f.height = 720;
        f.durationMs = 134000;
        f.posterId = posterId;
        return f;
    }

    /** @return The text a comparison says @p after is, and the one it says came @p before. */
    static QPair<QString, QString> rebuilt(const QVector<diff::Line>& lines) {
        QStringList before, after;
        for (const diff::Line& l : lines) {
            if (l.kind != diff::Line::Kind::Added) before << l.text;
            if (l.kind != diff::Line::Kind::Removed) after << l.text;
        }
        return { before.join(QLatin1Char('\n')), after.join(QLatin1Char('\n')) };
    }

private slots:
    void aParagraphOfPlacesIsARow() {
        const QString body = QStringLiteral(
            "# Setup\n\nSome words.\n\n![The compose file](media:0123abcd) ![](media:89abcdef01)\n\nMore words.");
        const auto blocks = docs::blocks(body);

        QCOMPARE(blocks.size(), 3);
        QCOMPARE(blocks[0].kind, Kind::Markdown);
        QCOMPARE(blocks[0].markdown, QStringLiteral("# Setup\n\nSome words."));

        QCOMPARE(blocks[1].kind, Kind::Media);
        QCOMPARE(blocks[1].places.size(), 2);
        QCOMPARE(blocks[1].places[0].key, QStringLiteral("0123abcd"));
        QCOMPARE(blocks[1].places[0].caption, QStringLiteral("The compose file"));
        QCOMPARE(blocks[1].places[1].key, QStringLiteral("89abcdef01"));
        QCOMPARE(blocks[1].places[1].caption, QString());
        QCOMPARE(blocks[2].markdown, QStringLiteral("More words."));
    }

    void placesAmongWordsOrInCodeStayMarkdown() {
        const QString body = QStringLiteral(
            "See ![this](media:0123abcd) here.\n\n```\n![code](media:0123abcd)\n\n```\n\n~~~~\n![x](media:0123abcd)\n~~~\n~~~~");
        const auto blocks = docs::blocks(body);

        QCOMPARE(blocks.size(), 1);
        QCOMPARE(blocks[0].kind, Kind::Markdown);
        QCOMPARE(blocks[0].markdown, body);
        QVERIFY(docs::placedKeys(body).isEmpty());
    }

    void shortOrUpperCaseKeysAreNotPlaces() {
        const auto blocks = docs::blocks(QStringLiteral("![a](media:0123abc)\n\n![b](media:0123ABCD)"));
        for (const auto& b : blocks) QCOMPARE(b.kind, Kind::Markdown);
    }

    void placeTextReadsBack() {
        const QString written = docs::placeText(QStringLiteral("0123abcd"), QStringLiteral("A [tricky]\ncaption"));
        QCOMPARE(written, QStringLiteral("![A (tricky) caption](media:0123abcd)"));

        const auto blocks = docs::blocks(written);
        QCOMPARE(blocks.size(), 1);
        QCOMPARE(blocks[0].places[0].caption, QStringLiteral("A (tricky) caption"));
    }

    void pageLinksReadBack() {
        QCOMPARE(docs::pageLinkText(QStringLiteral("42"), QStringLiteral("Docker [setup]")), QStringLiteral("[Docker (setup)](page:42)"));
        QCOMPARE(docs::pageOfLink(QStringLiteral("page:42")), QStringLiteral("42"));
        QCOMPARE(docs::pageOfLink(QStringLiteral("page:0")), QString());
        QCOMPARE(docs::pageOfLink(QStringLiteral("page:12x")), QString());
        QCOMPARE(docs::pageOfLink(QStringLiteral("https://example.org")), QString());
    }

    void postersComeWithTheirVideos() {
        const QString posterId(32, QLatin1Char('a'));
        const QString videoId = QStringLiteral("b") + QString(31, QLatin1Char('0'));
        const QString pictureId = QStringLiteral("c") + QString(31, QLatin1Char('1'));

        const QStringList tokens = docs::tokensOf({ picture(posterId), picture(pictureId) }, { video(videoId, posterId) });
        QCOMPARE(tokens.size(), 3);

        const auto media = docs::mediaOf(tokens);
        QCOMPARE(media.size(), 2);
        QCOMPARE(media[0].kind, docs::Media::Kind::Picture);
        QCOMPARE(media[0].id(), pictureId);
        QCOMPARE(media[1].kind, docs::Media::Kind::Video);
        QCOMPARE(media[1].picture.id, posterId);
        QCOMPARE(media[1].file.durationMs, qint64(134000));
    }

    void keysAreTheShortestUnsharedStart() {
        const QString first = QStringLiteral("0123abcd") + QString(24, QLatin1Char('e'));
        const QString second = QStringLiteral("0123abcd9") + QString(23, QLatin1Char('f'));
        const auto before = docs::mediaOf(docs::tokensOf({ picture(first) }, {}));

        QCOMPARE(docs::keyFor(first, {}), QStringLiteral("0123abcd"));
        QCOMPARE(docs::keyFor(second, before), QStringLiteral("0123abcd9"));

        const auto both = docs::mediaOf(docs::tokensOf({ picture(first), picture(second) }, {}));
        QCOMPARE(docs::find(both, QStringLiteral("0123abcd"))->id(), first);
        QCOMPARE(docs::find(both, QStringLiteral("0123abcd9"))->id(), second);
        QVERIFY(!docs::find(both, QStringLiteral("0123abc")));
        QVERIFY(!docs::find(both, QStringLiteral("ffffffff")));
    }

    void diffKeepsWhatStayed() {
        const auto lines = diff::lines(QStringLiteral("a\nb\nc\nd"), QStringLiteral("a\nx\nc\nd\ne"));

        QStringList shown;
        for (const auto& l : lines)
            shown << (l.kind == diff::Line::Kind::Same ? QStringLiteral(" ") : l.kind == diff::Line::Kind::Added ? QStringLiteral("+") : QStringLiteral("-")) + l.text;

        QCOMPARE(shown, QStringList({ " a", "-b", "+x", " c", " d", "+e" }));
    }

    void diffOfNothing() {
        QCOMPARE(diff::lines(QString(), QString()).size(), 1);

        const auto added = diff::lines(QString(), QStringLiteral("one\ntwo"));
        QCOMPARE(rebuilt(added).second, QStringLiteral("one\ntwo"));
    }

    void diffRebuildsBothSidesMinimally_data() {
        QTest::addColumn<int>("seed");
        for (int seed = 1; seed <= 40; ++seed) QTest::addRow("seed %d", seed) << seed;
    }

    void diffRebuildsBothSidesMinimally() {
        QFETCH(int, seed);
        std::mt19937 rng(static_cast<unsigned>(seed));
        auto text = [&rng](int n) {
            QStringList lines;
            for (int i = 0; i < n; ++i) lines << QString::number(rng() % 6);
            return lines.join(QLatin1Char('\n'));
        };

        const QString a = text(int(rng() % 40));
        const QString b = text(int(rng() % 40));
        const auto lines = diff::lines(a, b);
        const auto [before, after] = rebuilt(lines);

        QCOMPARE(before, a);
        QCOMPARE(after, b);

        // As short as the longest common subsequence allows.
        const QStringList la = a.split(QLatin1Char('\n')), lb = b.split(QLatin1Char('\n'));
        std::vector<std::vector<int>> lcs(size_t(la.size() + 1), std::vector<int>(size_t(lb.size() + 1), 0));
        for (int i = la.size() - 1; i >= 0; --i)
            for (int j = lb.size() - 1; j >= 0; --j)
                lcs[size_t(i)][size_t(j)] = la[i] == lb[j] ? lcs[size_t(i + 1)][size_t(j + 1)] + 1
                                                           : std::max(lcs[size_t(i + 1)][size_t(j)], lcs[size_t(i)][size_t(j + 1)]);

        int kept = 0;
        for (const auto& l : lines) kept += l.kind == diff::Line::Kind::Same ? 1 : 0;
        QCOMPARE(kept, lcs[0][0]);
    }

    void aLongPageComparesQuickly() {
        QStringList lines;
        for (int i = 0; i < 6000; ++i) lines << QStringLiteral("line %1").arg(i);
        const QString before = lines.join(QLatin1Char('\n'));
        for (int i = 0; i < 6000; i += 50) lines[i] = QStringLiteral("changed %1").arg(i);
        const QString after = lines.join(QLatin1Char('\n'));

        QElapsedTimer timer;
        timer.start();
        const auto result = diff::lines(before, after);
        QVERIFY2(timer.elapsed() < 2000, "a long page took too long");

        const auto [b, a] = rebuilt(result);
        QCOMPARE(b, before);
        QCOMPARE(a, after);
    }

    void quotesAreFoundNearWhereTheyWere() {
        const QStringList texts{ QStringLiteral("one two one"), QString(), QStringLiteral("three one") };
        QCOMPARE(docs::findQuote(texts, 0, 8, QStringLiteral("one")), qMakePair(0, 8));
        QCOMPARE(docs::findQuote(texts, 0, 1, QStringLiteral("one")), qMakePair(0, 0));
        // Gone from its stretch: the first anywhere; gone altogether: nowhere.
        QCOMPARE(docs::findQuote(texts, 1, 0, QStringLiteral("three")), qMakePair(2, 0));
        QCOMPARE(docs::findQuote(texts, 0, 0, QStringLiteral("four")), qMakePair(-1, 0));
        QCOMPARE(docs::findQuote(texts, 9, 0, QString()), qMakePair(-1, 0));
    }

    void suggestionsChangeTheOccurrenceTheyWereAbout() {
        const QString body = QStringLiteral("Say hi.\n\n![a](media:c514c909)\n\nhi and hi again");
        const auto changed = [&](int block, const QString& quote, int occurrence, const QString& replacement) {
            const auto out = docs::withSuggestion(body, block, quote, occurrence, replacement);
            return out ? *out : QStringLiteral("<none>");
        };
        // The second stretch of words is block 2, after the row of files.
        QCOMPARE(changed(2, QStringLiteral("hi"), 1, QStringLiteral("hello")), QStringLiteral("Say hi.\n\n![a](media:c514c909)\n\nhi and hello again"));
        QCOMPARE(changed(0, QStringLiteral("hi"), 0, QString()), QStringLiteral("Say .\n\n![a](media:c514c909)\n\nhi and hi again"));
        // More than there are: the last.
        QCOMPARE(changed(2, QStringLiteral("hi"), 7, QStringLiteral("yo")), QStringLiteral("Say hi.\n\n![a](media:c514c909)\n\nhi and yo again"));
        // Not as written, a row of files, no such stretch: nothing.
        QVERIFY(!docs::withSuggestion(QStringLiteral("a **bold** word"), 0, QStringLiteral("bold word"), 0, QStringLiteral("x")));
        QCOMPARE(changed(1, QStringLiteral("a"), 0, QStringLiteral("x")), QStringLiteral("<none>"));
        QCOMPARE(changed(5, QStringLiteral("hi"), 0, QStringLiteral("x")), QStringLiteral("<none>"));
    }

    void commentWordsAreBoundedWhateverWasSealed() {
        const docs::CommentWords w = docs::CommentWords::fromJson(QJsonObject{
            {"text", QString(5000, QLatin1Char('x'))}, {"quote", QString(900, QLatin1Char('q'))}, {"block", -7}, {"from", 1 << 30},
            {"replacement", QString(3000, QLatin1Char('r'))} });
        QCOMPARE(w.text.size(), 2000);
        QCOMPARE(w.quote.size(), 500);
        QCOMPARE(w.block, -1);
        QCOMPARE(w.replacement.size(), 2000);
        QVERIFY(w.from <= 60000);

        docs::CommentWords reply;
        reply.text = QStringLiteral("ok");
        QVERIFY(!reply.toJson().contains("quote"));
        QCOMPARE(docs::CommentWords::fromJson(reply.toJson()).block, -1);
    }
};

QTEST_MAIN(TestDocsText)
#include "tst_docstext.moc"
