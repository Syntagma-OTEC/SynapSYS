/**
 * @file tst_place.cpp
 * @brief Place, where the session says the user is, and the channel type table.
 * @author SashexSRB
 */
#include <QtTest>
#include <QSignalSpy>

#include "src/controllers/hub/HubWire.h"
#include "src/model/ChannelTypeInfo.h"
#include "src/model/Place.h"
#include "src/session/ClientSession.h"

using namespace synapsys;
using model::Place;
using model::PlaceKind;

class TestPlace : public QObject {
    Q_OBJECT

    const QString kHub = QStringLiteral("aa/bb");

    static QList<Place> said(const QSignalSpy& spy) {
        QList<Place> out;
        for (const QList<QVariant>& args : spy) out << args.at(0).value<Place>();
        return out;
    }

private slots:
    void initTestCase() {
        qRegisterMetaType<Place>();
    }

    void validity() {
        QVERIFY(!Place().isValid());
        QVERIFY(!Place::channel(0).isValid());
        QVERIFY(Place::channel(7).isValid());
        QVERIFY(Place::dm(QStringLiteral("7")).isValid());
        QVERIFY(Place::notebook(QStringLiteral("n1")).isValid());
        QVERIFY(Place::hubChannel(kHub, QStringLiteral("c1")).isValid());
        QVERIFY(!Place::hubChannel(QString(), QStringLiteral("c1")).isValid());
        QVERIFY(!(Place{ PlaceKind::Channel, QStringLiteral("7"), kHub }).isValid());
    }

    // The same channel id under two hubs is two places, and hashes apart.
    void equalityAndHash() {
        const Place a = Place::hubChannel(QStringLiteral("h1/x"), QStringLiteral("c"));
        const Place b = Place::hubChannel(QStringLiteral("h2/x"), QStringLiteral("c"));
        QVERIFY(a != b);
        QVERIFY(a == Place::hubChannel(QStringLiteral("h1/x"), QStringLiteral("c")));
        QVERIFY(Place::channel(7) != Place::dm(QStringLiteral("7")));
        QSet<Place> set{ a, b, Place::channel(7), Place::dm(QStringLiteral("7")) };
        QCOMPARE(set.size(), 4);
    }

    void confidentiality() {
        QCOMPARE(model::confidentiality(PlaceKind::Channel), model::Confidentiality::ServerReadable);
        QCOMPARE(model::confidentiality(PlaceKind::HubChannel), model::Confidentiality::ServerReadable);
        QCOMPARE(model::confidentiality(PlaceKind::Dm), model::Confidentiality::EndToEnd);
        QCOMPARE(model::confidentiality(PlaceKind::Notebook), model::Confidentiality::DeviceOnly);
    }

    // Each setter says the new place once, after everything it touches is set.
    void theSessionSaysEachChangeOnce() {
        session::ClientSession s;
        QSignalSpy spy(&s, &session::ClientSession::placeChanged);

        s.setCurrentChannelId(7);
        QCOMPARE(said(spy), QList<Place>{ Place::channel(7) });

        s.setCurrentNotebookId(QStringLiteral("n1"));
        s.setCurrentChannelId(8);   // a channel opened closes the notebook: one change, to the channel
        QCOMPARE(said(spy), (QList<Place>{ Place::channel(7), Place::notebook(QStringLiteral("n1")), Place::channel(8) }));

        spy.clear();
        s.setCurrentHubChannel(kHub, QStringLiteral("c1"));
        QCOMPARE(said(spy), QList<Place>{ Place::hubChannel(kHub, QStringLiteral("c1")) });
        QCOMPARE(s.currentPlace(), Place::hubChannel(kHub, QStringLiteral("c1")));

        spy.clear();
        s.setCurrentDmPeerId(QStringLiteral("9"));   // a conversation of this server closes the hub channel
        QCOMPARE(said(spy), QList<Place>{ Place::dm(QStringLiteral("9")) });

        spy.clear();
        s.setCurrentDmPeerId(QStringLiteral("9"));   // no change, nothing said
        QVERIFY(spy.isEmpty());
    }

    // My calendar and a notebook lie over what is open; closing them shows it again.
    void calendarAndNotebookLieOver() {
        session::ClientSession s;
        s.setCurrentChannelId(7);
        s.setMyCalendarOpen(true);
        QVERIFY(!s.currentPlace().isValid());
        s.setMyCalendarOpen(false);
        QCOMPARE(s.currentPlace(), Place::channel(7));

        s.setCurrentNotebookId(QStringLiteral("n1"));
        QCOMPARE(s.currentPlace(), Place::notebook(QStringLiteral("n1")));
        s.setCurrentNotebookId(QString());
        QCOMPARE(s.currentPlace(), Place::channel(7));
    }

    // Every type has its row, in order, and the template bits follow the item kind.
    void theTypeTable() {
        for (const model::ChannelType t : model::allChannelTypes()) {
            QCOMPARE(model::channelTypeInfo(t).type, t);
            QVERIFY(!model::channelTypeName(t).isEmpty());
            QVERIFY(!model::channelTypeDescription(t).isEmpty());
        }
        QCOMPARE(model::channelTypeInfo(model::ChannelType::Forum).templateItems, model::TemplateItems::Threads);
        QCOMPARE(model::channelTypeInfo(model::ChannelType::Docs).templateItems, model::TemplateItems::Messages);
        QCOMPARE(model::channelTypeInfo(model::ChannelType::Calendar).templateItems, model::TemplateItems::Events);
        QCOMPARE(model::channelTypeInfo(model::ChannelType::Voice).templateItems, model::TemplateItems::None);
    }

    // A hub channel's word maps to its type and back; no other type comes from a hub.
    void hubWords() {
        using controller::hubwire::kindOf;
        using controller::hubwire::kindWord;
        for (const char* word : { "text", "announcement", "voice", "streaming" })
            QCOMPARE(kindWord(*kindOf(QLatin1String(word))), QLatin1String(word));
        QCOMPARE(kindOf(QStringLiteral("announcement")), std::optional<model::ChannelType>(model::ChannelType::Announcements));
        QVERIFY(!kindOf(QStringLiteral("forum")));
        QVERIFY(!kindOf(QStringLiteral("announcements")));
    }
};

QTEST_GUILESS_MAIN(TestPlace)
#include "tst_place.moc"
