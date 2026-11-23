/**
 * @file tst_favouritechannels.cpp
 * @brief Favourite channels: kept in order, sealed, bounded, and shown above the list in step with it.
 */

#include <QtTest>
#include <QSignalSpy>
#include <QStandardItemModel>
#include <sodium.h>

#include "src/controllers/personal/FavouritesController.h"
#include "src/store/FavouriteChannels.h"
#include "src/vault/LocalVault.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/views/ChannelTreeView.h"
#include "src/ui/components/views/UnreadBadge.h"

using synapsys::controller::FavouritesController;
using synapsys::network::FavouriteChannels;
using synapsys::network::LocalVault;

namespace {
    const QString kAccount = QStringLiteral("ACC0000000000000000000000000000F");

    QByteArray key(char fill) { return QByteArray(32, fill); }

    /** @return A channel list: one category of channels 11, 12, 13. */
    void fill(QStandardItemModel& model) {
        auto* category = new QStandardItem(QStringLiteral("Text"));
        category->setData(QStringLiteral("1"), PersistentIdRole);
        for (const char* id : { "11", "12", "13" }) {
            auto* channel = new QStandardItem(QStringLiteral("channel-%1").arg(QLatin1String(id)));
            channel->setData(QString::fromLatin1(id), PersistentIdRole);
            category->appendRow(channel);
        }
        model.appendRow(category);
    }
}

class TestFavouriteChannels : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_favouritechannels"));
        QVERIFY(LocalVault::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() {
        FavouriteChannels::instance().close();
        QFile::remove(FavouriteChannels::pathFor(kAccount));
    }

    void cleanupTestCase() { init(); }

    void closedTakesNothing() {
        QVERIFY(!FavouriteChannels::instance().add(QStringLiteral("11")));
        FavouriteChannels::instance().open(kAccount, QByteArray());
        QVERIFY(!FavouriteChannels::instance().isOpen());
    }

    void keepsOrderAndSurvivesARestart() {
        auto& list = FavouriteChannels::instance();
        list.open(kAccount, key('a'));
        QVERIFY(list.add(QStringLiteral("12")));
        QVERIFY(list.add(QStringLiteral("11")));
        QVERIFY(!list.add(QStringLiteral("11")));      // once
        QVERIFY(!list.add(QStringLiteral("x")));       // ids only
        QVERIFY(!list.add(QStringLiteral("0")));
        QVERIFY(!list.add(QStringLiteral("012")));     // as the server writes them

        list.reorder({ QStringLiteral("11"), QStringLiteral("12") });
        list.reorder({ QStringLiteral("11"), QStringLiteral("99") });  // not the same ids: ignored
        QCOMPARE(list.ids(), QStringList({ QStringLiteral("11"), QStringLiteral("12") }));

        // Sealed: no id readable in the file.
        QFile file(FavouriteChannels::pathFor(kAccount));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("\"11\""));
        file.close();

        list.close();
        QVERIFY(list.ids().isEmpty());
        list.open(kAccount, key('a'));
        QCOMPARE(list.ids(), QStringList({ QStringLiteral("11"), QStringLiteral("12") }));

        // Another key opens nothing.
        list.open(kAccount, key('b'));
        QVERIFY(list.ids().isEmpty());
    }

    void bounded() {
        auto& list = FavouriteChannels::instance();
        list.open(kAccount, key('a'));
        for (int i = 1; i <= FavouriteChannels::kMaxEntries; ++i) QVERIFY(list.add(QString::number(100 + i)));
        QVERIFY(!list.add(QStringLiteral("99")));
        list.remove(QStringLiteral("101"));
        QVERIFY(list.add(QStringLiteral("99")));
    }

    void sectionFollowsTheList() {
        auto& list = FavouriteChannels::instance();
        list.open(kAccount, key('a'));

        QStandardItemModel channels;
        fill(channels);
        ChannelTreeView view;
        FavouritesController controller(&view, &channels);

        // None: hidden.
        QTest::qWait(10);
        QVERIFY(view.isHidden());
        QVERIFY(controller.shown().isEmpty());

        // A channel the list does not hold stays a favourite, unshown.
        list.add(QStringLiteral("13"));
        list.add(QStringLiteral("77"));
        list.add(QStringLiteral("11"));
        QTRY_COMPARE(controller.shown(), QStringList({ QStringLiteral("13"), QStringLiteral("11") }));
        QVERIFY(!view.isHidden());

        // What changes in the list shows here: unread state, a name.
        QStandardItem* thirteen = channels.item(0)->child(2);
        thirteen->setData(true, UnreadBadge::ChannelUnreadRole);
        thirteen->setText(QStringLiteral("renamed"));
        const QModelIndex copy = view.model()->index(0, 0, view.model()->index(0, 0));
        QVERIFY(copy.data(UnreadBadge::ChannelUnreadRole).toBool());
        QCOMPARE(copy.data().toString(), QStringLiteral("renamed"));

        // A click opens the channel itself.
        QSignalSpy chosen(&controller, &FavouritesController::channelChosen);
        emit view.clicked(copy);
        QCOMPARE(chosen.size(), 1);
        QCOMPARE(chosen.at(0).at(0).toString(), QStringLiteral("13"));

        // Dragged below the other, as the view moves it: a copy dropped, the old one taken out.
        auto* model = qobject_cast<QStandardItemModel*>(view.model());
        const QModelIndex section = model->index(0, 0);
        QMimeData* data = model->mimeData({ model->index(0, 0, section) });
        QVERIFY(model->dropMimeData(data, Qt::MoveAction, 2, 0, section));
        delete data;
        model->removeRow(0, section);
        QTRY_COMPARE(list.ids(), QStringList({ QStringLiteral("11"), QStringLiteral("77"), QStringLiteral("13") }));
        QTRY_COMPARE(controller.shown(), QStringList({ QStringLiteral("11"), QStringLiteral("13") }));
    }
};

QTEST_MAIN(TestFavouriteChannels)
#include "tst_favouritechannels.moc"
