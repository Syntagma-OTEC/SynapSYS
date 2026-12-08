/**
 * @file tst_messagelist.cpp
 * @brief The message list keeps what it laid out, and lays a row out again whenever what it shows changes.
 *
 * The delegate keeps each message's document, and the size worked out from
 * it, between one layout of the list and the next, so a message arriving at
 * its foot costs the list next to nothing. These pin the other half: that a
 * size it keeps is the size it would work out afresh, and that what changes
 * how a row looks, its words, its reactions, the names it shows or the roles
 * this account holds, has it laid out again. Offscreen, without a server.
 */

#include <QtTest>
#include <QtWidgets>

#include "src/model/Message.h"
#include "src/model/Role.h"
#include "src/ui/chat/UiMessageDelegate.h"
#include "src/ui/chat/UiMessageModel.h"
#include "src/ui/chat/UiMessageView.h"

using synapsys::model::Message;
using synapsys::model::RoleDef;

class TestMessageList : public QObject {
    Q_OBJECT

    /** @brief A list as the application has one, with a role and this account's roles it can change. */
    struct List {
        UiMessageModel model;
        UiMessageView view;
        UiMessageDelegate* delegate = nullptr;
        QVector<quint64> held;

        List() {
            delegate = makeDelegate();
            view.setItemDelegate(delegate);
            view.setModel(&model);
            view.resize(900, 700);

            RoleDef crew;
            crew.id = 5001;
            crew.name = QStringLiteral("Crew");
            crew.position = 1;
            model.context()->setRoles({ crew });
            view.show();
            QCoreApplication::processEvents();
        }

        /** @return A delegate as the reflexes wire one: greyed where this account holds none of a button's roles. */
        UiMessageDelegate* makeDelegate() {
            auto* d = new UiMessageDelegate(&view);
            d->setReflexHeldRoles([this] { return held; });
            d->setReflexPressRule([this](const QVector<quint64>& roles) {
                for (quint64 r : roles)
                    if (held.contains(r)) return true;
                return false;
            });
            return d;
        }

        /** @return The row of a message as the list lays it out now. */
        QRect rowOf(const QString& id) {
            view.doItemsLayout();
            QCoreApplication::processEvents();
            return view.visualRect(model.index(model.rowForMessageId(id)));
        }
    };

    static Message message(const QString& id, quint64 author, const QString& content, int minutes) {
        Message m(QStringLiteral("user%1").arg(author), content, QDateTime(QDate(2026, 5, 4), QTime(12, 0)).addSecs(minutes * 60),
                  QStringLiteral("1"));
        m.setId(id);
        m.setUserId(author);
        return m;
    }

    static Message reflexPost(const QString& id, int minutes) {
        Message m = message(id, Message::kReflexAuthorId, QStringLiteral("Someone applied"), minutes);
        m.setReflex(QStringLiteral("77"), QStringLiteral("Applications"), QString());
        m.setKind(QStringLiteral("rcard"), QString());
        m.setCard(QJsonObject{ {"style", "card"}, {"title", "An application"},
                               {"fields", QJsonArray{ QJsonObject{ {"name", "Why"}, {"value", "Because <@10> said so"} } }},
                               {"buttons", QJsonArray{ QJsonObject{ {"label", "Accept"}, {"style", "primary"}, {"roles", QJsonArray{ "5001" }} } }} });
        return m;
    }

private slots:
    void initTestCase() {
        // The model keeps its picture cache under the app's data, which in a test is the test's own.
        QStandardPaths::setTestModeEnabled(true);
    }

    void aKeptSizeIsTheSizeWorkedOutAfresh_data() {
        QTest::addColumn<bool>("compact");
        QTest::newRow("cozy") << false;
        QTest::newRow("compact") << true;
    }

    void aKeptSizeIsTheSizeWorkedOutAfresh() {
        QFETCH(bool, compact);
        List l;
        l.delegate->setCompact(compact);
        l.model.context()->setUserNames({ {10, "alice"}, {20, "bob"} });
        l.model.setMessages({
            message("1", 10, QStringLiteral("hello"), 0),
            message("2", 10, QStringLiteral("and on, following the one above"), 1),
            message("3", 20, QStringLiteral("<reply:1>a reply to <@10>, with **bold** and `code` that runs on for a while so it wraps "
                                             "across more than one line of a list this wide, as people write"), 2),
            reflexPost("4", 3),
            message("5", 20, QStringLiteral("# A heading\n- one\n- two\n\n> a quote"), 30),
        });
        l.view.doItemsLayout();

        QStyleOptionViewItem option;
        option.initFrom(l.view.viewport());
        option.rect = QRect(0, 0, l.view.viewport()->width(), 0);

        // Asked twice, the second answer comes from what the first kept; a delegate that never saw
        // the rows works each one out afresh.
        UiMessageDelegate* fresh = l.makeDelegate();
        fresh->setCompact(compact);
        for (int row = 0; row < l.model.rowCount(); ++row) {
            const QModelIndex index = l.model.index(row);
            l.delegate->sizeHint(option, index);
            QCOMPARE(l.delegate->sizeHint(option, index), fresh->sizeHint(option, index));
        }
    }

    void anEditLaysItsRowOutAgain() {
        List l;
        l.model.setMessages({ message("1", 10, QStringLiteral("short"), 0), message("2", 20, QStringLiteral("below"), 1) });
        const int before = l.rowOf("1").height();

        l.model.editMessage("1", QStringLiteral("one\n\ntwo\n\nthree\n\nfour\n\nfive"));
        QVERIFY(l.rowOf("1").height() > before);
    }

    void aReactionGrowsItsRow() {
        List l;
        l.model.setMessages({ message("1", 10, QStringLiteral("react to me"), 0), message("2", 20, QStringLiteral("below"), 1) });
        const int before = l.rowOf("1").height();

        QVERIFY(l.model.setReaction("1", QStringLiteral("👍"), 20, true));
        QVERIFY(l.rowOf("1").height() > before);
    }

    void aRenameRewrapsTheMessagesThatNameThem() {
        List l;
        l.model.context()->setUserNames({ {10, "al"}, {20, "bob"} });
        l.model.setMessages({ message("1", 20, QStringLiteral("hi <@10>"), 0), message("2", 20, QStringLiteral("hi there"), 30) });
        const int naming = l.rowOf("1").height();
        const int plain = l.rowOf("2").height();

        // A name as long as a line and more: the message that shows it wraps, the other does not change.
        l.model.context()->setUserNames({ {10, QString(40, QLatin1Char('w')) + QLatin1Char(' ') + QString(80, QLatin1Char('w'))}, {20, "bob"} });
        QVERIFY(l.rowOf("1").height() > naming);
        QCOMPARE(l.rowOf("2").height(), plain);
    }

    void aReflexsButtonsFollowTheRolesThisAccountHolds() {
        List l;
        l.model.context()->setUserNames({ {10, "alice"} });
        l.model.setMessages({ reflexPost("1", 0) });

        // Without the role, its button is greyed and says who it is for, under it.
        const int without = l.rowOf("1").height();

        // Given the role, nothing tells the list but the next paint, which finds the line gone and has the row laid out again.
        l.held = { 5001 };
        l.view.viewport()->repaint();
        QTRY_VERIFY(l.view.visualRect(l.model.index(0)).height() < without);
    }

    void aDecisionTakenBackBringsTheButtonsBack() {
        List l;
        l.held = { 5001 };
        l.model.context()->setUserNames({ {10, "alice"} });
        l.model.setMessages({ reflexPost("1", 0) });
        const int open = l.rowOf("1").height();

        // Decided: one line where the buttons were.
        QVERIFY(l.model.setReflexDecided("1", QJsonObject{ {"by", "10"}, {"button", 0} }));
        const int decided = l.rowOf("1").height();
        QVERIFY(decided != open);

        // Taken back: the buttons again, as they were.
        QVERIFY(l.model.setReflexDecided("1", QJsonObject()));
        QCOMPARE(l.rowOf("1").height(), open);
    }

    void movingThePointerWithinAPartRepaintsNothing() {
        // Not the day's first, which has the day's line over it in the same row.
        List l;
        l.model.setMessages({ message("0", 30, QStringLiteral("above"), 0), message("1", 10, QStringLiteral("some words to point at"), 1),
                              message("2", 20, QStringLiteral("below"), 2) });
        const QRect row = l.rowOf("1");
        const QModelIndex index = l.model.index(1);
        l.delegate->setHoveredIndex(index);

        // Over the words: a move along them changes nothing drawn.
        QVERIFY(l.delegate->hoverChanged(row, index, QPoint(row.left() + 90, row.bottom() - 8)));
        QVERIFY(!l.delegate->hoverChanged(row, index, QPoint(row.left() + 120, row.bottom() - 8)));

        // Onto the reply button at the hover bar's right-hand end, on the row's top edge where the bar
        // stands half above the message, it lights up; along it, nothing more.
        QVERIFY(l.delegate->hoverChanged(row, index, QPoint(row.right() - 27, row.top())));
        QVERIFY(!l.delegate->hoverChanged(row, index, QPoint(row.right() - 25, row.top() + 1)));
    }

    void theHoverBarStandsHalfAboveItsMessage() {
        List l;
        l.model.setMessages({ message("0", 30, QStringLiteral("above"), 0), message("1", 10, QStringLiteral("hovered"), 1) });
        const QRect row = l.rowOf("1");
        const QModelIndex index = l.model.index(1);

        // Only the hovered row has one.
        QVERIFY(l.delegate->hoverBarRect(row, index).isEmpty());
        l.delegate->setHoveredIndex(index);
        const QRect bar = l.delegate->hoverBarRect(row, index);
        QVERIFY(!bar.isEmpty());

        // Centred on the message's top edge: off its words, over the row above.
        QCOMPARE(bar.top(), row.top() - UiMessageDelegate::hoverBarReach());
        QVERIFY(bar.bottom() < row.top() + bar.height());
        QVERIFY(bar.top() < row.top());

        // At the top of the list it stays inside it.
        const QRect first = l.rowOf("0");
        l.delegate->setHoveredIndex(l.model.index(0));
        QVERIFY(l.delegate->hoverBarRect(first, l.model.index(0)).top() >= 0);
    }

    void aFrameOfAnAvatarShownElsewhereRepaintsNothingHere() {
        List l;
        l.model.setMessages({ message("1", 10, QStringLiteral("no picture that moves"), 0) });
        l.rowOf("1");
        l.view.viewport()->repaint();

        struct Paints : QObject {
            int count = 0;
            bool eventFilter(QObject*, QEvent* e) override {
                if (e->type() == QEvent::Paint) ++count;
                return false;
            }
        } paints;
        l.view.viewport()->installEventFilter(&paints);

        for (int frame = 0; frame < 5; ++frame) {
            l.delegate->repaintMoving(&l.view, UiMessageDelegate::Motion::Avatars);
            l.delegate->repaintMoving(&l.view, UiMessageDelegate::Motion::Emoji);
            QCoreApplication::processEvents();
        }
        QCOMPARE(paints.count, 0);
        l.view.viewport()->removeEventFilter(&paints);
    }
};

QTEST_MAIN(TestMessageList)
#include "tst_messagelist.moc"
