/**
 * @file ReflexController.h
 * @brief The server's reflexes over the wire: listed, read, saved, deleted, switched and paused.
 * @author SashexSRB
 *
 * The Reflexes section asks through it and hears back from it. Notices that
 * a reflex paused itself arrive here whether the section is open or not, so
 * the chat page can say so.
 */
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>

namespace synapsys::network { class SocketManager; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class MessageController;

    class ReflexController : public QObject {
        Q_OBJECT
    public:
        ReflexController(MessageController* messageController, synapsys::network::SocketManager* socketManager,
                         synapsys::session::ClientSession* session, QObject* parent = nullptr);

        /** @brief Asks for every reflex; listReceived() answers. */
        void requestList();

        /** @brief Asks for one, all of it; reflexReceived() or reflexFailed() answers. */
        void requestReflex(const QString& id);

        /**
         * @brief Saves one; saved() or saveFailed() answers.
         * @param id Empty to make one.
         * @param definition As model/Reflex.h on the server reads it.
         * @param enabled Whether it is on.
         * @param picture A PNG as base64, "" for the standard one; a null QString keeps it.
         */
        void save(const QString& id, const QJsonObject& definition, bool enabled, const QString& picture);

        /** @brief Deletes one; removed() or actionFailed() answers. */
        void remove(const QString& id);

        /** @brief Switches one on or off. */
        void setEnabled(const QString& id, bool enabled);

        /** @brief Pauses every reflex at once, or lets them run again. */
        void setPausedAll(bool paused);

    signals:
        /** @brief Every reflex as the server has them now: its answer to a request, or because one changed. */
        void listReceived(const QJsonArray& reflexes, bool pausedAll, int limit);

        void reflexReceived(const QString& id, const QJsonObject& definition, const QJsonObject& summary);
        void reflexFailed(const QString& id, const QString& error);

        void saved(const QString& id);

        /** @brief A save refused: its code, and where and what it was about (where, permission, role, channel). */
        void saveFailed(const QString& error, const QJsonObject& details);

        void removed(const QString& id);

        /** @brief Something other than a save was refused. */
        void actionFailed(const QString& error);

        /** @brief A reflex paused itself; @p args say what it can no longer do. */
        void pausedItself(const QString& id, const QString& name, const QString& reason, const QJsonObject& args);

    private:
        void handleFrame(quint32 magic, const QJsonObject& obj);
        void send(quint32 magic, const QJsonObject& request);

        MessageController* messageController_ = nullptr;
        synapsys::network::SocketManager* socketManager_ = nullptr;
        synapsys::session::ClientSession* session_ = nullptr;
    };
}
