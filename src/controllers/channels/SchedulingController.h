/**
 * @file SchedulingController.h
 * @brief Scheduling channels: their poll, painting when one is free, everyone's times, and the best ones.
 * @author SashexSRB
 *
 * A poll's title is sealed under the channel's key and opened here; its half
 * hours, and who is free in which, come as the server keeps them. This
 * account's times are painted in the view and sent a moment after the last
 * stroke; everyone's arrive as they change. The best times are worked out
 * here, and the first one made into an event in a calendar on request.
 */

#pragma once

#include "src/model/Scheduling.h"
#include "src/ui/components/elements/Scheduling/SchedulingView.h"

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

class ChatPage;
class SchedulingPanel;
class QTimer;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class CalendarController;
    class MessageController;
    class NotificationController;
    class UiController;

    /**
     * @class SchedulingController
     * @brief Drives a scheduling channel's view and panel, and its poll's answers.
     */
    class SchedulingController : public QObject {
        Q_OBJECT
    public:
        SchedulingController(ChatPage* page, UiController* uiController, MessageController* messageController,
                             network::SocketManager* socketManager, session::ClientSession* session,
                             CalendarController* calendar, NotificationController* notifications, ui::IUserPrompts* prompts,
                             QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

    private:
        /** @return Whether a scheduling channel is what is open. */
        bool schedulingOpen() const;

        /** @brief What is open changed: the poll, its bar and its panel come or go. */
        void placeChanged();

        /** @brief Asks for the open channel's poll. */
        void request();

        /** @brief Sends this account's times now, if any are painted and not yet sent. */
        void flushMine();

        /** @brief One frame of MAGIC_SCHED_*. */
        void handleFrame(quint32 magic, const QJsonObject& obj);

        /** @brief The channel's poll as the server sent it. */
        void showPoll(const QJsonObject& answer);

        /** @brief Somebody said when they are free: the counts follow. */
        void applyAnswer(quint64 userId, const QByteArray& free);

        /** @brief The bar, the view and the panel, as the poll stands. */
        void refresh();
        void refreshBar();
        void refreshPanel();

        /** @brief Asks for a new poll, in place of the one there is. */
        void newPoll();

        /** @brief Makes the best time an event in the first calendar this account may add to. */
        void createEvent();

        /** @return The calendar the best time would go to; 0 for none. */
        quint64 targetCalendar() const;

        /** @return "Saturday 17 Oct, 19:00–21:30" */
        static QString whenText(qint64 startMs, qint64 endMs);

        /** @return Whether this account may paint its times: it may answer, and the poll is open. */
        bool mayAnswer() const;

        QString seal(const QString& plain, const QString& channelId) const;
        QString unseal(const QString& sealed, const QString& channelId) const;
        QString nameOf(quint64 userId) const;
        void send(quint32 magic, const QJsonObject& request);

        QPointer<ChatPage>      page_;
        UiController*           uiController_;
        MessageController*      messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;
        CalendarController*     calendar_;
        NotificationController* notifications_;
        ui::IUserPrompts*       prompts_;

        SchedulingPanel* panel_ = nullptr;

        /** @brief The channel shown, and how. */
        QString channel_;
        QHash<QString, int> modes_;
        bool loaded_ = false;

        /** @brief Its poll, as the server keeps it, and its title opened. */
        std::optional<model::scheduling::PollInfo> poll_;
        QString title_;
        bool mayChange_ = false;

        /** @brief Who is free when: per half hour, per member, and this account's own. */
        QVector<int> counts_;
        QHash<quint64, QByteArray> answers_;
        bool answersComplete_ = true;
        int answered_ = 0;
        QByteArray mine_;

        /** @brief Who has not said: the first so many, and how many in all. */
        QStringList notYet_;
        int notYetCount_ = 0;

        QVector<model::scheduling::PastPoll> history_;

        /** @brief This account's times wait a moment after the last stroke before they go. */
        QTimer* saveTimer_ = nullptr;
        bool unsaved_ = false;

        /** @brief "Remind them" comes back when it may be used again. */
        QTimer* remindTimer_ = nullptr;
    };

}
