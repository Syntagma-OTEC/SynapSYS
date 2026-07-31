#include "src/ui/components/dialogs/ImageCropDialog.h"

#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QSlider>
#include <QLabel>
#include <QDialogButtonBox>
#include <cmath>

// ---------------------------------------------------------------------------
// CropCanvas
// ---------------------------------------------------------------------------

CropCanvas::CropCanvas(QWidget* parent)
    : QWidget(parent) {
    setFixedSize(kViewportSize, kViewportSize);
    setCursor(Qt::OpenHandCursor);
    setMouseTracking(false);
}

void CropCanvas::setImage(const QPixmap& image) {
    sourceImage_ = image;
    panOffset_   = QPointF(0, 0);
    zoomFactor_  = 1.0;
    recomputeBaseScale();
    update();
    emit zoomPercentChanged(100);
}

void CropCanvas::recomputeBaseScale() {
    if (sourceImage_.isNull()) {
        baseScale_ = 1.0;
        return;
    }
    const qreal sx = qreal(kViewportSize) / sourceImage_.width();
    const qreal sy = qreal(kViewportSize) / sourceImage_.height();
    baseScale_ = std::max(sx, sy); // "KeepAspectRatioByExpanding" scale
}

QRectF CropCanvas::drawnImageRect() const {
    if (sourceImage_.isNull()) {
        return QRectF();
    }
    const qreal scale = baseScale_ * zoomFactor_;
    const qreal w = sourceImage_.width()  * scale;
    const qreal h = sourceImage_.height() * scale;
    const qreal cx = kViewportSize / 2.0 + panOffset_.x();
    const qreal cy = kViewportSize / 2.0 + panOffset_.y();
    return QRectF(cx - w / 2.0, cy - h / 2.0, w, h);
}

void CropCanvas::clampPan() {
    if (sourceImage_.isNull()) {
        return;
    }
    const qreal scale = baseScale_ * zoomFactor_;
    const qreal w = sourceImage_.width()  * scale;
    const qreal h = sourceImage_.height() * scale;

    const qreal maxPanX = std::max(0.0, (w - kViewportSize) / 2.0);
    const qreal maxPanY = std::max(0.0, (h - kViewportSize) / 2.0);

    panOffset_.setX(std::clamp(panOffset_.x(), -maxPanX, maxPanX));
    panOffset_.setY(std::clamp(panOffset_.y(), -maxPanY, maxPanY));
}

void CropCanvas::setZoomFactor(qreal factor) {
    zoomFactor_ = std::clamp(factor, 1.0, kMaxZoom);
    clampPan();
    update();
    emit zoomPercentChanged(static_cast<int>(std::round(zoomFactor_ * 100)));
}

void CropCanvas::setZoomPercent(int percent) {
    setZoomFactor(percent / 100.0);
}

QPixmap CropCanvas::croppedImage(int outputSize) const {
    if (sourceImage_.isNull()) {
        return QPixmap();
    }

    const qreal scale = baseScale_ * zoomFactor_;
    const QRectF drawn = drawnImageRect();

    // Map the viewport rect (0,0,V,V) back into source-image pixel coordinates.
    QRectF srcRect(
        (0.0 - drawn.left()) / scale,
        (0.0 - drawn.top())  / scale,
        kViewportSize / scale,
        kViewportSize / scale
    );
    // Guard against floating point drift pushing us a hair outside the image.
    srcRect = srcRect.intersected(QRectF(sourceImage_.rect()));

    QPixmap out(outputSize, outputSize);
    out.fill(Qt::transparent);

    QPainter painter(&out);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.drawPixmap(QRectF(0, 0, outputSize, outputSize), sourceImage_, srcRect);
    painter.end();

    return out;
}

void CropCanvas::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setRenderHint(QPainter::Antialiasing);

    painter.fillRect(rect(), QColor(30, 30, 30));

    if (!sourceImage_.isNull()) {
        painter.drawPixmap(drawnImageRect(), sourceImage_, QRectF(sourceImage_.rect()));
    }

    // Dim everything outside the circular preview so the user can see how the
    // image will actually appear once clipped to a round avatar.
    QPainterPath outer;
    outer.addRect(rect());
    QPainterPath inner;
    const int margin = 4;
    inner.addEllipse(rect().adjusted(margin, margin, -margin, -margin));
    QPainterPath mask = outer.subtracted(inner);

    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 140));
    painter.drawPath(mask);

    painter.setPen(QPen(QColor(255, 255, 255, 200), 2));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(rect().adjusted(margin, margin, -margin, -margin));
}

void CropCanvas::wheelEvent(QWheelEvent* event) {
    if (sourceImage_.isNull()) {
        return;
    }
    const qreal step = event->angleDelta().y() > 0 ? 0.1 : -0.1;
    setZoomFactor(zoomFactor_ + step);
    event->accept();
}

void CropCanvas::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        dragging_ = true;
        lastMousePos_ = event->pos();
        setCursor(Qt::ClosedHandCursor);
    }
}

void CropCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (!dragging_) {
        return;
    }
    const QPoint delta = event->pos() - lastMousePos_;
    panOffset_ += QPointF(delta);
    lastMousePos_ = event->pos();
    clampPan();
    update();
}

void CropCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        dragging_ = false;
        setCursor(Qt::OpenHandCursor);
    }
}

// ---------------------------------------------------------------------------
// ImageCropDialog
// ---------------------------------------------------------------------------

ImageCropDialog::ImageCropDialog(const QPixmap& sourceImage, QWidget* parent)
    : QDialog(parent)
    , canvas_(new CropCanvas(this))
    , zoomSlider_(new QSlider(Qt::Horizontal, this))
    , hintLabel_(new QLabel(this)) {
    setWindowTitle(tr("label.cropImageDialogTitle"));
    setModal(true);

    canvas_->setImage(sourceImage);

    zoomSlider_->setRange(100, 400);
    zoomSlider_->setValue(100);

    hintLabel_->setText(tr("label.cropImageHint")); // "Drag to reposition · scroll or use the slider to zoom"
    hintLabel_->setAlignment(Qt::AlignCenter);
    hintLabel_->setWordWrap(true);

    auto* canvasRow = new QHBoxLayout();
    canvasRow->addStretch();
    canvasRow->addWidget(canvas_);
    canvasRow->addStretch();

    auto* zoomRow = new QHBoxLayout();
    zoomRow->addWidget(new QLabel(tr("label.zoomLabel"), this));
    zoomRow->addWidget(zoomSlider_);

    auto* buttonBox = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);

    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->addLayout(canvasRow);
    mainLayout->addWidget(hintLabel_);
    mainLayout->addLayout(zoomRow);
    mainLayout->addWidget(buttonBox);

    connect(zoomSlider_, &QSlider::valueChanged, canvas_, &CropCanvas::setZoomPercent);
    connect(canvas_, &CropCanvas::zoomPercentChanged, zoomSlider_, [this](int percent) {
        QSignalBlocker blocker(zoomSlider_); // avoid feedback loop while dragging/scrolling
        zoomSlider_->setValue(percent);
    });

    connect(buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);

    setFixedSize(sizeHint());
}

QPixmap ImageCropDialog::croppedPixmap() const {
    return canvas_->croppedImage();
}