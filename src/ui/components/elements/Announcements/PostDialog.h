/**
 * @file PostDialog.h
 * @brief Writing an announcement post: a title, a body, and a cover picture if wanted.
 * @author SashexSRB
 */

#pragma once

#include "src/model/Post.h"

#include <QDateTime>
#include <QDialog>
#include <QPair>
#include <QVector>

class QAbstractButton;
class QButtonGroup;
class QComboBox;
class QDateEdit;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

/** @brief When a post goes out, and where else: for a new post, and for one waiting to go out. */
struct PostPublishing {
    bool offered = false;                         ///< Whether it may go out later and to other channels.
    QDateTime at;                                 ///< A waiting post's time; invalid to start from now.
    QVector<QPair<QString, quint64>> channels;    ///< Other announcement channels this account may post in, named.
    QVector<quint64> also;                        ///< Those picked.
    bool channelsFixed = false;                   ///< A waiting post's copies stay where they are.
    bool confirm = false;                         ///< It asks its readers to press Got it, to start from.
};

/**
 * @class PostDialog
 * @brief A new post, or one being changed: now or later, here and in other channels.
 */
class PostDialog : public QDialog {
    Q_OBJECT
public:
    using Publishing = PostPublishing;

    /**
     * @param title The title to start from; empty for a new post.
     * @param body The body as it would be typed.
     * @param hasCover Whether the post being changed has a cover, which stays unless taken off.
     * @param editing Whether a post is being changed; its cover is then not replaced here.
     * @param layout Where its cover goes, to start from.
     */
    PostDialog(const QString& title, const QString& body, bool hasCover, bool editing,
               synapsys::model::posts::Layout layout = synapsys::model::posts::Layout::Banner,
               const Publishing& publishing = Publishing(), QWidget* parent = nullptr);

    QString title() const;
    QString body() const;

    /** @return Where the cover goes, as picked. */
    synapsys::model::posts::Layout layout() const;

    /** @return A picture file to make the cover; empty for none. */
    QString coverPath() const { return coverPath_; }

    /** @return Whether the cover the post had is to go. */
    bool coverRemoved() const { return coverRemoved_; }

    /** @return When it is to go out, in UTC; invalid for now. */
    QDateTime publishAt() const;

    /** @return The other channels it also goes to. */
    QVector<quint64> alsoIn() const { return also_; }

    /** @return Whether it asks its readers to press Got it. */
    bool asksToConfirm() const;

private:
    /** @brief Offers posting once there is a title and a body. */
    void refresh();

    /** @brief Says which cover there will be. */
    void showCover();

    /** @brief When it goes out, and where else: the board's Publish and Also post in. */
    void addPublishing(class QVBoxLayout* root);

    /** @brief The channels it also goes to, as chips, and the way to add one. */
    void showAlso();

    /** @return The time of day picked or typed; invalid for anything that is not one. */
    QTime pickedTime() const;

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
    bool    editing_ = false;

    Publishing publishing_;
    QVector<quint64> also_;
    QPushButton* now_ = nullptr;
    QPushButton* later_ = nullptr;
    QWidget*     when_ = nullptr;
    QDateEdit*   date_ = nullptr;
    QComboBox*   time_ = nullptr;   ///< A time of day, picked from the quarter hours or typed as HH:mm.
    QLabel*      zone_ = nullptr;
    QHBoxLayout* chips_ = nullptr;
    QLabel*      problem_ = nullptr;
    QAbstractButton* confirm_ = nullptr;
};
