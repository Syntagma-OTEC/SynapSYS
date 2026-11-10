/**
 * @file NotesController.h
 * @brief Personal notebooks in the chat page: the Personal tab, a notebook in the message list, its side panel.
 * @author SashexSRB
 */

#pragma once

#include "src/model/Message.h"
#include "src/network/DmHistoryStore.h"
#include "src/utils/MessageMarkup.h"

#include <QHash>
#include <QSet>
#include <QVector>

#include <QJsonObject>
#include <QModelIndex>
#include <QObject>
#include <QPair>
#include <QPoint>
#include <QString>

#include <functional>

class NotebookPanel;
class QTimer;
namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class IUserPrompts; }
QT_BEGIN_NAMESPACE
namespace Ui { class ChatPage; }
QT_END_NAMESPACE

namespace synapsys::controller {

class MessageController;
class SavedController;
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

    /** @brief The server this is on, as the server list keeps it. */
    struct Server {
        QString id;     ///< Its id in the server list; empty while on none.
        QString name;
        QString icon;   ///< Base64; empty for none.
    };

    /**
     * @brief What a message saved to a notebook is told of it.
     * @param saved Reads a message as the Saved page does: where it is, who wrote it, when.
     * @param server The server this is on.
     */
    void setSources(SavedController* saved, std::function<Server()> server);

    /** @return @p base64's picture, its first frame, cut square and made small, as PNG in base64; empty if it is none. */
    static QString thumbnail(const QString& base64);

    /** @brief Shows a notebook at one of its notes, as a pin or a search shows it. */
    void openAt(const QString& notebookId, const QString& noteId);

    /** @brief Writes a notebook into a folder made for it in @p parent: notebook.md, and its pictures and files under files/. */
    void exportNotebookTo(const QString& notebookId, const QString& parent);

    /** @brief Reads a Markdown file, and what it links under files/ beside it, into a notebook; an empty id makes one. */
    void importFrom(const QString& notebookId, const QString& path);

private:
    bool writeFailedShown_ = false;   ///< The notice that a write failed, once a run.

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

    /** @brief The + of the Personal tab: a new notebook, or one imported. */
    void showAddMenu(const QPoint& at);

    /** @brief A notebook's menu, from its row or the bar: rename, export, import into, delete. */
    void showNotebookMenu(const QString& notebookId, const QPoint& at);

    /** @brief Copies a message into a notebook; an empty @p notebookId asks for a new one's name first. */
    void saveMessage(const QModelIndex& index, const QString& notebookId);

    /** @brief A message being saved to a notebook, while its pictures and files are copied in. */
    struct PendingSave {
        QString notebookId;
        QString words;
        QJsonObject source;
        bool dm = false;
        QVector<utils::MessageMarkup::Attachment> pictures;
        QVector<utils::MessageMarkup::FileAttachment> files;
        QHash<QString, utils::MessageMarkup::Attachment> keptPictures;   ///< By the source's id.
        QHash<QString, utils::MessageMarkup::FileAttachment> keptFiles;  ///< By the source's id.
        QSet<QString> missing;    ///< Ones that could not be had.
        QSet<QString> sealing;    ///< Files being sealed into the notes.
        QSet<QString> waiting;    ///< Ones still on their way here.
    };

    /** @brief Saves a message's copy once its pictures and files are copied in; see PendingSave. */
    void startSave(const QString& notebookId, const QString& words, const QJsonObject& source, bool dm, const QString& content);

    /** @brief Copies in what of a pending save is here, and finishes it once nothing is left to wait for. */
    void gatherSave(int saveId);

    /** @brief The pending save with what it has; those still missing are said to be. */
    void finishSave(int saveId);

    /** @brief Adds a saved message's copy to a notebook, and shows it if that notebook is open. */
    bool saveInto(const QString& notebookId, const QString& text, const QJsonObject& source);

    /** @brief Removes the pictures and files sealed for a save that was not kept. */
    static void dropKept(const PendingSave& save);

    /** @brief Moves a note of the open notebook to another. */
    void moveNote(const QString& noteId, const QString& notebookId);

    /** @brief Writes a notebook to a folder the user picks, as notebook.md. */
    void exportNotebook(const QString& notebookId);

    /** @brief Reads a Markdown file into a notebook; an empty @p notebookId makes one, named by the file. */
    void importInto(const QString& notebookId);

    /** @brief Whether a note's Forward is offered: while signed in to a server. */
    void refreshForwardable();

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
    SavedController* saved_ = nullptr;
    std::function<Server()> server_;
    QHash<int, PendingSave> saves_;
    int nextSave_ = 0;
};

}
