/**
 * @file BlockController.h
 * @brief Blocking and unblocking people: the question first, then the server, then any refusal.
 * @author SashexSRB
 */
#pragma once

#include <QObject>
#include <QString>

#include <functional>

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

        /**
         * @brief Where a model's number for a linked server's person (peer::numericId()) turns back into their store
         *        key, for a card or menu that knows them only by it; empty when it is nobody known.
         */
        void setRemoteKeyOf(std::function<QString(quint64)> keyOf) { remoteKeyOf_ = std::move(keyOf); }

        /** @brief This server's name, for what blocking a linked server's person does ("… dropped on <home>", 17g-3b). */
        void setHomeName(std::function<QString()> homeName) { homeName_ = std::move(homeName); }

    public slots:
        /**
         * @brief Blocks someone, once the user says yes, or unblocks them at once.
         * @param userId Who.
         * @param block Whether to block them.
         */
        void requestChange(quint64 userId, bool block);

        /**
         * @brief The same by store key (17g-3): someone here, or a linked server's person, whose block their home
         *        server keeps as any other. An address nobody was found at is blocked on this device only.
         * @param peerKey Who.
         * @param block Whether to block them.
         */
        void requestChangeKey(const QString& peerKey, bool block);


    private:
        /** @brief Tells why the server refused a block or an unblock; nothing when it did not. */
        void onAnswered(const QString& userId, const QString& error);

        /** @return What @p peerKey is shown as: name@alias, or from the member list; a neutral phrase for someone not known. */
        QString nameOf(const QString& peerKey) const;

        std::function<QString(quint64)> remoteKeyOf_;
        std::function<QString()> homeName_;

        UiController* uiController_;
        MessageController* messageController_;
        network::SocketManager* socketManager_;
        ui::IUserPrompts* prompts_;
    };
}
