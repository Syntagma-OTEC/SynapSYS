/**
 * @file tst_dmtranscript.cpp
 * @brief The HTML a conversation is saved as.
 *
 * The file is opened in a browser, and everything in it was written by
 * somebody, so the cases that matter most are the ones where what they wrote
 * tries to be more than text.
 */

#include <QtTest>
#include <QGuiApplication>

#include "src/content/DmTranscript.h"
#include "src/content/MessageMarkup.h"

namespace DmTranscript = synapsys::utils::DmTranscript;
namespace MessageMarkup = synapsys::utils::MessageMarkup;

class TestDmTranscript : public QObject {
    Q_OBJECT

    static DmTranscript::Entry message(const QString& id, const QString& author, const QString& text, bool mine = false) {
        DmTranscript::Entry e;
        e.id = id; e.author = author; e.text = text; e.mine = mine;
        e.when = QDateTime(QDate(2026, 9, 30), QTime(11, 12));
        return e;
    }

    static QString page(const QVector<DmTranscript::Entry>& entries, const DmTranscript::ImageSource& images = {},
                        const QString& peer = QStringLiteral("bob")) {
        return DmTranscript::html({ peer, QStringLiteral("alice"), QDateTime(QDate(2026, 9, 30), QTime(12, 0)) },
                                  entries, images, [](quint64) { return QStringLiteral("someone"); });
    }

    static MessageMarkup::Attachment image(const QString& type) {
        MessageMarkup::Attachment a;
        a.id = QString(32, QLatin1Char('a'));
        a.key = QByteArray(32, '\x01');
        a.type = type; a.width = 1200; a.height = 600; a.bytes = 3; a.name = QStringLiteral("cat.png");
        return a;
    }

private slots:
    void itIsACompleteDocument() {
        const QString html = page({ message("1", "bob", "hello there") });

        QVERIFY(html.startsWith(QLatin1String("<!DOCTYPE html>")));
        QVERIFY(html.contains(QLatin1String("--bg-base: #0f1115")));   // the app's dark theme
        QVERIFY(html.contains(QLatin1String("hello there")));
        QVERIFY(html.contains(QLatin1String("<meta charset=\"utf-8\">")));
    }

    void namesAndTextNeverBecomeMarkup() {
        const QString html = page({ message("1", "<b>mallory</b>", "<script>alert(1)</script>") },
                                  {}, QStringLiteral("<img src=x onerror=alert(1)>"));

        QVERIFY(!html.contains(QLatin1String("<script>")));
        QVERIFY(!html.contains(QLatin1String("<b>mallory</b>")));
        QVERIFY(!html.contains(QLatin1String("<img src=x")));
        QVERIFY(html.contains(QLatin1String("&lt;b&gt;mallory&lt;/b&gt;")));
    }

    void linksThatRunThingsAreDisarmed() {
        const QString html = page({ message("1", "bob", "[click](javascript:alert(1)) and [fine](https://example.org)") });
        QVERIFY(!html.contains(QLatin1String("javascript:"), Qt::CaseInsensitive));
        QVERIFY(html.contains(QLatin1String("https://example.org")));
    }

    void nothingIsFetchedWhenThePageOpens() {
        const QString html = page({ message("1", "bob", "![pixel](https://tracker.example/p.png)") });
        QVERIFY(!html.contains(QLatin1String("tracker.example/p.png\"")) || !html.contains(QLatin1String("<img")));
    }

    void imagesAreEmbeddedOrNamedAsMissing() {
        const QString text = MessageMarkup::withAttachments({ image("png") }, QStringLiteral("look"));
        const QString embedded = page({ message("1", "bob", text) }, [](const MessageMarkup::Attachment&) { return QByteArray("PNG"); });

        QVERIFY(embedded.contains(QLatin1String("data:image/png;base64,UE5H")));
        QVERIFY(embedded.contains(QLatin1String("width=\"480\" height=\"240\"")));   // scaled to fit

        const QString missing = page({ message("1", "bob", text) });
        QVERIFY(!missing.contains(QLatin1String("data:image")));
        QVERIFY(missing.contains(QLatin1String("class=\"missing\"")));
    }

    void filesAreNamedNotCarried() {
        MessageMarkup::FileAttachment f;
        f.id = QString(32, QLatin1Char('b'));
        f.key = QByteArray(32, '\x02');
        f.bytes = 3 * 1024 * 1024;

        // Angle brackets never survive a file name; what does is still escaped.
        f.name = QStringLiteral("a&b <i>report.pdf");
        const QString html = page({ message("1", "bob", MessageMarkup::withFiles({ f }, QStringLiteral("here"))) });

        QVERIFY(html.contains(QLatin1String("class=\"file\"")));
        QVERIFY(html.contains(QLatin1String("a&amp;b ireport.pdf")));
        QVERIFY(!html.contains(QLatin1String("<i>report")));
        QVERIFY(html.contains(QLatin1String("label.transcriptFileNotIncluded")) || html.contains(QLatin1String("3.0 MB")));
    }

    void anImageTypeTheAppDoesNotKnowIsNotWritten() {
        const QString text = MessageMarkup::withAttachments({ image("svg+xml") }, QStringLiteral("x"));
        const QString html = page({ message("1", "bob", text) }, [](const MessageMarkup::Attachment&) { return QByteArray("<svg/>"); });
        QVERIFY(!html.contains(QLatin1String("data:image/svg")));
    }

    void mathIsDrawnAndBrokenMathStaysCode() {
        const QString html = page({ message("1", "bob", "inline $`x^2`$ and\n\n```math\n\\frac{a}{b}\n```\n\nbroken $`\\frac{1}{`$") });

        QCOMPARE(html.count(QLatin1String("<svg")), 2);
        QVERIFY(html.contains(QLatin1String("class=\"math\" style=\"vertical-align:")));
        QVERIFY(!html.contains(QRegularExpression(QStringLiteral("M[0-9a-f]{16}x[0-9]+x"))));
        QVERIFY(html.contains(QLatin1String("\\frac{1}")));    // left as written, as code
    }

    void aMessageSetsAtMostTheAppsFormulas() {
        QString text;
        for (int i = 0; i < 200; ++i) text += QStringLiteral("$`x_{%1}`$ ").arg(i);
        QCOMPARE(page({ message("1", "bob", text) }).count(QLatin1String("<svg")), 64);
    }

    void aMarkerTypedInTheTextIsNotAFormula() {
        // The old fixed marker, typed: it stays text, and the one formula is drawn once.
        const QString html = page({ message("1", "bob", QStringLiteral("SYNMATH0Z then $`y`$")) });
        QCOMPARE(html.count(QLatin1String("<svg")), 1);
        QVERIFY(html.contains(QLatin1String("SYNMATH0Z")));
    }

    void dividersAndRepliesShowWhereTheyHappened() {
        DmTranscript::Entry off;
        off.divider = true; off.text = QStringLiteral("History is off from here");
        off.when = QDateTime(QDate(2026, 9, 30), QTime(11, 13));

        const QString html = page({ message("1", "bob", "first"), off,
                                    message("2", "alice", MessageMarkup::withReply("1", "answer"), true) });

        QVERIFY(html.indexOf(QLatin1String("first")) < html.indexOf(QLatin1String("History is off from here")));
        QVERIFY(html.indexOf(QLatin1String("History is off from here")) < html.indexOf(QLatin1String("answer")));
        QVERIFY(html.contains(QLatin1String("class=\"reply\"")));
        QVERIFY(html.contains(QLatin1String("class=\"msg mine\"")));
    }
};

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    TestDmTranscript t;
    return QTest::qExec(&t, argc, argv);
}
#include "tst_dmtranscript.moc"
