/**
 * @file tst_channellayout.cpp
 * @brief Putting categories and channels in order in the server settings.
 *
 * Where the arrows take an item, who may make which move, and what the
 * section sends once something has moved.
 */

#include <QtTest>
#include <QButtonGroup>
#include <QInputDialog>
#include <QLineEdit>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QPushButton>
#include <QToolButton>
#include <QTreeView>
#include <QStandardItemModel>

#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/model/User.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/dialogs/CreateChannelDialog.h"
#include "src/ui/pages/server/ChannelsSection.h"

using namespace synapsys::model;

class TestChannelLayout : public QObject {
    Q_OBJECT

private:
    QStandardItemModel* source_ = nullptr;
    synapsys::session::ClientSession* session_ = nullptr;
    ChannelsSection* section_ = nullptr;

    /** @brief The server's tree: two categories, the first with two channels. */
    void fillSource() {
        source_->clear();
        auto add = [](QStandardItem* parent, const QString& name, const QString& id) {
            auto* item = new QStandardItem(name);
            item->setData(id, PersistentIdRole);
            parent->appendRow(item);
            return item;
        };

        QStandardItem* text = add(source_->invisibleRootItem(), "Text", "100");
        add(text, "general", "101");
        add(text, "random", "102");

        QStandardItem* other = add(source_->invisibleRootItem(), "Other", "200");
        add(other, "memes", "201");
    }

    /** @brief The logged-in account holds what @everyone is given here. */
    void grant(quint64 permissions) {
        RoleDef everyone;
        everyone.id = kEveryoneRoleId;
        everyone.name = "@everyone";
        everyone.permissions = permissions;

        session_->setRoles({ everyone });
    }

    QTreeView* tree() const { return section_->findChild<QTreeView*>("tree"); }
    QToolButton* up() const { return section_->findChild<QToolButton*>("btnMoveUp"); }
    QToolButton* down() const { return section_->findChild<QToolButton*>("btnMoveDown"); }
    QStandardItemModel* working() const { return qobject_cast<QStandardItemModel*>(tree()->model()); }

    /** @brief The names in the section's tree, category by category. */
    QStringList layout() const {
        QStringList out;
        for (int r = 0; r < working()->rowCount(); ++r) {
            QStringList names;
            for (int c = 0; c < working()->item(r)->rowCount(); ++c) names << working()->item(r)->child(c)->text();
            out << working()->item(r)->text() + ":" + names.join(',');
        }
        return out;
    }

    QModelIndex category(int row) const { return working()->index(row, 0); }
    QModelIndex channel(int categoryRow, int row) const { return working()->index(row, 0, category(categoryRow)); }

    /** @brief Answers the name the section asked for, and lets the overlay go. */
    bool answer(const QString& text) {
        auto* input = section_->window()->findChild<QInputDialog*>();
        if (!input) return false;

        input->setTextValue(text);
        input->accept();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return true;
    }

    /** @brief Fills in the Create channel dialog the section opened, and creates. */
    bool create(const QString& name, synapsys::model::ChannelType type = synapsys::model::ChannelType::Text) {
        auto* dialog = section_->window()->findChild<CreateChannelDialog*>();
        if (!dialog) return false;
        auto* group = dialog->findChild<QButtonGroup*>();
        if (!group || !group->button(static_cast<int>(type))) return false;

        group->button(static_cast<int>(type))->click();
        dialog->findChild<QLineEdit*>()->setText(name);
        dialog->accept();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return true;
    }

    /** @brief Saves, and returns the operations it sent. */
    QJsonArray save() {
        QSignalSpy sent(section_, &ChannelsSection::requestChannelUpdate);
        section_->findChild<QPushButton*>("btnSave")->click();
        if (sent.count() != 1) return {};
        return QJsonDocument::fromJson(sent.first().at(0).toByteArray()).object().value("ops").toArray();
    }

private slots:
    void init() {
        source_ = new QStandardItemModel;
        fillSource();

        session_ = new synapsys::session::ClientSession;
        User user;
        user.setRoles({ kEveryoneRoleId });
        session_->setUser(user);
        grant(ManageChannels | ManagePermissions | ViewChannel);

        section_ = new ChannelsSection(source_, session_);
        section_->resize(420, 400);
        section_->show();
        QVERIFY(QTest::qWaitForWindowExposed(section_));
    }

    void cleanup() {
        delete section_;
        delete session_;
        delete source_;
    }

    void selectItemPicksTheCategoryOrChannelByItsId() {
        // As the channel list's menu opens the section: the item picked, the buttons for it.
        QVERIFY(section_->selectItem(201, false));
        QCOMPARE(tree()->currentIndex(), channel(1, 0));

        QVERIFY(section_->selectItem(100, true));
        QCOMPARE(tree()->currentIndex(), category(0));

        // A category's id is not a channel's, nor the other way round; nothing unknown is picked.
        QVERIFY(!section_->selectItem(100, false));
        QVERIFY(!section_->selectItem(101, true));
        QVERIFY(!section_->selectItem(999, false));
        QCOMPARE(tree()->currentIndex(), category(0));
    }

    void channelsReorderWithinTheirCategory() {
        QCOMPARE(layout(), (QStringList{ "Text:general,random", "Other:memes" }));
        QVERIFY(!section_->hasUnsavedChanges());

        // Below random, counted before general leaves.
        QVERIFY(section_->moveItem(channel(0, 0), category(0), 2));
        QCOMPARE(layout(), (QStringList{ "Text:random,general", "Other:memes" }));
        QVERIFY(section_->hasUnsavedChanges());

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        const QJsonObject op = ops.at(0).toObject();
        QCOMPARE(op.value("type").toString(), QString("set_layout"));

        const QJsonArray sent = op.value("layout").toArray();
        QCOMPARE(sent.size(), 2);
        QCOMPARE(sent.at(0).toObject().value("category").toString(), QString("100"));
        QCOMPARE(sent.at(0).toObject().value("channels").toArray(), (QJsonArray{ "102", "101" }));
        QCOMPARE(sent.at(1).toObject().value("channels").toArray(), (QJsonArray{ "201" }));
    }

    void aChannelsThreadsStayOutOfTheEditor() {
        // The live tree shows threads under their channels; the editor edits categories and channels.
        cleanup();
        source_ = new QStandardItemModel;
        fillSource();

        auto* thread = new QStandardItem("a thread");
        thread->setData("901", PersistentIdRole);
        source_->item(0)->child(0)->appendRow(thread);
        QVERIFY(isThreadRow(source_->index(0, 0, source_->index(0, 0, source_->index(0, 0)))));
        QVERIFY(!isThreadRow(source_->index(0, 0, source_->index(0, 0))));

        session_ = new synapsys::session::ClientSession;
        User user;
        user.setRoles({ kEveryoneRoleId });
        session_->setUser(user);
        grant(ManageChannels | ManagePermissions | ViewChannel);
        section_ = new ChannelsSection(source_, session_);

        QCOMPARE(working()->item(0)->child(0)->rowCount(), 0);
        QVERIFY(section_->moveItem(channel(0, 0), category(0), 2));

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        QCOMPARE(ops.at(0).toObject().value("layout").toArray().at(0).toObject().value("channels").toArray(),
                 (QJsonArray{ "102", "101" }));
    }

    void droppingAnItemWhereItIsChangesNothing() {
        QVERIFY(!section_->moveItem(channel(0, 0), category(0), 0));
        QVERIFY(!section_->moveItem(channel(0, 0), category(0), 1));
        QVERIFY(!section_->moveItem(category(1), QModelIndex(), 2));
        QVERIFY(!section_->hasUnsavedChanges());
    }

    void categoriesStayAmongCategoriesAndChannelsInOne() {
        QVERIFY(section_->moveItem(category(1), QModelIndex(), 0));
        QCOMPARE(layout(), (QStringList{ "Other:memes", "Text:general,random" }));

        // Their channels go with them, and the tree stays two levels deep.
        QVERIFY(!section_->canMove(category(0), category(1)));
        QVERIFY(!section_->canMove(channel(0, 0), QModelIndex()));
        QVERIFY(!section_->canMove(channel(1, 0), channel(1, 1)));
    }

    void movingToAnotherCategoryNeedsOnlyManageChannels() {
        grant(ManageChannels | ViewChannel);

        // It keeps what applied to it, so arranging is all it takes.
        QVERIFY(section_->canMove(channel(0, 0), category(1)));
        QVERIFY(section_->moveItem(channel(0, 0), category(1), 1));
        QCOMPARE(layout(), (QStringList{ "Text:random", "Other:memes,general" }));

        // Without Manage Permissions it never follows the new category, and nobody is asked.
        QVERIFY(!section_->window()->findChild<QMessageBox*>());
        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        QCOMPARE(ops.at(0).toObject().value("layout").toArray().at(1).toObject().value("channels").toArray(),
                 (QJsonArray{ "201", "101" }));
        QVERIFY(!ops.at(0).toObject().contains("sync"));
    }

    void aMovedChannelFollowsACategoryWithTheSameSettings() {
        // Neither category says anything: following the new one changes nothing, so it does.
        QVERIFY(section_->moveItem(channel(0, 0), category(1), 1));
        QVERIFY(!section_->window()->findChild<QMessageBox*>());

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        QCOMPARE(ops.at(0).toObject().value("sync").toArray(), (QJsonArray{ "101" }));
    }

    void nothingMovesWithoutManageChannels() {
        grant(ManagePermissions | ViewChannel);

        QVERIFY(!section_->canMove(channel(0, 0), category(0)));
        QVERIFY(!section_->canMove(category(1), QModelIndex()));
        QVERIFY(!section_->moveItem(category(1), QModelIndex(), 0));
    }

    void aChannelNotMadeYetMovesWithManageChannelsAlone() {
        grant(ManageChannels | ViewChannel);

        // Made in Text through the working tree, as onAddChannel does it.
        auto* made = new QStandardItem("new");
        made->setData("temp-made", PersistentIdRole);
        working()->itemFromIndex(category(0))->appendRow(made);

        // Not one of the server's: Manage Channels is enough to move it anywhere.
        QVERIFY(section_->canMove(channel(0, 2), category(1)));
    }

    void aChannelIsMadeAsTheKindPicked() {
        tree()->setCurrentIndex(category(0));
        section_->findChild<QPushButton*>("btnAddChannel")->click();

        // Every kind is offered.
        auto* dialog = section_->window()->findChild<CreateChannelDialog*>();
        QVERIFY(dialog);
        QVERIFY(dialog->findChild<QButtonGroup*>()->button(static_cast<int>(synapsys::model::ChannelType::Voice)));
        QVERIFY(dialog->findChild<QButtonGroup*>()->button(static_cast<int>(synapsys::model::ChannelType::Scheduling)));

        QVERIFY(create("talk", synapsys::model::ChannelType::Voice));
        QCOMPARE(channel(0, 2).data(ChannelTypeRole).toInt(), static_cast<int>(synapsys::model::ChannelType::Voice));

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        QCOMPARE(ops.at(0).toObject().value("name").toString(), QString("talk"));
        QCOMPARE(ops.at(0).toObject().value("channel_type").toString(), QString("voice"));
    }

    void createsComeFirstAndInTheCategoryTheChannelIsIn() {
        // Through the buttons, as a user would: a category, then a channel in Text.
        auto* tree = this->tree();
        tree->setCurrentIndex(category(0));
        section_->findChild<QPushButton*>("btnAddChannel")->click();
        QVERIFY(create("fresh"));
        QCOMPARE(layout().first(), QString("Text:general,random,fresh"));

        // Then into Other, and Other above Text.
        QVERIFY(section_->moveItem(channel(0, 2), category(1), 0));
        QVERIFY(section_->moveItem(category(1), QModelIndex(), 0));
        QCOMPARE(layout(), (QStringList{ "Other:fresh,memes", "Text:general,random" }));

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 2);
        QCOMPARE(ops.at(0).toObject().value("type").toString(), QString("create_channel"));
        QCOMPARE(ops.at(0).toObject().value("channel_type").toString(), QString("text"));
        // Made where it is now, not where it was made, so it never inherits Text.
        QCOMPARE(ops.at(0).toObject().value("category_id").toString(), QString("200"));
        const QString tempId = ops.at(0).toObject().value("client_id").toString();

        QCOMPARE(ops.at(1).toObject().value("type").toString(), QString("set_layout"));
        const QJsonArray sent = ops.at(1).toObject().value("layout").toArray();
        QCOMPARE(sent.at(0).toObject().value("category").toString(), QString("200"));
        QCOMPARE(sent.at(0).toObject().value("channels").toArray(), (QJsonArray{ tempId, "201" }));

        // Saved: the new channel takes its real id, and nothing is left to send.
        section_->onSaved({ { tempId, 555 } });
        QCOMPARE(working()->itemFromIndex(channel(0, 0))->data(PersistentIdRole).toString(), QString("555"));
        QVERIFY(!section_->hasUnsavedChanges());
    }

    void deletingACategoryTakesWhatWasMadeInItOutOfTheBatch() {
        // A channel made in Other and renamed, then Other deleted.
        tree()->setCurrentIndex(category(1));
        section_->findChild<QPushButton*>("btnAddChannel")->click();
        QVERIFY(create("doomed"));
        QCOMPARE(layout().last(), QString("Other:memes,doomed"));

        tree()->setCurrentIndex(channel(1, 1));
        auto* name = section_->findChild<QLineEdit*>("channelNameEdit");
        QVERIFY(name);
        name->selectAll();
        QTest::keyClicks(name, "renamed");
        QCOMPARE(layout().last(), QString("Other:memes,renamed"));

        const QString doomed = working()->itemFromIndex(channel(1, 1))->data(PersistentIdRole).toString();
        QVERIFY(doomed.startsWith("temp-"));

        tree()->setCurrentIndex(category(1));
        section_->findChild<QPushButton*>("btnDelete")->click();
        auto* box = section_->window()->findChild<QMessageBox*>();
        QVERIFY(box);
        box->button(QMessageBox::Yes)->click();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(layout(), (QStringList{ "Text:general,random" }));

        // Only the delete is sent: no create, and no rename of something not made.
        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 1);
        QCOMPARE(ops.at(0).toObject().value("type").toString(), QString("delete_category"));

        // An answer naming the channel anyway touches nothing that is gone:
        // its item went with the category's.
        section_->onSaved({ { doomed, 9 } });
        QVERIFY(!section_->hasUnsavedChanges());
    }

    void movedChannelsAreInTheirNewCategoryBeforeTheOldOneIsDeleted() {
        // Both channels of Text go to Other, then Text is deleted: the server
        // deletes a category with the channels it still holds, so the moves
        // must be in by then.
        QVERIFY(section_->moveItem(channel(0, 0), category(1), 0));
        QVERIFY(section_->moveItem(channel(0, 0), category(1), 0));
        QCOMPARE(layout(), (QStringList{ "Text:", "Other:random,general,memes" }));

        tree()->setCurrentIndex(category(0));
        section_->findChild<QPushButton*>("btnDelete")->click();
        auto* box = section_->window()->findChild<QMessageBox*>();
        QVERIFY(box);
        box->button(QMessageBox::Yes)->click();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 2);
        QCOMPARE(ops.at(0).toObject().value("type").toString(), QString("set_layout"));
        QCOMPARE(ops.at(1).toObject().value("type").toString(), QString("delete_category"));
        QCOMPARE(ops.at(1).toObject().value("id").toString(), QString("100"));
    }

    void anAnswerNobodyWaitedForChangesNothing() {
        // Edited here, not saved; then another admin's batch is answered.
        QVERIFY(section_->moveItem(channel(0, 0), category(0), 2));
        QCOMPARE(layout(), (QStringList{ "Text:random,general", "Other:memes" }));
        section_->onSaved({});

        // The server's tree is still the server's, and the edit is still here.
        QCOMPARE(source_->item(0)->child(0)->text(), QString("general"));
        QVERIFY(section_->hasUnsavedChanges());

        section_->onSaveFailed();
        QVERIFY(section_->hasUnsavedChanges());
        QCOMPARE(layout(), (QStringList{ "Text:random,general", "Other:memes" }));
        QVERIFY(!section_->window()->findChild<QMessageBox*>());
    }

    void aFailedSaveShowsWhatTheServerHas() {
        QVERIFY(section_->moveItem(channel(0, 0), category(0), 2));
        QCOMPARE(save().size(), 1);

        // Refused, part applied: what the server sends again is what it has,
        // and nothing kept here is sent a second time.
        source_->item(0)->child(0)->setText("general-renamed");
        section_->onSaveFailed();
        QCoreApplication::processEvents();
        QVERIFY(!section_->hasUnsavedChanges());
        QVERIFY(section_->isEnabled());
        QCOMPARE(layout(), (QStringList{ "Text:general-renamed,random", "Other:memes" }));

        // And says so.
        auto* box = section_->window()->findChild<QMessageBox*>();
        QVERIFY(box);
        QCOMPARE(box->text(), QString("messageBox.channelSaveFailed.body"));
        box->button(QMessageBox::Ok)->click();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

        // Nothing left to save.
        QSignalSpy sent(section_, &ChannelsSection::requestChannelUpdate);
        section_->findChild<QPushButton*>("btnSave")->click();
        QCOMPARE(sent.count(), 0);
    }

    void theArrowsMoveAChannelAlongAndIntoTheNextCategory() {
        tree()->setCurrentIndex(channel(0, 0));

        // general is first in Text, and Text is the first category.
        QVERIFY(!up()->isEnabled());
        QVERIFY(down()->isEnabled());
        down()->click();
        QCOMPARE(layout(), (QStringList{ "Text:random,general", "Other:memes" }));

        // Still the one selected, now last in Text: down goes into Other, at the top.
        QCOMPARE(tree()->currentIndex(), channel(0, 1));
        down()->click();
        QCOMPARE(layout(), (QStringList{ "Text:random", "Other:general,memes" }));
        QCOMPARE(tree()->currentIndex(), channel(1, 0));

        // And up from the top of Other is the end of Text again.
        up()->click();
        QCOMPARE(layout(), (QStringList{ "Text:random,general", "Other:memes" }));
        QVERIFY(section_->hasUnsavedChanges());
    }

    void theArrowsSwapCategories() {
        tree()->setCurrentIndex(category(0));
        QVERIFY(!up()->isEnabled());

        down()->click();
        QCOMPARE(layout(), (QStringList{ "Other:memes", "Text:general,random" }));
        QCOMPARE(tree()->currentIndex(), category(1));
        QVERIFY(!down()->isEnabled());

        up()->click();
        QCOMPARE(layout(), (QStringList{ "Text:general,random", "Other:memes" }));
    }

    void theArrowsCrossCategoriesWithManageChannelsAlone() {
        grant(ManageChannels | ViewChannel);
        tree()->setCurrentIndex(channel(0, 1));
        // random is last in Text: on into Other keeps its permissions, so it may.
        QVERIFY(up()->isEnabled());
        QVERIFY(down()->isEnabled());

        // memes is first in Other: up into Text; nowhere further down.
        tree()->setCurrentIndex(channel(1, 0));
        QVERIFY(up()->isEnabled());
        QVERIFY(!down()->isEnabled());

        // Without Manage Channels, nothing moves at all.
        grant(ManagePermissions | ViewChannel);
        tree()->setCurrentIndex(channel(0, 0));
        QVERIFY(!up()->isEnabled());
        QVERIFY(!down()->isEnabled());

        tree()->setCurrentIndex(category(0));
        QVERIFY(!down()->isEnabled());
    }

    void nothingSelectedNothingMoves() {
        tree()->setCurrentIndex(QModelIndex());
        QVERIFY(!up()->isEnabled());
        QVERIFY(!down()->isEnabled());
    }
};

QTEST_MAIN(TestChannelLayout)
#include "tst_channellayout.moc"
