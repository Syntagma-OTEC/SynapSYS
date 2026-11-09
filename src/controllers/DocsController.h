/**
 * @file DocsController.h
 * @brief Docs channels: their pages, reading and writing them, one writer at a time, and their history.
 * @author SashexSRB
 *
 * A docs channel shows its pages as a tree beside the page open
 * (DocsView). Its titles and words are sealed under the channel's key, and
 * opened here. Writing a page takes holding it: the server lets one
 * connection hold a page at a time, for as long as its editor renews the
 * hold. An edit in progress outlives going to another channel and back; a
 * draft is only lost with the connection, or when its writer leaves it.
 *
 * The bar over the middle says where in the channel the reader is and offers
 * History and Edit; the panel beside says what is on the page, its newest
 * versions and who may edit.
 */

#pragma once

#include "src/model/Docs.h"
#include "src/utils/DocsText.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <optional>

class ChatPage;
class DocsExport;
class DocsHistoryDialog;
class QTimer;
class QVBoxLayout;
class SidePanel;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; class AttachmentTransfer; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class ComposerAttachments;
    class MessageController;
    class UiController;

    /**
     * @class DocsController
     * @brief Drives a docs channel's tree, its pages, writing them and their history.
     */
    class DocsController : public QObject {
        Q_OBJECT
    public:
        DocsController(ChatPage* page, UiController* uiController, MessageController* messageController,
                       network::SocketManager* socketManager, session::ClientSession* session,
                       network::AttachmentTransfer* transfer, ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

    public slots:
        /** @brief The largest file the server takes, as it said at login. */
        void setMaxFileBytes(qint64 bytes);

    private:
        /** @brief A page as this client knows it: what the server says, and its title opened. */
        struct Page {
            model::docs::PageInfo info;
            QString title;
        };

        /** @brief A page being written: a new one, or one this connection holds. */
        struct Draft {
            QString channelId;
            QString pageId;          ///< Empty for a new page.
            int baseVersion = 0;     ///< The version it started from.
            bool held = false;       ///< Whether the server said this connection holds it.
            bool saving = false;
        };

        /** @return Whether a docs channel is what is open. */
        bool docsOpen() const;

        /** @brief What is open changed: the tree, the bar's buttons and the panel come or go. */
        void placeChanged();

        /** @brief One frame of MAGIC_DOCS_*. */
        void handleFrame(quint32 magic, const QJsonObject& obj);

        /** @brief The channel's pages, as the server sent them. */
        void showList(const QJsonObject& answer);

        /** @brief A change somebody made, as the server told everyone who sees the channel. */
        void applyUpdate(const QJsonObject& update);

        /** @brief The page asked for, as the server sent it. */
        void showPage(const QJsonObject& answer);

        /** @brief Opens a page of the open channel; asks first if that leaves an edit unsaved. */
        void openPage(const QString& pageId);

        /** @brief Draws the tree again from what is known. */
        void refreshTree();

        /** @brief The bar: where the reader is, and what it offers. */
        void refreshBar();

        /** @brief The panel beside: the page's outline and versions, and who may edit. */
        void fillPanel();

        /** @brief "Last edited by … · when · version N", and who is editing it now. */
        QString metaLine(const model::docs::PageInfo& info) const;

        /** @brief Asks to hold the page open, to edit it. */
        void startEdit();

        /** @brief Starts writing a new page under @p parentId ("0" for the top). */
        void newPage(const QString& parentId);

        /** @brief Seals the draft and sends it, once its files are up. */
        void save();

        /** @brief Leaves the draft, asking first if it changed, then does @p next; nothing if the writer stays. */
        void leaveEditThen(const std::function<void()>& next);

        /** @brief The editor gone: the hold let go, files nobody will name dropped, the page shown. */
        void endEdit();

        /** @brief Picks files for the draft and uploads them. */
        void attachFiles();

        /** @brief A menu of the channel's pages, to link one from the draft. */
        void offerPageLinks(const QPoint& globalPos);

        /** @brief A page's menu in the tree: new page inside it, delete it. */
        void showPageMenu(const QString& pageId, const QPoint& globalPos);

        /** @brief Opens the history of the page open, at @p version if given. */
        void openHistory(int version = 0);

        /** @brief A link clicked on a page: another page of the channel, or the usual way out. */
        void followLink(const QString& href, const QString& text);

        /** @brief Opens the templates to start a page under @p parentId from, once the channel's own are known. */
        void showNewPageDialog(const QJsonObject& answer);

        /** @brief Starts writing a new page under @p parentId, with @p body to begin with. */
        void startNewPage(const QString& parentId, const QString& body);

        /** @brief Who may see the open page, role by role; sent once picked. */
        void openAccessDialog();

        /** @brief Keeps the open page as one of the channel's templates. */
        void saveAsTemplate();

        /** @brief Asks how to take the open page away, then gathers it and writes it. */
        void exportPage();

        /** @brief Writes the export once every page in it has its words. */
        void exportIfGathered();

        /** @return Whether the page with @p pageId may be edited here: the channel lets this account, and the page does. */
        bool canEditPage(const QString& pageId) const;

        /** @return Whether this account may comment on the open page and suggest changes to it. */
        bool canComment() const;

        /** @brief Reads the page, writes it, or suggests changes to it: the bar's modes. */
        enum class Mode { Viewing, Editing, Suggesting };
        void setMode(Mode mode);

        /** @brief Asks for the open page's comments: the first page, or the one after thread @p after. */
        void requestComments(const QString& after = QString());

        /** @brief A page of the open page's comments, as the server sent it, or why it did not; the rest is asked for. */
        void showComments(const QJsonObject& answer, bool ok);

        /** @brief Marks on the page the text each open thread is about; notes which are no longer there. */
        void refreshHighlights();

        /** @brief The Comments tab: the open threads in page order, then the resolved ones if shown. */
        void fillComments(QVBoxLayout* into);

        /** @brief Asks for a comment, a reply or a suggestion, seals it and sends it. */
        void writeComment(const QString& threadId, const QString& quote, int block, int from, bool suggestion);

        /** @brief Applies an open suggestion to the page: takes the hold, saves the page with it, then settles it. */
        void acceptSuggestion(const QString& id);

        /** @brief Shows a thread's card, marked, in the Comments tab. */
        void goToThread(const QString& id);

        /** @return A page's title and the titles over it, from the top. */
        QStringList pathOf(const QString& pageId) const;

        /** @return How deep a page is: 1 at the top. */
        int depthOf(const QString& pageId) const;

        /** @return A page and every page inside it. */
        QStringList subtreeOf(const QString& pageId) const;

        /** @return Every page as somewhere a new page may go: id and title, indented by depth. */
        QVector<QPair<QString, QString>> placesForNewPage() const;

        /** @return Whether this account writes in the open channel. */
        bool canWrite() const;

        /** @return @p plain sealed under @p channelId's key; empty without one. */
        QString seal(const QString& plain, const QString& channelId) const;

        /** @return @p sealed opened under @p channelId's key; empty without one. */
        QString unseal(const QString& sealed, const QString& channelId) const;

        /** @return Who an id names, for showing. */
        QString nameOf(quint64 userId) const;

        /** @brief A request, sent if connected. */
        void send(quint32 magic, const QJsonObject& request);

        /** @brief Held weakly: the window may go before the session's and the server's last signals reach this. */
        QPointer<ChatPage>      page_;
        UiController*           uiController_;
        MessageController*      messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;
        network::AttachmentTransfer* transfer_;
        ui::IUserPrompts*       prompts_;

        SidePanel* panel_ = nullptr;
        QTimer*    renew_ = nullptr;
        ComposerAttachments* files_ = nullptr;

        /** @brief The channel shown, its pages by id, and the roles that write there. */
        QString channel_;
        QHash<QString, Page> pages_;
        QStringList editors_;
        bool listKnown_ = false;

        /** @brief The page open, as it reads now; and the one the page view last showed. */
        QString open_;
        QString shown_;
        QString openBody_;
        QStringList openMedia_;
        QVector<model::docs::VersionInfo> versions_;
        qint64 versionCount_ = 0;
        /** @brief A page to open once the list has it: one just made, or one a link names. */
        QString wanted_;

        /** @brief The page being written, if any. */
        Draft draft_;
        bool editing_ = false;
        bool uploading_ = false;

        QPointer<DocsHistoryDialog> history_;
        QString historyPage_;
        int historyOffset_ = 0;

        /** @brief The open page's backlinks, and its own access rows when this account may change them. */
        QStringList backlinks_;
        QVector<model::docs::AccessRow> openAccess_;
        bool accessKnown_ = false;

        /** @brief A dialog to show once its page is open: who may see it. */
        QString accessWanted_;

        /** @brief Where a new page goes, while the channel's templates are asked for. */
        QString newPageParent_;
        bool templatesAsked_ = false;

        /** @brief A page being taken away: what it holds, the words still to come, and where it goes. */
        struct ExportJob {
            bool pdf = false;
            QString path;
            QStringList order;               ///< The page first, then the pages below it, in tree order.
            QHash<QString, int> depth;
            QHash<QString, QString> bodies;
            QHash<QString, QStringList> media;
            QStringList waiting;
            QString channel;                 ///< Whose key the pages are sealed under; its pages only.
            quint64 serial = 0;              ///< Which export, for a retry that outlives it.
            int retries = 0;                 ///< Times the page waited for was asked again.
            int missing = 0;                 ///< Pages the server would not give, left out.
        };
        std::optional<ExportJob> export_;
        quint64 exportSerial_ = 0;

        /** @brief Ends an export still asking for pages: its channel or connection is gone. */
        void dropGatheringExport();
        QPointer<DocsExport> exporter_;

        /** @brief Viewing or Suggesting while not writing; the bar's modes, in the order offered. */
        Mode mode_ = Mode::Viewing;
        QVector<Mode> barModes_;

        /** @brief A comment as this client has it: what the server keeps, and its words opened. */
        struct Talk {
            model::docs::Comment info;
            utils::docs::CommentWords words;
        };

        /** @brief The open page's comments, oldest first; the threads whose text is gone; the one gone to. */
        QString commentsPage_;
        QVector<Talk> comments_;

        /** @brief Comments come in pages: asks sent and not yet answered (their generations), which list they belong to, and where it is. */
        QVector<quint64> commentAsks_;
        quint64 commentsGeneration_ = 0;
        bool commentsPaging_ = false;
        int commentsPages_ = 0;
        QString commentsAfter_;
        QVector<Talk> commentsAsLoaded_;   ///< What was shown before the list was asked for again: its opened words are kept.
        QTimer* commentsRefresh_ = nullptr;
        QSet<QString> stale_;
        QHash<QString, QPair<int, int>> where_;   ///< Each open thread's text on the page now: stretch, start.
        int commentsTab_ = -1;
        QString currentThread_;
        bool showResolved_ = false;

        /** @brief A suggestion being accepted: its page's words with it applied, saved once held, then settled. */
        QString acceptBody_;
        QString pendingSettle_;
        bool autoSave_ = false;
    };

}
