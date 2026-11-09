/**
 * @file ForumView.h
 * @brief A forum's list of posts: search, tags to filter by, an order, and a row per post.
 * @author SashexSRB
 *
 * Each row says a post's title, whether it is solved, the start of what it
 * says, its tags and author, and on the right how many replies it has and
 * when it last had one. Pinned posts come first and say so. The view holds
 * only what it is given; ForumController asks the server and fills it.
 */

#pragma once

#include "src/model/Forum.h"

#include <QDateTime>
#include <QFrame>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

class QButtonGroup;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListView;
class QStackedWidget;
class QTimer;
class QToolButton;
class ForumListModel;

/**
 * @class ForumView
 * @brief Lists a forum's posts, and says how the reader wants them filtered and ordered.
 */
class ForumView : public QFrame {
    Q_OBJECT
public:
    /** @brief One post, as its row shows it. */
    struct Row {
        QString id;             ///< Its message.
        QString title;
        QString excerpt;        ///< The start of what it says, on one line.
        QStringList tags;       ///< Its tags' names.
        QString author;
        int replies = 0;
        QDateTime lastActivity;
        bool solved = false;
        bool pinned = false;
        bool locked = false;    ///< No new replies.
        bool duplicate = false; ///< Closed as a duplicate of another post.
    };

    explicit ForumView(QWidget* parent = nullptr);

    /**
     * @brief The forum's tags, to filter by: ids and names, in order.
     *        The one chosen stays chosen while the forum still has it.
     */
    void setTags(const QVector<QPair<QString, QString>>& tags);

    /** @return The tag to filter by; empty for all. */
    QString tag() const { return tag_; }

    /** @return The words to search for, trimmed. */
    QString query() const;

    /** @return The order chosen. */
    synapsys::model::forum::Sort sort() const { return sort_; }

    /** @brief Back to every post, latest activity first, nothing searched: as a forum opens. */
    void resetFilters();

    /** @brief Question and answer mode: each row leads with a box of how many answers, green once one is accepted. */
    void setAnswers(bool on);

    /** @brief A first page of posts, in place of what was shown. */
    void setRows(const QVector<Row>& rows, bool more);

    /** @brief The next page, after what is shown. */
    void appendRows(const QVector<Row>& rows, bool more);

    /** @brief One post's row, as it is now, where it is: nothing moves, nothing scrolls. */
    void updateRow(const Row& row);

    /** @brief Says the posts are on their way. */
    void setLoading();

    /** @brief Says why there are none: @p words, under nothing. */
    void setProblem(const QString& words);

    /** @return How many posts are shown. */
    int shownCount() const;

    /** @return The id of the post shown at @p row of the list, for its menu. */
    QString postAt(const QPoint& viewportPos) const;

signals:
    /** @brief The search, the tag or the order changed: the first page again. */
    void filtersChanged();

    /** @brief Scrolled to the end of what is shown while there is more. */
    void moreWanted();

    /** @brief A post was clicked, to open it. */
    void postActivated(const QString& postId);

    /** @brief A post's menu was asked for, at @p globalPos. */
    void postMenuRequested(const QString& postId, const QPoint& globalPos);

protected:
    void changeEvent(QEvent* event) override;

private:
    void retranslate();
    void showSortText();

    QLineEdit*      search_ = nullptr;
    QWidget*        tagRow_ = nullptr;
    QHBoxLayout*    tagLayout_ = nullptr;
    QButtonGroup*   tagGroup_ = nullptr;
    QToolButton*    sortButton_ = nullptr;
    QStackedWidget* body_ = nullptr;
    QListView*      list_ = nullptr;
    QLabel*         note_ = nullptr;
    ForumListModel* model_ = nullptr;
    QTimer*         typing_ = nullptr;

    QVector<QPair<QString, QString>> tags_;
    QString tag_;
    synapsys::model::forum::Sort sort_ = synapsys::model::forum::Sort::Activity;
    bool more_ = false;
    bool askedMore_ = false;
};
