/**
 * @file ImageCropDialog.h
 * @brief Modal dialog that lets the user pan, zoom, and crop a square region
 *        out of an image — used for picking a new profile picture.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>
#include <QWidget>
#include <QPixmap>
#include <QPointF>

class QSlider;
class QLabel;
class QWheelEvent;
class QMouseEvent;

/**
 * @class CropCanvas
 * @brief Internal widget that renders a pannable/zoomable image inside a
 *        fixed-size square viewport, and exposes the currently visible
 *        region as a cropped QPixmap.
 *
 * The image always fully covers the viewport (like a typical avatar
 * cropper): the minimum zoom is whatever scale makes the image's shorter
 * side match the viewport, and panning is clamped so the viewport can never
 * show empty space.
 */
class CropCanvas : public QWidget
{
    Q_OBJECT

public:
    explicit CropCanvas(QWidget* parent = nullptr);

    /**
     * @brief Sets the source image and resets zoom/pan to defaults.
     */
    void setImage(const QPixmap& image);

    /**
     * @brief Renders the currently visible viewport region into a square
     *        pixmap.
     * @param outputSize Width/height (in px) of the returned pixmap.
     */
    QPixmap croppedImage(int outputSize = 512) const;

    QSize sizeHint() const override { return QSize(kViewportSize, kViewportSize); }
    QSize minimumSizeHint() const override { return sizeHint(); }

public slots:
    /**
     * @brief Sets zoom as a percentage, where 100 = minimum zoom (image just
     *        covers the viewport) and kMaxZoomPercent = maximum zoom.
     */
    void setZoomPercent(int percent);

signals:
    /** @brief Emitted whenever zoom changes (including via wheel/drag), so a slider can stay in sync. */
    void zoomPercentChanged(int percent);

protected:
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    static constexpr int kViewportSize   = 360;
    static constexpr qreal kMaxZoom      = 4.0; // 400%

    QPixmap sourceImage_;
    qreal   baseScale_  = 1.0; // scale at which the image just covers the viewport
    qreal   zoomFactor_ = 1.0; // multiplier on top of baseScale_, in [1.0, kMaxZoom]
    QPointF panOffset_;        // drawn-image-center offset from viewport center, in px

    bool  dragging_ = false;
    QPoint lastMousePos_;

    QRectF drawnImageRect() const; // where the image currently lands, in widget coords
    void recomputeBaseScale();
    void clampPan();
    void setZoomFactor(qreal factor); // internal setter shared by wheel/slider paths
};

/**
 * @class ImageCropDialog
 * @brief Wraps a CropCanvas with a zoom slider and OK/Cancel buttons.
 *
 * Usage:
 * @code
 * ImageCropDialog dlg(originalPixmap, this);
 * if (dlg.exec() == QDialog::Accepted) {
 *     QPixmap cropped = dlg.croppedPixmap();
 * }
 * @endcode
 */
class ImageCropDialog : public QDialog
{
    Q_OBJECT

public:
    explicit ImageCropDialog(const QPixmap& sourceImage, QWidget* parent = nullptr);

    /** @brief The cropped, square result. Only meaningful if the dialog was accepted. */
    QPixmap croppedPixmap() const;

private:
    CropCanvas* canvas_;
    QSlider*    zoomSlider_;
    QLabel*     hintLabel_;
};