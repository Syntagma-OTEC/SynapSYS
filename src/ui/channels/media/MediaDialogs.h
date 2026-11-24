/**
 * @file MediaDialogs.h
 * @brief Adding to a media channel: pictures, videos and sounds from disk, a link, and a new title.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/dialogs/PickDialog.h"

#include <QDialog>
#include <QStringList>
#include <QVector>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;
class QWidget;

/** @brief The pictures, videos and sounds picked to upload, each with the title it will have; a sound with a cover, if one is picked. */
class MediaUploadDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief Most files uploaded at once. */
    static constexpr int kMaxFiles = 20;

    /** @param paths The files picked; their names are the titles to start with. */
    explicit MediaUploadDialog(const QStringList& paths, QWidget* parent = nullptr);
    ~MediaUploadDialog() override;

    /** @return The files kept, and their titles, in order. */
    QStringList paths() const;
    QStringList titles() const;

    /** @return Each kept file's cover, in order: a picture's path for a sound given one, empty otherwise. */
    QStringList covers() const;

private:
    struct Row {
        QWidget*     box = nullptr;
        QString      path;
        QLineEdit*   title = nullptr;
        QString      cover;
        QPushButton* coverButton = nullptr;
    };

    void refresh();

    QVBoxLayout*  rows_ = nullptr;
    QVector<Row*> files_;
    QPushButton*  upload_ = nullptr;
};

/** @brief A link to add, and the title it will have; its preview is the site's. */
class MediaLinkDialog : public QDialog {
    Q_OBJECT
public:
    explicit MediaLinkDialog(QWidget* parent = nullptr);

    /** @return The link, as written. */
    QString link() const;

    /** @return The title; empty for the page's own. */
    QString title() const;

    /** @return Whether @p link is one a preview may be fetched for: https, to a host on the internet. */
    static bool isAcceptable(const QString& link);

private:
    QLineEdit*   link_ = nullptr;
    QLineEdit*   title_ = nullptr;
    QPushButton* add_ = nullptr;
};

/** @brief Gallery items to tick, a page at a time as the controller fetches them: a new album (with its name), or more for one. */
class MediaAlbumPickDialog : public synapsys::ui::PickDialog {
    Q_OBJECT
public:
    /** @brief One item to tick. */
    struct Choice {
        QString id;
        QString title;
        QString meta;
        QString icon;   ///< Its kind's glyph.
    };

    /** @brief @p named: a new album, so its name is asked; @p one: one item, as an album's cover, rather than any number. */
    explicit MediaAlbumPickDialog(bool named, bool one = false, QWidget* parent = nullptr);

    /** @brief More items, after those there are, and whether there are more still. */
    void addChoices(const QVector<Choice>& choices, bool more);

    /** @return The name typed. */
    QString name() const;

    /** @return The ids ticked, in the gallery's order. */
    QStringList picked() const;

signals:
    /** @brief "Load more" was clicked. */
    void moreWanted();

private:
    void refresh();

    /** @brief One item's row: its box, and its id. */
    struct Pick {
        QCheckBox* box = nullptr;
        QString id;
    };

    bool named_;
    bool one_ = false;
    QLineEdit*   name_ = nullptr;
    QVector<Pick> picks_;
    QPushButton* more_ = nullptr;
    QPushButton* ok_ = nullptr;
};
