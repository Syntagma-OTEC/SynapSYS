#include <QtTest>

#include "src/controllers/chat/MessageController.h"

using synapsys::controller::FrameTable;
using synapsys::controller::MessageController;

/** @brief MessageController's frame table: every frame routed once, and the checks the linked servers' frames go through. */
class TestFrameDispatch : public QObject {
    Q_OBJECT

    static FrameTable table() {
        FrameTable t;
        MessageController::route(t);
        return t;
    }

    static QSet<quint32> flagged(const FrameTable& t, FrameTable::Flag flag) {
        QSet<quint32> out;
        for (auto it = t.rows.cbegin(); it != t.rows.cend(); ++it)
            if (it->flags.testFlag(flag)) out.insert(it.key());
        return out;
    }

private slots:
    void everyRowHasAReader() {
        const FrameTable t = table();
        QCOMPARE(t.rows.size(), 328);
        for (auto it = t.rows.cbegin(); it != t.rows.cend(); ++it) QVERIFY2(it->run, qPrintable(QString::number(it.key(), 16)));
        QVERIFY(!t.rows.contains(0));
    }

    void remoteFramesTakeThePlexusForm() {
        const QSet<quint32> remote{ MAGIC_PREKEY_BUNDLE_RESPONSE, MAGIC_DM_IDENTITY_RESPONSE, MAGIC_DEVICE_LIST_FETCH_RESPONSE,
                                    MAGIC_DEVICE_LIST_CHANGED, MAGIC_DM_REQUEST, MAGIC_DM_REQUEST_ACCEPT, MAGIC_DM_REQUEST_REJECT,
                                    MAGIC_DM_SESSION_END, MAGIC_DM_MESSAGE_RECEIVE, MAGIC_DM_MESSAGE_EDIT_RECEIVE,
                                    MAGIC_DM_MESSAGE_SENT_COPY, MAGIC_DM_MESSAGE_SEND_RESPONSE, MAGIC_KEYLOG_HEAD_RESPONSE,
                                    MAGIC_KEYLOG_CONSISTENCY_RESPONSE, MAGIC_PLEXUS_DM_LOOKUP_RESPONSE, MAGIC_PLEXUS_DM_STATUS,
                                    MAGIC_ERROR, MAGIC_BLOCK_SET_RESPONSE, MAGIC_BLOCKS_CHANGED,
                                    MAGIC_PLEXUS_PROFILES_FETCH_RESPONSE, MAGIC_PLEXUS_PROFILE_CHANGED };
        QCOMPARE(flagged(table(), FrameTable::Flag::Remote), remote);
    }

    void proofsAndKeyHeads() {
        const FrameTable t = table();
        const QSet<quint32> proofs{ MAGIC_PREKEY_BUNDLE_RESPONSE, MAGIC_DM_IDENTITY_RESPONSE, MAGIC_DEVICE_LIST_FETCH_RESPONSE,
                                    MAGIC_PLEXUS_DM_LOOKUP_RESPONSE };
        const QSet<quint32> heads{ MAGIC_DM_IDENTITY_RESPONSE, MAGIC_PREKEY_BUNDLE_RESPONSE, MAGIC_DEVICE_LIST_FETCH_RESPONSE,
                                   MAGIC_DEVICE_HELLO_RESPONSE };
        QCOMPARE(flagged(t, FrameTable::Flag::Proofs), proofs);
        QCOMPARE(flagged(t, FrameTable::Flag::KeyHead), heads);

        // Proofs are only ever checked inside the Plexus form.
        QVERIFY(flagged(t, FrameTable::Flag::Remote).contains(proofs));
    }
};

QTEST_GUILESS_MAIN(TestFrameDispatch)
#include "tst_framedispatch.moc"
