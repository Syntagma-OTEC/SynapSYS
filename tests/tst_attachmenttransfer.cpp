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

#include <sodium.h>

#define private public
#include "src/network/AttachmentTransfer.h"
#undef private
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

    // --- Plexus Hub files (17g-6b, protocol 66) ---

    static QByteArray hashOf(const QByteArray& blob) {
        QByteArray out(32, 0);
        crypto_generichash(reinterpret_cast<unsigned char*>(out.data()), 32, reinterpret_cast<const unsigned char*>(blob.constData()),
                           static_cast<unsigned long long>(blob.size()), nullptr, 0);
        return out;
    }

    void aHubUploadNamesItsHubAndHashesWhatWent() {
        AttachmentTransfer t(nullptr);
        QSignalSpy hashed(&t, &AttachmentTransfer::uploadHashed);
        QSignalSpy finished(&t, &AttachmentTransfer::uploadFinished);
        const QString hub(32, QLatin1Char('d')), host(64, QLatin1Char('9'));
        QVERIFY(AttachmentTransfer::isHubTarget(AttachmentTransfer::hubTarget(host, hub)));
        QVERIFY(AttachmentTransfer::isHubTarget(AttachmentTransfer::hubTarget(QString(), hub)));
        QVERIFY(!AttachmentTransfer::isHubTarget(QStringLiteral("hub:x/") + hub));
        QVERIFY(!AttachmentTransfer::isHubTarget(QStringLiteral("42")));

        const QByteArray blob = blobOf(2 * kChunk + 77);
        const QString ref = t.upload(blob, AttachmentTransfer::hubTarget(host, hub));
        auto begin = take(MAGIC_ATTACH_BEGIN);
        QCOMPARE(begin.size(), 1);
        QCOMPARE(begin[0].body["scope"].toString(), QStringLiteral("hub"));
        QCOMPARE(begin[0].body["hostFp"].toString(), host);
        QCOMPARE(begin[0].body["hub"].toString(), hub);
        QVERIFY(!begin[0].body.contains("toUserId"));

        const QString id(32, QLatin1Char('a'));
        t.handleFrame(MAGIC_ATTACH_BEGIN_RESPONSE, { {"ref", ref}, {"attachmentId", id}, {"chunkSize", kChunk}, {"chunkCount", 3} });
        for (int round = 0; round < 6 && finished.isEmpty(); ++round)
            for (const Sent& c : take(MAGIC_ATTACH_CHUNK)) {
                const int index = c.body["index"].toInt();
                t.handleFrame(MAGIC_ATTACH_CHUNK_RESPONSE, { {"attachmentId", id}, {"index", index}, {"stored", index == 2} });
            }
        QCOMPARE(hashed.size(), 1);
        QCOMPARE(hashed[0][1].toString(), QString::fromLatin1(hashOf(blob).toHex()));
        QCOMPARE(finished.size(), 1);

        // A channel upload is not hashed.
        t.upload(blob);
        QCOMPARE(take(MAGIC_ATTACH_BEGIN)[0].body["scope"].toString(), QStringLiteral("channel"));
    }

    void aHubFileComesFromItsHostAndOnlyWithItsHash() {
        AttachmentTransfer t(nullptr);
        QSignalSpy finished(&t, &AttachmentTransfer::fetchFinished);
        QSignalSpy failed(&t, &AttachmentTransfer::fetchFailed);
        const QByteArray blob = blobOf(2 * kChunk + 9);
        const QString local(32, QLatin1Char('1')), wire(32, QLatin1Char('2')), hub(32, QLatin1Char('3')), host(64, QLatin1Char('4'));
        t.setHubFile(local, { host, hub, wire, hashOf(blob), blob.size() });
        t.fetch(local);
        auto asks = take(MAGIC_ATTACH_FETCH);
        QCOMPARE(asks.size(), 1);
        QCOMPARE(asks[0].body["attachmentId"].toString(), wire);
        QCOMPARE(asks[0].body["hostFp"].toString(), host);
        QCOMPARE(asks[0].body["hub"].toString(), hub);

        auto answer = [&](const QByteArray& b, int i) {
            t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", wire}, {"index", i}, {"chunkCount", 3}, {"size", b.size()},
                {"data", QString::fromLatin1(b.mid(qsizetype(i) * kChunk, kChunk).toBase64())}, {"hostFp", host}, {"hub", hub} });
        };
        answer(blob, 0);
        asks = take(MAGIC_ATTACH_FETCH);
        QCOMPARE(asks.size(), 2);
        QCOMPARE(asks[0].body["attachmentId"].toString(), wire);
        answer(blob, 2);   // out of order: hashed once the one before it is in
        answer(blob, 1);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished[0][0].toString(), local);   // under the id this client keeps it by
        QCOMPARE(finished[0][1].toByteArray(), blob);

        // Another blob of the same size: never handed on.
        QByteArray forged = blob;
        forged[kChunk + 3] = char(forged[kChunk + 3] ^ 1);
        t.fetch(local);
        take(MAGIC_ATTACH_FETCH);
        answer(forged, 0);
        take(MAGIC_ATTACH_FETCH);
        answer(forged, 1);
        answer(forged, 2);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed[0][1].toString(), QStringLiteral("HASH_MISMATCH"));

        // A size other than the host said is refused at once.
        t.fetch(local);
        take(MAGIC_ATTACH_FETCH);
        t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", wire}, {"index", 0}, {"chunkCount", 3}, {"size", blob.size() + 1},
            {"data", QString::fromLatin1(blob.mid(0, kChunk).toBase64())} });
        QCOMPARE(failed.size(), 2);
        QCOMPARE(failed[1][1].toString(), QStringLiteral("SERVER_ERROR"));

        // A token naming a file its post does not list (zeros): nothing asked, failed on the next pass.
        t.fetch(QString(32, QLatin1Char('0')));
        QVERIFY(take(MAGIC_ATTACH_FETCH).isEmpty());
        QCOMPARE(failed.size(), 3);
        QCOMPARE(failed[2][1].toString(), QStringLiteral("NOT_FOUND"));
    }

    void aHubFileToDiskIsKeptOnlyWithItsHash() {
        AttachmentTransfer t(nullptr);
        QSignalSpy saved(&t, &AttachmentTransfer::fetchSaved);
        QSignalSpy failed(&t, &AttachmentTransfer::fetchFailed);
        QTemporaryDir dir;
        const QByteArray blob = blobOf(3 * kChunk + 1);
        const QString local(32, QLatin1Char('5')), wire(32, QLatin1Char('6')), hub(32, QLatin1Char('7'));
        QByteArray wrongHash = hashOf(blob);
        wrongHash[0] = char(wrongHash[0] ^ 1);
        t.setHubFile(local, { QString(), hub, wire, wrongHash, 0 });
        const QString path = dir.filePath(QStringLiteral("blob"));
        t.fetchToFile(local, path, blob.size());
        auto answer = [&](int i) {
            t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", wire}, {"index", i}, {"chunkCount", 4}, {"size", blob.size()},
                {"data", QString::fromLatin1(blob.mid(qsizetype(i) * kChunk, kChunk).toBase64())} });
        };
        QCOMPARE(take(MAGIC_ATTACH_FETCH)[0].body["hostFp"].toString(), QString());
        answer(0);
        take(MAGIC_ATTACH_FETCH);
        answer(1);
        answer(3);
        answer(2);
        QVERIFY(saved.isEmpty());
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed[0][1].toString(), QStringLiteral("HASH_MISMATCH"));
        QVERIFY(!QFile::exists(path));   // what was written goes

        // The right hash: kept.
        t.setHubFile(local, { QString(), hub, wire, hashOf(blob), 0 });
        t.fetchToFile(local, path, blob.size());
        take(MAGIC_ATTACH_FETCH);
        answer(0);
        take(MAGIC_ATTACH_FETCH);
        answer(1);
        answer(2);
        answer(3);
        QCOMPARE(saved.size(), 1);
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), blob);
    }

    void aBusyHostIsAskedAgainLater() {
        AttachmentTransfer t(nullptr);
        QSignalSpy finished(&t, &AttachmentTransfer::fetchFinished);
        QSignalSpy failed(&t, &AttachmentTransfer::fetchFailed);
        const QByteArray blob = blobOf(10);
        const QString local(32, QLatin1Char('c')), wire(32, QLatin1Char('d')), hub(32, QLatin1Char('e'));
        t.setHubFile(local, { QString(), hub, wire, hashOf(blob), 0 });
        t.fetch(local);
        QCOMPARE(take(MAGIC_ATTACH_FETCH).size(), 1);
        t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", wire}, {"index", 0}, {"error", "RATE_LIMITED"}, {"retryAfterSeconds", 1} });
        QVERIFY(failed.isEmpty());
        QVERIFY(QTest::qWaitFor([&] { return !take(MAGIC_ATTACH_FETCH).isEmpty(); }, 3000));
        t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", wire}, {"index", 0}, {"chunkCount", 1}, {"size", blob.size()},
            {"data", QString::fromLatin1(blob.toBase64())} });
        QCOMPARE(finished.size(), 1);
        QVERIFY(failed.isEmpty());
    }

    // Review 5: a hub file's window moves with its hash, so out-of-order chunks held stay a window's worth; a chunk not asked
    // for is refused.
    void aHubFilesWindowFollowsItsHash() {
        AttachmentTransfer t(nullptr);
        QSignalSpy failed(&t, &AttachmentTransfer::fetchFailed);
        QTemporaryDir dir;
        const QByteArray blob = blobOf(6 * kChunk);
        const QString local(32, QLatin1Char('a')), wire(32, QLatin1Char('b')), hub(32, QLatin1Char('c'));
        t.setHubFile(local, { QString(), hub, wire, hashOf(blob), 0 });
        t.fetchToFile(local, dir.filePath(QStringLiteral("x")), blob.size());
        auto answer = [&](int i) {
            t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", wire}, {"index", i}, {"chunkCount", 6}, {"size", blob.size()},
                {"data", QString::fromLatin1(blob.mid(qsizetype(i) * kChunk, kChunk).toBase64())} });
        };
        take(MAGIC_ATTACH_FETCH);
        answer(0);
        QCOMPARE(take(MAGIC_ATTACH_FETCH).size(), 3);   // 1, 2, 3
        answer(2);
        answer(3);
        QVERIFY(take(MAGIC_ATTACH_FETCH).isEmpty());     // 1 still missing: nothing more asked while 2 and 3 wait
        answer(1);
        QCOMPARE(take(MAGIC_ATTACH_FETCH).size(), 2);   // 4, 5
        answer(5);
        QVERIFY(failed.isEmpty());

        // Another one: an index never asked for fails it.
        const QString local2(32, QLatin1Char('d'));
        t.setHubFile(local2, { QString(), hub, QString(32, QLatin1Char('e')), hashOf(blob), 0 });
        t.fetch(local2);
        take(MAGIC_ATTACH_FETCH);
        t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", QString(32, QLatin1Char('e'))}, {"index", 0}, {"chunkCount", 6},
            {"size", blob.size()}, {"data", QString::fromLatin1(blob.mid(0, kChunk).toBase64())} });
        take(MAGIC_ATTACH_FETCH);
        t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", QString(32, QLatin1Char('e'))}, {"index", 5}, {"chunkCount", 6},
            {"size", blob.size()}, {"data", QString::fromLatin1(blob.mid(5 * kChunk, kChunk).toBase64())} });
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed[0][1].toString(), QStringLiteral("SERVER_ERROR"));
    }

    // Review 6: an id named as a hub file and dropped from the names is never fetched plain; a retry timer of before a
    // reset does nothing.
    void aHubIdIsNeverFetchedPlain() {
        AttachmentTransfer t(nullptr);
        QSignalSpy failed(&t, &AttachmentTransfer::fetchFailed);
        const QString hub(32, QLatin1Char('1')), first(32, QLatin1Char('f'));
        const QByteArray hash(32, 1);
        t.setHubFile(first, { QString(), hub, QString(32, QLatin1Char('2')), hash, 0 });
        for (int i = 0; i < 50000; ++i)
            t.setHubFile(QStringLiteral("%1").arg(i, 32, 16, QLatin1Char('0')), { QString(), hub, QString(32, QLatin1Char('3')), hash, 0 });
        QVERIFY(!t.hubFiles_.contains(first));   // the longest unused went
        t.fetch(first);
        QVERIFY(take(MAGIC_ATTACH_FETCH).isEmpty());
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed[0][1].toString(), QStringLiteral("NOT_FOUND"));

        const QString busy(32, QLatin1Char('4')), wire(32, QLatin1Char('5'));
        t.setHubFile(busy, { QString(), hub, wire, hash, 0 });
        t.fetch(busy);
        QCOMPARE(take(MAGIC_ATTACH_FETCH).size(), 1);
        t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", wire}, {"index", 0}, {"error", "RATE_LIMITED"}, {"retryAfterSeconds", 1} });
        t.reset();
        QTest::qWait(1400);
        QVERIFY(take(MAGIC_ATTACH_FETCH).isEmpty());
    }

    // The real E2E: the host's file lane spent mid-file. Only the refused chunk is asked again; what came stays, the file
    // completes with its hash; refusals in a row without progress fail it in the end.
    void aRateLimitedChunkIsAskedAgainAndTheFileCompletes() {
        AttachmentTransfer t(nullptr);
        QSignalSpy saved(&t, &AttachmentTransfer::fetchSaved);
        QSignalSpy failed(&t, &AttachmentTransfer::fetchFailed);
        QTemporaryDir dir;
        const QByteArray blob = blobOf(5 * kChunk + 3);
        const QString local(32, QLatin1Char('6')), wire(32, QLatin1Char('7')), hub(32, QLatin1Char('8'));
        t.setHubFile(local, { QString(), hub, wire, hashOf(blob), 0 });
        const QString path = dir.filePath(QStringLiteral("big"));
        t.fetchToFile(local, path, blob.size());
        auto answer = [&](int i) {
            t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", wire}, {"index", i}, {"chunkCount", 6}, {"size", blob.size()},
                {"data", QString::fromLatin1(blob.mid(qsizetype(i) * kChunk, kChunk).toBase64())} });
        };
        auto refuse = [&](int i) {
            t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", wire}, {"index", i}, {"error", "RATE_LIMITED"}, {"retryAfterSeconds", 1} });
        };
        take(MAGIC_ATTACH_FETCH);
        answer(0);
        take(MAGIC_ATTACH_FETCH);   // 1, 2, 3
        answer(1);
        refuse(2);                  // the lane spent at chunk 2
        answer(3);
        QVERIFY(failed.isEmpty());
        QVERIFY(QFile::exists(path));   // the part kept
        QVector<Sent> again;
        QVERIFY(QTest::qWaitFor([&] { again += take(MAGIC_ATTACH_FETCH); return std::any_of(again.begin(), again.end(), [](const Sent& x) {
            return x.body["index"].toInt() == 2; }); }, 2500));
        QVERIFY(std::none_of(again.begin(), again.end(), [](const Sent& x) { return x.body["index"].toInt() == 0; }));   // never from 0
        answer(2);
        take(MAGIC_ATTACH_FETCH);
        answer(4);
        answer(5);
        QCOMPARE(saved.size(), 1);
        QVERIFY(failed.isEmpty());
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), blob);

        // Ten refusals in a row with nothing landing: it fails.
        const QString local2(32, QLatin1Char('9')), wire2(32, QLatin1Char('a'));
        t.setHubFile(local2, { QString(), hub, wire2, hashOf(blob), 0 });
        t.fetch(local2);
        take(MAGIC_ATTACH_FETCH);
        for (int i = 0; i < 11; ++i)
            t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", wire2}, {"index", 0}, {"error", "RATE_LIMITED"}, {"retryAfterSeconds", 30} });
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed[0][1].toString(), QStringLiteral("RATE_LIMITED"));
    }

    void twoFetchesOfOneServerIdNeverRunAtOnce() {
        AttachmentTransfer t(nullptr);
        const QString wire(32, QLatin1Char('8')), hub(32, QLatin1Char('9'));
        const QString localA(32, QLatin1Char('a')), localB(32, QLatin1Char('b'));
        const QByteArray blob = blobOf(10);
        t.setHubFile(localA, { QString(), hub, wire, hashOf(blob), 0 });
        t.setHubFile(localB, { QString(64, QLatin1Char('f')), hub, wire, hashOf(blob), 0 });
        t.fetch(localA);
        t.fetch(localB);
        t.fetch(wire);   // one of this server's own by that id
        QCOMPARE(take(MAGIC_ATTACH_FETCH).size(), 1);
        t.handleFrame(MAGIC_ATTACH_FETCH_RESPONSE, { {"attachmentId", wire}, {"index", 0}, {"chunkCount", 1}, {"size", blob.size()},
            {"data", QString::fromLatin1(blob.toBase64())} });
        QCOMPARE(take(MAGIC_ATTACH_FETCH).size(), 1);   // the next, only once the first is done
    }
};

QTEST_GUILESS_MAIN(TestAttachmentTransfer)
#include "tst_attachmenttransfer.moc"
