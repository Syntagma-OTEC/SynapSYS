/**
 * @file ImageCropDialog.h
 * @brief Lets the user pan, zoom and crop a square out of an image.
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

/** @brief A pannable, zoomable image inside a fixed square viewport. */
class CropCanvas : public QWidget
{
    Q_OBJECT

public:
    /** @brief Builds an empty canvas. */
    /** @brief Edge of the square avatar crop window, in logical pixels. */
    static constexpr int kViewportSize = 360;

    /** @brief What the crop is for: a round avatar or a rectangular banner. */
    enum class Shape { Circle, Rectangle };

    /** @brief Builds the canvas. */
    explicit CropCanvas(const QSize& viewport = QSize(kViewportSize, kViewportSize), Shape shape = Shape::Circle, QWidget* parent = nullptr);

    /** @brief Sets the source image and resets zoom and pan. */
    void setImage(const QPixmap& image);

    /** @brief Renders the visible region into a square pixmap. @return The cropped image. */
    QPixmap croppedImage(int outputSize = 512) const;

    /** @brief The crop rendered at a given size, in the viewport's ratio. @return The pixmap. */
    QPixmap croppedImage(const QSize& outputSize) const;

    /**
     * @brief The part of the source image the viewport shows, in its own pixels.
     *
     * What croppedImage() draws from, for applying the same crop to images
     * the canvas never showed, as every frame of an animation after its first.
     *
     * @return The rectangle; empty with no image.
     */
    QRectF sourceRect() const;

    /** @brief The canvas's fixed size. @return A square of the viewport's edge length. */
    QSize sizeHint() const override { return viewport_; }

    /** @brief The smallest the canvas may become. @return The same square as sizeHint(); it does not shrink. */
    QSize minimumSizeHint() const override { return sizeHint(); }

public slots:
    /** @brief Sets the zoom level. */
    void setZoomPercent(int percent);

signals:
    /** @brief The zoom changed, by wheel, drag or slider. */
    void zoomPercentChanged(int percent);

protected:
    /** @brief Draws the image at its current zoom and pan. */
    void paintEvent(QPaintEvent* event) override;

    /** @brief Zooms towards or away from the cursor. */
    void wheelEvent(QWheelEvent* event) override;

    /** @brief Begins a pan. */
    void mousePressEvent(QMouseEvent* event) override;

    /** @brief Pans the image while the button is held. */
    void mouseMoveEvent(QMouseEvent* event) override;

    /** @brief Ends a pan. */
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    /** @brief Edge length of the square viewport, in pixels. */
    /** @brief The crop window. */
    QSize viewport_;

    /** @brief How the window is drawn. */
    Shape shape_;

    /** @brief How far past the covering scale the user may zoom in. */
    static constexpr qreal kMaxZoom      = 4.0;

    /** @brief The image being cropped, at its original size. */
    QPixmap sourceImage_;

    /** @brief The scale at which the image just covers the viewport. */
    qreal   baseScale_  = 1.0;

    /** @brief Zoom on top of @ref baseScale_, between 1.0 and kMaxZoom. */
    qreal   zoomFactor_ = 1.0;

    /** @brief The image centre's offset from the viewport centre, in pixels. */
    QPointF panOffset_;

    /** @brief True while the mouse button is held for a pan. */
    bool  dragging_ = false;

    /** @brief Where the cursor was on the last move, for the pan delta. */
    QPoint lastMousePos_;

    /** @brief Where the image currently lands. @return Its rectangle, in widget coordinates. */
    QRectF drawnImageRect() const;

    /** @brief Recomputes the scale at which the image covers the viewport. */
    void recomputeBaseScale();

    /** @brief Pulls the pan back until no empty space shows. */
    void clampPan();

    /** @brief Sets the zoom and re-clamps the pan. */
    void setZoomFactor(qreal factor);
};

/** @brief Wraps a CropCanvas with a zoom slider and the usual buttons. */
class ImageCropDialog : public QDialog
{
    Q_OBJECT

public:
    /** @brief Builds the dialog around an image. */
    explicit ImageCropDialog(const QPixmap& sourceImage, QWidget* parent = nullptr);

    /** @brief Builds a dialog that crops to a rectangle of a given size. */
    ImageCropDialog(const QPixmap& sourceImage, const QSize& outputSize, QWidget* parent = nullptr);

    /** @brief The cropped, square result. @return The pixmap, only meaningful if the dialog was accepted. */
    QPixmap croppedPixmap() const;

    /** @return The chosen part of the image, in its own pixels; see CropCanvas::sourceRect(). */
    QRectF sourceRect() const;

private:
    /** @brief The pannable, zoomable image. */
    CropCanvas* canvas_;

    /** @brief The zoom slider, kept in step with the canvas. */
    QSlider*    zoomSlider_;

    /** @brief The line explaining that the image can be dragged. */
    QLabel*     hintLabel_;

    /** @brief The size of the result; empty for the square avatar. */
    QSize outputSize_;

    /** @brief Lays out the canvas, the slider and the buttons. */
    void build(const QPixmap& sourceImage);
};