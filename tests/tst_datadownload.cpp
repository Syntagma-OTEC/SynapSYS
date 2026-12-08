/** @file tst_datadownload.cpp @brief "Download my data": the files named in the server's archive found, and the archive written again with them opened. */
#include <QtTest>

#include "src/content/MessageMarkup.h"
#include "src/controllers/session/DataDownload.h"
#include "src/crypto/AttachmentCrypto.h"
#include "src/crypto/FileCrypto.h"
#include "src/shared/Zip.h"

#include <QBuffer>
#include <QJsonDocument>
#include <QTemporaryDir>

using synapsys::controller::DataDownload;
namespace markup = synapsys::utils::MessageMarkup;

class TestDataDownload : public QObject {
    Q_OBJECT

    /** @return The entries of the archive at @p path by name, read whole. */
    static QHash<QString, QByteArray> read(const QString& path) {
        QHash<QString, QByteArray> out;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return out;
        const auto entries = synapsys::zip::zipEntries(file);
        if (!entries) return out;
        for (const synapsys::zip::ZipEntry& e : *entries) {
            file.seek(qint64(e.dataOffset));
            out.insert(e.name, file.read(qint64(e.size)));
        }
        return out;
    }

private slots:
    void theFilesOfTheAccountsMessagesGoInOpened() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        // A picture and a file, sealed as the chat sends them.
        const QByteArray picture("not really a png, but bytes all the same");
        const auto sealedPicture = synapsys::crypto::AttachmentCrypto::seal(picture);
        markup::Attachment image;
        image.id = QString(32, QLatin1Char('a'));
        image.key = sealedPicture.key;
        image.type = QStringLiteral("png");
        image.width = image.height = 4;
        image.bytes = picture.size();
        image.name = QStringLiteral("cat.png");

        const QByteArray document(200 * 1024, 'd');
        markup::FileAttachment file;
        file.id = QString(32, QLatin1Char('b'));
        file.key = QByteArray(32, '\x07');
        file.bytes = document.size();
        file.name = QStringLiteral("notes.txt");
        QBuffer plain(const_cast<QByteArray*>(&document));
        plain.open(QIODevice::ReadOnly);
        QFile sealedFile(dir.filePath(file.id));
        QVERIFY(sealedFile.open(QIODevice::WriteOnly));
        QVERIFY(synapsys::crypto::FileCrypto::seal(plain, document.size(), sealedFile, file.key));
        sealedFile.close();

        // The server's archive as it writes it: one object a line, the second naming the picture twice over.
        const QByteArray lines = "[\n" + QJsonDocument(QJsonObject{{"content", markup::withAttachments({image}, QStringLiteral("look"))}}).toJson(QJsonDocument::Compact)
            + ",\n" + QJsonDocument(QJsonObject{{"content", markup::withFiles({file}, markup::withAttachments({image}, QString()))}}).toJson(QJsonDocument::Compact)
            + ",\n" + QJsonDocument(QJsonObject{{"content", QStringLiteral("no files")}}).toJson(QJsonDocument::Compact) + "\n]";
        const QString archivePath = dir.filePath(QStringLiteral("archive.zip"));
        {
            QFile out(archivePath);
            QVERIFY(out.open(QIODevice::WriteOnly));
            synapsys::zip::ZipWriter zip(out);
            QVERIFY(zip.add(QStringLiteral("README.html"), "<p>readme</p>") && zip.add(QStringLiteral("data/messages.json"), lines) && zip.finish());
        }

        QFile archive(archivePath);
        QVERIFY(archive.open(QIODevice::ReadOnly));
        QVector<DataDownload::File> files = DataDownload::filesNamedIn(archive);
        QCOMPARE(files.size(), 2);
        QVERIFY(files[0].image && !files[1].image);
        QCOMPARE(files[1].sealedBytes, QFileInfo(sealedFile).size());

        QFile sealedImage(dir.filePath(image.id));
        QVERIFY(sealedImage.open(QIODevice::WriteOnly) && sealedImage.write(sealedPicture.blob) == sealedPicture.blob.size());
        sealedImage.close();
        files[0].sealedPath = sealedImage.fileName();
        files[1].sealedPath = sealedFile.fileName();

        const QString saved = dir.filePath(QStringLiteral("mine.zip"));
        QCOMPARE(DataDownload::repack(archivePath, saved, files), 0);
        const QHash<QString, QByteArray> got = read(saved);
        QCOMPARE(got.value(QStringLiteral("data/messages.json")), lines);
        QCOMPARE(got.value(QStringLiteral("README.html")), QByteArray("<p>readme</p>"));
        QCOMPARE(got.value(QStringLiteral("files/aaaaaaaa-cat.png")), picture);
        QCOMPARE(got.value(QStringLiteral("files/bbbbbbbb-notes.txt")), document);

        // A wrong key leaves the file out and says so; one never fetched is simply not there.
        files[0].key = QByteArray(32, '\x01');
        files[1].sealedPath.clear();
        QCOMPARE(DataDownload::repack(archivePath, saved, files), 1);
        QCOMPARE(read(saved).size(), 2);
    }
};

QTEST_GUILESS_MAIN(TestDataDownload)
#include "tst_datadownload.moc"
