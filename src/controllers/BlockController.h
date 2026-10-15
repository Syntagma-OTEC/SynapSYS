/**
 * @file BlockController.h
 * @brief Blocking and unblocking people: the question first, then the server, then any refusal.
 * @author SashexSRB
 */
#pragma once

#include <QObject>
#include <QString>

namespace synapsys::network { class SocketManager; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class MessageController;
    class UiController;

    /**
     * @class BlockController
     * @brief Takes the block and unblock requests from menus, cards, notices and the Privacy page.
     *
     * A block is asked about first, saying what it does; an unblock is not.
     * What the server answers changes the list everywhere through
     * MAGIC_BLOCKS_CHANGED, so this only has refusals to tell about.
     */
    class BlockController : public QObject {
        Q_OBJECT

    public:
        BlockController(UiController* uiController, MessageController* messageController,
                        network::SocketManager* socketManager, ui::IUserPrompts* prompts, QObject* parent = nullptr);

    public slots:
        /**
         * @brief Blocks someone, once the user says yes, or unblocks them at once.
         * @param userId Who.
         * @param block Whether to block them.
         */
        void requestChange(quint64 userId, bool block);

    private:
        /** @brief Tells why the server refused a block or an unblock; nothing when it did not. */
        void onAnswered(const QString& userId, const QString& error);

        /** @return What @p userId is shown as, from the member list; a neutral phrase for someone not in it. */
        QString nameOf(quint64 userId) const;

        UiController* uiController_;
        MessageController* messageController_;
        network::SocketManager* socketManager_;
        ui::IUserPrompts* prompts_;
    };
}
