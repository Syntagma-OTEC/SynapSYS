/**
 * @file tst_channelviewers.cpp
 * @brief The members list as one channel shows it.
 *
 * The server answers who can see a channel as everyone, only some, or
 * everyone but some; the list shows only those, in the same groups, with
 * counts of who is shown. The roster model keeps everyone.
 */

#include <QtTest>
#include <QJsonArray>
#include <QJsonObject>

#include "src/model/Role.h"
#include "src/ui/components/models/ChannelViewersProxy.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/components/models/AdminUserModel.h"

using namespace synapsys::model;
using Filter = ChannelViewersProxy::Filter;

namespace {
    QJsonObject member(quint64 id, const QString& name, const QJsonArray& roles = {}) {
        return { { "userId", QString::number(id) }, { "username", name }, { "roles", roles } };
    }

    /** @brief Two staff and two members online, two offline. */
    QJsonObject roster(const QJsonArray& extraOnline = {}) {
        QJsonArray online{ member(1, "mira", { "10" }), member(2, "rita", { "10" }),
                           member(3, "sam"), member(4, "ada") };
        for (const QJsonValue& v : extraOnline) online.append(v);
        return { { "activeUsers", online },
                 { "inactiveUsers", QJsonArray{ member(5, "ren"), member(6, "kai") } } };
    }

    QVector<RoleDef> roles() {
        RoleDef staff;
        staff.id = 10;
        staff.name = "Staff";
        staff.position = 5;
        staff.hoist = true;
        return { everyoneRole(), staff };
    }
}

class TestChannelViewers : public QObject {
    Q_OBJECT

private:
    UsersTreeModel* model_ = nullptr;
    ChannelViewersProxy* proxy_ = nullptr;

    /** @brief The headings as shown, empty groups left out, as the list hides them. */
    QStringList headings() const {
        QStringList out;
        for (int g = 0; g < proxy_->rowCount(); ++g) {
            const QModelIndex group = proxy_->index(g, 0);
            if (proxy_->rowCount(group) > 0) out << group.data().toString();
        }
        return out;
    }

    /** @brief The usernames shown, group by group. */
    QStringList shown() const {
        QStringList out;
        for (int g = 0; g < proxy_->rowCount(); ++g) {
            const QModelIndex group = proxy_->index(g, 0);
            for (int r = 0; r < proxy_->rowCount(group); ++r)
                out << proxy_->index(r, 0, group).data(UsersTreeModel::UsernameRole).toString();
        }
        return out;
    }

    QString online() const { return model_->item(1)->data(UsersTreeModel::GroupNameRole).toString(); }
    QString offline() const { return model_->item(2)->data(UsersTreeModel::GroupNameRole).toString(); }

    static Filter filter(Filter::Mode mode, QSet<quint64> ids) {
        Filter f;
        f.mode = mode;
        f.ids = std::move(ids);
        return f;
    }

private slots:
    void init() {
        model_ = new UsersTreeModel;
        model_->setRoles(roles());
        model_->updateFromJson(roster());

        proxy_ = new ChannelViewersProxy;
        proxy_->setSourceModel(model_);
    }

    void cleanup() {
        delete proxy_;
        delete model_;
    }

    void readsTheThreeAnswers() {
        QCOMPARE(Filter::fromAnswer({ { "status", "success" }, { "channelId", "7" }, { "all", true } }).mode,
                 Filter::Mode::All);

        const Filter viewers = Filter::fromAnswer({ { "channelId", "7" }, { "viewers", QJsonArray{ "1", "2" } } });
        QCOMPARE(viewers.mode, Filter::Mode::Viewers);
        QCOMPARE(viewers.ids, (QSet<quint64>{ 1, 2 }));
        QVERIFY(viewers.shows(1));
        QVERIFY(!viewers.shows(3));

        const Filter hidden = Filter::fromAnswer({ { "channelId", "7" }, { "hidden", QJsonArray{ "3", "x", "0" } } });
        QCOMPARE(hidden.mode, Filter::Mode::Hidden);
        QCOMPARE(hidden.ids, (QSet<quint64>{ 3 }));
        QVERIFY(!hidden.shows(3));
        QVERIFY(hidden.shows(4));
    }

    void aRefusalOrNonsenseShowsEveryone() {
        QCOMPARE(Filter::fromAnswer({ { "channelId", "7" }, { "error", "CHANNEL_NOT_FOUND" } }).mode, Filter::Mode::All);
        QCOMPARE(Filter::fromAnswer({ { "error", "RATE_LIMITED" }, { "viewers", QJsonArray{ "1" } } }).mode,
                 Filter::Mode::All);
        QCOMPARE(Filter::fromAnswer({ { "channelId", "7" } }).mode, Filter::Mode::All);
        QCOMPARE(Filter::fromAnswer({ { "viewers", QJsonArray{ "1" } }, { "hidden", QJsonArray{ "2" } } }).mode,
                 Filter::Mode::All);
        QCOMPARE(Filter::fromAnswer({ { "viewers", "1" } }).mode, Filter::Mode::All);
    }

    void everyoneIsListedAsTheModelHasThem() {
        QCOMPARE(shown(), (QStringList{ "mira", "rita", "ada", "sam", "kai", "ren" }));
        QCOMPARE(headings(), (QStringList{ "Staff - 2", online() + " - 2", offline() + " - 2" }));
    }

    void onlyViewersAreListedAndCounted() {
        proxy_->setFilter(filter(Filter::Mode::Viewers, { 1, 2 }));

        QCOMPARE(shown(), (QStringList{ "mira", "rita" }));
        QCOMPARE(headings(), (QStringList{ "Staff - 2" }));

        // Groups left empty stay in the model, and say no count.
        QCOMPARE(proxy_->rowCount(), 3);
        QCOMPARE(proxy_->index(1, 0).data().toString(), online());
    }

    void everyoneButTheHiddenIsListed() {
        proxy_->setFilter(filter(Filter::Mode::Hidden, { 3, 5 }));

        QCOMPARE(shown(), (QStringList{ "mira", "rita", "ada", "kai" }));
        QCOMPARE(headings(), (QStringList{ "Staff - 2", online() + " - 1", offline() + " - 1" }));
    }

    void backToEveryone() {
        proxy_->setFilter(filter(Filter::Mode::Viewers, { 1 }));
        proxy_->setFilter({});

        QCOMPARE(shown().size(), 6);
        QCOMPARE(headings(), (QStringList{ "Staff - 2", online() + " - 2", offline() + " - 2" }));
    }

    void theHeadingsFollowTheirGroupsCount() {
        proxy_->setFilter(filter(Filter::Mode::Viewers, { 1, 2 }));
        QSignalSpy changed(proxy_, &QAbstractItemModel::dataChanged);

        proxy_->setFilter(filter(Filter::Mode::Viewers, { 1, 3 }));
        QVERIFY(!changed.isEmpty());
        QCOMPARE(headings(), (QStringList{ "Staff - 1", online() + " - 1" }));
    }

    void someoneNewIsShownOnlyWhereNotListedAsSeeing() {
        // Everyone but some: someone who joined is not among them, so shown.
        proxy_->setFilter(filter(Filter::Mode::Hidden, { 3 }));
        model_->updateFromJson(roster({ member(7, "tom") }));
        QVERIFY(shown().contains("tom"));
        QCOMPARE(headings(), (QStringList{ "Staff - 2", online() + " - 2", offline() + " - 2" }));

        // Only some: not one of them until the server says so.
        proxy_->setFilter(filter(Filter::Mode::Viewers, { 1, 3 }));
        QVERIFY(!shown().contains("tom"));
        QCOMPARE(headings(), (QStringList{ "Staff - 1", online() + " - 1" }));
    }

    void theModelStillKnowsEveryone() {
        // A card or a mention finds someone who cannot see the channel.
        proxy_->setFilter(filter(Filter::Mode::Viewers, { 1 }));
        QVERIFY(model_->indexOfUser(5).isValid());
        QCOMPARE(model_->shownNameOf(3), QString("sam"));
    }

    // --- Kept up to date member by member ---

    /** @brief Every group's label and its members' usernames, in order, straight from a model. */
    static QStringList layoutOf(const UsersTreeModel& model) {
        QStringList out;
        for (int g = 0; g < model.rowCount(); ++g) {
            const QStandardItem* group = model.item(g);
            out << QLatin1Char('[') + group->text() + QLatin1Char(']');
            for (int r = 0; r < group->rowCount(); ++r) out << group->child(r)->data(UsersTreeModel::UsernameRole).toString();
        }
        return out;
    }

    /** @brief What a model built afresh from a roster lists. */
    static QStringList freshLayout(const QJsonObject& roster) {
        UsersTreeModel fresh;
        fresh.setRoles(roles());
        fresh.updateFromJson(roster);
        return layoutOf(fresh);
    }

    void aPresenceChangeMovesOneRowAndRebuildsNothing() {
        QSignalSpy resets(model_, &QAbstractItemModel::modelReset);
        QSignalSpy rebuilt(model_, &UsersTreeModel::treeRebuilt);
        QSignalSpy changed(model_, &UsersTreeModel::membersChanged);

        // Sam goes offline; Ada goes idle and stays where she is.
        RosterMember sam = model_->members().value(3);
        sam.connected = false;
        sam.presence.clear();
        RosterMember ada = model_->members().value(4);
        ada.presence = QStringLiteral("idle");
        model_->applyChanges({ sam, ada }, {});

        QCOMPARE(resets.count(), 0);
        QCOMPARE(rebuilt.count(), 0);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.first().first().value<QSet<quint64>>(), (QSet<quint64>{ 3, 4 }));
        QCOMPARE(model_->indexOfUser(4).data(UsersTreeModel::StatusRole).toInt(), int(UsersTreeModel::UserStatus::Idle));

        QJsonObject expected = roster();
        QJsonArray connected = expected["activeUsers"].toArray();
        QJsonArray away = expected["inactiveUsers"].toArray();
        connected.removeAt(2);
        QJsonObject idle = connected.at(2).toObject();
        idle["presence"] = "idle";
        connected.replace(2, idle);
        away.append(member(3, "sam"));
        expected["activeUsers"] = connected;
        expected["inactiveUsers"] = away;
        QCOMPARE(layoutOf(*model_), freshLayout(expected));
        QCOMPARE(headings(), (QStringList{ "Staff - 2", online() + " - 1", offline() + " - 3" }));
    }

    void aRenameSortsTheMemberAgainAndTheIndexFollows() {
        RosterMember mira = model_->members().value(1);
        mira.displayName = QStringLiteral("Zed");
        model_->applyChanges({ mira }, {});

        QCOMPARE(shown().mid(0, 2), (QStringList{ "rita", "mira" }));
        QCOMPARE(model_->shownNameOf(1), QString("Zed"));
        QCOMPARE(model_->indexOfUser(1).data(UsersTreeModel::ShownNameRole).toString(), QString("Zed"));
        QCOMPARE(model_->indexOfUser(2).data(UsersTreeModel::UsernameRole).toString(), QString("rita"));
    }

    void joiningLeavingAndRolesMatchAFreshBuild() {
        // Kai leaves, Tom joins online, Sam is made staff.
        QJsonObject tom = member(7, "tom");
        tom["presence"] = "dnd";
        RosterMember sam = model_->members().value(3);
        sam.roles = { 10 };
        model_->applyChanges({ RosterMember::fromJson(tom, true), sam }, { 6 });

        QJsonObject expected{ { "activeUsers", QJsonArray{ member(1, "mira", { "10" }), member(2, "rita", { "10" }),
                                                           member(3, "sam", { "10" }), member(4, "ada"), tom } },
                              { "inactiveUsers", QJsonArray{ member(5, "ren") } } };
        QCOMPARE(layoutOf(*model_), freshLayout(expected));
        QVERIFY(!model_->indexOfUser(6).isValid());
        QCOMPARE(model_->indexOfUser(7).data(UsersTreeModel::StatusRole).toInt(), int(UsersTreeModel::UserStatus::DoNotDisturb));
    }

    void aWholeRosterAgainChangesOnlyWhatDiffers() {
        QSignalSpy resets(model_, &QAbstractItemModel::modelReset);
        QSignalSpy changed(model_, &UsersTreeModel::membersChanged);

        model_->updateFromJson(roster());
        QCOMPARE(changed.count(), 0);

        QJsonObject again = roster();
        QJsonArray away = again["inactiveUsers"].toArray();
        QJsonObject ren = away.at(0).toObject();
        ren["customStatus"] = "away for lunch";
        away.replace(0, ren);
        again["inactiveUsers"] = away;
        model_->updateFromJson(again);

        QCOMPARE(resets.count(), 0);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.first().first().value<QSet<quint64>>(), (QSet<quint64>{ 5 }));
        QCOMPARE(model_->indexOfUser(5).data(UsersTreeModel::CustomStatusRole).toString(), QString("away for lunch"));
    }

    void aPictureIsReadFromTheStoreByItsHash() {
        model_->setPictureSource([](const QString& hash) { return hash == QLatin1String("abc") ? QStringLiteral("R0lGOD") : QString(); });
        QSignalSpy changed(model_, &QAbstractItemModel::dataChanged);

        RosterMember ada = model_->members().value(4);
        ada.avatarHash = QStringLiteral("abc");
        model_->applyChanges({ ada }, {});
        QCOMPARE(model_->indexOfUser(4).data(UsersTreeModel::AvatarBase64Role).toString(), QString("R0lGOD"));
        QCOMPARE(model_->indexOfUser(3).data(UsersTreeModel::AvatarBase64Role).toString(), QString());

        // A picture arriving later draws the rows naming it again.
        bool told = false;
        for (const QList<QVariant>& signal : std::as_const(changed))
            told |= signal.at(0).toModelIndex() == model_->indexOfUser(4)
                 && signal.at(2).value<QList<int>>().contains(UsersTreeModel::AvatarBase64Role);
        QVERIFY(told);
    }

    void theOnlineAndOfflineGroupsAreNamedAgainInANewLanguage() {
        model_->item(1)->setData(QStringLiteral("stale"), UsersTreeModel::GroupNameRole);
        model_->item(2)->setData(QStringLiteral("stale"), UsersTreeModel::GroupNameRole);
        model_->retranslate();
        QCOMPARE(online(), UsersTreeModel::tr("label.groupOnline"));
        QCOMPARE(offline(), UsersTreeModel::tr("label.groupOffline"));
        QCOMPARE(model_->item(1)->text(), online() + " - 2");
        QCOMPARE(model_->item(0)->data(UsersTreeModel::GroupNameRole).toString(), QString("Staff"));
    }

    void theMembersSettingsModelChangesRowsInPlace() {
        AdminUserModel admin;
        admin.setRoles(roles());
        admin.updateFromJson(roster());
        QCOMPARE(admin.rowCount(), 6);
        QCOMPARE(admin.entryFor(1)->rank, 5);
        QCOMPARE(admin.entryFor(1)->topRoleName, QString("Staff"));

        QSignalSpy resets(&admin, &QAbstractItemModel::modelReset);
        QSignalSpy changed(&admin, &QAbstractItemModel::dataChanged);
        QSignalSpy removed(&admin, &QAbstractItemModel::rowsRemoved);

        RosterMember sam = RosterMember::fromJson(member(3, "sam"), false);
        admin.applyChanges({ sam, RosterMember::fromJson(member(4, "ada"), true) }, { 6 });

        QCOMPARE(resets.count(), 0);
        QCOMPARE(changed.count(), 1);   // ada is as she was
        QCOMPARE(removed.count(), 1);
        QCOMPARE(admin.rowCount(), 5);
        QVERIFY(!admin.entryFor(3)->online);
        QVERIFY(!admin.entryFor(6));
        QCOMPARE(admin.indexOf(5).data(AdminUserModel::UsernameRole).toString(), QString("ren"));
    }
};

QTEST_MAIN(TestChannelViewers)
#include "tst_channelviewers.moc"
