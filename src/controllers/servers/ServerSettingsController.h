/**
 * @file ServerSettingsController.h
 * @brief Server settings: an opened page's requests as frames, the server's answers to its sections.
 * @author SashexSRB
 */
#pragma once

#include <QObject>
#include <QString>

class ServerSettingsPage;

namespace synapsys::network { class SocketManager; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

class MessageController;
class UiController;
class TemplateImportController;
class ReflexController;

/** @brief Wires each ServerSettingsPage as it opens; every connection goes with the page. */
class ServerSettingsController : public QObject {
    Q_OBJECT
public:
    ServerSettingsController(network::SocketManager* socket, MessageController* messages, session::ClientSession* session,
                             UiController* ui, TemplateImportController* templates, ReflexController* reflexes,
                             QObject* parent = nullptr);

    /** @brief Connects @p page to the socket, the server's answers and the template and reflex controllers. */
    void wire(ServerSettingsPage* page);

    /** @brief A role or end-of-timeout action, from the page or a member card. */
    void sendUserAction(const QString& action, quint64 userId, const QString& roleId);

private:
    network::SocketManager* socket_;
    MessageController* messages_;
    session::ClientSession* session_;
    UiController* ui_;
    TemplateImportController* templates_;
    ReflexController* reflexes_;
};

}
