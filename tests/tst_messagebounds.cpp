/**
 * @file tst_messagebounds.cpp
 * @brief A message as the client reads it from the server: lists in it are read only so far.
 *
 * The server is not trusted to keep its lists short. A frame may hold
 * hundreds of thousands of ids, and reading each against all before it
 * would hang every login that loads the message.
 */

#include <QtTest>
#include "src/model/Message.h"

using synapsys::model::Message;

class TestMessageBounds : public QObject {
    Q_OBJECT

private slots:
    void listsAreReadOnlySoFarAndEachIdOnce() {
        // More roles mentioned than any server has, and each one twice.
        QJsonArray roles;
        for (int i = 1; i <= 5000; ++i) {
            roles.append(QString::number(i));
            roles.append(QString::number(i));
        }

        // More kinds of reaction than are read, the first with more people than are read, each twice.
        QJsonArray users;
        for (int i = 1; i <= 30000; ++i) {
            users.append(QString::number(i));
            users.append(QString::number(i));
        }
        QJsonArray reactions;
        reactions.append(QJsonObject{ {"key", "thumbs"}, {"users", users} });
        for (int i = 0; i < 500; ++i) reactions.append(QJsonObject{ {"key", QStringLiteral("k%1").arg(i)}, {"users", QJsonArray{ "7", "7", "0" }} });

        QElapsedTimer clock;
        clock.start();
        const Message m = Message::fromJsonObject(QJsonObject{ {"id", "1"}, {"userId", "2"}, {"content", "x"},
                                                               {"mentionRoles", roles}, {"reactions", reactions} });
        QVERIFY2(clock.elapsed() < 2000, "reading one message took seconds");

        QCOMPARE(m.mentionRoles().size(), Message::kMaxReadMentionRoles);
        QCOMPARE(m.mentionRoles().first(), 1ull);
        QCOMPARE(m.mentionRoles().at(1), 2ull);
        QCOMPARE(m.reactions().size(), Message::kMaxReadReactionKinds);
        QCOMPARE(m.reactions().first().users.size(), Message::kMaxReadReactors);
        QCOMPARE(m.reactions().at(1).users, (QVector<quint64>{ 7 }));
    }

    void namesAreShownAsOneLineAndCapped() {
        // A server's own words for who wrote, and which command: no line breaks, no bidi marks, no length.
        const QString messy = QStringLiteral("ali\nce\u202Eevil") + QString(500, QLatin1Char('x'));
        const Message m = Message::fromJsonObject(QJsonObject{
            {"id", "1"}, {"userId", QString::number(Message::kReflexAuthorId)}, {"username", messy}, {"content", "x"},
            {"reflex", QJsonObject{ {"id", "5"}, {"name", messy} }},
            {"invocation", QJsonObject{ {"userId", "9"}, {"kind", "command"}, {"name", messy} }} });

        for (const QString& name : { m.username(), m.personaName(), m.invocationName() }) {
            QVERIFY(!name.contains(QLatin1Char('\n')));
            QVERIFY(!name.contains(QChar(0x202E)));
            QVERIFY(name.size() <= 100);
            QVERIFY(name.startsWith(QLatin1String("ali ce")) || name.startsWith(QLatin1String("alice")));
        }

        Message own;
        own.setReflex(QStringLiteral("5"), messy, QString());
        QVERIFY(own.personaName().size() <= 100);
    }

    void aReflexCardKeepsItsState() {
        // How a reflex's post with buttons was decided comes with it, and is kept.
        const QJsonObject decided{ {"decided", QJsonObject{ {"by", "5"} }} };
        const Message m = Message::fromJsonObject(QJsonObject{ {"id", "1"}, {"userId", "3"}, {"content", "x"},
                                                               {"kind", "rcard"}, {"card", decided} });
        QCOMPARE(m.card(), decided);
    }
};

QTEST_GUILESS_MAIN(TestMessageBounds)
#include "tst_messagebounds.moc"
