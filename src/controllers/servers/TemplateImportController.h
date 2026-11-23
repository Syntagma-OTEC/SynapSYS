/**
 * @file TemplateImportController.h
 * @brief Sends a template import to the server, then finishes what only the client can.
 * @author SashexSRB
 *
 * The server makes the roles, categories and channels of a plan in one go.
 * A forum's guidelines and tag names are sealed under its channel's key,
 * which only exists once the forum does: so once the server has answered and
 * the new channels' keys have arrived, each imported forum's settings are
 * sealed and saved here, one at a time, as the forum settings dialog would.
 *
 * Saving the server as a template is the other way round: the forums'
 * settings are asked for and unsealed here, and the rest is what the client
 * already holds.
 */

#pragma once

#include "src/model/Template.h"
#include "src/content/TemplateImport.h"

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QVector>

class QTimer;

namespace synapsys::network { class SocketManager; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {
    class ReflexController;

    class MessageController;

    /**
     * @class TemplateImportController
     * @brief MAGIC_TEMPLATE_*: whether Replace is offered, the import, and the imported forums' settings.
     */
    class TemplateImportController : public QObject
    {
        Q_OBJECT

    public:
        TemplateImportController(MessageController* messageController, synapsys::network::SocketManager* socketManager,
                                 synapsys::session::ClientSession* session, QObject* parent = nullptr);

        /** @brief Asks whether the server may be replaced; answered by stateReceived(). */
        void requestState();

        /**
         * @brief Sends a plan.
         * @param draft What it was made from, for the forums' settings afterwards.
         * @param plan What to make.
         */
        void importPlan(const synapsys::templates::Draft& draft, const synapsys::model::tmpl::Plan& plan);

        /** @return Whether an import is on its way or being finished. */
        bool busy() const { return busy_; }

        /**
         * @brief Saves the server as a SynapSYS template, once its forums' settings are in.
         * @param shape The server as the client knows it; forums' settings are filled in here.
         * @param path Where to write it.
         */
        void exportTemplate(const synapsys::templates::ServerShape& shape, const QString& path);

        /** @brief Where reflexes are read on export and saved on import; none for a template without them. */
        void setReflexController(ReflexController* reflexes);

    signals:
        /** @brief Whether Replace is on offer. */
        void stateReceived(bool replaceAllowed);

        /** @brief The server refused the import, or it failed; nothing was changed. */
        void importFailed(const QString& message);

        /**
         * @brief The import went through.
         * @param roles Roles made.
         * @param categories Categories made.
         * @param channels Channels made.
         */
        void imported(int roles, int categories, int channels);

        /**
         * @brief Every imported forum's settings are done with.
         * @param saved The forums whose guidelines and tags were set.
         * @param failed Those that could not be.
         */
        void forumsSettled(const QStringList& saved, const QStringList& failed);

        /**
         * @brief The Roles channels' pages are saved, or could not be.
         * @param saved Names of the Roles channels set up.
         * @param failed Names of those that could not be.
         */
        void rolesPagesSettled(const QStringList& saved, const QStringList& failed);

        /** @brief The template was written to @p path. */
        void exported(const QString& path);

        /** @brief The template could not be written. */
        void exportFailed(const QString& message);

        /** @brief The template's reflexes were saved, switched off, or refused. */
        void reflexesImported(int saved, int failed);

    private:
        /** @brief A forum still to have its guidelines and tags set. */
        struct PendingForum {
            QString channelId;
            QString name;
            QString guidelines;
            QStringList tags;
        };

        void handleFrame(quint32 magic, const QJsonObject& obj);
        void onImported(const QJsonObject& obj);

        /** @brief Seals and saves the next forum's settings once its key is here; gives up after a while. */
        void settleNext();

        /** @brief The answer to the forum settings just saved. */
        void onForumSaved(bool ok);

        void finishForums();
        void send(quint32 magic, const QJsonObject& request);

        /** @return What a refusal means, in words. */
        QString refusalText(const QJsonObject& obj) const;

        /** @brief One forum's settings, asked for while exporting. */
        void onForumSettings(const QJsonObject& obj);

        /** @brief Writes the export with what has arrived. */
        void finishExport();

        /** @brief Writes the file: forums' settings and reflexes in, or as many as came in time. */
        void writeExport();

        /** @brief After an import: the saved values first, then each reflex, switched off. */
        /** @return Whether there were reflexes to save: finishReflexes() ends it then. */
    bool importReflexes();

        /** @brief Lets members pick the template's roles, then saves its Roles pages. @return false when there are none. */
        bool importRolesPages();
        void saveNextRolesPage();
        void finishRolesPages();

        /** @brief One Roles page still to save. */
        struct PendingPage {
            QString channelId;
            QString name;
            QJsonObject page;   ///< Roles by the server's ids.
        };
        void saveNextReflex();
        void finishReflexes();

        MessageController* messageController_;
        synapsys::network::SocketManager* socketManager_;
        synapsys::session::ClientSession* session_;

        QTimer* keyWait_ = nullptr;
        synapsys::templates::Draft draft_;
        QVector<PendingForum> pending_;
        QStringList saved_;
        QStringList failed_;
        int waitedMs_ = 0;
        bool awaitingSave_ = false;
        bool busy_ = false;

        // Exporting.
        QTimer* exportWait_ = nullptr;
        synapsys::templates::ServerShape exportShape_;
        QString exportPath_;
        QStringList exportForums_;
        QStringList exportRolePages_;                 ///< Roles channels asked for their pages, not yet in.

        QPointer<ReflexController> reflexes_;
        enum class ExportPhase { Forums, Reflexes } exportPhase_ = ExportPhase::Forums;
        QStringList exportReflexIds_;                 ///< Asked for, not yet in.
        bool exportListAsked_ = false;

        QJsonObject importedRoles_, importedChannels_, importedCategories_;   ///< The server's answer: reference → new id.
        QVector<QJsonObject> pendingReflexes_;
        int valuesWaiting_ = 0;
        int reflexesSaved_ = 0, reflexesFailed_ = 0;
        bool reflexWaiting_ = false;
        QTimer* reflexWait_ = nullptr;

        QSet<QString> picksWaiting_;                  ///< Roles asked to be pickable, not yet answered.
        QVector<PendingPage> pendingPages_;
        QStringList pagesSaved_, pagesFailed_;
        bool pageWaiting_ = false;
        QTimer* pageWait_ = nullptr;
    };

}
