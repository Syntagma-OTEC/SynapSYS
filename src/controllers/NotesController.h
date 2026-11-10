/**
 * @file NotesController.h
 * @brief Personal notebooks in the chat page: the Personal tab, a notebook in the message list, its side panel.
 * @author SashexSRB
 */

#pragma once

#include "src/model/Message.h"
#include "src/network/DmHistoryStore.h"

#include <QObject>
#include <QString>

class NotebookPanel;
class QTimer;
namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class IUserPrompts; }
QT_BEGIN_NAMESPACE
namespace Ui { class ChatPage; }
QT_END_NAMESPACE

namespace synapsys::controller {

class MessageController;
class UiController;

/**
 * @class NotesController
 * @brief Shows a notebook as a conversation is shown, and does in the notebook what the composer and menus ask.
 *
 * A notebook is shown in the same message list, by the same delegate, as a
 * text channel; its notes come from PersonalNotes, never from the server, and
 * what is written, edited, pinned or deleted goes back there. Nothing of it
 * reaches the network: no link preview is fetched, nothing is uploaded.
 */
class NotesController : public QObject {
    Q_OBJECT

public:
    NotesController(session::ClientSession* session, MessageController* messageController, UiController* uiController,
                    Ui::ChatPage* ui, QObject* parent = nullptr);

    /** @brief Follows the notes, the Personal tab and the session. Call once. */
    void connectSignals();

    /** @return Whether a notebook is on screen. */
    bool isOpen() const;

    /** @brief Shows a notebook in the message list, as a channel or a conversation is shown. */
    void open(const QString& notebookId);

    /** @brief The composer's text: a new note at the end of the open notebook. @return Whether it was kept. */
    bool addNote(const QString& text);

    /** @brief An edited note's new text. */
    void editNote(const QString& noteId, const QString& text);

    /** @brief Deletes a note, after asking. */
    void deleteNote(const QString& noteId, bool confirm);

    /** @brief Pins or unpins a note. */
    void setPinned(const QString& noteId, bool pinned);

private:
    void rebuildList();
    void reload();
    void refreshPanel();
    void refreshBar();
    void search(const QString& query);
    void showNote(const QString& noteId);
    void left();
    void createNotebook();
    void renameNotebook(const QString& notebookId);
    void deleteNotebook(const QString& notebookId);

    /** @return A note as the message list shows it: by whoever is signed in. */
    model::Message toMessage(const network::DmHistoryStore::MessageRecord& note) const;

    /** @brief Says why something was refused, if it was. */
    void refused(int result);

    QString text(const char* key) const;

    session::ClientSession* session_ = nullptr;
    MessageController* messageController_ = nullptr;
    UiController* uiController_ = nullptr;
    Ui::ChatPage* ui_ = nullptr;
    NotebookPanel* panel_ = nullptr;
    QTimer* flash_ = nullptr;
    QString shown_;
};

}
