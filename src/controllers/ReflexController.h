/**
 * @file ReflexController.h
 * @brief The server's reflexes over the wire: managed, and used as commands and actions.
 * @author SashexSRB
 *
 * The Reflexes section asks through it and hears back from it. Notices that
 * a reflex paused itself arrive here whether the section is open or not, so
 * the chat page can say so. For everyone, it keeps the commands they may use
 * in each channel and the actions they may use, and the answers only they
 * see, which the server never keeps.
 */
#pragma once

#include <functional>

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QVector>

namespace synapsys::network { class AttachmentTransfer; class SocketManager; }
namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class IUserPrompts; }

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
         * @param ref Whose save it is ("editor", "import"…): its answer carries it, so each takes only its own.
         */
        void save(const QString& id, const QJsonObject& definition, bool enabled, const QString& picture, bool confirmEveryone,
                  const QString& ref);

        /** @brief Deletes one; removed() or actionFailed() answers. */
        void remove(const QString& id);

        /** @brief Switches one on or off; switching on may be refused NEEDS_CONFIRM until @p confirmEveryone (enableRefused()). */
        void setEnabled(const QString& id, bool enabled, bool confirmEveryone);

        /** @brief Pauses every reflex at once, or lets them run again. */
        void setPausedAll(bool paused);

        /**
         * @brief A list's columns, in order, as ids and names, for picking one in a trigger or a step: asked of the
         *        server, opened with the list's key, and handed to @p done; nothing if it cannot be read.
         */
        void listColumns(quint64 listId, std::function<void(const QVector<QPair<QString, QString>>&)> done);

        // --- Pictures and videos a post shows ---

        /**
         * @brief Where the editor uploads a post's pictures and videos, and how it tells the user what it refused.
         * @param transfer The uploads; it outlives nothing here, so it is watched.
         * @param prompts Messages to the user.
         */
        void setMediaUploads(synapsys::network::AttachmentTransfer* transfer, synapsys::ui::IUserPrompts* prompts);

        /** @brief How large a file the server takes, as it said at login. */
        void setMaxFileBytes(qint64 bytes) { maxFileBytes_ = bytes; }

        /** @return Where uploads go; null before setMediaUploads(), or once it is gone. */
        synapsys::network::AttachmentTransfer* attachmentTransfer() const;

        /** @return How the user is told; null before setMediaUploads(). */
        synapsys::ui::IUserPrompts* prompts() const { return prompts_; }

        /** @return The largest file the server takes; 0 until it has said. */
        qint64 maxFileBytes() const { return maxFileBytes_; }

        // --- Commands and actions, for anyone ---

        /**
         * @return The commands the user may use in a channel, as last heard; asks again when it is
         *         older than half a minute, and commandsReceived() tells when the answer is in.
         */
        QJsonArray commands(quint64 channelId);

        /** @brief Uses a command; commandRefused() says why when it was not taken. */
        void runCommand(quint64 channelId, const QString& name, const QJsonObject& options);

        /** @brief Asks for the actions the user may use; actionsChanged() tells when they are in. */
        void requestActions();

        /** @return The actions the user may use on a message: {id, label}. */
        QJsonArray messageActions() const { return messageActions_; }

        /** @return The actions the user may use on a member: {id, label}. */
        QJsonArray memberActions() const { return memberActions_; }

        /** @brief Uses an action on a message (@p messageId) or on a member (@p userId). */
        void runAction(const QString& id, const QString& messageId, const QString& userId);

        /** @return The answers only the user sees, kept for a channel until dismissed. */
        QVector<QJsonObject> privateAnswers(quint64 channelId) const { return answers_.value(channelId); }

        /** @brief Dismisses one. */
        void dismissAnswer(quint64 channelId, const QString& localId);

        // --- Buttons under reflex posts, and forms they ask with: for anyone ---

        /** @brief Presses a post's button; buttonRefused() answers a refusal, the post's update everything else. */
        void press(const QString& messageId, int button);

        /** @brief Picks from a post's dropdown of roles: what they want of its roles now; refusals as buttonRefused(). */
        void pick(const QString& messageId, const QVector<quint64>& roles);

        /** @brief Hands a channel a reflex made to the administrators for good; a refusal comes as takeOverRefused(). */
        void takeOverChannel(quint64 channelId);

        /** @brief Answers a form a reflex asked with, the text answers plain; formAnswered() answers. */
        void answerForm(const QString& runId, const QJsonArray& answers);

        /** @brief Closes a form unanswered: its run ends. */
        void cancelForm(const QString& runId);

        // --- Test runs, history, schedules, versions and saved values: for managers ---

        /** @brief Runs a definition dry; testDone() or testFailed() answers. */
        void test(const QString& id, const QJsonObject& definition, const QJsonObject& pretend);

        /** @brief Asks for a reflex's last runs, or every reflex's with an empty id; historyReceived() answers. */
        void requestHistory(const QString& id);

        void stopRun(const QString& id, const QString& runId);
        void runAgain(const QString& id, const QString& runId);
        void runNow(const QString& id);

        void requestVersions(const QString& id);
        void requestVersion(const QString& id, int n);
        void restore(const QString& id, int n, bool confirmEveryone);

        void requestValues();
        void requestValueEntries(const QString& id);

        /**
         * @brief Asks for a calendar's events to pick from, or with @p ids for the names of those picked;
         *        eventsReceived() answers.
         */
        void requestEvents(quint64 calendarId, const QVector<quint64>& ids = {}, bool byIds = false);

        /** @brief Makes a saved value (no id) or changes its range; valueAnswered() carries @p ref in its details. */
        void saveValue(const QJsonObject& value, const QString& ref);
        void deleteValue(const QString& id);

        /** @brief Changes an entry by hand: {number} | {removeLine} | {reset: true}. */
        void setValue(const QString& id, const QString& user, const QJsonObject& change);

    signals:
        /** @brief Every reflex as the server has them now: its answer to a request, or because one changed. */
        void listReceived(const QJsonArray& reflexes, bool pausedAll, int limit);

        void reflexReceived(const QString& id, const QJsonObject& definition, const QJsonObject& summary);
        void reflexFailed(const QString& id, const QString& error);

        /** @brief A save went through; @p ref says whose it was. */
        void saved(const QString& id, const QString& ref);

        /** @brief A save refused: its code, and where and what it was about (where, permission, role, channel); @p ref whose. */
        void saveFailed(const QString& error, const QJsonObject& details, const QString& ref);

        /** @brief Switching one on or off was refused: NEEDS_CONFIRM asks for the confirmation a save asks. */
        void enableRefused(const QString& id, const QString& error, const QJsonObject& details);

        void removed(const QString& id);

        /** @brief Something other than a save was refused. */
        void actionFailed(const QString& error);

        /** @brief A reflex paused itself; @p args say what it can no longer do. */
        void pausedItself(const QString& id, const QString& name, const QString& reason, const QJsonObject& args);

        /** @brief The commands for a channel are in. */
        void commandsReceived(quint64 channelId);

        /** @brief The server answered a command, by its name: taken, or why not in words. */
        void commandAnswered(const QString& name, bool taken, const QString& text);

        /** @brief An action was not taken; @p text says why in words. */
        void actionRefused(const QString& text);

        /** @brief The actions the user may use changed. */
        void actionsChanged();

        /** @brief An answer only the user sees came, for a channel: {localId, channelId, reflex, text, at, invocation}. */
        void privateAnswerArrived(quint64 channelId, const QJsonObject& answer);

        /** @brief One was dismissed. */
        void privateAnswerDismissed(quint64 channelId, const QString& localId);

        void testDone(const QJsonArray& results);
        void testFailed(const QString& error, const QJsonObject& details);
        void historyReceived(const QString& id, const QJsonArray& runs);
        void versionsReceived(const QString& id, const QJsonArray& versions);
        void versionReceived(const QString& id, int n, const QJsonObject& definition, bool enabled);
        void restored(const QString& id);
        void restoreFailed(const QString& error, const QJsonObject& details);

        /** @brief Stop, run again or run now was answered: @p error empty when it was taken. */
        void runAnswered(const QString& what, const QString& error);

        void valuesReceived(const QJsonArray& values, int limit);

        /**
         * @brief A calendar's events came: each {id, title (plain; empty when it cannot be read), start, end, allDay, repeat, until}.
         * @param byIds Whether they were asked for by id: @p missing then lists the ids that are gone.
         * @param more Whether the calendar holds more than were listed.
         */
        void eventsReceived(quint64 calendarId, bool byIds, const QJsonArray& events, bool more, const QVector<quint64>& missing);

        /** @brief The events could not be listed: @p error is the server's code. */
        void eventsFailed(quint64 calendarId, const QString& error);
        void valueEntriesReceived(const QString& id, const QJsonArray& entries);

        /** @brief A saved value was made, changed, deleted or set by hand: @p error empty when it was. */
        void valueAnswered(const QString& what, const QString& error, const QJsonObject& details);

        /** @brief A press was refused: @p retryAfterSeconds for a press too soon. */
        void buttonRefused(const QString& error, int retryAfterSeconds);

        /** @brief Taking a channel over was refused: FORBIDDEN, NOT_FOUND or a busy server. */
        void takeOverRefused(const QString& error);

        /** @brief A reflex asks the user something: {title, description, questions}, answered by @p until (ms). */
        void formAsked(const QString& runId, const QJsonObject& reflex, const QJsonObject& form, qint64 until);

        /** @brief A form's answers or its closing were answered: @p error empty when taken. */
        void formAnswered(const QString& runId, const QString& error);

    private:
        QPointer<synapsys::network::AttachmentTransfer> transfer_;
        synapsys::ui::IUserPrompts* prompts_ = nullptr;
        qint64 maxFileBytes_ = 0;

        void handleFrame(quint32 magic, const QJsonObject& obj);
        void send(quint32 magic, const QJsonObject& request);

        /** @brief A channel's commands as last heard, and when. */
        struct Commands {
            QJsonArray list;
            qint64 at = 0;
            bool asked = false;
        };

        /** @brief Forgets what was kept for the last login. */
        void forget();

        /** @brief Who waits for a list's columns, by list. */
        QHash<quint64, QVector<std::function<void(const QVector<QPair<QString, QString>>&)>>> columnsWanted_;

        QHash<quint64, Commands> commands_;
        QJsonArray messageActions_;
        QJsonArray memberActions_;
        QHash<quint64, QVector<QJsonObject>> answers_;
        int nextAnswer_ = 0;

        // Whose saves are still out, oldest first: an answer refused before the server read it names nobody.
        QStringList savesOut_;
        QStringList valueSavesOut_;

        /** @return Whose an answer is: the ref it carries, or the oldest still out. */
        static QString ownerOf(const QJsonObject& answer, QStringList& out);

        MessageController* messageController_ = nullptr;
        synapsys::network::SocketManager* socketManager_ = nullptr;
        synapsys::session::ClientSession* session_ = nullptr;
    };
}
