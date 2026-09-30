/**
 * @file tst_messagemodel.cpp
 * @brief What the message list shows for deleted messages and deleted accounts.
 *
 * A deleted message is gone from the conversation, whether or not the server
 * keeps a tombstone of it, and a message whose author no longer has an
 * account shows as Deleted User. Both are decided in the model, so both are
 * pinned here rather than on screen.
 */

#include <QtTest>
#include <QGuiApplication>
#include "src/ui/components/models/UiMessageModel.h"
#include "src/model/User.h"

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
        // The model loads its picture cache from the working directory.
        QVERIFY(dir_.isValid());
        QDir::setCurrent(dir_.path());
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

    void anAuthorMissingFromTheMemberListIsADeletedUser() {
        UiMessageModel model;
        model.setMessages({ message("1", 10, "alice"), message("2", 20, "bob"), message("3", 30, QString()) });

        // Before the member list, the server's own naming is all there is:
        // it names every author it still has an account for.
        QCOMPARE(nameAt(model, 0), QStringLiteral("alice"));
        QCOMPARE(nameAt(model, 2), QStringLiteral("label.deletedUser"));

        model.setUserNames({ {10, "alice"} });
        QCOMPARE(nameAt(model, 0), QStringLiteral("alice"));
        QCOMPARE(nameAt(model, 1), QStringLiteral("label.deletedUser"));   // bob has since gone
        QCOMPARE(nameAt(model, 2), QStringLiteral("label.deletedUser"));
        QCOMPARE(model.nameForUserId(20), QStringLiteral("label.deletedUser"));
    }

    void aMessageKeptWithoutItsAuthorIsADeletedUser() {
        UiMessageModel model;
        model.setMessages({ message("1", static_cast<quint64>(User::kDeletedUserId), QString()) });
        QCOMPARE(nameAt(model, 0), QStringLiteral("label.deletedUser"));
    }

    void systemMessagesKeepTheirName() {
        UiMessageModel model;
        model.setUserNames({ {10, "alice"} });
        model.setMessages({ message("1", 0, "[SERVER]") });
        QCOMPARE(nameAt(model, 0), QStringLiteral("[SERVER]"));
    }

private:
    QTemporaryDir dir_;
};

QTEST_MAIN(TestMessageModel)
#include "tst_messagemodel.moc"
