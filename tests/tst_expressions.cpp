#include <QtTest>

#include "src/model/Expressions.h"
#include "src/model/Message.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>

namespace ex = synapsys::model::expressions;
using synapsys::model::Message;

class TestExpressions : public QObject {
    Q_OBJECT
private slots:
    void everyEmojiThePickerOffersCanBeAReaction() {
        QFile file(QStringLiteral(SYNAPSYS_CLIENT_SOURCE_DIR "/assets/emojis.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));

        const QJsonArray all = QJsonDocument::fromJson(file.readAll()).array();
        QVERIFY(all.size() > 1000);

        QStringList refused;
        for (const QJsonValue& v : all) {
            const QString glyph = v.toObject().value("emoji").toString();
            if (!glyph.isEmpty() && !ex::isEmojiReaction(glyph)) refused << glyph;
        }

        QVERIFY2(refused.isEmpty(), qPrintable(refused.mid(0, 20).join(' ')));
    }

    void onlyEmojiAreReactions() {
        for (const QString& yes : { QStringLiteral("👍"), QStringLiteral("👍🏽"), QStringLiteral("1️⃣"), QStringLiteral("🇩🇪"),
                                    QStringLiteral("👨‍👩‍👧"), QStringLiteral("❤️"), QStringLiteral("c:123") })
            QVERIFY2(ex::isReactionKey(yes), qPrintable(yes));

        for (const QString& no : { QString(), QStringLiteral("a"), QStringLiteral("lol"), QStringLiteral(" "), QStringLiteral("1"),
                                   QStringLiteral("#"), QStringLiteral("<b>"), QStringLiteral("👍 a"), QStringLiteral("👍\n"),
                                   QStringLiteral("c:"), QStringLiteral("c:0"), QStringLiteral("c:01"), QStringLiteral("c:abc"),
                                   QStringLiteral("‍"), QString(17, QChar(0x2600)) })
            QVERIFY2(!ex::isReactionKey(no), qPrintable(no));

        QCOMPARE(ex::customReactionId(QStringLiteral("c:42")), quint64(42));
        QCOMPARE(ex::customReactionId(QStringLiteral("👍")), quint64(0));
    }

    void namesAndTokens() {
        QVERIFY(ex::isValidName(QStringLiteral("party_parrot")));
        QVERIFY(!ex::isValidName(QStringLiteral("a")));
        QVERIFY(!ex::isValidName(QStringLiteral("no spaces")));
        QVERIFY(!ex::isValidName(QString(33, QLatin1Char('x'))));

        const QString emoji = ex::emojiToken(12, QStringLiteral("wave"));
        QCOMPARE(emoji, QStringLiteral("<emoji:12:wave>"));
        QVERIFY(ex::emojiTokenPattern().match(QStringLiteral("hi ") + emoji).hasMatch());
        QVERIFY(ex::stickerTokenPattern().match(ex::stickerToken(5, QStringLiteral("cat"))).hasMatch());

        // A sticker is the whole of a message.
        QVERIFY(!ex::stickerTokenPattern().match(QStringLiteral("look ") + ex::stickerToken(5, QStringLiteral("cat"))).hasMatch());

        ex::Expression e{ 7, ex::Kind::Sticker, true, QStringLiteral("cat"), QString(64, QLatin1Char('a')), 3 };
        const auto back = ex::Expression::fromJson(e.toJson());
        QVERIFY(back.has_value());
        QCOMPARE(back->kind, ex::Kind::Sticker);
        QVERIFY(back->animated);
        QVERIFY(!ex::Expression::fromJson(QJsonObject{ {"id", "1"}, {"kind", "emoji"}, {"name", "x y"}, {"hash", QString(64, 'a')} }));
    }

    void reactionsTravelWithTheMessage() {
        Message m;
        QVERIFY(m.setReaction(QStringLiteral("👍"), 1, true));
        QVERIFY(m.setReaction(QStringLiteral("👍"), 2, true));
        QVERIFY(!m.setReaction(QStringLiteral("👍"), 2, true));
        QVERIFY(m.setReaction(QStringLiteral("c:9"), 1, true));

        const Message back = Message::fromJsonObject(m.toJsonObject());
        QCOMPARE(back.reactions(), m.reactions());

        QVERIFY(m.setReaction(QStringLiteral("c:9"), 1, false));
        QCOMPARE(m.reactions().size(), 1);
        QVERIFY(!m.setReaction(QStringLiteral("🎉"), 1, false));
    }
};

QTEST_GUILESS_MAIN(TestExpressions)
#include "tst_expressions.moc"
