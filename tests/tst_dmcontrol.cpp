#include <QtTest>

#include "src/utils/DmControl.h"

namespace DmControl = synapsys::utils::DmControl;
using Kind = DmControl::Kind;

/**
 * @brief The markers a conversation carries inside its own encryption.
 *
 * What they say about a message, its deletion, its edit, the conversation's
 * end, has to be read from the marker alone: the server relays these and
 * must not be able to make one up or aim one elsewhere.
 */
class TestDmControl : public QObject {
    Q_OBJECT

private slots:
    void everyPlainMarkerRoundTrips() {
        for (Kind k : { Kind::RequestOn, Kind::RequestOff, Kind::SetOn, Kind::SetOff,
                        Kind::DeclinedOn, Kind::DeclinedOff, Kind::Exported, Kind::End }) {
            const QString text = DmControl::encode(k);
            QVERIFY(DmControl::isMarker(text));
            QCOMPARE(DmControl::parse(text), k);
        }
    }

    void aDeletionNamesItsMessage() {
        const QString text = DmControl::encodeDelete(QStringLiteral("1700000000123"));
        QVERIFY(DmControl::isMarker(text));
        QCOMPARE(DmControl::parse(text), Kind::Delete);
        QCOMPARE(DmControl::deleteTarget(text), QStringLiteral("1700000000123"));
        QVERIFY(DmControl::deleteTarget(DmControl::encode(Kind::End)).isEmpty());
        QVERIFY(DmControl::deleteTarget(QStringLiteral("delete:1")).isEmpty());   // typed, not a marker
    }

    void anEditCarriesItsTargetAndText() {
        const QString text = DmControl::encodeEdit(QStringLiteral("42"), QStringLiteral("now\nwith lines"));
        QCOMPARE(DmControl::parse(text), Kind::Edit);
        QString id, body;
        QVERIFY(DmControl::parseEdit(text, id, body));
        QCOMPARE(id, QStringLiteral("42"));
        QCOMPARE(body, QStringLiteral("now\nwith lines"));

        // No text, or no id: not an edit at all.
        QVERIFY(!DmControl::parseEdit(DmControl::editPrefix() + QStringLiteral("42"), id, body));
        QVERIFY(!DmControl::parseEdit(DmControl::editPrefix() + QStringLiteral("\ntext"), id, body));
        QVERIFY(!DmControl::parseEdit(QStringLiteral("edit:42\ntext"), id, body));
    }

    void typedTextCanNeverBeAMarker() {
        const QString sneaky = QString(DmControl::kLead) + QStringLiteral("delete:1");
        QVERIFY(DmControl::isMarker(sneaky));
        const QString typed = DmControl::stripTyped(sneaky);
        QVERIFY(!DmControl::isMarker(typed));
        QCOMPARE(DmControl::parse(typed), Kind::None);
        QCOMPARE(DmControl::parse(QStringLiteral("history:set:on")), Kind::None);
    }

    void anUnknownMarkerIsNone() {
        QCOMPARE(DmControl::parse(QString(DmControl::kLead) + QStringLiteral("something:else")), Kind::None);
        QVERIFY(DmControl::isMarker(QString(DmControl::kLead) + QStringLiteral("something:else")));
    }
};

QTEST_APPLESS_MAIN(TestDmControl)
#include "tst_dmcontrol.moc"
