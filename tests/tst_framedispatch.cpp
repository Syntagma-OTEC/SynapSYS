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

    static QSet<Magic> flagged(const FrameTable& t, FrameTable::Flag flag) {
        QSet<Magic> out;
        for (auto it = t.rows.cbegin(); it != t.rows.cend(); ++it)
            if (it->flags.testFlag(flag)) out.insert(it.key());
        return out;
    }

private slots:
    void everyRowHasAReader() {
        const FrameTable t = table();
        QCOMPARE(t.rows.size(), 330);
        for (auto it = t.rows.cbegin(); it != t.rows.cend(); ++it) QVERIFY2(it->run, qPrintable(QString::number(quint32(it.key()), 16)));
        QVERIFY(!t.rows.contains(Magic::None));
    }

    void remoteFramesTakeThePlexusForm() {
        const QSet<Magic> remote{ Magic::PrekeyBundleResponse, Magic::DmIdentityResponse, Magic::DeviceListFetchResponse,
                                    Magic::DeviceListChanged, Magic::DmRequest, Magic::DmRequestAccept, Magic::DmRequestReject,
                                    Magic::DmSessionEnd, Magic::DmMessageReceive, Magic::DmMessageEditReceive,
                                    Magic::DmMessageSentCopy, Magic::DmMessageSendResponse, Magic::KeylogHeadResponse,
                                    Magic::KeylogConsistencyResponse, Magic::PlexusDmLookupResponse, Magic::PlexusDmStatus,
                                    Magic::Error, Magic::BlockSetResponse, Magic::BlocksChanged,
                                    Magic::PlexusProfilesFetchResponse, Magic::PlexusProfileChanged };
        QCOMPARE(flagged(table(), FrameTable::Flag::Remote), remote);
    }

    void proofsAndKeyHeads() {
        const FrameTable t = table();
        const QSet<Magic> proofs{ Magic::PrekeyBundleResponse, Magic::DmIdentityResponse, Magic::DeviceListFetchResponse,
                                    Magic::PlexusDmLookupResponse };
        const QSet<Magic> heads{ Magic::DmIdentityResponse, Magic::PrekeyBundleResponse, Magic::DeviceListFetchResponse,
                                   Magic::DeviceHelloResponse };
        QCOMPARE(flagged(t, FrameTable::Flag::Proofs), proofs);
        QCOMPARE(flagged(t, FrameTable::Flag::KeyHead), heads);

        // Proofs are only ever checked inside the Plexus form.
        QVERIFY(flagged(t, FrameTable::Flag::Remote).contains(proofs));
    }
};

QTEST_GUILESS_MAIN(TestFrameDispatch)
#include "tst_framedispatch.moc"
