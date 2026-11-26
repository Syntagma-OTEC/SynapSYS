/**
 * @file RolesChannelController.h
 * @brief A Roles channel: its page asked for when it opens, picks sent, edits saved.
 * @author SashexSRB
 */
#pragma once

#include "ChannelTypeController.h"
#include "src/ui/channels/roles/RolesView.h"

#include <QJsonObject>
#include <QObject>

namespace synapsys::controller {

    /**
     * @class RolesChannelController
     * @brief Shows the open Roles channel and sends what is done in it. The server decides every pick.
     */
    class RolesChannelController : public ChannelTypeController {
        Q_OBJECT
    public:
        RolesChannelController(const ControllerContext& context, QObject* parent = nullptr);

        void connectSignals();

    private:
        /** @brief Another channel opened, or what the account may do changed. */
        void placeChanged() override;
        void placeLeft() override;

        /** @brief Shows a page the server sent. */
        void showPage(const QJsonObject& page);

        /** @brief Shows the Edit button only for one who may edit and only once the page is here: an editor built from nothing would save an empty page. */
        void updateEditButton();

        /** @brief Shows the page kept, with the role list as it is now. */
        void render();

        /** @brief The page's groups: each role's current name and color with gone ones left out, or raw for the editor. */
        QList<RolesView::Group> pageGroups(bool resolved) const;

        /** @brief Opens the editor. */
        void edit();

        /** @return Whether the account may edit the open one: Manage Channels there and Manage Roles. */
        bool mayEdit() const;

        /** @return The roles the account holds. */
        QSet<quint64> held() const;

        QJsonObject shownPage_;         ///< The page last sent for the open channel.
        int savesWaiting_ = 0;          ///< Saves sent from here and not yet answered.
        quint64 askedFor_ = 0;          ///< The channel the page was asked for.
        QHash<quint64, int> counts_;
    };
}
