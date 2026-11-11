#include "VaultRotation.h"
#include "LocalVault.h"

#include <QCoreApplication>
#include <QDebug>
#include <QFuture>
#include <QMutex>
#include <QMutexLocker>
#include <QThread>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#include <sodium.h>
#include <memory>

namespace synapsys::network {

namespace {
    /** @brief Passes over every file before a run gives up until the next session. */
    constexpr int kMaxPasses = 4;

    /** @brief A pause after each file, so a run never holds the disk from the app. */
    constexpr int kPauseMs = 2;

    struct Run {
        QMutex lock;
        QFuture<void> future;
        std::shared_ptr<std::atomic<bool>> cancel;
    };

    Run& current() {
        static Run run;
        return run;
    }

    /** @brief One thread of its own: a run is slow on purpose, and must not take the shared pool's. */
    QThreadPool& pool() {
        static QThreadPool* p = [] {
            auto* made = new QThreadPool();
            made->setMaxThreadCount(1);

            // Stopped before the process goes: the keys and locks it uses go with it.
            if (QCoreApplication* app = QCoreApplication::instance())
                QObject::connect(app, &QCoreApplication::aboutToQuit, app, [] { VaultRotation::stop(); });
            return made;
        }();
        return *p;
    }

    void wipe(QByteArray& bytes) {
        if (!bytes.isEmpty()) {
            bytes.detach();
            sodium_memzero(bytes.data(), static_cast<size_t>(bytes.size()));
        }
        bytes.clear();
    }
}

void VaultRotation::start(const QString& accountId, const QByteArray& currentKey, const QList<QByteArray>& oldKeys) {
    stop();
    if (!LocalVault::isAccountId(accountId) || currentKey.isEmpty() || oldKeys.isEmpty()) return;

    // Copies of their own, wiped when the run ends.
    auto key = std::make_shared<QByteArray>(currentKey.constData(), currentKey.size());
    auto olds = std::make_shared<QList<QByteArray>>();
    for (const QByteArray& old : oldKeys) olds->append(QByteArray(old.constData(), old.size()));

    Run& run = current();
    const QMutexLocker locked(&run.lock);
    run.cancel = std::make_shared<std::atomic<bool>>(false);
    run.future = QtConcurrent::run(&pool(), [accountId, key, olds, cancel = run.cancel] {
        try {
            if (resealAll(accountId, *key, *olds, *cancel))
                qInfo() << "Local keys: every file is sealed under the new key; the old keys are gone.";
        } catch (const std::exception& e) {
            qWarning() << "Local keys: sealing again stopped:" << e.what();
        }
        wipe(*key);
        for (QByteArray& old : *olds) wipe(old);
    });
}

void VaultRotation::stop() {
    Run& run = current();
    QFuture<void> future;
    {
        const QMutexLocker locked(&run.lock);
        if (run.cancel) run.cancel->store(true);
        future = run.future;
        run.future = QFuture<void>();
        run.cancel.reset();
    }
    future.waitForFinished();
}

bool VaultRotation::running() {
    Run& run = current();
    const QMutexLocker locked(&run.lock);
    return run.future.isValid() && !run.future.isFinished();
}

bool VaultRotation::resealAll(const QString& accountId, const QByteArray& currentKey,
                              const QList<QByteArray>& oldKeys, const std::atomic<bool>& cancel)
{
    for (int pass = 0; pass < kMaxPasses; ++pass) {
        int resealed = 0;
        int unreadable = 0;
        bool failed = false;

        for (const QString& path : LocalVault::sealedFilesFor(accountId)) {
            if (cancel.load()) return false;

            try {
                const LocalVault::Resealed done = LocalVault::resealFile(path, currentKey, oldKeys);
                resealed += done.resealed;
                unreadable += done.unreadable;
            } catch (const std::exception& e) {
                // Tried again on the next pass, or in the next session.
                qWarning() << "Local keys: a file could not be sealed again:" << e.what();
                failed = true;
            }

            QThread::msleep(kPauseMs);
        }

        if (unreadable > 0)
            qWarning() << "Local keys:" << unreadable << "damaged entries stay as unreadable as they were.";

        // A pass that changed nothing found nothing under an old key: a store
        // writing meanwhile writes under the new one.
        if (resealed == 0 && !failed) {
            if (cancel.load() || !LocalVault::finishRotation(accountId, currentKey)) return false;
            LocalVault::releaseOldKeys(currentKey);
            return true;
        }
    }
    return false;
}

}
