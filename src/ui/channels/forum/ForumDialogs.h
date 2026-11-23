/**
 * @file ForumDialogs.h
 * @brief Writing a forum post, setting a forum's guidelines, tags and mode, and picking another post.
 * @author SashexSRB
 */

#pragma once

#include "src/model/Forum.h"

#include <QDialog>
#include <QPair>
#include <QStringList>
#include <QVector>

class QButtonGroup;
class QCheckBox;
class QLabel;
class QTimer;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QVBoxLayout;
class QWidget;

/**
 * @class ForumPostDialog
 * @brief A new forum post, or one being changed: its title, tags, words and, when new, pictures and files.
 */
class ForumPostDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @param tags The forum's tags, ids and names; a post takes at least one when there are any.
     * @param title The title to start from; empty for a new post.
     * @param body Its words as they would be typed.
     * @param chosen The tags it has.
     * @param editing Whether a post is being changed: what it carries stays as it is.
     */
    ForumPostDialog(const QVector<QPair<QString, QString>>& tags, const QString& title, const QString& body,
                    const QStringList& chosen, bool editing, QWidget* parent = nullptr);

    QString title() const;
    QString body() const;

    /** @return The ids of the tags picked. */
    QStringList tags() const;

    /** @return The files to attach to a new post. */
    QStringList files() const { return files_; }

    /** @brief A post like the one being written, as the forum has it. */
    struct Similar {
        QString id;
        QString title;
        bool solved = false;
        int replies = 0;
    };

    /**
     * @brief Looks for similar posts as the title is typed: similarWanted() after a pause, once it is
     *        long enough, and only for a new post. @p answers says them as answered questions.
     */
    void offerSimilar(bool answers);

    /** @brief The posts like @p title; a title since changed is not shown. */
    void setSimilar(const QString& title, const QVector<Similar>& posts);

signals:
    /** @brief The title, typed and paused on: posts like it are wanted. */
    void similarWanted(const QString& title);

    /** @brief A similar post's Open was clicked. */
    void openRequested(const QString& postId);

private:
    /** @brief Offers posting once there is a title, words and, where there are tags, a tag. */
    void refresh();

    /** @brief Lists the files picked, each with its way out. */
    void showFiles();

    QLineEdit*      title_ = nullptr;
    QPlainTextEdit* body_ = nullptr;
    QButtonGroup*   tagGroup_ = nullptr;
    QLabel*         tagNote_ = nullptr;
    QWidget*        fileList_ = nullptr;
    QVBoxLayout*    fileRows_ = nullptr;
    QPushButton*    post_ = nullptr;
    QStringList     files_;
    bool            hasTags_ = false;
    bool            editing_ = false;

    /** @brief See offerSimilar(). */
    QWidget*        similar_ = nullptr;
    QLabel*         similarHead_ = nullptr;
    QVBoxLayout*    similarRows_ = nullptr;
    QTimer*         similarPause_ = nullptr;
    QString         askedFor_;
    bool            answers_ = false;
};

/**
 * @class ForumSettingsDialog
 * @brief A forum's guidelines and its tags, added, renamed and taken away.
 */
class ForumSettingsDialog : public QDialog {
    Q_OBJECT
public:
    /** @param qa Whether it is in question and answer mode. */
    ForumSettingsDialog(const synapsys::model::forum::SettingsText& current, bool qa, QWidget* parent = nullptr);

    /** @return The guidelines and tags as written; a new tag with a new id. */
    synapsys::model::forum::SettingsText settings() const;

    /** @return Whether question and answer mode is on. */
    bool qa() const;

private:
    struct TagRow {
        QWidget*   box = nullptr;
        QString    id;
        QLineEdit* name = nullptr;
    };

    void addTag(const QString& id, const QString& name);
    void refresh();

    QPlainTextEdit*  guidelines_ = nullptr;
    QCheckBox*       qa_ = nullptr;
    QVBoxLayout*     tagRows_ = nullptr;
    QVector<TagRow*> tags_;
    QPushButton*     add_ = nullptr;
    QPushButton*     save_ = nullptr;
};

/**
 * @class ForumPostPickDialog
 * @brief Another post of the forum, found by its title: the original of a duplicate, or where a post is merged into.
 */
class ForumPostPickDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief One post to pick. */
    struct Choice {
        QString id;
        QString title;
        bool solved = false;
        int replies = 0;
    };

    /**
     * @param title What is being done, as the dialog's heading.
     * @param note What it does.
     * @param action What its button says.
     * @param answers Whether the forum's posts are questions, answered rather than solved.
     */
    ForumPostPickDialog(const QString& title, const QString& note, const QString& action, bool answers, QWidget* parent = nullptr);

    /** @brief The posts found for @p query; an answer for words since changed is not shown. */
    void setChoices(const QString& query, const QVector<Choice>& choices);

    /** @return The words being searched for, trimmed. */
    QString query() const;

    /** @return The post picked; empty for none. */
    QString picked() const { return picked_; }

signals:
    /** @brief The words searched for changed, and settled: posts are wanted for them. */
    void queryChanged(const QString& query);

private:
    QLineEdit*   search_ = nullptr;
    QVBoxLayout* rows_ = nullptr;
    QLabel*      empty_ = nullptr;
    QPushButton* action_ = nullptr;
    QTimer*      pause_ = nullptr;
    QString      picked_;
    bool         answers_ = false;
};
