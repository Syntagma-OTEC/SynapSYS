/**
 * @file MemberListController.h
 * @brief The members column follows the place open: this server's roster, or an open Plexus Hub's members.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/sources/MemberSource.h"
#include "src/controllers/sources/SourceBinding.h"

#include <QMetaObject>
#include <QObject>
#include <QPointer>

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class ChannelSources;

    /** Shows the open place's MemberSource in the members column and hands it what is done there. */
    class MemberListController : public QObject {
        Q_OBJECT
    public:
        MemberListController(MembersPanel* panel, session::ClientSession* session, QObject* parent = nullptr);

        /** @brief This server's roster, shown where the open channel has no members list of its own. */
        void setSources(MemberSource* home, const ChannelSources* channels);

        void connectSignals();

        /** @return The members shown. */
        MemberSource* shown() const { return shown_.get(); }

    private:
        /** @brief The open place's members, shown. */
        void follow();

        QPointer<MembersPanel> panel_;
        session::ClientSession* session_;
        MemberSource* home_ = nullptr;
        const ChannelSources* channels_ = nullptr;
        SourceBinding<MemberSource> shown_;
    };
}
