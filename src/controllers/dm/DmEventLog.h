/**
 * @file DmEventLog.h
 * @brief The lines in a conversation's timeline that are not messages: history switches, pins, calls, devices, keys.
 * @author SashexSRB
 */
#pragma once

#include <QDateTime>
#include <QString>

#include "src/controllers/dm/DmHistoryMode.h"
#include "src/model/Message.h"

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

class UiController;

/** Writes the event lines of a conversation, kept or shown only; one part of DmMessageController, reached by its events(). */
class DmEventLog {
public:
    using Event = utils::DmHistoryMode::Event;

    DmEventLog(session::ClientSession* session, UiController* ui) : session_(session), ui_(ui) {}

    /** @brief The translated line of @p event; @p byMe: whether this side caused it. */
    static QString eventText(Event event, bool byMe, const QString& peerName);

    /** @return The name @p event has in the history file; empty for events never written to disk. */
    static QString eventName(Event event);

    /** @return The event named @p name by eventName(), or SessionEphemeral for an unknown name. */
    static Event eventFromName(const QString& name);

    /** @return "added" or "removed" for a contact's device line, for the list to draw it; empty for any other event. */
    static QString deviceChangeOf(Event event);

    /** @return A timeline divider with @p text at @p when, with an id unique even within one millisecond. */
    static model::Message divider(const QString& text, const QDateTime& when);

    /** @return The words of a call's line; see DmMessageController::recordCall(). */
    static QString callLineText(const QString& outcome, bool byMe, const QString& peerName);

    /** @return The divider of @p event; @p target: the pinned message, the call's outcome or the server's alias. */
    static model::Message line(Event event, bool byMe, const QString& peerName, const QString& target, const QDateTime& when);

    /** @brief Writes @p event into the conversation, to its history file when @p toDisk, else to this session only. */
    void record(const QString& peerUserId, Event event, bool byMe, bool toDisk, const QString& target = {});

    /** @brief record(), kept as the conversation keeps its messages: on disk only when both sides keep them. */
    void recordKept(const QString& peerUserId, Event event, bool byMe = false, const QString& target = {});

    /** @brief Writes "added a device" / "removed a device" into a conversation (DmSessionController::peerDevicesChanged). */
    void recordDeviceChange(const QString& peerUserId, bool added, bool removed);

private:
    session::ClientSession* session_;
    UiController* ui_;
};

}
