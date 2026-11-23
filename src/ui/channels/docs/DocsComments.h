/**
 * @file DocsComments.h
 * @brief What is said about a docs page: a pop-up to comment, reply or suggest a change, and a thread's card.
 * @author SashexSRB
 *
 * Both only show and ask: DocsController opens what was sealed, decides who
 * may do what, and seals and sends what is written. Everything shown here
 * is someone else's text, so it is shown as plain text.
 */

#pragma once

#include <QDialog>
#include <QFrame>
#include <QPixmap>
#include <QString>
#include <QVector>

class QLabel;
class QPlainTextEdit;
class QPushButton;

/**
 * @class DocsCommentDialog
 * @brief A comment on selected text, a reply to a thread, or a change to suggest for selected text.
 */
class DocsCommentDialog : public QDialog {
    Q_OBJECT
public:
    enum class Kind { Comment, Reply, Suggestion };

    /** @param quote The text it is about; for a suggestion, what its new text starts as. */
    DocsCommentDialog(Kind kind, const QString& quote, QWidget* parent = nullptr);

    /** @return The comment's words; a suggestion's reason, which may be empty. */
    QString words() const;

    /** @return A suggestion's new text. */
    QString replacement() const;

private:
    void refresh();

    Kind kind_;
    QString quote_;
    QPlainTextEdit* words_ = nullptr;
    QPlainTextEdit* replacement_ = nullptr;
    QLabel* problem_ = nullptr;
    QPushButton* send_ = nullptr;
};

/**
 * @class DocsThreadCard
 * @brief One thread in the Comments tab: the text it is about, the comment, its replies, and what may be done.
 */
class DocsThreadCard : public QFrame {
    Q_OBJECT
public:
    /** @brief One comment of a thread, as shown. */
    struct Entry {
        QString id;
        QString author;
        QPixmap avatar;
        QString when;
        QString text;
        bool deletable = false;    ///< Its author's, or someone who may remove it.
    };

    /** @brief A thread, as shown, and what this account may do with it. */
    struct Thread {
        QString id;
        bool suggestion = false;
        int state = 0;             ///< A suggestion's: open, accepted, rejected.
        bool resolved = false;
        bool stale = false;        ///< The text it is about is no longer on the page.
        QString quote;
        QString replacement;
        Entry first;
        QVector<Entry> replies;
        bool canReply = false;
        bool canResolve = false;
        bool canSettle = false;
    };

    explicit DocsThreadCard(const Thread& thread, QWidget* parent = nullptr);

    /** @return Which thread it shows. */
    QString threadId() const { return id_; }

    /** @brief Draws it as the one the reader went to, or not. */
    void setCurrent(bool current);

signals:
    void activated(const QString& threadId);
    void replyRequested(const QString& threadId);
    void resolveRequested(const QString& threadId, bool resolved);
    void settleRequested(const QString& threadId, bool accepted);
    void deleteRequested(const QString& commentId);

protected:
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    /** @return One comment: who, when, and what they wrote; deletable from its menu. */
    QWidget* entryWidget(const Entry& entry, bool reply);

    QString id_;
};
