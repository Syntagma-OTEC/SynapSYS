/**
 * @file tst_messagemodel.cpp
 * @brief What the message list shows for deleted messages and deleted accounts.
 *
 * A deleted message is gone from the conversation, whether or not the server
 * keeps a tombstone of it, and a message whose author no longer has an
 * account shows as Deleted User. Both are decided in the model, so both are
 * pinned here rather than on screen; so is what a list keeps worked out per
 * row, and when it says the row changed.
 */

#include <QtTest>
#include <QGuiApplication>
#include <QJsonArray>
#include "src/ui/chat/UiMessageModel.h"
#include "src/model/User.h"
#include "src/model/Forward.h"
#include "src/store/BlockedUsers.h"
#include "src/content/MessageMarkup.h"

#include <QSettings>
#include <QSignalSpy>

using synapsys::model::Message;
using synapsys::model::User;

class TestMessageModel : public QObject {
    Q_OBJECT

    static Message message(const QString& id, quint64 author, const QString& name, bool deleted = false) {
        Message m(name, deleted ? QString() : QStringLiteral("hello"), QDateTime::currentDateTimeUtc(), QStringLiteral("5"));
        m.setId(id);
        m.setUserId(author);
        m.setDeleted(deleted);
        return m;
    }

    static QString nameAt(const UiMessageModel& model, int row) {
        return model.data(model.index(row), UiMessageModel::UsernameRole).toString();
    }

private slots:
    void initTestCase() {
        // The model keeps its picture cache under the app's data, which in a
        // test is the test location, never the user's own.
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(dir_.isValid());
        QDir::setCurrent(dir_.path());

        // How blocked messages show is a device setting: kept in the test's folder, never the user's.
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, dir_.path());
    }

    void aForwardIsBelievedOnlyWhereItCanBe() {
        namespace fwd = synapsys::model::forward;
        fwd::Header from;
        from.channelId = 11;
        from.messageId = 22;
        from.authorId = 33;
        from.sentMs = 1700000000000;
        from.name = QStringLiteral("jo");
        const QString words = QStringLiteral("<@10> plan <@everyone>");

        Message stamped = message("1", 20, "kai");
        stamped.setContent(fwd::token(from) + words);
        stamped.setForward(fwd::stamp(from));
        Message unstamped = stamped;
        unstamped.setId(QStringLiteral("2"));
        unstamped.setForward({});
        Message wrong = stamped;
        wrong.setId(QStringLiteral("3"));
        fwd::Header other = from;
        other.messageId = 23;
        wrong.setForward(fwd::stamp(other));

        // In a channel: only what the server stamped, and what it stamped must be what the text says.
        UiMessageModel model;
        model.context()->setOwnUserId(10);
        model.setMessages({ stamped, unstamped, wrong });
        const auto source = [&model](int row) { return model.data(model.index(row), UiMessageModel::ForwardRole); };
        QVERIFY(source(0).isValid());
        QCOMPARE(source(0).toMap().value("messageId").toString(), QStringLiteral("22"));
        QCOMPARE(source(0).toMap().value("name").toString(), QStringLiteral("jo"));
        QVERIFY(!source(1).isValid());
        QVERIFY(!source(2).isValid());

        // Its words without the header; a mention of this account in them marks nothing.
        QCOMPARE(model.data(model.index(0), UiMessageModel::BodyRole).toString(), words);
        QVERIFY(!model.data(model.index(0), UiMessageModel::MentionsMeRole).toBool());

        // In a DM the header is all there is.
        model.setRepliesResolveLocally(true);
        QVERIFY(source(1).isValid());
        QVERIFY(!source(1).toMap().value("dm").toBool());
    }

    void blockedMessagesFoldIntoRunsThatOpen() {
        using synapsys::network::BlockedUsers;
        using Blocked = UiMessageModel::Blocked;
        auto& blocks = BlockedUsers::instance();
        blocks.setDisplay(BlockedUsers::Display::Placeholder);
        blocks.reset(QJsonArray{ QJsonObject{ {"userId", "20"}, {"at", "1"} } });

        UiMessageModel model;
        model.context()->setOwnUserId(10);
        model.setMessages({ message("1", 10, "me"), message("2", 20, "kai"), message("3", 20, "kai"),
                            message("4", 30, "sam"), message("5", 20, "kai") });

        const auto state = [&model](int row) {
            return static_cast<Blocked>(model.data(model.index(row), UiMessageModel::BlockedRole).toInt());
        };
        const auto count = [&model](int row) { return model.data(model.index(row), UiMessageModel::BlockedCountRole).toInt(); };

        // One placeholder for each run, standing for all of it.
        QCOMPARE(state(0), Blocked::None);
        QCOMPARE(state(1), Blocked::Folded);
        QCOMPARE(count(1), 2);
        QCOMPARE(state(2), Blocked::Gone);
        QCOMPARE(state(3), Blocked::None);
        QCOMPARE(state(4), Blocked::Folded);
        QCOMPARE(count(4), 1);

        // Show opens only its own run, from any row of it, and Hide folds it again.
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        model.toggleBlockedRun(2);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(state(1), Blocked::ShownHead);
        QCOMPARE(state(2), Blocked::Shown);
        QCOMPARE(state(4), Blocked::Folded);

        // A run grown at its end stays open.
        model.addMessage(message("6", 20, "kai"));
        QCOMPARE(state(4), Blocked::Folded);
        QCOMPARE(count(4), 2);
        QCOMPARE(state(5), Blocked::Gone);

        model.toggleBlockedRun(1);
        QCOMPARE(state(1), Blocked::Folded);

        // Hidden completely: nothing of any of them.
        blocks.setDisplay(BlockedUsers::Display::Hidden);
        QCOMPARE(state(1), Blocked::Gone);
        QCOMPARE(state(4), Blocked::Gone);
        QCOMPARE(state(0), Blocked::None);
        blocks.setDisplay(BlockedUsers::Display::Placeholder);

        // Unblocked, every row is a message again, and every row was told.
        changed.clear();
        blocks.apply(QStringLiteral("20"), false, 0);
        QVERIFY(!changed.isEmpty());
        for (int row = 0; row < model.rowCount(); ++row) QCOMPARE(state(row), Blocked::None);

        blocks.clear();
    }

    void aBlockedPersonsReactionsAreNotCounted() {
        using synapsys::network::BlockedUsers;
        using synapsys::model::Reaction;
        BlockedUsers::instance().reset(QJsonArray{ QJsonObject{ {"userId", "20"}, {"at", "1"} } });

        UiMessageModel model;
        model.context()->setOwnUserId(10);
        Message m = message("1", 30, "sam");
        m.setReactions({ Reaction{ QStringLiteral("a"), { 10, 20 }, 0 }, Reaction{ QStringLiteral("b"), { 20 }, 0 } });
        model.setMessages({ m });

        const auto shown = model.data(model.index(0), UiMessageModel::ReactionsRole).value<QVector<Reaction>>();
        QCOMPARE(shown.size(), 1);
        QCOMPARE(shown.first().key, QStringLiteral("a"));
        QCOMPARE(shown.first().users, QVector<quint64>{ 10 });

        BlockedUsers::instance().clear();
        QCOMPARE(model.data(model.index(0), UiMessageModel::ReactionsRole).value<QVector<Reaction>>().size(), 2);
    }

    void aVideosPosterIsInItsCardNotAmongTheImages() {
        namespace MM = synapsys::utils::MessageMarkup;
        MM::Attachment poster;
        poster.id = QString(32, QLatin1Char('a'));
        poster.key = QByteArray(32, '\x01');
        poster.type = QStringLiteral("png");
        poster.width = 640;
        poster.height = 360;

        MM::Attachment photo = poster;
        photo.id = QString(32, QLatin1Char('f'));

        MM::FileAttachment video;
        video.kind = MM::FileAttachment::Kind::Video;
        video.id = QString(32, QLatin1Char('b'));
        video.key = QByteArray(32, '\x02');
        video.bytes = 1000;
        video.posterId = poster.id;

        MM::FileAttachment file = video;
        file.kind = MM::FileAttachment::Kind::File;
        file.id = QString(32, QLatin1Char('c'));
        file.posterId.clear();

        Message m = message("1", 10, "a");
        m.setContent(MM::withAttachments({ photo, poster }, MM::withFiles({ video, file }, QStringLiteral("look"))));

        UiMessageModel model;
        model.setMessages({ m });

        const QModelIndex row = model.index(0);
        const auto images = row.data(UiMessageModel::AttachmentsRole).value<QVector<MM::Attachment>>();
        const auto files = row.data(UiMessageModel::FilesRole).value<QVector<MM::FileAttachment>>();
        const auto posters = row.data(UiMessageModel::PostersRole).value<QVector<MM::Attachment>>();

        QCOMPARE(images, (QVector<MM::Attachment>{ photo }));
        QCOMPARE(files, (QVector<MM::FileAttachment>{ video, file }));
        QCOMPARE(posters.size(), 2);
        QCOMPARE(posters[0], poster);
        QVERIFY(posters[1].id.isEmpty());
    }

    void deletedMessagesNeverEnterTheList() {
        UiMessageModel model;
        model.setMessages({ message("1", 10, "a"), message("2", 10, "a", true), message("3", 10, "a") });
        QCOMPARE(model.rowCount(), 2);

        model.prependMessages({ message("0", 10, "a", true) });
        QCOMPARE(model.rowCount(), 2);

        model.addMessage(message("4", 10, "a", true));
        QCOMPARE(model.rowCount(), 2);
    }

    void deletingTakesTheRowAwayAndRepliesSayItWasDeleted() {
        UiMessageModel model;
        model.setRepliesResolveLocally(false);

        Message reply = message("2", 10, "a");
        reply.setContent(QStringLiteral("<reply:1>thanks"));
        model.setMessages({ message("1", 10, "a"), reply });
        QCOMPARE(model.data(model.index(1), UiMessageModel::ReplyPreviewRole).toMap().value("state").toString(), QStringLiteral("ready"));

        model.deleteMessage("1");
        QCOMPARE(model.rowCount(), 1);
        QCOMPARE(model.data(model.index(0), UiMessageModel::MessageIdRole).toString(), QStringLiteral("2"));
        QCOMPARE(model.data(model.index(0), UiMessageModel::ReplyPreviewRole).toMap().value("state").toString(), QStringLiteral("deleted"));
    }

    void trimmingKeepsTheNewestRowsAndTheirLookups() {
        UiMessageModel model;
        QList<Message> all;
        for (int i = 1; i <= 10; ++i) all.append(message(QString::number(i), 10, "a"));
        model.setMessages(all);
        model.setNewMessagesLine("2");
        QSignalSpy removed(&model, &QAbstractItemModel::rowsRemoved);

        model.trimToNewest(4);
        QCOMPARE(removed.count(), 1);
        QCOMPARE(model.rowCount(), 4);
        QCOMPARE(model.oldestMessageId(), QStringLiteral("7"));
        QCOMPARE(model.rowForMessageId("10"), 3);
        QCOMPARE(model.rowForMessageId("3"), -1);

        // The line's row went with the rows: it is above what is loaded.
        QVERIFY(model.hasNewMessages());
        QVERIFY(model.newMessagesAbove());
        QCOMPARE(model.newMessagesRow(), -1);

        // Nothing to drop, nothing signalled.
        model.trimToNewest(4);
        QCOMPARE(removed.count(), 1);
    }

    void aMessageFollowsOnFromTheSameSendersLastFewMinutes() {
        // Noon, so a few minutes either way stay on the same day.
        const QDateTime noon(QDate::currentDate(), QTime(12, 0));
        auto at = [](const Message& m, const QDateTime& when) {
            Message timed(m.username(), m.content(), when, m.channelId());
            timed.setId(m.id());
            timed.setUserId(m.userId());
            return timed;
        };

        Message reply = at(message("5", 10, "alice"), noon.addSecs(9 * 60));
        reply.setContent(QStringLiteral("<reply:1>thanks"));

        UiMessageModel model;
        model.setMessages({
            at(message("1", 10, "alice"), noon),
            at(message("2", 10, "alice"), noon.addSecs(60)),               // a minute on
            at(message("3", 10, "alice"), noon.addSecs(60 + 7 * 60 + 1)),  // over seven minutes on
            at(message("4", 20, "bob"), noon.addSecs(9 * 60)),            // someone else
            reply,                                                       // a reply shows its own name
            at(message("6", 10, "alice"), noon.addSecs(10 * 60)),
            at(message("7", 10, "alice"), noon.addDays(1)),                // the next day
        });

        auto continues = [&](int row) { return model.data(model.index(row), UiMessageModel::ContinuationRole).toBool(); };
        QVERIFY(!continues(0));
        QVERIFY(continues(1));
        QVERIFY(!continues(2));
        QVERIFY(!continues(3));
        QVERIFY(!continues(4));
        QVERIFY(continues(5));
        QVERIFY(!continues(6));

        QVERIFY(!model.data(model.index(1), UiMessageModel::ShortTimeRole).toString().isEmpty());

        // The one in between taken away, the next one starts again with its name.
        QSignalSpy changed(&model, &UiMessageModel::dataChanged);
        model.deleteMessage("4");

        bool told = false;
        for (const auto& args : changed)
            told = told || args.at(2).value<QList<int>>().contains(UiMessageModel::ContinuationRole);
        QVERIFY(told);
    }

    void anAuthorMissingFromTheMemberListIsADeletedUser() {
        UiMessageModel model;
        model.setMessages({ message("1", 10, "alice"), message("2", 20, "bob"), message("3", 30, QString()) });

        // Before the member list, the server's own naming is all there is:
        // it names every author it still has an account for.
        QCOMPARE(nameAt(model, 0), QStringLiteral("alice"));
        QCOMPARE(nameAt(model, 2), QStringLiteral("label.deletedUser"));

        model.context()->setUserNames({ {10, "alice"} });
        QCOMPARE(nameAt(model, 0), QStringLiteral("alice"));
        QCOMPARE(nameAt(model, 1), QStringLiteral("label.deletedUser"));   // bob has since gone
        QCOMPARE(nameAt(model, 2), QStringLiteral("label.deletedUser"));
        QCOMPARE(model.context()->nameForUserId(20), QStringLiteral("label.deletedUser"));
    }

    void aMessageKeptWithoutItsAuthorIsADeletedUser() {
        UiMessageModel model;
        model.setMessages({ message("1", static_cast<quint64>(User::kDeletedUserId), QString()) });
        QCOMPARE(nameAt(model, 0), QStringLiteral("label.deletedUser"));
    }

    void systemMessagesKeepTheirName() {
        UiMessageModel model;
        model.context()->setUserNames({ {10, "alice"} });
        model.setMessages({ message("1", 0, "[SERVER]") });
        QCOMPARE(nameAt(model, 0), QStringLiteral("[SERVER]"));
    }

    void theAvatarCacheTakesOnlyUsernamesAndAvatarSizedPictures() {
        UiMessageModel model;
        model.context()->setProfilePictureCache({
            { QStringLiteral("alice"), QStringLiteral("iVBORw0KGgo=") },
            { QStringLiteral("bad\tname"), QStringLiteral("iVBORw0KGgo=") },
            { QStringLiteral("evil\nline"), QStringLiteral("iVBORw0KGgo=") },
            { QStringLiteral("bob"), QString(2 * 1024 * 1024, QLatin1Char('A')) },
        });

        QCOMPARE(model.context()->profilePictureCacheMap().keys(), QStringList{ QStringLiteral("alice") });

        // Each server keeps its own: another one's names are not this one's people.
        model.context()->setAvatarScope(QString(32, QLatin1Char('a')));
        QVERIFY(model.context()->profilePictureCacheMap().contains(QStringLiteral("alice")));
        model.context()->setAvatarScope(QString(32, QLatin1Char('b')));
        QVERIFY(model.context()->profilePictureCacheMap().isEmpty());
        model.context()->setAvatarScope(QString());
    }

    void aPreviewForALinkTheMessageDoesNotShowIsDropped() {
        namespace MM = synapsys::utils::MessageMarkup;
        MM::LinkPreview p;
        p.url = QStringLiteral("https://elsewhere.test/login");
        p.site = QStringLiteral("Your Bank");
        p.title = QStringLiteral("Sign in");

        Message lying = message("1", 10, "alice");
        lying.setContent(MM::withLinkPreview(p, QStringLiteral("see https://bank.example/login")));
        Message honest = message("2", 10, "alice");
        honest.setContent(MM::withLinkPreview(p, QStringLiteral("see https://elsewhere.test/login")));

        UiMessageModel model;
        model.setMessages({ lying, honest });

        QVERIFY(model.data(model.index(0), UiMessageModel::LinkPreviewRole).toMap().isEmpty());
        const QVariantMap shown = model.data(model.index(1), UiMessageModel::LinkPreviewRole).toMap();
        QCOMPARE(shown.value(QStringLiteral("site")).toString(), QStringLiteral("elsewhere.test · Your Bank"));
    }

    void aRowsRevisionsChangeWithWhatItShows() {
        UiMessageModel model;
        model.setMessages({ message("1", 10, "a"), message("2", 10, "a") });
        auto rev = [&](int row) { return model.data(model.index(row), UiMessageModel::RevisionRole).toULongLong(); };
        auto words = [&](int row) { return model.data(model.index(row), UiMessageModel::TextRevisionRole).toULongLong(); };
        QVERIFY(rev(0) != 0 && rev(1) != 0 && rev(0) != rev(1));

        // A reaction, a pin or a thread changes the row, not its words.
        quint64 r = rev(0), w = words(0);
        QVERIFY(model.setReaction("1", QStringLiteral("x"), 20, true));
        QVERIFY(rev(0) != r);
        QCOMPARE(words(0), w);
        r = rev(0);
        model.setPinned("1", QDateTime::currentDateTimeUtc(), 20);
        QVERIFY(rev(0) != r);
        r = rev(0);
        model.setThreadOf("1", QStringLiteral("99"));
        QVERIFY(rev(0) != r);
        r = rev(0);
        model.refreshThreadChips();
        QVERIFY(rev(0) != r);
        QCOMPARE(words(0), w);

        // An edit changes both, and what is worked out from the words with them.
        const quint64 other = rev(1);
        model.editMessage("1", QStringLiteral("now **this**"));
        QVERIFY(words(0) != w);
        QCOMPARE(model.data(model.index(0), UiMessageModel::BodyRole).toString(), QStringLiteral("now **this**"));
        QCOMPARE(rev(1), other);

        // Loaded again, the same message is a new row.
        w = words(1);
        model.setMessages({ message("2", 10, "a") });
        QVERIFY(words(0) != w);
    }

    void aMessageLoadedTwiceKeepsItsOwnWordsInEachRow() {
        Message first = message("7", 10, "a");
        first.setContent(QStringLiteral("first"));
        Message second = message("7", 10, "a");
        second.setContent(QStringLiteral("second"));

        UiMessageModel model;
        model.setMessages({ first });
        model.addMessage(second);
        QCOMPARE(model.data(model.index(0), UiMessageModel::BodyRole).toString(), QStringLiteral("first"));
        QCOMPARE(model.data(model.index(1), UiMessageModel::BodyRole).toString(), QStringLiteral("second"));
        QVERIFY(model.data(model.index(0), UiMessageModel::TextRevisionRole) != model.data(model.index(1), UiMessageModel::TextRevisionRole));
    }

    void rowsAreFoundByIdAfterEveryKindOfInsert() {
        UiMessageModel model;
        model.setMessages({ message("3", 10, "a"), message("4", 10, "a") });
        QCOMPARE(model.rowForMessageId("4"), 1);

        model.addMessage(message("5", 10, "a"));
        QCOMPARE(model.rowForMessageId("5"), 2);
        model.appendMessages({ message("6", 10, "a"), message("5", 10, "a") });   // the one already here is left out
        QCOMPARE(model.rowCount(), 4);
        QCOMPARE(model.rowForMessageId("6"), 3);

        model.prependMessages({ message("1", 10, "a"), message("2", 10, "a") });
        QCOMPARE(model.rowForMessageId("1"), 0);
        QCOMPARE(model.rowForMessageId("6"), 5);

        model.deleteMessage("3");
        QCOMPARE(model.rowForMessageId("6"), 4);
        model.addMessage(message("8", 10, "a"));
        QCOMPARE(model.rowForMessageId("8"), 5);
        QCOMPARE(model.rowForMessageId("4"), 2);
    }

    void replyParentsAreLookedForOnlyInTheRowsAsked() {
        namespace markup = synapsys::utils::MessageMarkup;
        auto reply = [](const QString& id, const QString& to) {
            Message m = message(id, 10, "a");
            m.setContent(markup::withReply(to, QStringLiteral("answer")));
            return m;
        };

        UiMessageModel model;
        model.setMessages({ reply("1", "901"), reply("2", "902"), reply("3", "903") });

        // The whole list, by default; or only the rows just inserted, as a new message needs.
        QCOMPARE(model.unresolvedReplyRefs().size(), 3);
        QCOMPARE(model.unresolvedReplyRefs(2, 2), QStringList{ QStringLiteral("903") });
        QCOMPARE(model.unresolvedReplyRefs(0, 1).size(), 2);

        // A last row past the end, or a first before the start, is cut to the list; one that is here is not asked for.
        QCOMPARE(model.unresolvedReplyRefs(-5, 99).size(), 3);
        model.addMessage(message("901", 10, "a"));
        QCOMPARE(model.unresolvedReplyRefs(0, 0).size(), 0);
    }

    void stickersAndCardsAreReadOnceAndStillRight() {
        Message sticker = message("1", 10, "a");
        sticker.setContent(QStringLiteral("<sticker:42:wave>"));
        Message text = message("2", 10, "a");
        text.setContent(QStringLiteral("not <sticker:42:wave> alone"));

        UiMessageModel model;
        model.setMessages({ sticker, text });
        QCOMPARE(model.data(model.index(0), UiMessageModel::StickerRole).toULongLong(), 42ull);
        QCOMPARE(model.data(model.index(1), UiMessageModel::StickerRole).toULongLong(), 0ull);

        model.editMessage("1", QStringLiteral("words now"));
        QCOMPARE(model.data(model.index(0), UiMessageModel::StickerRole).toULongLong(), 0ull);
    }

    void namesAndRolesChangeTheGenerationOnlyWhenTheyChange() {
        UiMessageModel model;
        model.setMessages({ message("1", 10, "a") });
        model.context()->setUserNames({ {10, "alice"} });
        const quint64 names = model.context()->textGeneration();
        model.context()->setUserNames({ {10, "alice"} });
        QCOMPARE(model.context()->textGeneration(), names);
        model.context()->setUserNames({ {10, "alicia"} });
        QVERIFY(model.context()->textGeneration() != names);

        synapsys::model::RoleDef role;
        role.id = 5000;
        role.name = QStringLiteral("Crew");
        role.color = 0x336699;
        model.context()->setRoles({ role });
        const quint64 text = model.context()->textGeneration(), account = model.context()->accountGeneration();

        // The same list again, as a second list is handed on every change: nothing is redone or said.
        QSignalSpy context(model.context().get(), &MessageContext::colorsChanged);
        QSignalSpy changed(&model, &UiMessageModel::dataChanged);
        model.context()->setRoles({ role });
        QCOMPARE(context.count(), 0);
        QCOMPARE(changed.count(), 0);
        QCOMPARE(model.context()->textGeneration(), text);
        QCOMPARE(model.context()->accountGeneration(), account);

        role.color = 0x993366;
        model.context()->setRoles({ role });
        QCOMPARE(context.count(), 1);
        QVERIFY(model.context()->textGeneration() != text);
        QVERIFY(model.context()->accountGeneration() != account);

        // An author's colour follows the roles they hold.
        model.context()->setUserRoles({ {10, {5000}} });
        QCOMPARE(model.context()->authorColor(10), QColor::fromRgb(0x993366));
        model.context()->setUserRoles({ {10, {}} });
        QVERIFY(!model.context()->authorColor(10).isValid());
    }

    void aReflexCardIsHeldToTheServersOwnLimits() {
        QJsonArray fields, buttons, roles;
        for (int i = 0; i < 200; ++i) roles.append(QString::number(1000 + i));
        for (int i = 0; i < 200; ++i) {
            fields.append(QJsonObject{ {"name", QString(300, QLatin1Char('n'))}, {"value", QString(9000, QLatin1Char('v'))} });
            buttons.append(QJsonObject{ {"label", QString(90, QLatin1Char('b'))}, {"style", "primary"}, {"roles", roles} });
        }
        const QJsonObject card{ {"style", "card"}, {"title", QString(9000, QLatin1Char('t'))}, {"fields", fields}, {"buttons", buttons},
                                {"footer", QString(9000, QLatin1Char('f'))},
                                {"menu", QJsonObject{ {"roles", roles}, {"who", roles}, {"placeholder", QString(500, QLatin1Char('p'))} }},
                                {"decided", QJsonObject{ {"by", "10"}, {"note", QString(900, QLatin1Char('d'))} }} };

        Message m = message("1", Message::kReflexAuthorId, "bot");
        m.setReflex(QStringLiteral("77"), QStringLiteral("Bot"), QString());
        m.setKind(QStringLiteral("rcard"), QString());
        m.setCard(card);

        UiMessageModel model;
        model.setMessages({ m });
        const QJsonObject shown = model.data(model.index(0), UiMessageModel::ReflexCardRole).toJsonObject();

        QCOMPARE(shown["fields"].toArray().size(), 10);
        QCOMPARE(shown["fields"].toArray().first().toObject()["name"].toString().size(), 64);
        QCOMPARE(shown["fields"].toArray().first().toObject()["value"].toString().size(), 4000);
        QCOMPARE(shown["title"].toString().size(), 4000);
        QCOMPARE(shown["footer"].toString().size(), 4000);
        QCOMPARE(shown["buttons"].toArray().size(), 5);
        QCOMPARE(shown["buttons"].toArray().first().toObject()["label"].toString().size(), 40);
        QCOMPARE(shown["buttons"].toArray().first().toObject()["roles"].toArray().size(), 25);
        QCOMPARE(shown["menu"].toObject()["roles"].toArray().size(), 25);
        QCOMPARE(shown["menu"].toObject()["who"].toArray().size(), 25);
        QCOMPARE(shown["menu"].toObject()["placeholder"].toString().size(), 100);
        QCOMPARE(shown["decided"].toObject()["note"].toString().size(), 200);
        QCOMPARE(shown["decided"].toObject()["by"].toString(), QStringLiteral("10"));

        // And so is a decision that comes later.
        QVERIFY(model.setReflexDecided("1", QJsonObject{ {"by", "11"}, {"note", QString(900, QLatin1Char('e'))} }));
        QCOMPARE(model.data(model.index(0), UiMessageModel::ReflexCardRole).toJsonObject()["decided"].toObject()["note"].toString().size(), 200);

        // Taken back, the post is undecided again and says so: its buttons are live.
        const quint64 before = model.data(model.index(0), UiMessageModel::RevisionRole).toULongLong();
        QVERIFY(model.setReflexDecided("1", QJsonObject()));
        QVERIFY(!model.data(model.index(0), UiMessageModel::ReflexCardRole).toJsonObject().contains("decided"));
        QVERIFY(model.data(model.index(0), UiMessageModel::RevisionRole).toULongLong() != before);
        QCOMPARE(model.data(model.index(0), UiMessageModel::ReflexCardRole).toJsonObject()["buttons"].toArray().size(), 5);
    }

private:
    QTemporaryDir dir_;
};

QTEST_MAIN(TestMessageModel)
#include "tst_messagemodel.moc"
