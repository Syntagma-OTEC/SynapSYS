/**
 * @file tst_channelsources.cpp
 * @brief The channel views' source follows the open channel, and can() answers as the session's permissions do.
 * @author SashexSRB
 */
#include <QtTest>
#include <QSignalSpy>

#include "src/controllers/sources/ChannelSource.h"
#include "src/controllers/sources/ChannelSources.h"
#include "src/model/Role.h"
#include "src/session/ClientSession.h"

using namespace synapsys;
using controller::ChannelAction;

class TestChannelSources : public QObject {
    Q_OBJECT

    static void grant(session::ClientSession& s, const QHash<quint64, quint64>& permissions) {
        s.setChannelPermissions(permissions, {}, {}, {});
    }

private slots:
    void nothingOpenMayNothing() {
        session::ClientSession s;
        controller::ChannelSources sources(&s, nullptr);
        QVERIFY(!sources.current());
        QVERIFY(!sources.can(ChannelAction::Post));
    }

    // can() answers what canIn() answers for the open channel, action by action.
    void canMatchesThePermissions() {
        session::ClientSession s;
        controller::ChannelSources sources(&s, nullptr);
        s.setChannelTypes({ { 7, model::ChannelType::Text } });
        grant(s, { { 7, model::SendMessages | model::AttachFiles | model::Connect | model::Whisper } });
        s.setCurrentChannelId(7);

        const QList<QPair<ChannelAction, model::Permission>> pairs = {
            { ChannelAction::Post, model::SendMessages },          { ChannelAction::Attach, model::AttachFiles },
            { ChannelAction::Pin, model::PinMessages },            { ChannelAction::ManageMessages, model::ManageMessages },
            { ChannelAction::CreateAnnouncements, model::CreateAnnouncements },
            { ChannelAction::ManageAnnouncements, model::ManageAnnouncements },
            { ChannelAction::ManageChannel, model::ManageChannels }, { ChannelAction::Join, model::Connect },
            { ChannelAction::Speak, model::Speak },                { ChannelAction::Camera, model::Camera },
            { ChannelAction::ShareScreen, model::ShareScreen },    { ChannelAction::Whisper, model::Whisper },
            { ChannelAction::MuteMembers, model::MuteMembers },    { ChannelAction::DeafenMembers, model::DeafenMembers },
            { ChannelAction::MoveMembers, model::MoveMembers },    { ChannelAction::CreateRooms, model::CreateRooms },
        };
        for (const auto& [action, permission] : pairs)
            QCOMPARE(sources.can(action), s.canIn(7, permission));
        QVERIFY(sources.can(ChannelAction::Post));
        QVERIFY(!sources.can(ChannelAction::Pin));
    }

    // Managing items takes the type's own permission; a text channel has none to grant.
    void manageItemsFollowsTheType() {
        session::ClientSession s;
        controller::ChannelSources sources(&s, nullptr);
        s.setChannelTypes({ { 7, model::ChannelType::Text }, { 8, model::ChannelType::Announcements } });
        grant(s, { { 7, model::ManageAnnouncements }, { 8, model::ManageAnnouncements } });
        s.setCurrentChannelId(7);
        QVERIFY(!sources.can(ChannelAction::ManageItems));
        s.setCurrentChannelId(8);
        QVERIFY(sources.can(ChannelAction::ManageItems));
    }

    // The source follows the channel; a conversation over it leaves the channel views, and so the source, as they are.
    void followsTheOpenChannel() {
        session::ClientSession s;
        controller::ChannelSources sources(&s, nullptr);
        s.setCurrentChannelId(7);
        QCOMPARE(sources.current()->place(), model::Place::channel(7));
        s.setCurrentChannelId(8);
        QCOMPARE(sources.current()->place(), model::Place::channel(8));
        s.setCurrentDmPeerId(QStringLiteral("9"));
        QCOMPARE(sources.current()->place(), model::Place::channel(8));

        s.setCurrentChannelId(0);
        s.setCurrentHubChannel(QStringLiteral("aa/bb"), QStringLiteral("c1"));
        QVERIFY(!sources.current());
        QVERIFY(!sources.can(ChannelAction::Post));
    }

    void newPermissionsSayRightsChanged() {
        session::ClientSession s;
        controller::ChannelSources sources(&s, nullptr);
        s.setCurrentChannelId(7);
        QSignalSpy spy(sources.current(), &controller::ChannelSource::rightsChanged);
        grant(s, { { 7, model::SendMessages } });
        QCOMPARE(spy.size(), 1);
        QVERIFY(sources.can(ChannelAction::Post));
    }
};

QTEST_GUILESS_MAIN(TestChannelSources)
#include "tst_channelsources.moc"
