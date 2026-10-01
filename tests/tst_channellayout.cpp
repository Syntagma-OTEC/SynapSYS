/**
 * @file tst_channellayout.cpp
 * @brief Arranging categories and channels in the server settings by dragging.
 *
 * Where a drop lands, who may make which move, and what the section sends
 * once something has moved. The drag itself is the platform's; what it
 * ends in is a move the section is asked for, and that is tested here.
 */

#include <QtTest>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QStandardItemModel>

#include "src/model/Role.h"
#include "src/model/User.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/views/ChannelTreeView.h"
#include "src/ui/pages/server/ChannelLayoutView.h"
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

    ChannelLayoutView* tree() const { return section_->findChild<ChannelLayoutView*>("tree"); }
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

    void movingToAnotherCategoryNeedsManagePermissions() {
        grant(ManageChannels | ViewChannel);
        // It would take on the other category's permissions.
        QVERIFY(!section_->canMove(channel(0, 0), category(1)));
        QVERIFY(!section_->moveItem(channel(0, 0), category(1), 0));
        // Reordering is still allowed, and so is the order of the categories.
        QVERIFY(section_->canMove(channel(0, 1), category(0)));
        QVERIFY(section_->canMove(category(0), QModelIndex()));

        grant(ManageChannels | ManagePermissions | ViewChannel);
        QVERIFY(section_->moveItem(channel(0, 0), category(1), 1));
        QCOMPARE(layout(), (QStringList{ "Text:random", "Other:memes,general" }));
        const QJsonArray ops = save();
        QCOMPARE(ops.at(0).toObject().value("layout").toArray().at(1).toObject().value("channels").toArray(),
                 (QJsonArray{ "201", "101" }));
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

    void createsComeFirstAndInTheCategoryTheChannelIsIn() {
        // Through the buttons, as a user would: a category, then a channel in Text.
        auto* tree = this->tree();
        tree->setCurrentIndex(category(0));
        section_->findChild<QPushButton*>("btnAddChannel")->click();
        QVERIFY(answer("fresh"));
        QCOMPARE(layout().first(), QString("Text:general,random,fresh"));

        // Then into Other, and Other above Text.
        QVERIFY(section_->moveItem(channel(0, 2), category(1), 0));
        QVERIFY(section_->moveItem(category(1), QModelIndex(), 0));
        QCOMPARE(layout(), (QStringList{ "Other:fresh,memes", "Text:general,random" }));

        const QJsonArray ops = save();
        QCOMPARE(ops.size(), 2);
        QCOMPARE(ops.at(0).toObject().value("type").toString(), QString("create_channel"));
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
        QVERIFY(answer("doomed"));
        QCOMPARE(layout().last(), QString("Other:memes,doomed"));
        tree()->setCurrentIndex(channel(1, 1));
        section_->findChild<QPushButton*>("btnEdit")->click();
        QVERIFY(answer("renamed"));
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

    void aDropLandsWhereTheLineSays() {
        ChannelLayoutView* view = tree();
        const QRect general = view->visualRect(channel(0, 0));
        const QRect random = view->visualRect(channel(0, 1));
        const QRect other = view->visualRect(category(1));
        const QRect memes = view->visualRect(channel(1, 0));
        const QPoint upper(10, 2), lower(10, general.height() - 3);

        // A channel over a channel: before or after it, by the half.
        auto t = view->targetAt(channel(1, 0), random.topLeft() + upper);
        QCOMPARE(t.parent, QPersistentModelIndex(category(0)));
        QCOMPARE(t.row, 1);
        t = view->targetAt(channel(1, 0), random.topLeft() + lower);
        QCOMPARE(t.row, 2);
        // Over the upper half of a category: the end of the one above.
        t = view->targetAt(channel(0, 0), other.topLeft() + upper);
        QCOMPARE(t.parent, QPersistentModelIndex(category(0)));
        QCOMPARE(t.row, 2);
        // Over its lower half: the top of it.
        t = view->targetAt(channel(0, 0), other.topLeft() + lower);
        QCOMPARE(t.parent, QPersistentModelIndex(category(1)));
        QCOMPARE(t.row, 0);
        // Below everything: the end of the last category.
        t = view->targetAt(channel(0, 0), QPoint(10, memes.bottom() + 40));
        QCOMPARE(t.parent, QPersistentModelIndex(category(1)));
        QCOMPARE(t.row, 1);

        // A category over a category, and over another category's channel.
        t = view->targetAt(category(1), view->visualRect(category(0)).topLeft() + upper);
        QVERIFY(!t.parent.isValid());
        QCOMPARE(t.row, 0);
        t = view->targetAt(category(0), memes.topLeft() + upper);
        QCOMPARE(t.row, 2);

        // Where the check refuses, there is nowhere to land.
        grant(ManageChannels | ViewChannel);
        QVERIFY(!view->targetAt(channel(0, 0), memes.topLeft() + upper).isValid());
        QVERIFY(view->targetAt(channel(0, 0), random.topLeft() + lower).isValid());
    }

    void onlyItsOwnDragsAreTaken() {
        // Something dragged in from outside, a file or text, is not a move.
        ChannelLayoutView* view = tree();
        QMimeData mime;
        mime.setText("101");
        QDragEnterEvent enter(view->viewport()->rect().center(), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(view->viewport(), &enter);
        QVERIFY(!enter.isAccepted());
        QDropEvent drop(QPointF(view->viewport()->rect().center()), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QSignalSpy moved(view, &ChannelLayoutView::moveRequested);
        QApplication::sendEvent(view->viewport(), &drop);
        QCOMPARE(moved.count(), 0);
        QCOMPARE(layout(), (QStringList{ "Text:general,random", "Other:memes" }));
    }

    void theChatPagesTreeIsNotArrangedByDragging() {
        // The channel list beside the chat is for reading; only the settings arrange.
        ChannelTreeView chatTree;
        QVERIFY(!chatTree.dragEnabled());
        QVERIFY(!chatTree.acceptDrops());
        QCOMPARE(chatTree.dragDropMode(), QAbstractItemView::NoDragDrop);
        QVERIFY(!qobject_cast<ChannelLayoutView*>(&chatTree));
    }
};

QTEST_MAIN(TestChannelLayout)
#include "tst_channellayout.moc"
