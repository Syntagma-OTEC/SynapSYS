/**
 * @file PostDialog.h
 * @brief Writing an announcement post: a title, a body, and a cover picture if wanted.
 * @author SashexSRB
 */

#pragma once

#include "src/model/Post.h"

#include <QDialog>

class QButtonGroup;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

/**
 * @class PostDialog
 * @brief A new post, or one being changed.
 */
class PostDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @param title The title to start from; empty for a new post.
     * @param body The body as it would be typed.
     * @param hasCover Whether the post being changed has a cover, which stays unless taken off.
     * @param editing Whether a post is being changed; its cover is then not replaced here.
     * @param layout Where its cover goes, to start from.
     */
    PostDialog(const QString& title, const QString& body, bool hasCover, bool editing,
               synapsys::model::posts::Layout layout = synapsys::model::posts::Layout::Banner, QWidget* parent = nullptr);

    QString title() const;
    QString body() const;

    /** @return Where the cover goes, as picked. */
    synapsys::model::posts::Layout layout() const;

    /** @return A picture file to make the cover; empty for none. */
    QString coverPath() const { return coverPath_; }

    /** @return Whether the cover the post had is to go. */
    bool coverRemoved() const { return coverRemoved_; }

private:
    /** @brief Offers posting once there is a title and a body. */
    void refresh();

    /** @brief Says which cover there will be. */
    void showCover();

    QLineEdit*      title_ = nullptr;
    QPlainTextEdit* body_ = nullptr;
    QLabel*         cover_ = nullptr;
    QPushButton*    pickCover_ = nullptr;
    QPushButton*    dropCover_ = nullptr;
    QPushButton*    post_ = nullptr;
    QButtonGroup*   layouts_ = nullptr;
    QString coverPath_;
    bool    hadCover_ = false;
    bool    coverRemoved_ = false;
};
