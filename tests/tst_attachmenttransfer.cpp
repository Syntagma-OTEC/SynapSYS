/**
 * @file tst_attachmenttransfer.cpp
 * @brief Chunked uploads and downloads, against a server played by the test.
 *
 * AttachmentTransfer only ever calls SocketManager::sendRequest, so that one
 * function is defined here to hand each frame to the test instead of a socket.
 * The test answers the way the server does, or deliberately does not.
 */

#include <QtTest>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTemporaryFile>

#include "src/network/AttachmentTransfer.h"
#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"

using synapsys::network::AttachmentTransfer;
using synapsys::network::SocketManager;

namespace {
    struct Sent { quint32 magic; QJsonObject body; };
    QVector<Sent> g_sent;
    bool g_connected = true;
}

bool SocketManager::sendRequest(quint32 magic, const QJsonObject& body) {
    if (!g_connected) return false;
    g_sent.append({ magic, body });
    return true;
}

class TestAttachmentTransfer : public QObject {
    Q_OBJECT

    static constexpr int kChunk = 256 * 1024;

    QVector<Sent> take(quint32 magic) {
        // Uploads begin on the next pass of the event loop.
        QCoreApplication::processEvents();
        QVector<Sent> out, rest;
        for (const Sent& s : g_sent) (s.magic == magic ? out : rest).append(s);
        g_sent = rest;
        return out;
    }

    static QByteArray blobOf(int size) {
        QByteArray b(size, Qt::Uninitialized);
        for (int i = 0; i < size; ++i) b[i] = char(i * 31 + (i >> 9));
        return b;
    }

private slots:
    void init() { g_sent.clear(); g_connected = true; }

    void anUploadGoesInOrderAFewChunksAtATime() {
        AttachmentTransfer t(nullptr);
        QSignalSpy finished(&t, &AttachmentTransfer::uploadFinished);
        QSignalSpy progress(&t, &AttachmentTransfer::uploadProgress);

        const QByteArray blob = blobOf(4 * kChunk + 10);
        const QString ref = t.upload(blob, QStringLiteral("42"));

        auto begin = take(MAGIC_ATTACH_BEGIN);
        QCOMPARE(begin.size(), 1);
        QCOMPARE(begin[0].body["scope"].toString(), QStringLiteral("dm"));
        QCOMPARE(begin[0].body["toUserId"].toString(), QStringLiteral("42"));
        QCOMPARE(begin[0].body["size"].toInteger(), blob.size());

        const QString id(32, QLatin1Char('a'));
        t.handleFrame(MAGIC_ATTACH_BEGIN_RESPONSE, { {"ref", begin[0].body["ref"]}, {"attachmentId", id},
                                                    {"chunkSize", kChunk}, {"chunkCount", 5} });

        QByteArray received;
        for (int round = 0; round < 10 && finished.isEmpty(); ++round) {
            const auto chunks = take(MAGIC_ATTACH_CHUNK);
            // Never more than two unanswered.
            QVERIFY(chunks.size() <= 2);
            QVERIFY(!chunks.isEmpty());

            for (const Sent& c : chunks) {
                QCOMPARE(c.body["index"].toInt() * kChunk, received.size());
                received += QByteArray::fromBase64(c.body["data"].toString().toLatin1());
                const bool last = received.size() == blob.size();
                QJsonObject ack{ {"attachmentId", id}, {"index", c.body["index"]} };
                if (last) ack["stored"] = true;
                t.handleFrame(MAGIC_ATTACH_CHUNK_RESPONSE, ack);
            }
        }

        QCOMPARE(received, blob);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished[0][0].toString(), ref);
        QCOMPARE(finished[0][1].toString(), id);
        QCOMPARE(progress.last()[1].toLongLong(), qint64(blob.size()));
    }

    void aRefusedUploadSaysWhy() {
        AttachmentTransfer t(nullptr);
        QSignalSpy failed(&t, &AttachmentTransfer::uploadFailed);

        const QString ref = t.upload(blobOf(10));
        const auto begin = take(MAGIC_ATTACH_BEGIN);
        QCOMPARE(begin[0].body["scope"].toString(), QStringLiteral("channel"));

        t.handleFrame(MAGIC_ATTACH_BEGIN_RESPONSE, { {"ref", begin[0].body["ref"]}, {"error", "TOO_MANY_UPLOADS"} });
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed[0][0].toString(), ref);
        QCOMPARE(failed[0][1].toString(), QStringLiteral("TOO_MANY_UPLOADS"));
    }

    void onlyTwoUploadsAtOnceTheRestWait() {
        AttachmentTransfer t(nullptr);
        for (int i = 0; i < 4; ++i) t.upload(blobOf(10));

        auto begins = take(MAGIC_ATTACH_BEGIN);
        QCOMPARE(begins.size(), 2);

        t.handleFrame(MAGIC_ATTACH_BEGIN_RESPONSE, { {"ref", begins[0].body["ref"]}, {"error", "SERVER_BUSY"} });
        QCOMPARE(take(MAGIC_ATTACH_BEGIN).size(), 1);
    }

    void cancellingBeforeTheAnswerReleasesWhatTheServerMade() {
        AttachmentTransfer t(nullptr);
        QSignalSpy finished(&t, &AttachmentTransfer::uploadFinished);
        const QString ref = t.upload(blobOf(10));
        const auto begin = take(MAGIC_ATTACH_BEGIN);
        t.cancelUpload(ref);

        const QString id(32, QLatin1Char('b'));
        t.handleFrame(MAGIC_ATTACH_BEGIN_RESPONSE, { {"ref", begin[0].body["ref"]}, {"attachmentId", id},
                                                    {"chunkSize", kChunk}, {"chunkCount", 1} });

        const auto released = take(MAGIC_ATTACH_RELEASE);
        QCOMPARE(released.size(), 1);
        QCOMPARE(released[0].body["attachmentId"].toString(), id);
        QVERIFY(take(MAGIC_ATTACH_CHUNK).isEmpty());
        QVERIFY(finished.isEmpty());
    }

    void aDownloadIsReassembledWhateverOrderChunksCome() {
        AttachmentTransfer t(nullptr);
        QSignalSpy finished(&t, &AttachmentTransfer::fetchFinished);
        const QByteArray blob = blobOf(3 * kChunk + 5);
        const QString id(32, QLatin1Char('c'));
        t.fetch(id);
        t.fetch(id);   // asked twice, fetched once

        auto asks = take(MAGIC_ATTACH_FETCH);
        QCOMPARE(asks.size(), 1);
        QCOMPARE(asks[0].body["index"].toInt(), 0);

        auto answer = [&](int i) {
            t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", id}, {"index", i}, {"chunkCount", 4},
                {"size", blob.size()}, {"data", QString::fromLatin1(blob.mid(qsizetype(i) * kChunk, kChunk).toBase64())} });
        };

        answer(0);
        asks = take(MAGIC_ATTACH_FETCH);
        QCOMPARE(asks.size(), 3);   // the window, all at once

        answer(3);
        answer(1);
        QVERIFY(finished.isEmpty());
        answer(2);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished[0][1].toByteArray(), blob);
    }

    void anIdThatIsNotAnIdIsRefused() {
        // Ids name files on this disk from the moment they arrive.
        AttachmentTransfer t(nullptr);
        QSignalSpy failed(&t, &AttachmentTransfer::uploadFailed);

        const QByteArray blob = blobOf(kChunk);
        const QString ref = t.upload(blob, QStringLiteral("42"));
        auto begin = take(MAGIC_ATTACH_BEGIN);
        QCOMPARE(begin.size(), 1);

        t.handleFrame(MAGIC_ATTACH_BEGIN_RESPONSE, { {"ref", begin[0].body["ref"]}, {"attachmentId", "../../evil"},
                                                    {"chunkSize", kChunk}, {"chunkCount", 1} });
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed[0][1].toString(), QStringLiteral("SERVER_ERROR"));
        QVERIFY(take(MAGIC_ATTACH_CHUNK).isEmpty());

        t.fetch(QStringLiteral("../../../etc/passwd"));
        t.fetch(QStringLiteral("0123456789ABCDEF0123456789ABCDEF"));   // upper case is not the shape either
        QVERIFY(take(MAGIC_ATTACH_FETCH).isEmpty());
    }

    void aChunkInMemoryIsNoBiggerThanAChunk() {
        AttachmentTransfer t(nullptr);
        QSignalSpy failed(&t, &AttachmentTransfer::fetchFailed);

        const QString id(32, QLatin1Char('d'));
        t.fetch(id);
        take(MAGIC_ATTACH_FETCH);

        // Two chunks promised, the first one already bigger than a chunk.
        t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", id}, {"index", 0}, {"chunkCount", 2},
            {"size", kChunk + 5}, {"data", QString::fromLatin1(blobOf(kChunk + 1).toBase64())} });
        QCOMPARE(failed.size(), 1);
    }

    void aFileUploadIsReadFromDiskAChunkAtATime() {
        AttachmentTransfer t(nullptr);
        QSignalSpy finished(&t, &AttachmentTransfer::uploadFinished);

        const QByteArray blob = blobOf(3 * kChunk + 77);
        QTemporaryFile file;
        QVERIFY(file.open());
        file.write(blob);
        file.flush();

        QVERIFY(t.uploadFile(QStringLiteral("/nonexistent/for/sure")).isEmpty());
        const QString ref = t.uploadFile(file.fileName());
        QVERIFY(!ref.isEmpty());

        const auto begin = take(MAGIC_ATTACH_BEGIN);
        QCOMPARE(begin[0].body["size"].toInteger(), blob.size());
        const QString id(32, QLatin1Char('f'));
        t.handleFrame(MAGIC_ATTACH_BEGIN_RESPONSE, { {"ref", begin[0].body["ref"]}, {"attachmentId", id},
                                                    {"chunkSize", kChunk}, {"chunkCount", 4} });

        QByteArray received;
        for (int round = 0; round < 10 && finished.isEmpty(); ++round) {
            for (const Sent& c : take(MAGIC_ATTACH_CHUNK)) {
                received += QByteArray::fromBase64(c.body["data"].toString().toLatin1());
                QJsonObject ack{ {"attachmentId", id}, {"index", c.body["index"]} };
                if (received.size() == blob.size()) ack["stored"] = true;
                t.handleFrame(MAGIC_ATTACH_CHUNK_RESPONSE, ack);
            }
        }

        QCOMPARE(received, blob);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished[0][0].toString(), ref);
    }

    void aDownloadToDiskLandsEachChunkInItsPlace() {
        AttachmentTransfer t(nullptr);
        QSignalSpy saved(&t, &AttachmentTransfer::fetchSaved);
        QSignalSpy progress(&t, &AttachmentTransfer::fetchProgress);

        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("sub/blob"));
        const QByteArray blob = blobOf(3 * kChunk + 5);
        const QString id(32, QLatin1Char('e'));
        t.fetchToFile(id, path, blob.size());
        QVERIFY(t.isFetching(id));

        auto answer = [&](int i) {
            t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", id}, {"index", i}, {"chunkCount", 4},
                {"size", blob.size()}, {"data", QString::fromLatin1(blob.mid(qsizetype(i) * kChunk, kChunk).toBase64())} });
        };

        take(MAGIC_ATTACH_FETCH);
        answer(0);
        take(MAGIC_ATTACH_FETCH);
        answer(2);
        answer(3);
        QVERIFY(saved.isEmpty());

        answer(1);
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved[0][1].toString(), path);
        QVERIFY(!t.isFetching(id));
        QCOMPARE(progress.last()[1].toLongLong(), qint64(blob.size()));

        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), blob);
    }

    void aChunkAnsweredTwiceCountsOnce() {
        // To disk: the server answers chunk 2 twice and never sends chunk 1.
        // The download is not complete, so nothing is saved, and nothing that
        // relies on it being whole (the release of a DM's server copy) follows.
        AttachmentTransfer t(nullptr);
        QSignalSpy saved(&t, &AttachmentTransfer::fetchSaved);

        QTemporaryDir dir;
        const QByteArray blob = blobOf(3 * kChunk + 5);
        const QString id(32, QLatin1Char('d'));
        t.fetchToFile(id, dir.filePath(QStringLiteral("blob")), blob.size());

        auto answer = [&](int i) {
            t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", id}, {"index", i}, {"chunkCount", 4},
                {"size", blob.size()}, {"data", QString::fromLatin1(blob.mid(qsizetype(i) * kChunk, kChunk).toBase64())} });
        };

        take(MAGIC_ATTACH_FETCH);
        answer(0);
        answer(2);
        answer(2);
        answer(3);
        QVERIFY(saved.isEmpty());
        QVERIFY(t.isFetching(id));
        answer(1);
        QCOMPARE(saved.size(), 1);

        // In memory, the same.
        QSignalSpy finished(&t, &AttachmentTransfer::fetchFinished);
        const QString other(32, QLatin1Char('f'));
        t.fetch(other);

        auto inMemory = [&](int i) {
            t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", other}, {"index", i}, {"chunkCount", 4},
                {"size", blob.size()}, {"data", QString::fromLatin1(blob.mid(qsizetype(i) * kChunk, kChunk).toBase64())} });
        };

        inMemory(0);
        inMemory(3);
        inMemory(3);
        inMemory(2);
        QVERIFY(finished.isEmpty());
        inMemory(1);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished[0][1].toByteArray(), blob);
    }

    void aDownloadToDiskIsHeldToWhatTheMessageSaid() {
        AttachmentTransfer t(nullptr);
        QSignalSpy failed(&t, &AttachmentTransfer::fetchFailed);
        QTemporaryDir dir;
        const QByteArray blob = blobOf(2 * kChunk + 5);

        // Larger than the message said it would be.
        const QString big(32, QLatin1Char('1'));
        t.fetchToFile(big, dir.filePath(QStringLiteral("big")), blob.size() - 1);
        t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", big}, {"index", 0}, {"chunkCount", 3},
            {"size", blob.size()}, {"data", QString::fromLatin1(blob.left(kChunk).toBase64())} });

        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed[0][1].toString(), QStringLiteral("SERVER_ERROR"));
        QVERIFY(!QFile::exists(dir.filePath(QStringLiteral("big"))));

        // A chunk that is not the size its place calls for, and what was written goes.
        const QString odd(32, QLatin1Char('2'));
        t.fetchToFile(odd, dir.filePath(QStringLiteral("odd")), blob.size());
        t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", odd}, {"index", 0}, {"chunkCount", 3},
            {"size", blob.size()}, {"data", QString::fromLatin1(blob.left(kChunk).toBase64())} });

        QCOMPARE(failed.size(), 1);
        t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", odd}, {"index", 1}, {"chunkCount", 3},
            {"size", blob.size()}, {"data", QString::fromLatin1(blob.mid(kChunk, 100).toBase64())} });
        QCOMPARE(failed.size(), 2);
        QVERIFY(!QFile::exists(dir.filePath(QStringLiteral("odd"))));

        // A lost connection takes a half-written file with it.
        const QString cut(32, QLatin1Char('3'));
        t.fetchToFile(cut, dir.filePath(QStringLiteral("cut")), blob.size());
        t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", cut}, {"index", 0}, {"chunkCount", 3},
            {"size", blob.size()}, {"data", QString::fromLatin1(blob.left(kChunk).toBase64())} });

        QVERIFY(QFile::exists(dir.filePath(QStringLiteral("cut"))));
        t.reset();
        QVERIFY(!QFile::exists(dir.filePath(QStringLiteral("cut"))));
        QCOMPARE(failed.last()[1].toString(), QStringLiteral("DISCONNECTED"));
    }

    void theNewestDownloadGoesFirst() {
        AttachmentTransfer t(nullptr);
        for (int i = 0; i < 5; ++i) t.fetch(QString(31, QLatin1Char('d')) + QString::number(i));

        auto asks = take(MAGIC_ATTACH_FETCH);
        QCOMPARE(asks.size(), 3);

        // Three at once; the two waiting are the oldest, the newest went at once.
        QStringList ids;
        for (const Sent& a : asks) ids << a.body["attachmentId"].toString();
        QVERIFY(ids.contains(QString(31, QLatin1Char('d')) + QStringLiteral("0")));

        t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", ids[0]}, {"error", "NOT_FOUND"} });
        asks = take(MAGIC_ATTACH_FETCH);
        QCOMPARE(asks.size(), 1);
        QCOMPARE(asks[0].body["attachmentId"].toString(), QString(31, QLatin1Char('d')) + QStringLiteral("4"));
    }

    void losingTheConnectionFailsEverything() {
        AttachmentTransfer t(nullptr);
        QSignalSpy upFailed(&t, &AttachmentTransfer::uploadFailed);
        QSignalSpy fetchFailed(&t, &AttachmentTransfer::fetchFailed);

        t.upload(blobOf(10));
        t.fetch(QString(32, QLatin1Char('e')));
        t.reset();

        QCOMPARE(upFailed.size(), 1);
        QCOMPARE(upFailed[0][1].toString(), QStringLiteral("DISCONNECTED"));
        QCOMPARE(fetchFailed.size(), 1);

        // Refused at once for want of a connection, it says so only once its ref is the caller's.
        g_connected = false;
        const QString ref = t.upload(blobOf(10));
        QCOMPARE(upFailed.size(), 1);
        QVERIFY(QTest::qWaitFor([&] { return upFailed.size() == 2; }, 1000));
        QCOMPARE(upFailed[1][0].toString(), ref);
    }
};

QTEST_GUILESS_MAIN(TestAttachmentTransfer)
#include "tst_attachmenttransfer.moc"
