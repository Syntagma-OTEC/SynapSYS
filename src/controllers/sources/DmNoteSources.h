/**
 * @file DmNoteSources.h
 * @brief The open conversation's and the open notebook's messages, as the composer writes to them.
 * @author SashexSRB
 */
#pragma once

#include "src/controllers/dm/DmMessageController.h"
#include "src/controllers/personal/NotesController.h"
#include "src/controllers/sources/MessageSource.h"
#include "src/network/ComposerAttachments.h"
#include "src/session/ClientSession.h"

namespace synapsys::controller {

    /** The open conversation: every word is sealed by DmMessageController, never handed to the socket here. */
    class DmMessageSource : public MessageSource {
    public:
        DmMessageSource(session::ClientSession* session, DmMessageController* dms, QObject* parent)
            : MessageSource(parent), session_(session), dms_(dms) {}

        Outcome send(const QString&, const QString& content, const QList<ComposerAttachments*>& trays) override {
            const QString to = target(false);
            if (!dms_->sendDmMessage(to, content)) return Outcome::failed({}, {});
            // An ephemeral conversation keeps no copy of its files here.
            for (ComposerAttachments* tray : trays) tray->commitSent(true, !dms_->isEphemeral(to));
            return {};
        }
        Outcome edit(const QString& id, const QString&, const QString& content) override { dms_->sendDmMessageEdit(target(false), id, content); return {}; }
        Outcome remove(const QString& id, const QString&) override { dms_->sendDmMessageDelete(target(false), id); return {}; }
        Outcome react(const QString& id, const QString& key, bool on) override { dms_->sendDmReaction(target(false), id, key, on); return {}; }
        void loadOlder() override {}   // DmConversationController pages the conversation.
        QString uploadTarget() const override { return target(false); }
        QString target(bool) const override { return session_->currentDmPeerId(); }

    private:
        session::ClientSession* session_;
        DmMessageController* dms_;
    };

    /** The open notebook: kept on this device, with or without a connection. */
    class NoteMessageSource : public MessageSource {
    public:
        NoteMessageSource(NotesController* notes, QObject* parent) : MessageSource(parent), notes_(notes) {}

        Outcome send(const QString&, const QString& content, const QList<ComposerAttachments*>& trays) override {
            if (!notes_->addNote(content)) return Outcome::failed({}, {});
            for (ComposerAttachments* tray : trays) tray->commitSent(false, true);
            return {};
        }
        Outcome edit(const QString& id, const QString&, const QString& content) override { notes_->editNote(id, content); return {}; }
        Outcome remove(const QString& id, const QString&) override { notes_->deleteNote(id); return {}; }
        Outcome react(const QString&, const QString&, bool) override { return {}; }
        void loadOlder() override {}
        Question removeQuestion(const QModelIndex&) const override {
            return { QCoreApplication::translate("NotesController", "messageBox.deleteNote.title"),
                     QCoreApplication::translate("NotesController", "messageBox.deleteNote.body") };
        }

    private:
        NotesController* notes_;
    };

}
