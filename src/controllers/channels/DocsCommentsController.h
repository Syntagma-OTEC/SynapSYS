/** @file DocsCommentsController.h @brief What is said about the docs page open: its comments and suggestions, marked on the page and written. */
#pragma once

#include "ControllerContext.h"

#include "src/model/Docs.h"
#include "src/content/DocsText.h"

#include <QObject>

class QTimer;
class SidePanel;

namespace synapsys::controller {

    class DocsController;
    struct DocsState;

    /** @brief A docs channel's comments on the page open: the side panel's Comments tab and the marks on the page. */
    class DocsCommentsController : public QObject {
        Q_OBJECT
    public:
        DocsCommentsController(const ControllerContext& context, const DocsController& docs, SidePanel* panel, QObject* parent);

        /** @brief A comment as this client has it: what the server keeps, and its words opened. */
        struct Talk {
            model::docs::Comment info;
            utils::docs::CommentWords words;
        };

        /** @return Whether this account may comment on the open page and suggest changes to it. */
        bool canComment() const;

        /** @brief Another channel: nothing of the last one's comments is kept. */
        void reset();

        /** @brief A page shown: its comments asked for when it is another page, marked again on its words either way. */
        void pageShown(const QString& pageId);

        /** @brief Bursts of changes on @p pageId (a reply, a resolve, a delete) are one ask, as the ask is for every comment of the page. */
        void changedOn(const QString& pageId);

        /** @brief A page of the open page's comments, as the server sent it, or why it did not; the rest is asked for. */
        void showComments(const QJsonObject& answer, bool ok);

        /** @brief The Comments tab: the open threads in page order, then the resolved ones if shown. */
        void fillTab();

        /** @return The comment with @p id; null when there is none. */
        const Talk* find(const QString& id) const;

    signals:
        /** @brief What the panel shows changed. */
        void changed();

        /** @brief An editor accepted suggestion @p id. */
        void acceptRequested(const QString& id);

    private:
        /** @brief Asks for the open page's comments: the first page, or the one after thread @p after. */
        void requestComments(const QString& after = QString());

        /** @brief Marks on the page the text each open thread is about; notes which are no longer there. */
        void refreshHighlights();

        /** @brief Asks for a comment, a reply or a suggestion, seals it and sends it. */
        void writeComment(const QString& threadId, const QString& quote, int block, int from, bool suggestion);

        /** @brief Shows a thread's card, marked, in the Comments tab. */
        void goToThread(const QString& id);

        ControllerContext context_;
        const DocsController& docs_;
        const DocsState& state_;
        SidePanel* panel_;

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
    };

}
