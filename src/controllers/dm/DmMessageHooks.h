/**
 * @file DmMessageHooks.h
 * @brief What DmMessageController asks the session and identity side; each default body is the safe answer while unwired.
 * @author SashexSRB
 */
#pragma once

#include <QJsonObject>
#include <QString>

namespace synapsys::controller {

    /** Device sessions (DmSessionController); unwired, nothing is ready. */
    class DmSessionHooks {
    public:
        virtual ~DmSessionHooks() = default;

        /** @return Whether a message to the user can be sealed now: the sessions with every device of theirs are known. */
        virtual bool sessionsReady(const QString&) const { return false; }

        /** @brief Sets up the sessions the user's devices lack; deviceSessionsReady() or deviceSessionsFailed() follows. */
        virtual void prepareSessions(const QString&) {}

        /** @brief Takes what is held about the user's devices as out of date: the next send fetches their bundle. */
        virtual void invalidateSessions(const QString&) {}

        /** @brief Drops the session with one device that keeps failing and sets it up again, replacing it there too. */
        virtual void resetDeviceSession(const QString&, const QString&) {}
    };

    /** A request's first message (DmOutgoingRequests); unwired, nothing waits or is sent. */
    class DmFirstMessageHooks {
    public:
        virtual ~DmFirstMessageHooks() = default;

        /** @return Whether a request to the linked server's person waits for its first message. */
        virtual bool awaitingFirst(const QString&) { return false; }

        /** @return Whether the requests went, carrying the first message (dmwire::firstMessage()); false when none waited. */
        virtual bool sendRemoteFirst(const QString&, const QJsonObject&) { return false; }

        /** @return Whether a first message to an address nobody was found at was waiting; it is kept here and never leaves. */
        virtual bool keepFirstHere(const QString&) { return false; }

        /** @return Whether a request whose first message was refused or expired waits for it again (Retry). */
        virtual bool reopenFirst(const QString&) { return false; }
    };

    /** Whether this device is on its account's device list (DmIdentityController); unwired, no, so nothing is sent. */
    class DmDeviceLink {
    public:
        virtual ~DmDeviceLink() = default;

        /** @return Whether this device is linked. */
        virtual bool deviceLinked() const { return false; }
    };

}
