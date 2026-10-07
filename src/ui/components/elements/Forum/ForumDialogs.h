/**
 * @file ForumDialogs.h
 * @brief Writing a forum post, and setting a forum's guidelines and tags.
 * @author SashexSRB
 */

#pragma once

#include "src/model/Forum.h"

#include <QDialog>
#include <QPair>
#include <QStringList>
#include <QVector>

class QButtonGroup;
class QLabel;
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
};

/**
 * @class ForumSettingsDialog
 * @brief A forum's guidelines and its tags, added, renamed and taken away.
 */
class ForumSettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit ForumSettingsDialog(const synapsys::model::forum::SettingsText& current, QWidget* parent = nullptr);

    /** @return The guidelines and tags as written; a new tag with a new id. */
    synapsys::model::forum::SettingsText settings() const;

private:
    struct TagRow {
        QWidget*   box = nullptr;
        QString    id;
        QLineEdit* name = nullptr;
    };

    void addTag(const QString& id, const QString& name);
    void refresh();

    QPlainTextEdit*  guidelines_ = nullptr;
    QVBoxLayout*     tagRows_ = nullptr;
    QVector<TagRow*> tags_;
    QPushButton*     add_ = nullptr;
    QPushButton*     save_ = nullptr;
};
