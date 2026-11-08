/**
 * @file ThreadToForumDialog.h
 * @brief Turning a thread into a forum post: which forum, with which of its tags.
 * @author SashexSRB
 *
 * Only asks: ThreadController offers the forums this account may post in,
 * fetches the chosen one's tags, and sends what was picked. The server does
 * the copying.
 */

#pragma once

#include <QDialog>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

class QButtonGroup;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QWidget;

/**
 * @class ThreadToForumDialog
 * @brief Which forum a thread becomes a post in, and its tags.
 */
class ThreadToForumDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @param replies How many messages follow its first, as the thread counts them.
     * @param forums The forums this account may post in, ids and names.
     */
    ThreadToForumDialog(int replies, const QVector<QPair<QString, QString>>& forums, QWidget* parent = nullptr);

    /** @return The forum chosen. */
    QString forumId() const;

    /** @return The ids of the tags picked. */
    QStringList tags() const;

    /** @brief The tags of forum @p forumId, ids and names, once known; another forum's are let go. */
    void setTags(const QString& forumId, const QVector<QPair<QString, QString>>& tags);

signals:
    /** @brief A forum was chosen: its tags are wanted. */
    void forumChosen(const QString& forumId);

private:
    /** @brief Offers creating the post once the forum's tags are known and, where it has some, one is picked. */
    void refresh();

    QComboBox*    forum_ = nullptr;
    QWidget*      tagBox_ = nullptr;
    QHBoxLayout*  tagRow_ = nullptr;
    QButtonGroup* tagGroup_ = nullptr;
    QLabel*       tagNote_ = nullptr;
    QPushButton*  create_ = nullptr;
    QString       tagsOf_;         ///< The forum the tags shown are of; empty while they are asked for.
    bool          hasTags_ = false;
};
