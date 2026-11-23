/**
 * @file tst_channelpermissions.cpp
 * @brief The Permissions tab of a channel or category in the server settings.
 *
 * What the switches, the private switch, the picker and a move to another
 * category do to the sets as the section holds them, and what it sends:
 * each changed entry once, roles by "roleId" and members by "userId", the
 * ones that give before the ones that take.
 */

#include <QtTest>
#include <QAbstractButton>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeView>
#include <QStandardItemModel>

#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/model/User.h"
#include "src/session/ClientSession.h"
#include "src/ui/pages/settings/server/AdminUserModel.h"
#include "src/ui/sidebar/ChannelTreeRoles.h"
#include "src/ui/pages/settings/server/ChannelPermissionsPane.h"
#include "src/ui/pages/settings/server/ChannelsSection.h"
#include "src/ui/pages/settings/server/SubjectPicker.h"

using namespace synapsys::model;

namespace {
    constexpr quint64 kMod = 10;    ///< The user's own role.
    constexpr quint64 kCrew = 11;   ///< Below it.
    constexpr quint64 kTop = 12;    ///< Above it.
    constexpr quint64 kMe = 5;
    constexpr quint64 kMira = 7;  ///< Holds Crew: below the user.
    constexpr quint64 kAda = 8;   ///< Holds Top: above the user.

    /** @brief Where the section marks a private item for its lock. */
    constexpr int kPrivateRole = Qt::UserRole + 40;

    RoleDef role(quint64 id, const QString& name, int position, quint64 permissions, quint32 color = 0) {
        RoleDef r;
        r.id = id;
        r.name = name;
        r.position = position;
        r.permissions = permissions;
        r.color = color;
        return r;
    }

    Overwrite entry(quint64 id, quint64 allow, quint64 deny, bool member = false) {
        Overwrite w;
        w.id = id;
        w.allow = allow;
        w.deny = deny;
        w.member = member;
        return w;
    }
}

class TestChannelPermissions : public QObject {
    Q_OBJECT

private:
    QStandardItemModel* source_ = nullptr;
    synapsys::session::ClientSession* session_ = nullptr;
    AdminUserModel* members_ = nullptr;
    ChannelsSection* section_ = nullptr;

    /** @brief Text with general and random; Other with memes and a docs channel. */
    void fillSource() {
        auto add = [](QStandardItem* parent, const QString& name, const QString& id, ChannelType type = ChannelType::Text) {
            auto* item = new QStandardItem(name);
            item->setData(id, PersistentIdRole);
            item->setData(static_cast<int>(type), ChannelTypeRole);
            parent->appendRow(item);
            return item;
        };

        QStandardItem* text = add(source_->invisibleRootItem(), "Text", "100");
        add(text, "general", "101");
        add(text, "random", "102");

        QStandardItem* other = add(source_->invisibleRootItem(), "Other", "200");
        add(other, "memes", "201");
        add(other, "handbook", "202", ChannelType::Docs);
    }

    /**
     * @brief The sets as the server sent them: Other lets Crew write, and
     *        random holds its own set, which keeps @everyone from writing.
     */
    void serverSets(QHash<QString, QVector<Overwrite>> extra = {}) {
        QHash<QString, QVector<Overwrite>> sets{
            { synapsys::session::ClientSession::overwriteKey(200, true), { entry(kCrew, SendMessages, 0) } },
            { synapsys::session::ClientSession::overwriteKey(102, false), { entry(kEveryoneRoleId, 0, SendMessages) } },
        };
        for (auto it = extra.cbegin(); it != extra.cend(); ++it) sets.insert(it.key(), it.value());

        session_->setChannelPermissions({}, sets, { 102 }, { { 101, 100 }, { 102, 100 }, { 201, 200 }, { 202, 200 } });
    }

    QTreeView* tree() const { return section_->findChild<QTreeView*>("tree"); }
    QStandardItemModel* working() const { return qobject_cast<QStandardItemModel*>(tree()->model()); }
    QModelIndex category(int row) const { return working()->index(row, 0); }
    QModelIndex channel(int categoryRow, int row) const { return working()->index(row, 0, category(categoryRow)); }

    /** @brief Lets go of the pages the pane has built over. */
    static void settle() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }

    /** @brief A widget of the pane's current page by name; null if it has none. */
    template <typename T> T* shown(const QString& name) const {
        for (T* w : section_->findChildren<T*>(name))
            if (w->isVisibleTo(section_)) return w;
        return nullptr;
    }

    /** @brief Selects an item and shows its Permissions tab. */
    void openPermissions(const QModelIndex& index) {
        tree()->setCurrentIndex(index);
        for (QPushButton* tab : section_->findChildren<QPushButton*>("channelItemTab"))
            if (tab->text() == "tab.permissions") tab->click();
        settle();
    }

    /** @brief Clicks one part of a permission's switch: 0 deny, 1 inherit, 2 allow. */
    bool flip(Permission p, int part) {
        auto* tri = shown<QWidget>(QStringLiteral("permissionSwitch_%1").arg(quint64(p)));
        if (!tri || !tri->isEnabled()) return false;
        QTest::mouseClick(tri, Qt::LeftButton, {}, QPoint(1 + part * 34 + 17, tri->height() / 2));
        settle();
        return true;
    }

    /** @brief Picks a subject on the left by name. */
    bool pickSubject(const QString& name) {
        for (QAbstractButton* row : section_->findChildren<QAbstractButton*>("permissionSubject"))
            if (row->isVisibleTo(section_) && row->accessibleName() == name) {
                row->click();
                settle();
                return true;
            }
        return false;
    }

    /** @return The names the open picker offers. */
    QStringList offered() const {
        QStringList out;
        auto* picker = section_->findChild<SubjectPicker*>();
        if (!picker || !picker->isVisible()) return out;
        auto* list = picker->findChild<QListWidget*>("rolePickerList");
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->flags() != Qt::NoItemFlags) out << list->item(i)->toolTip();
        return out;
    }

    /** @brief Ticks the named ones in the open picker and adds them. */
    bool tickAndAdd(const QStringList& names) {
        auto* picker = section_->findChild<SubjectPicker*>();
        if (!picker || !picker->isVisible()) return false;
        auto* list = picker->findChild<QListWidget*>("rolePickerList");
        for (const QString& name : names) {
            bool found = false;
            for (int i = 0; i < list->count() && !found; ++i)
                if (list->item(i)->toolTip().contains(name)) {
                    QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(i)).center());
                    found = true;
                }
            if (!found) return false;
        }
        picker->findChild<QPushButton*>("subjectPickerAdd")->click();
        settle();
        return true;
    }

    /** @brief Saves, and returns the operations it sent. */
    QJsonArray save() {
        QSignalSpy sent(section_, &ChannelsSection::requestChannelUpdate);
        section_->findChild<QPushButton*>("btnSave")->click();
        if (sent.count() != 1) return {};
        return QJsonDocument::fromJson(sent.first().at(0).toByteArray()).object().value("ops").toArray();
    }

    /** @return A notice or question the section opened, by what it says; null for none. */
    QMessageBox* box(const QString& text) const {
        for (QMessageBox* b : section_->window()->findChildren<QMessageBox*>())
            if (b->text() == text) return b;
        return nullptr;
    }

private slots:
    void init() {
        source_ = new QStandardItemModel;
        fillSource();

        session_ = new synapsys::session::ClientSession;
        User me(kMe, "me");
        me.setRoles({ kMod });
        session_->setUser(me);
        RoleDef divider = role(13, "ABOUT", 4, 0);
        divider.divider = true;
        session_->setRoles({
            role(kEveryoneRoleId, "@everyone", 0, ViewChannel | SendMessages | AttachFiles),
            role(kOwnerRoleId, "Owner", kOwnerPosition, kAllPermissions),
            role(kTop, "Top", 9, 0, 0xd32f2f),
            role(kMod, "Mod", 5, ManageChannels | ManagePermissions | ViewChannel | SendMessages | AttachFiles | PinMessages),
            divider,
            role(kCrew, "Crew", 3, 0, 0x7b5ea7),
        });
        serverSets();

        // The roster: mira below the user, ada above, the owner, and the user.
        members_ = new AdminUserModel;
        members_->setRoles(session_->roles());
        const auto user = [](quint64 id, const QString& name, quint64 held) {
            return QJsonObject{ { "userId", QString::number(id) }, { "username", name },
                                { "roles", QJsonArray{ QString::number(held) } } };
        };
        members_->updateFromJson(QJsonObject{ { "activeUsers", QJsonArray{
            user(kMira, "mira", kCrew), user(kAda, "ada", kTop), user(9, "boss", kOwnerRoleId), user(kMe, "me", kMod) } } });

        section_ = new ChannelsSection(source_, session_, members_);
        section_->resize(1100, 900);
        section_->show();
        QVERIFY(QTest::qWaitForWindowExposed(section_));
    }

    void cleanup() {
        delete section_;
        delete members_;
        delete session_;
        delete source_;
        settle();
    }

    void editingASyncedChannelGivesItACopy() {
        openPermissions(channel(0, 0));
        QVERIFY(!shown<QPushButton>("btnSyncPermissions"));

        // @everyone may no longer write in general: it now holds a set of its own.
        QVERIFY(flip(SendMessages, 0));
        QVERIFY(shown<QPushButton>("btnSyncPermissions"));
        QVERIFY(section_->hasUnsavedChanges());

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        const QJsonObject op = ops.at(0).toObject();
        QCOMPARE(op.value("type").toString(), QString("set_permissions"));
        QCOMPARE(op.value("kind").toString(), QString("channel"));
        QCOMPARE(op.value("id").toString(), QString("101"));
        QCOMPARE(op.value("roleId").toString(), QString::number(kEveryoneRoleId));
        QVERIFY(!op.contains("userId"));
        QCOMPARE(op.value("allow").toString(), QString("0"));
        QCOMPARE(op.value("deny").toString(), QString::number(quint64(SendMessages)));
    }

    void repeatedEditsOfOneSubjectCollapse() {
        openPermissions(channel(0, 0));
        QVERIFY(flip(SendMessages, 0));
        QVERIFY(flip(SendMessages, 2));
        QVERIFY(flip(AttachFiles, 0));

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        QCOMPARE(ops.at(0).toObject().value("allow").toString(), QString::number(quint64(SendMessages)));
        QCOMPARE(ops.at(0).toObject().value("deny").toString(), QString::number(quint64(AttachFiles)));
    }

    void anEditTakenBackStillLeavesItsOwnCopy() {
        // Changed and changed back: it says what the category says, as a copy of its own.
        openPermissions(channel(0, 0));
        QVERIFY(flip(SendMessages, 0));
        QVERIFY(flip(SendMessages, 1));
        QVERIFY(shown<QPushButton>("btnSyncPermissions"));

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        QCOMPARE(ops.at(0).toObject().value("type").toString(), QString("detach_permissions"));
        QCOMPARE(ops.at(0).toObject().value("id").toString(), QString("101"));
    }

    void syncingFollowsTheCategoryAgain() {
        openPermissions(channel(0, 1));
        auto* sync = shown<QPushButton>("btnSyncPermissions");
        QVERIFY(sync);
        sync->click();
        settle();
        QVERIFY(!shown<QPushButton>("btnSyncPermissions"));

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        QCOMPARE(ops.at(0).toObject().value("type").toString(), QString("sync_permissions"));
        QCOMPARE(ops.at(0).toObject().value("id").toString(), QString("102"));
        QVERIFY(!ops.at(0).toObject().contains("kind"));
    }

    void thePickerOffersOnlyWhoTheUserMaySetAndMembersGoByUserId() {
        openPermissions(category(1));
        auto* plus = shown<QAbstractButton>("btnAddSubject");
        QVERIFY(plus);
        plus->click();

        // Crew is listed already; Mod is the user's own, Top above it; no divider, owner or @everyone.
        // Of the members, only mira is below the user.
        QTRY_COMPARE(offered().size(), 1);
        QVERIFY(offered().first().contains("mira"));

        // Listed with nothing set, then allowed to see the category.
        QVERIFY(tickAndAdd({ "mira" }));
        QVERIFY(flip(ViewChannel, 2));

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        const QJsonObject op = ops.at(0).toObject();
        QCOMPARE(op.value("kind").toString(), QString("category"));
        QCOMPARE(op.value("id").toString(), QString("200"));
        QCOMPARE(op.value("userId").toString(), QString::number(kMira));
        QVERIFY(!op.contains("roleId"));
        QCOMPARE(op.value("allow").toString(), QString::number(quint64(ViewChannel)));
    }

    void makingACategoryPrivateAllowsTheChosenFirst() {
        openPermissions(category(0));
        auto* toggle = shown<QAbstractButton>("privateSwitch");
        QVERIFY(toggle && toggle->isEnabled());
        toggle->click();
        settle();

        // Who may still see it is picked at once.
        QTRY_VERIFY(offered().join(',').contains("Crew"));
        QVERIFY(tickAndAdd({ "Crew" }));

        // The user holds Mod, not Crew: they are told they would lose sight of it.
        QTRY_VERIFY(box("messageBox.loseSight.body"));

        // Locked in the tree, and so is general, which follows it; random has its own set.
        QVERIFY(category(0).data(kPrivateRole).toBool());
        QVERIFY(channel(0, 0).data(kPrivateRole).toBool());
        QVERIFY(!channel(0, 1).data(kPrivateRole).toBool());

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 2);
        QCOMPARE(ops.at(0).toObject().value("roleId").toString(), QString::number(kCrew));
        QCOMPARE(ops.at(0).toObject().value("allow").toString(), QString::number(quint64(ViewChannel)));
        QCOMPARE(ops.at(1).toObject().value("roleId").toString(), QString::number(kEveryoneRoleId));
        QCOMPARE(ops.at(1).toObject().value("deny").toString(), QString::number(quint64(ViewChannel)));
    }

    void turningPrivateOffKeepsTheOtherBits() {
        // Other keeps @everyone out and from pinging; the user holds the View Channel it needs through Mod.
        serverSets({ { synapsys::session::ClientSession::overwriteKey(200, true),
                       { entry(kEveryoneRoleId, 0, ViewChannel | MentionEveryone), entry(kMod, ViewChannel, 0) } } });
        QCoreApplication::processEvents();
        QVERIFY(category(1).data(kPrivateRole).toBool());

        openPermissions(category(1));
        auto* toggle = shown<QAbstractButton>("privateSwitch");
        QVERIFY(toggle && toggle->isChecked());
        toggle->click();
        settle();
        QVERIFY(!category(1).data(kPrivateRole).toBool());

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        QCOMPARE(ops.at(0).toObject().value("roleId").toString(), QString::number(kEveryoneRoleId));
        QCOMPARE(ops.at(0).toObject().value("deny").toString(), QString::number(quint64(MentionEveryone)));
    }

    void onlyWhatTheUserHoldsCanBeChanged() {
        openPermissions(channel(0, 0));
        QVERIFY(shown<QWidget>(QStringLiteral("permissionSwitch_%1").arg(quint64(SendMessages)))->isEnabled());
        QVERIFY(!shown<QWidget>(QStringLiteral("permissionSwitch_%1").arg(quint64(MentionEveryone)))->isEnabled());
    }

    void aRoleAboveTheUsersIsReadOnly() {
        serverSets({ { synapsys::session::ClientSession::overwriteKey(200, true),
                       { entry(kCrew, SendMessages, 0), entry(kTop, 0, AttachFiles) } } });
        QCoreApplication::processEvents();

        openPermissions(category(1));
        QVERIFY(pickSubject("Top"));
        QVERIFY(!shown<QWidget>(QStringLiteral("permissionSwitch_%1").arg(quint64(SendMessages)))->isEnabled());
        QVERIFY(!shown<QPushButton>("btnRemoveSubject")->isEnabled());

        // Crew, below, can be taken off the list: its entry goes.
        QVERIFY(pickSubject("Crew"));
        shown<QPushButton>("btnRemoveSubject")->click();
        settle();

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        QCOMPARE(ops.at(0).toObject().value("type").toString(), QString("clear_permissions"));
        QCOMPARE(ops.at(0).toObject().value("roleId").toString(), QString::number(kCrew));
    }

    void aChannelOffersWhatItsKindHas() {
        openPermissions(channel(1, 1));
        // A docs channel: pages, and sending as commenting on them; no mentions, no events.
        QVERIFY(shown<QWidget>(QStringLiteral("permissionSwitch_%1").arg(quint64(CreatePages))));
        QVERIFY(shown<QWidget>(QStringLiteral("permissionSwitch_%1").arg(quint64(SendMessages))));
        QVERIFY(!shown<QWidget>(QStringLiteral("permissionSwitch_%1").arg(quint64(MentionEveryone))));
        QVERIFY(!shown<QWidget>(QStringLiteral("permissionSwitch_%1").arg(quint64(CreateEvents))));
    }

    void aMoveToADifferentCategoryAsksAndCanFollow() {
        // general follows Text, which says nothing; Other lets Crew write.
        QVERIFY(section_->moveItem(channel(0, 0), category(1), 0));
        QMessageBox* question = nullptr;
        for (QMessageBox* b : section_->window()->findChildren<QMessageBox*>())
            if (b->text() == "messageBox.moveSync.body") question = b;
        QVERIFY(question);

        QAbstractButton* follow = nullptr;
        for (QAbstractButton* b : question->buttons())
            if (question->buttonRole(b) == QMessageBox::AcceptRole) follow = b;
        QVERIFY(follow);
        follow->click();
        settle();

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        QCOMPARE(ops.at(0).toObject().value("type").toString(), QString("set_layout"));
        QCOMPARE(ops.at(0).toObject().value("sync").toArray(), (QJsonArray{ "101" }));
    }

    void aMoveKeepsWhatAppliedByDefault() {
        QVERIFY(section_->moveItem(channel(0, 0), category(1), 0));
        QMessageBox* question = box("messageBox.moveSync.body");
        QVERIFY(question);
        question->escapeButton()->click();
        settle();

        // It holds Text's set as its own now: no lock, nothing more to send than the order.
        openPermissions(channel(1, 0));
        QVERIFY(shown<QPushButton>("btnSyncPermissions"));
        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        QVERIFY(!ops.at(0).toObject().contains("sync"));
    }

    void aChannelMadeHereIsEditedByItsClientId() {
        auto* made = new QStandardItem("fresh");
        made->setData("temp-fresh", PersistentIdRole);
        made->setData(static_cast<int>(ChannelType::Text), ChannelTypeRole);
        working()->itemFromIndex(category(0))->appendRow(made);

        openPermissions(channel(0, 2));
        QVERIFY(flip(AttachFiles, 0));

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        QCOMPARE(ops.at(0).toObject().value("client_id").toString(), QString("temp-fresh"));
        QVERIFY(!ops.at(0).toObject().contains("id"));
    }

    void discardingDropsThePermissionChanges() {
        openPermissions(channel(0, 0));
        QVERIFY(flip(SendMessages, 0));
        QVERIFY(section_->hasUnsavedChanges());

        section_->findChild<QPushButton*>("btnDiscard")->click();
        settle();
        QVERIFY(!section_->hasUnsavedChanges());
        QCOMPARE(tree()->currentIndex(), channel(0, 0));
        QVERIFY(!shown<QPushButton>("btnSyncPermissions"));
    }

    void openingTheSectionTwiceInARow() {
        // A second section on the same tree and login, the first one gone while its picker is open.
        openPermissions(category(1));
        shown<QAbstractButton>("btnAddSubject")->click();
        delete section_;
        section_ = new ChannelsSection(source_, session_, members_);
        section_->show();
        QVERIFY(QTest::qWaitForWindowExposed(section_));

        openPermissions(channel(0, 0));
        QVERIFY(flip(SendMessages, 0));
        QCOMPARE(save().size(), 1);
    }
};

QTEST_MAIN(TestChannelPermissions)
#include "tst_channelpermissions.moc"
