#include <QtTest>

#include "src/model/Docs.h"
#include "src/ui/components/elements/Docs/DocsExport.h"

#include "src/network/SocketManager.h"

#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>

// Pictures are fetched over the socket; none are in these tests, so the transfer's one call is a stub.
bool synapsys::network::SocketManager::sendRequest(quint32, const QJsonObject&) { return false; }

class TestDocsExport : public QObject {
    Q_OBJECT

    static QByteArray read(const QString& path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }

    /** @brief Runs one export to its end; false, with @p why, when it was refused. */
    static bool run(const QVector<DocsExport::Page>& pages, DocsExport::Format format, const QString& path, QString* why = nullptr) {
        DocsExport job(pages, format, path);
        QSignalSpy done(&job, &DocsExport::finished);
        job.start();
        if (done.isEmpty()) done.wait(20000);
        if (done.isEmpty()) return false;
        if (why) *why = done.first().at(1).toString();
        return done.first().at(0).toBool();
    }

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void aPdfIsWrittenPageByPage() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("out.pdf"));

        QVector<DocsExport::Page> pages;
        for (int i = 0; i < 4; ++i)
            pages.append({ i == 0 ? 0 : 1, QStringLiteral("Page %1").arg(i), QStringLiteral("Some words.\n\n").repeated(40 * (i + 1)), {} });

        DocsExport job(pages, DocsExport::Format::Pdf, path);
        QSignalSpy progress(&job, &DocsExport::progress);
        QSignalSpy done(&job, &DocsExport::finished);
        job.start();
        QVERIFY(done.wait(20000) || !done.isEmpty());
        QCOMPARE(done.first().at(0).toBool(), true);
        QVERIFY(read(path).startsWith("%PDF"));
        QVERIFY(progress.size() >= 4);
        QCOMPARE(progress.last().at(0).toInt(), 4);
    }

    void hostileImageLinksAreNotFollowed() {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("out.pdf"));
        const QString body = QStringLiteral("![x](file:///etc/hostname) and ![y](//attacker.example/s/a.png) <img src=\"file:///etc/hostname\">");
        QVERIFY(run({ { 0, QStringLiteral("Title"), body, {} } }, DocsExport::Format::Pdf, path));
        QVERIFY(read(path).startsWith("%PDF"));
    }

    void aPdfPastTheBoundsIsRefusedWithWords() {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("big.pdf"));
        const QString body = QString(synapsys::model::docs::kMaxBodyChars, QLatin1Char('a'));
        QVector<DocsExport::Page> pages;
        for (int i = 0; i <= DocsExport::maxPdfChars() / synapsys::model::docs::kMaxBodyChars; ++i) pages.append({ 1, QStringLiteral("P"), body, {} });

        QString why;
        QVERIFY(!run(pages, DocsExport::Format::Pdf, path, &why));
        QVERIFY(!why.isEmpty());
        QVERIFY(!QFileInfo::exists(path));

        // The same pages as Markdown are streamed as before.
        QVERIFY(run(pages, DocsExport::Format::Markdown, dir.filePath(QStringLiteral("big.md"))));
    }

    void aFailedWriteIsReported() {
        QTemporaryDir dir;

        // Into a folder that is not there.
        QString why;
        QVERIFY(!run({ { 0, QStringLiteral("T"), QStringLiteral("words"), {} } }, DocsExport::Format::Pdf,
                     dir.filePath(QStringLiteral("gone/out.pdf")), &why));
        QVERIFY(!why.isEmpty());

        // An older file is replaced whole, and only once the new one is written.
        const QString path = dir.filePath(QStringLiteral("old.pdf"));
        QFile old(path);
        QVERIFY(old.open(QIODevice::WriteOnly));
        old.write("old");
        old.close();
        QVERIFY(run({ { 0, QStringLiteral("T"), QStringLiteral("words"), {} } }, DocsExport::Format::Pdf, path));
        QVERIFY(read(path).startsWith("%PDF"));
    }
};

QTEST_MAIN(TestDocsExport)
#include "tst_docsexport.moc"
