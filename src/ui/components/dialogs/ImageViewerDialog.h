/**
 * @file ImageViewerDialog.h
 * @brief A message's images at full size.
 * @author SashexSRB
 */

#pragma once

#include "src/content/MessageMarkup.h"

#include <QDialog>
#include <QImage>
#include <QVector>

class QLabel;
class QMovie;
class QBuffer;
class QPushButton;
class ImageCanvas;

/**
 * @class ImageViewerDialog
 * @brief Shows one image of a message at a time, fitted or zoomed, with save and copy.
 */
class ImageViewerDialog : public QDialog {
    Q_OBJECT

public:
    using Attachment = synapsys::utils::MessageMarkup::Attachment;

    /**
     * @brief Opens on one of a message's images; shown in an overlay over the window.
     * @param images All of the message's images, so the arrows can step through them.
     * @param start The one to show first.
     * @param parent Parent widget; the overlay takes it over.
     */
    ImageViewerDialog(const QVector<Attachment>& images, int start, QWidget* parent = nullptr);

    /**
     * @brief Asks where to save an image, and saves the file as it was sent.
     * @param image The image.
     * @param parent For the file dialog.
     */
    static void saveAs(const Attachment& image, QWidget* parent);

    /**
     * @brief Puts an image on the clipboard.
     * @param image The image.
     */
    static void copy(const Attachment& image);

protected:
    void keyPressEvent(QKeyEvent* e) override;

private:
    /** @brief Shows the image at @p index, loading it if need be. */
    void showImage(int index);

    /** @brief Puts the current image on the canvas once its file is here. */
    void refresh();

    QVector<Attachment> images_;
    int current_ = 0;
    ImageCanvas* canvas_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* details_ = nullptr;
    QPushButton* previous_ = nullptr;
    QPushButton* next_ = nullptr;
    QPushButton* save_ = nullptr;
    QPushButton* copy_ = nullptr;
};
