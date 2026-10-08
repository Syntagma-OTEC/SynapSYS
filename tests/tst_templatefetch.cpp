/**
 * @file tst_templatefetch.cpp
 * @brief Fetching a template by its code: what is asked, and what is refused.
 *
 * A scripted HTTP server on this machine stands in for the template service.
 * Each case is a way the fetch could be turned against the owner if it
 * regressed: asking an address that came in from outside, following a
 * redirect, reading without end, or taking something that is not JSON.
 */

#include <QtTest>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>

#include "src/network/TemplateFetcher.h"

using synapsys::network::TemplateFetcher;

namespace {
    /** @brief One scripted answer. */
    struct Answer {
        int status = 200;
        QByteArray type = "application/json";
        QByteArray body = "{\"ok\":true}";
        QByteArray headers;       ///< Extra header lines, each ending in \r\n.
        qint64 statedLength = -1; ///< Content-Length to state; -1 for the body's own, -2 for none.
        bool silent = false;      ///< Never answer at all.
    };

    /** @brief An answer with a status, a type and a body, and nothing else changed. */
    Answer answer(int status, const QByteArray& type, const QByteArray& body) {
        Answer a;
        a.status = status;
        a.type = type;
        a.body = body;
        return a;
    }

    /** @brief Answers each path as scripted, and remembers what was asked. */
    class FakeService : public QObject {
    public:
        FakeService() {
            server_.listen(QHostAddress::LocalHost, 0);
            connect(&server_, &QTcpServer::newConnection, this, [this] {
                while (QTcpSocket* s = server_.nextPendingConnection()) {
                    connect(s, &QTcpSocket::readyRead, this, [this, s] { serve(s); });
                    connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
                }
            });
        }

        QString base(const QString& prefix) const {
            return QStringLiteral("http://127.0.0.1:%1/%2/").arg(server_.serverPort()).arg(prefix);
        }

        quint16 port() const { return server_.serverPort(); }

        QHash<QString, Answer> answers;
        QStringList asked;

    private:
        void serve(QTcpSocket* s) {
            QByteArray& request = pending_[s];
            request += s->readAll();
            if (!request.contains("\r\n\r\n")) return;

            const QString path = QString::fromLatin1(request.split(' ').value(1));
            pending_.remove(s);
            asked << path;

            const Answer a = answers.value(path, answer(404, "application/json", "{\"code\":10057}"));
            if (a.silent) return;

            QByteArray out = "HTTP/1.1 " + QByteArray::number(a.status) + " X\r\n";
            out += "Content-Type: " + a.type + "\r\n" + a.headers;
            if (a.statedLength != -2)
                out += "Content-Length: " + QByteArray::number(a.statedLength == -1 ? a.body.size() : a.statedLength) + "\r\n";
            out += "Connection: close\r\n\r\n" + a.body;
            s->write(out);
            s->disconnectFromHost();
        }

        QTcpServer server_;
        QHash<QTcpSocket*, QByteArray> pending_;
    };

    /** @brief Fetches and waits for the one answer. */
    struct Outcome {
        bool ok = false;
        QByteArray json;
        TemplateFetcher::Failure why = TemplateFetcher::Failure::Unreachable;
        int wait = 0;
    };

    Outcome run(TemplateFetcher& fetcher, const QString& code, int timeoutMs = 5000) {
        QSignalSpy done(&fetcher, &TemplateFetcher::fetched);
        QSignalSpy failed(&fetcher, &TemplateFetcher::failed);
        fetcher.fetch(code);
        (void)QTest::qWaitFor([&] { return !done.isEmpty() || !failed.isEmpty(); }, timeoutMs);

        Outcome o;
        if (!done.isEmpty()) {
            o.ok = true;
            o.json = done.first().first().toByteArray();
        } else {
            o.why = failed.first().first().value<TemplateFetcher::Failure>();
            o.wait = failed.first().at(1).toInt();
        }
        return o;
    }
}

class TestTemplateFetch : public QObject {
    Q_OBJECT

private slots:
    void codesComeOutOfLinksAndNothingElse() {
        QCOMPARE(TemplateFetcher::codeFrom("V6kkfjQk66Ng").value_or(QString()), QStringLiteral("V6kkfjQk66Ng"));
        QCOMPARE(TemplateFetcher::codeFrom("  https://example.new/V6kkfjQk66Ng  ").value_or(QString()), QStringLiteral("V6kkfjQk66Ng"));
        QCOMPARE(TemplateFetcher::codeFrom("https://example.com/template/abc123/").value_or(QString()), QStringLiteral("abc123"));
        QCOMPARE(TemplateFetcher::codeFrom("example.new/abc123?ref=x#y").value_or(QString()), QStringLiteral("abc123"));

        // Anything that is not letters and digits alone can never become part of an address.
        // A path's last part is all that is kept, and only when it is letters and digits.
        QCOMPARE(TemplateFetcher::codeFrom("../../etc").value_or(QString()), QStringLiteral("etc"));

        for (const char* bad : { "", "a", "https://example.new/", "../..", "abc%2F..", "abc def", "abc.json", "ab\\cd",
                                 "https://example.new/abc-123", "äbc123", "abc123abc123abc123abc123abc123abc" })
            QVERIFY2(!TemplateFetcher::codeFrom(QString::fromUtf8(bad)), bad);
        QVERIFY(!TemplateFetcher::codeFrom(QString(TemplateFetcher::kMaxInputChars + 1, QLatin1Char('a'))));
    }

    void theJsonIsFetchedByTheCodeAlone() {
        FakeService service;
        service.answers["/a/abc123"] = Answer{};
        TemplateFetcher fetcher({ service.base("a") }, 3000);

        const Outcome o = run(fetcher, "abc123");
        QVERIFY(o.ok);
        QCOMPARE(o.json, QByteArray("{\"ok\":true}"));
        QCOMPARE(service.asked, QStringList{ "/a/abc123" });
    }

    void anythingButACodeIsRefusedWithoutAsking() {
        FakeService service;
        TemplateFetcher fetcher({ service.base("a") }, 3000);

        const Outcome o = run(fetcher, "../admin");
        QVERIFY(!o.ok);
        QCOMPARE(o.why, TemplateFetcher::Failure::NotFound);
        QVERIFY(service.asked.isEmpty());
    }

    void aFailingAddressGivesWayToTheNext() {
        FakeService service;
        service.answers["/new/abc123"] = answer(500, "application/json", "{}");
        service.answers["/old/abc123"] = Answer{};
        TemplateFetcher fetcher({ service.base("new"), service.base("old") }, 3000);

        QVERIFY(run(fetcher, "abc123").ok);
        QCOMPARE(service.asked, (QStringList{ "/new/abc123", "/old/abc123" }));
    }

    void unknownEverywhereIsNotFound() {
        FakeService service;
        TemplateFetcher fetcher({ service.base("new"), service.base("old") }, 3000);

        const Outcome o = run(fetcher, "zzz999");
        QCOMPARE(o.why, TemplateFetcher::Failure::NotFound);
        QCOMPARE(service.asked.size(), 2);
    }

    void aRedirectIsNeverFollowed() {
        FakeService service;
        Answer moved = answer(301, "text/html", "");
        moved.headers = "Location: http://127.0.0.1:" + QByteArray::number(service.port()) + "/elsewhere\r\n";
        service.answers["/a/abc123"] = moved;
        TemplateFetcher fetcher({ service.base("a") }, 3000);

        const Outcome o = run(fetcher, "abc123");
        QCOMPARE(o.why, TemplateFetcher::Failure::Unreachable);
        QCOMPARE(service.asked, QStringList{ "/a/abc123" });
    }

    void onlyJsonIsTaken() {
        FakeService service;
        service.answers["/a/abc123"] = answer(200, "text/html", "<html>{}</html>");
        TemplateFetcher fetcher({ service.base("a") }, 3000);

        QCOMPARE(run(fetcher, "abc123").why, TemplateFetcher::Failure::Unreachable);
    }

    void aStatedLengthPastTheLimitIsRefused() {
        FakeService service;
        Answer huge;
        huge.statedLength = TemplateFetcher::kMaxBytes + 1;
        service.answers["/a/abc123"] = huge;
        TemplateFetcher fetcher({ service.base("a") }, 3000);

        QCOMPARE(run(fetcher, "abc123").why, TemplateFetcher::Failure::TooLarge);
    }

    void bytesPastTheLimitAreRefusedWhateverIsStated() {
        FakeService service;
        Answer endless;
        endless.body = QByteArray(TemplateFetcher::kMaxBytes + 4096, 'x');
        endless.statedLength = -2;
        service.answers["/a/abc123"] = endless;
        TemplateFetcher fetcher({ service.base("a") }, 5000);

        QCOMPARE(run(fetcher, "abc123", 8000).why, TemplateFetcher::Failure::TooLarge);
    }

    void beingAskedToWaitStopsAtOnce() {
        FakeService service;
        Answer busy = answer(429, "application/json", "{}");
        busy.headers = "Retry-After: 30\r\n";
        service.answers["/new/abc123"] = busy;
        service.answers["/old/abc123"] = Answer{};
        TemplateFetcher fetcher({ service.base("new"), service.base("old") }, 3000);

        const Outcome o = run(fetcher, "abc123");
        QCOMPARE(o.why, TemplateFetcher::Failure::Busy);
        QCOMPARE(o.wait, 30);
        QCOMPARE(service.asked, QStringList{ "/new/abc123" });
    }

    void silenceEndsInTime() {
        FakeService service;
        Answer silent;
        silent.silent = true;
        service.answers["/a/abc123"] = silent;
        TemplateFetcher fetcher({ service.base("a") }, 400);

        QCOMPARE(run(fetcher, "abc123", 5000).why, TemplateFetcher::Failure::Unreachable);
    }

    void plainHttpOnlyToThisMachineEvenInTests() {
        FakeService service;
        service.answers["/a/abc123"] = Answer{};
        const QString byName = QStringLiteral("http://localhost:%1/a/").arg(service.port());
        TemplateFetcher fetcher({ byName }, 3000);

        QCOMPARE(run(fetcher, "abc123").why, TemplateFetcher::Failure::Unreachable);
        QVERIFY(service.asked.isEmpty());
    }

    void aNewFetchDropsTheOneBefore() {
        FakeService service;
        Answer silent;
        silent.silent = true;
        service.answers["/a/first1"] = silent;
        service.answers["/a/second2"] = Answer{};
        TemplateFetcher fetcher({ service.base("a") }, 3000);

        QSignalSpy failed(&fetcher, &TemplateFetcher::failed);
        fetcher.fetch("first1");
        QTRY_COMPARE(service.asked.size(), 1);

        QVERIFY(run(fetcher, "second2").ok);
        QTest::qWait(200);
        QVERIFY(failed.isEmpty());
    }
};

QTEST_MAIN(TestTemplateFetch)
#include "tst_templatefetch.moc"
