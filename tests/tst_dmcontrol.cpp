#include <QtTest>

#include "src/utils/DmControl.h"
#include "src/utils/DmEnvelope.h"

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

    void aPinNamesItsMessage() {
        namespace C = synapsys::utils::DmControl;
        const QString pin = C::encodePin(QStringLiteral("abc123"), true);
        const QString unpin = C::encodePin(QStringLiteral("abc123"), false);

        QCOMPARE(C::parse(pin), C::Kind::Pin);
        QCOMPARE(C::parse(unpin), C::Kind::Unpin);
        QCOMPARE(C::pinTarget(pin), QStringLiteral("abc123"));
        QCOMPARE(C::pinTarget(unpin), QStringLiteral("abc123"));

        // Without an id, not a pin at all.
        QCOMPARE(C::parse(C::pinPrefix()), C::Kind::None);
        QVERIFY(C::pinTarget(QStringLiteral("pin:abc123")).isEmpty());
        // Typed, it is text.
        QCOMPARE(C::parse(C::stripTyped(pin)), C::Kind::None);
    }

    void aReactionNamesItsMessageAndWhatWith() {
        namespace C = synapsys::utils::DmControl;
        const QString on = C::encodeReaction(QStringLiteral("abc123"), QStringLiteral("👍🏽"), true);
        const QString off = C::encodeReaction(QStringLiteral("abc123"), QStringLiteral("c:42"), false);

        QCOMPARE(C::parse(on), C::Kind::React);
        QCOMPARE(C::parse(off), C::Kind::Unreact);

        QString id, key;
        bool added = false;
        QVERIFY(C::parseReaction(on, id, key, added));
        QCOMPARE(id, QStringLiteral("abc123"));
        QCOMPARE(key, QStringLiteral("👍🏽"));
        QVERIFY(added);

        QVERIFY(C::parseReaction(off, id, key, added));
        QCOMPARE(key, QStringLiteral("c:42"));
        QVERIFY(!added);

        // Without a message or without an emoji, not a reaction.
        QVERIFY(!C::parseReaction(C::reactPrefix() + QStringLiteral("\n👍"), id, key, added));
        QVERIFY(!C::parseReaction(C::reactPrefix() + QStringLiteral("abc\n"), id, key, added));
        QCOMPARE(C::parse(C::stripTyped(on)), C::Kind::None);
    }

    void aCallSignalCarriesItsFieldsAndNothingTooLarge() {
        const QJsonObject ring{ {"t", "ring"}, {"id", "0123456789abcdef0123456789abcdef"},
                                {"key", QString::fromLatin1(QByteArray(32, 'k').toBase64())}, {"video", true}, {"at", "1793290000000"} };
        const QString text = DmControl::encodeCall(ring);
        QVERIFY(DmControl::isMarker(text));
        QCOMPARE(DmControl::parse(text), Kind::Call);
        QJsonObject back;
        QVERIFY(DmControl::parseCall(text, back));
        QCOMPARE(back, ring);

        // Not an object, or larger than any ring: not a call signal at all.
        QVERIFY(!DmControl::parseCall(DmControl::callPrefix() + QStringLiteral("[1,2]"), back));
        QCOMPARE(DmControl::parse(DmControl::callPrefix() + QStringLiteral("not json")), Kind::None);
        const QString huge = DmControl::encodeCall(QJsonObject{ {"t", QString(DmControl::kMaxCallSignal, QLatin1Char('x'))} });
        QVERIFY(!DmControl::parseCall(huge, back));

        // Typed, it is only text.
        QCOMPARE(DmControl::parse(DmControl::stripTyped(text)), Kind::None);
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

    // --- The envelope every message is sealed in ---

    void anEnvelopeCarriesTheKeepBitTheIdAndTheBody() {
        namespace Env = synapsys::utils::DmEnvelope;
        const QString id = Env::newId();
        QVERIFY(Env::isId(id));
        QVERIFY(Env::newId() != id);

        for (bool keep : { true, false }) {
            const auto opened = Env::open(Env::seal(keep, id, QStringLiteral("hello")));
            QVERIFY(opened.has_value());
            QCOMPARE(opened->keep, keep);
            QCOMPARE(opened->id, id);
            QCOMPARE(opened->body, QStringLiteral("hello"));
        }

        // A marker inside it stays a marker, and an empty body is a body.
        const QString marker = synapsys::utils::DmControl::encode(synapsys::utils::DmControl::Kind::SetOff);
        QCOMPARE(Env::open(Env::seal(false, id, marker))->body, marker);
        QCOMPARE(Env::open(Env::seal(true, id, QString()))->body, QString());

        // Text that looks like an envelope is only text inside one.
        const QString nested = Env::seal(true, Env::newId(), QStringLiteral("x"));
        QCOMPARE(Env::open(Env::seal(false, id, nested))->body, nested);
    }

    void anythingElseIsNotAnEnvelope() {
        namespace Env = synapsys::utils::DmEnvelope;
        const QString id = Env::newId();
        const QString good = Env::seal(true, id, QStringLiteral("text"));

        QVERIFY(!Env::open(QStringLiteral("text")).has_value());                     // no envelope
        QVERIFY(!Env::open(QString()).has_value());
        QVERIFY(!Env::open(good.left(Env::kHeaderLength - 1)).has_value());           // cut short

        QString wrongVersion = good; wrongVersion[1] = u'1';
        QVERIFY(!Env::open(wrongVersion).has_value());
        QString wrongBit = good; wrongBit[2] = u'2';
        QVERIFY(!Env::open(wrongBit).has_value());
        QString upperId = good; upperId.replace(3, Env::kIdLength, id.toUpper());
        QVERIFY(id == id.toUpper() || !Env::open(upperId).has_value());
        QString notHex = good; notHex[5] = u'g';
        QVERIFY(!Env::open(notHex).has_value());

        QVERIFY(!Env::isId(QStringLiteral("1727780400000")));                          // a timestamp
    }
};

QTEST_APPLESS_MAIN(TestDmControl)
#include "tst_dmcontrol.moc"
