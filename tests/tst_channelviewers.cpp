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

using namespace synapsys::model;
using Filter = ChannelViewersProxy::Filter;

namespace {
    QJsonObject member(quint64 id, const QString& name, const QJsonArray& roles = {}) {
        return { { "userId", QString::number(id) }, { "username", name }, { "roles", roles } };
    }

    /** @brief Two staff and two members online, two offline. */
    QJsonObject roster(const QJsonArray& extraOnline = {}) {
        QJsonArray online{ member(1, "misato", { "10" }), member(2, "ritsuko", { "10" }),
                           member(3, "shinji"), member(4, "asuka") };
        for (const QJsonValue& v : extraOnline) online.append(v);
        return { { "activeUsers", online },
                 { "inactiveUsers", QJsonArray{ member(5, "rei"), member(6, "kaworu") } } };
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
        QCOMPARE(shown(), (QStringList{ "misato", "ritsuko", "asuka", "shinji", "kaworu", "rei" }));
        QCOMPARE(headings(), (QStringList{ "Staff - 2", online() + " - 2", offline() + " - 2" }));
    }

    void onlyViewersAreListedAndCounted() {
        proxy_->setFilter(filter(Filter::Mode::Viewers, { 1, 2 }));

        QCOMPARE(shown(), (QStringList{ "misato", "ritsuko" }));
        QCOMPARE(headings(), (QStringList{ "Staff - 2" }));

        // Groups left empty stay in the model, and say no count.
        QCOMPARE(proxy_->rowCount(), 3);
        QCOMPARE(proxy_->index(1, 0).data().toString(), online());
    }

    void everyoneButTheHiddenIsListed() {
        proxy_->setFilter(filter(Filter::Mode::Hidden, { 3, 5 }));

        QCOMPARE(shown(), (QStringList{ "misato", "ritsuko", "asuka", "kaworu" }));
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
        model_->updateFromJson(roster({ member(7, "toji") }));
        QVERIFY(shown().contains("toji"));
        QCOMPARE(headings(), (QStringList{ "Staff - 2", online() + " - 2", offline() + " - 2" }));

        // Only some: not one of them until the server says so.
        proxy_->setFilter(filter(Filter::Mode::Viewers, { 1, 3 }));
        QVERIFY(!shown().contains("toji"));
        QCOMPARE(headings(), (QStringList{ "Staff - 1", online() + " - 1" }));
    }

    void theModelStillKnowsEveryone() {
        // A card or a mention finds someone who cannot see the channel.
        proxy_->setFilter(filter(Filter::Mode::Viewers, { 1 }));
        QVERIFY(model_->indexOfUser(5).isValid());
        QCOMPARE(model_->shownNameOf(3), QString("shinji"));
    }
};

QTEST_MAIN(TestChannelViewers)
#include "tst_channelviewers.moc"
