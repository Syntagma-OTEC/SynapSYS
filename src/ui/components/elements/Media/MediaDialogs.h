/**
 * @file MediaDialogs.h
 * @brief Adding to a media channel: pictures and videos from disk, a link, and a new title.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>
#include <QStringList>
#include <QVector>

class QLineEdit;
class QPushButton;
class QVBoxLayout;
class QWidget;

/**
 * @class MediaUploadDialog
 * @brief The pictures and videos picked to upload, each with the title it will have.
 */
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

private:
    struct Row {
        QWidget*   box = nullptr;
        QString    path;
        QLineEdit* title = nullptr;
    };

    void refresh();

    QVBoxLayout*  rows_ = nullptr;
    QVector<Row*> files_;
    QPushButton*  upload_ = nullptr;
};

/**
 * @class MediaLinkDialog
 * @brief A link to add, and the title it will have; its preview is the site's.
 */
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
