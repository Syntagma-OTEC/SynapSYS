/**
 * @file tst_cards.cpp
 * @brief Polls and forms: the shapes, votes and answers Card.h lets through.
 *
 * Card.h is what the server checks every card, vote and answer against, and
 * what the client builds them with. A vote or an answer that slips through
 * here is one the server keeps, so each rule is asserted on its own.
 */

#include <QtTest>
#include "src/model/Card.h"
#include "src/content/CardText.h"

using namespace synapsys::model::cards;

class TestCards : public QObject {
    Q_OBJECT

private slots:
    void aPollHasTwoToTenOptionsAndSaysHowItIsAnswered() {
        bool ok = false;

        PollSpec::fromJson({ {"options", 2}, {"multiple", false}, {"showVoters", true} }, &ok);
        QVERIFY(ok);

        PollSpec::fromJson({ {"options", kMaxPollOptions}, {"multiple", true}, {"showVoters", false} }, &ok);
        QVERIFY(ok);

        for (const QJsonObject& wrong : { QJsonObject{ {"options", 1}, {"multiple", false}, {"showVoters", false} },
                                          QJsonObject{ {"options", kMaxPollOptions + 1}, {"multiple", false}, {"showVoters", false} },
                                          QJsonObject{ {"options", 2.5}, {"multiple", false}, {"showVoters", false} },
                                          QJsonObject{ {"options", "3"}, {"multiple", false}, {"showVoters", false} },
                                          QJsonObject{ {"options", 3}, {"multiple", "no"}, {"showVoters", false} },
                                          QJsonObject{ {"options", 3} } }) {
            PollSpec::fromJson(wrong, &ok);
            QVERIFY2(!ok, qPrintable(QJsonDocument(wrong).toJson(QJsonDocument::Compact)));
        }
    }

    void aVotePicksOptionsThatExistOnceEach() {
        bool ok = false;
        const PollSpec one{ 3, false, false };
        const PollSpec several{ 3, true, false };

        QCOMPARE(checkVote(one, { 2 }, &ok), (QVector<int>{ 2 }));
        QVERIFY(ok);
        QCOMPARE(checkVote(one, {}, &ok), QVector<int>{});
        QVERIFY2(ok, "taking a vote back is a vote of nothing");
        QCOMPARE(checkVote(several, { 2, 0 }, &ok), (QVector<int>{ 0, 2 }));
        QVERIFY(ok);

        for (const QJsonArray& wrong : { QJsonArray{ 0, 1 }, QJsonArray{ 3 }, QJsonArray{ -1 }, QJsonArray{ "1" }, QJsonArray{ 1.5 } }) {
            checkVote(one, wrong, &ok);
            QVERIFY(!ok);
        }

        checkVote(several, { 1, 1 }, &ok);
        QVERIFY2(!ok, "an option was counted twice");
        checkVote(several, { 0, 1, 2, 0 }, &ok);
        QVERIFY(!ok);
    }

    void aFormHasOneToTwentyQuestionsOfKnownKinds() {
        bool ok = false;
        const QJsonObject choice{ {"type", "one"}, {"required", true}, {"choices", 3} };
        const FormSpec spec = FormSpec::fromJson({ {"questions", QJsonArray{ choice, QJsonObject{ {"type", "date"}, {"required", false} } }} }, &ok);
        QVERIFY(ok);
        QCOMPARE(spec.questions.size(), 2);
        QCOMPARE(spec.questions[0].choices, 3);
        QCOMPARE(spec.questions[1].choices, 0);

        QJsonArray tooMany;
        for (int i = 0; i <= kMaxFormQuestions; ++i) tooMany.append(QJsonObject{ {"type", "short"}, {"required", false} });
        for (const QJsonArray& wrong : { QJsonArray{}, tooMany,
                                         QJsonArray{ QJsonObject{ {"type", "one"}, {"required", true}, {"choices", 1} } },
                                         QJsonArray{ QJsonObject{ {"type", "several"}, {"required", true}, {"choices", kMaxChoices + 1} } },
                                         QJsonArray{ QJsonObject{ {"type", "colour"}, {"required", true} } },
                                         QJsonArray{ QJsonObject{ {"type", "short"} } },
                                         QJsonArray{ QStringLiteral("short") } }) {
            FormSpec::fromJson({ {"questions", wrong} }, &ok);
            QVERIFY(!ok);
        }
    }

    void answersAreCheckedQuestionByQuestion() {
        bool ok = false;
        const FormSpec spec = FormSpec::fromJson({ {"questions", QJsonArray{
            QJsonObject{ {"type", "short"}, {"required", true} },
            QJsonObject{ {"type", "several"}, {"required", false}, {"choices", 3} },
            QJsonObject{ {"type", "number"}, {"required", false} },
            QJsonObject{ {"type", "date"}, {"required", false} },
            QJsonObject{ {"type", "scale"}, {"required", false} },
        } } }, &ok);
        QVERIFY(ok);

        const QJsonObject name{ {"q", 0}, {"text", QStringLiteral("\U0001F600\U0001F600Bea")} };
        QString why;
        QVERIFY(checkResponse(spec, { name }, &why));
        QVERIFY(checkResponse(spec, { name, QJsonObject{ {"q", 1}, {"picks", QJsonArray{ 0, 2 }} }, QJsonObject{ {"q", 2}, {"number", -4.25} },
                                      QJsonObject{ {"q", 3}, {"date", "2026-02-28"} }, QJsonObject{ {"q", 4}, {"scale", 5} } }, &why));

        QVERIFY(!checkResponse(spec, {}, &why));
        QCOMPARE(why, QStringLiteral("ANSWER_REQUIRED"));

        const QVector<QJsonObject> wrong{
            QJsonObject{ {"q", 0}, {"text", "x"} },                              // shorter than any sealed text
            QJsonObject{ {"q", 1}, {"picks", QJsonArray{}} },
            QJsonObject{ {"q", 1}, {"picks", QJsonArray{ 1, 1 }} },
            QJsonObject{ {"q", 1}, {"picks", QJsonArray{ 3 }} },
            QJsonObject{ {"q", 2}, {"number", 1e13} },
            QJsonObject{ {"q", 2}, {"number", "4"} },
            QJsonObject{ {"q", 3}, {"date", "2026-02-30"} },
            QJsonObject{ {"q", 3}, {"date", "26-02-28"} },
            QJsonObject{ {"q", 3}, {"date", "1800-01-01"} },
            QJsonObject{ {"q", 4}, {"scale", 0} },
            QJsonObject{ {"q", 4}, {"scale", 2.5} },
            QJsonObject{ {"q", 4}, {"scale", 3}, {"extra", true} },
            QJsonObject{ {"q", 5}, {"scale", 3} },
            QJsonObject{ {"q", -1}, {"scale", 3} },
        };
        for (const QJsonObject& w : wrong) {
            QVERIFY2(!checkResponse(spec, { name, w }, &why), qPrintable(QJsonDocument(w).toJson(QJsonDocument::Compact)));
        }

        // Twice the same question, or too long an answer.
        QVERIFY(!checkResponse(spec, { name, name }, &why));
        QVERIFY(!checkResponse(spec, { QJsonObject{ {"q", 0}, {"text", QString(kMaxShortAnswerChars + 40, 'x')} } }, &why));
        QCOMPARE(why, QStringLiteral("ANSWER_TOO_LONG"));
    }

    void aCardIsClosedByHandOrByItsTime() {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        QVERIFY(!isClosed({}, now));
        QVERIFY(isClosed({ {"closed", true} }, now));
        QVERIFY(isClosed({ {"closesAt", now.addSecs(-1).toString(Qt::ISODateWithMs)} }, now));
        QVERIFY(!isClosed({ {"closesAt", now.addSecs(60).toString(Qt::ISODateWithMs)} }, now));

        QVERIFY(closingChoices().contains(0));
        QVERIFY(!closingChoices().contains(5));
    }

    void whatTheAuthorSealedIsOneCleanLineWhereShown() {
        // Bidi controls, zero-width characters and line breaks, sealed where the server cannot clean them.
        const QString evil = QStringLiteral("A\u202EB\u200BC\nD");
        const QJsonObject poll{ {"question", evil}, {"options", QJsonArray{ evil, "plain" }} };

        const PollText p = synapsys::utils::cards::pollTextOf(poll);
        for (const QString& text : { p.question, p.options.at(0) }) {
            QVERIFY(!text.contains(QChar(0x202E)));
            QVERIFY(!text.contains(QChar(0x200B)));
            QVERIFY(!text.contains(QLatin1Char('\n')));
        }
        QCOMPARE(p.options.at(1), QStringLiteral("plain"));

        const QJsonObject form{ {"title", evil}, {"description", QStringLiteral("one\ntwo\u202E")},
                                {"questions", QJsonArray{ QJsonObject{ {"label", evil}, {"choices", QJsonArray{ evil }} } }} };
        const FormText f = synapsys::utils::cards::formTextOf(form);
        QVERIFY(!f.title.contains(QChar(0x202E)));
        QVERIFY(!f.questions.at(0).label.contains(QLatin1Char('\n')));
        QVERIFY(!f.questions.at(0).choices.at(0).contains(QChar(0x202E)));

        // A description keeps its own line breaks, nothing else.
        QVERIFY(f.description.contains(QLatin1Char('\n')));
        QVERIFY(!f.description.contains(QChar(0x202E)));
    }
};

QTEST_GUILESS_MAIN(TestCards)
#include "tst_cards.moc"
