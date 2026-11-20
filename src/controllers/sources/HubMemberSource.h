#pragma once

#include "src/controllers/sources/MemberSource.h"

class UsersTreeModel;

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class HubController;
    class HubMembersModel;

    /** The open hub's members by server, how many, where it is stored and Leave hub; while the host is offline, what still works. */
    class HubMemberSource : public MemberSource {
        Q_OBJECT
    public:
        HubMemberSource(HubController* hubs, session::ClientSession* session, QObject* parent = nullptr);

        /** @brief This server's roster: its members show with their presence, status line and role color. */
        void setRoster(const UsersTreeModel* roster);

        /** @brief Lists the open hub's members again (or, the host away, what still works). */
        void refresh();

        QAbstractItemModel* model() const override;
        MembersPanel::Frame frame() const override { return frame_; }
        void openCard(const QModelIndex& row, const QRect& globalRow) override;
        void openMenu(const QModelIndex& row, const QPoint& globalPos) override;
        void act() override;

    signals:
        void cardWanted(const QString& fp, const QString& userId, const QRect& anchor);
        void menuWanted(const QString& fp, const QString& userId, const QPoint& globalPos);
        void leaveWanted(const QString& hubKey);

    private:
        void setFrame(const MembersPanel::Frame& frame);

        HubController* hubs_;
        session::ClientSession* session_;
        HubMembersModel* rows_;
        MembersPanel::Frame frame_;
    };

}
