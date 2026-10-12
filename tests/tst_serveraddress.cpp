/**
 * @file tst_serveraddress.cpp
 * @brief What an address typed in one field comes to, and where a connection to it goes.
 */

#include <QtTest>

#include "src/network/EndpointResolver.h"
#include "src/network/ServerAddress.h"

using namespace synapsys::network;

namespace {
    /** @brief Answers service lookups from a table instead of DNS, and counts them. */
    class TableResolver : public EndpointResolver {
    public:
        QHash<QString, QList<ServiceRecord>> table;
        QStringList asked;
        bool silent = false;

    protected:
        void lookUpService(const QString& name, quint64 ticket) override {
            asked.append(name);
            if (silent) return;

            const QList<ServiceRecord> records = table.value(name);
            QTimer::singleShot(0, this, [this, ticket, records] { serviceAnswered(ticket, records); });
        }
    };

    /** @brief Resolves and waits for the answer. */
    std::optional<QList<Endpoint>> resolveNow(EndpointResolver& resolver, const QString& host, quint16 port,
                                              int waitMs = 2000) {
        std::optional<QList<Endpoint>> out;
        resolver.resolve(host, port, [&out](const QList<Endpoint>& endpoints) { out = endpoints; });

        QElapsedTimer clock;
        clock.start();
        while (!out && clock.elapsed() < waitMs) QTest::qWait(10);
        return out;
    }
}

class TestServerAddress : public QObject {
    Q_OBJECT

private slots:
    void readsWhatPeopleType_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("host");
        QTest::addColumn<int>("port");

        QTest::newRow("name")             << "chat.example.org"         << "chat.example.org" << 0;
        QTest::newRow("name and port")    << "chat.example.org:1676"    << "chat.example.org" << 1676;
        QTest::newRow("spaces around")    << "  chat.example.org  "     << "chat.example.org" << 0;
        QTest::newRow("upper case")       << "Chat.Example.ORG"         << "chat.example.org" << 0;
        QTest::newRow("trailing dot")     << "chat.example.org."        << "chat.example.org" << 0;
        QTest::newRow("single label")     << "localhost"                << "localhost"        << 0;
        QTest::newRow("underscore")       << "my_host.lan:9000"         << "my_host.lan"      << 9000;
        QTest::newRow("ipv4")             << "203.0.113.5"              << "203.0.113.5"      << 0;
        QTest::newRow("ipv4 and port")    << "203.0.113.5:1644"         << "203.0.113.5"      << 1644;
        QTest::newRow("ipv6")             << "::1"                      << "::1"              << 0;
        QTest::newRow("ipv6 bracketed")   << "[::1]"                    << "::1"              << 0;
        QTest::newRow("ipv6 and port")    << "[2001:db8::1]:1700"       << "2001:db8::1"      << 1700;
        QTest::newRow("other script")     << "bücher.example"           << "xn--bcher-kva.example" << 0;
        QTest::newRow("highest port")     << "a.example:65535"          << "a.example"        << 65535;
    }

    void readsWhatPeopleType() {
        QFETCH(QString, text);
        QFETCH(QString, host);
        QFETCH(int, port);

        const auto address = ServerAddress::parse(text);
        QVERIFY2(address, qPrintable(text));
        QCOMPARE(address->host, host);
        QCOMPARE(int(address->port), port);
    }

    void refusesWhatIsNoAddress_data() {
        QTest::addColumn<QString>("text");

        QTest::newRow("empty")            << "";
        QTest::newRow("spaces")           << "   ";
        QTest::newRow("space inside")     << "chat example.org";
        QTest::newRow("scheme")           << "https://chat.example.org";
        QTest::newRow("path")             << "chat.example.org/x";
        QTest::newRow("user")             << "me@chat.example.org";
        QTest::newRow("port 0")           << "chat.example.org:0";
        QTest::newRow("port too high")    << "chat.example.org:65536";
        QTest::newRow("port not digits")  << "chat.example.org:16a4";
        QTest::newRow("port signed")      << "chat.example.org:+1644";
        QTest::newRow("empty port")       << "chat.example.org:";
        QTest::newRow("no host")          << ":1644";
        QTest::newRow("number alone")     << "1644";
        QTest::newRow("short ipv4")       << "127.1";
        QTest::newRow("bad ipv4")         << "1.2.3.999";
        QTest::newRow("hyphen first")     << "-chat.example.org";
        QTest::newRow("empty label")      << "chat..example.org";
        QTest::newRow("long label")       << QString(64, QLatin1Char('a')) + ".example";
        QTest::newRow("long name")        << QString(ServerAddress::kMaxChars + 1, QLatin1Char('a'));
        QTest::newRow("ipv6 and port")    << "::1:1644:zz";
        QTest::newRow("bracket unclosed") << "[::1:1644";
        QTest::newRow("bracketed name")   << "[chat.example.org]:1644";
        QTest::newRow("after bracket")    << "[::1]1644";
        QTest::newRow("control char")     << QStringLiteral("chat") + QChar(0x07) + QStringLiteral(".example.org");
        QTest::newRow("bidi override")    << QStringLiteral("chat") + QChar(0x202e) + QStringLiteral(".example.org");
    }

    void refusesWhatIsNoAddress() {
        QFETCH(QString, text);
        QVERIFY2(!ServerAddress::parse(text), qPrintable(text));
    }

    void writesTheAddressBackAsTyped() {
        QCOMPARE((ServerAddress{ "chat.example.org", 0 }.text()), QStringLiteral("chat.example.org"));
        QCOMPARE((ServerAddress{ "chat.example.org", 1676 }.text()), QStringLiteral("chat.example.org:1676"));
        QCOMPARE((ServerAddress{ "2001:db8::1", 1700 }.text()), QStringLiteral("[2001:db8::1]:1700"));
        QCOMPARE((ServerAddress{ "::1", 0 }.text()), QStringLiteral("::1"));

        // Read back to the same thing.
        for (const QString& t : { QStringLiteral("a.example:5"), QStringLiteral("[::1]:9"), QStringLiteral("10.0.0.1") })
            QCOMPARE(ServerAddress::parse(t)->text(), t);
    }

    void asksForTheNameTypedOnly() {
        QCOMPARE(serviceRecordName("chat.syntagma.site"), QStringLiteral("_synapsys._tcp.chat.syntagma.site"));
    }

    void ordersRecordsByPriorityThenWeight() {
        const QList<ServiceRecord> records{
            { "backup.example",  1644, 20, 0 },
            { "a.example",       1644, 10, 60 },
            { "b.example",       1700, 10, 40 },
        };

        // Draws at the bottom pick the first weighed; at the top, the last.
        const auto low = orderServiceRecords(records, [](quint32) { return 0u; });
        QCOMPARE(low.endpoints, (QList<Endpoint>{ { "a.example", 1644 }, { "b.example", 1700 }, { "backup.example", 1644 } }));

        const auto high = orderServiceRecords(records, [](quint32 bound) { return bound - 1; });
        QCOMPARE(high.endpoints, (QList<Endpoint>{ { "b.example", 1700 }, { "a.example", 1644 }, { "backup.example", 1644 } }));
        QVERIFY(!high.declined);
    }

    void weighsAsTheDomainAsked() {
        const QList<ServiceRecord> records{ { "a.example", 1, 0, 90 }, { "b.example", 2, 0, 10 } };

        int aFirst = 0;
        for (int i = 0; i < 2000; ++i)
            if (orderServiceRecords(records).endpoints.first().host == QLatin1String("a.example")) ++aFirst;

        // About 90 in 100: well clear of an even split either way.
        QVERIFY2(aFirst > 1600 && aFirst < 1950, qPrintable(QString::number(aFirst)));
    }

    void leavesOutWhatCannotBeConnectedTo() {
        const QList<ServiceRecord> records{
            { "zero.example",      0,    0, 0 },
            { "bad name!",         1644, 0, 0 },
            { "chat.example.org.", 1644, 5, 0 },
            { "chat.example.org",  1644, 6, 0 },
        };

        const auto answer = orderServiceRecords(records);
        QCOMPARE(answer.endpoints, (QList<Endpoint>{ { "chat.example.org", 1644 } }));
        QVERIFY(!answer.declined);
    }

    void aDotSaysThereIsNoService() {
        const auto answer = orderServiceRecords({ { ".", 0, 0, 0 } });
        QVERIFY(answer.endpoints.isEmpty());
        QVERIFY(answer.declined);

        // Nothing usable and no dot: no records at all, which falls back.
        QVERIFY(!orderServiceRecords({ { "x.example", 0, 0, 0 } }).declined);
    }

    void readsOnlySoManyRecords() {
        QList<ServiceRecord> records;
        for (int i = 0; i < 500; ++i)
            records.append({ QStringLiteral("h%1.example").arg(i), 1644, quint16(i % 3), 1 });

        QCOMPARE(orderServiceRecords(records).endpoints.size(), kMaxEndpoints);
    }

    void aPortGivenIsUsedAsItIs() {
        TableResolver resolver;
        const auto endpoints = resolveNow(resolver, "chat.example.org", 1676);
        QVERIFY(endpoints);
        QCOMPARE(*endpoints, (QList<Endpoint>{ { "chat.example.org", 1676 } }));
        QVERIFY(resolver.asked.isEmpty());
    }

    void anIpAddressGoesToTheDefaultPort() {
        TableResolver resolver;
        const auto endpoints = resolveNow(resolver, "203.0.113.5", 0);
        QVERIFY(endpoints);
        QCOMPARE(*endpoints, (QList<Endpoint>{ { "203.0.113.5", ServerAddress::kDefaultPort } }));
        QVERIFY(resolver.asked.isEmpty());
    }

    void aNameFollowsItsServiceRecord() {
        TableResolver resolver;
        resolver.table.insert("_synapsys._tcp.chat.example.org", { { "host.example.org", 1676, 0, 0 } });

        const auto endpoints = resolveNow(resolver, "chat.example.org", 0);
        QVERIFY(endpoints);
        QCOMPARE(*endpoints, (QList<Endpoint>{ { "host.example.org", 1676 } }));
        QCOMPARE(resolver.asked, QStringList{ "_synapsys._tcp.chat.example.org" });
    }

    void aNameWithoutOneGoesToTheDefaultPort() {
        TableResolver resolver;
        const auto endpoints = resolveNow(resolver, "chat.example.org", 0);
        QVERIFY(endpoints);
        QCOMPARE(*endpoints, (QList<Endpoint>{ { "chat.example.org", ServerAddress::kDefaultPort } }));
    }

    void aDomainWithNoServiceGivesNothing() {
        TableResolver resolver;
        resolver.table.insert("_synapsys._tcp.chat.example.org", { { ".", 0, 0, 0 } });

        const auto endpoints = resolveNow(resolver, "chat.example.org", 0);
        QVERIFY(endpoints);
        QVERIFY(endpoints->isEmpty());
    }

    void aSilentResolverIsGivenUpOn() {
        TableResolver resolver;
        resolver.silent = true;

        const auto endpoints = resolveNow(resolver, "chat.example.org", 0, EndpointResolver::kLookupTimeoutMs + 2000);
        QVERIFY(endpoints);
        QCOMPARE(*endpoints, (QList<Endpoint>{ { "chat.example.org", ServerAddress::kDefaultPort } }));
    }

    void aNewResolutionDropsTheOldOne() {
        TableResolver resolver;
        resolver.table.insert("_synapsys._tcp.old.example", { { "old-host.example", 1, 0, 0 } });

        int oldCalls = 0;
        resolver.resolve("old.example", 0, [&oldCalls](const QList<Endpoint>&) { ++oldCalls; });

        const auto endpoints = resolveNow(resolver, "new.example", 0);
        QVERIFY(endpoints);
        QCOMPARE(*endpoints, (QList<Endpoint>{ { "new.example", ServerAddress::kDefaultPort } }));

        QTest::qWait(50);
        QCOMPARE(oldCalls, 0);

        // Nor does a cancelled one answer.
        resolver.resolve("old.example", 0, [&oldCalls](const QList<Endpoint>&) { ++oldCalls; });
        resolver.cancel();
        QTest::qWait(50);
        QCOMPARE(oldCalls, 0);
    }
};

QTEST_MAIN(TestServerAddress)
#include "tst_serveraddress.moc"
