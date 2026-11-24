#include "ImageViewerDialog.h"

#include "src/store/AttachmentFiles.h"
#include "src/store/AttachmentImages.h"
#include "src/content/TextSanitize.h"
#include "src/media/ImagePrep.h"
#include "src/content/MessageMarkup.h"
#include "src/ui/shell/OverlayMessages.h"
#include "src/ui/base/PlainText.h"

#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QFile>
#include <QFileDialog>
#include <QHash>
#include <QPointer>
#include <QSaveFile>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMovie>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtConcurrent>

using synapsys::utils::AttachmentImages;
namespace ImagePrep = synapsys::utils::ImagePrep;
namespace MessageMarkup = synapsys::utils::MessageMarkup;

/**
 * @class ImageCanvas
 * @brief Draws one image fitted to the window, or zoomed and panned by hand.
 */
class ImageCanvas : public QWidget {
public:
    explicit ImageCanvas(QWidget* parent) : QWidget(parent) {
        setObjectName("imageViewerCanvas");
        setAttribute(Qt::WA_OpaquePaintEvent);
        setMouseTracking(true);
        setMinimumSize(320, 240);
    }

    ~ImageCanvas() override { dropMovie(); }

    /** @brief Nothing to show yet, or no longer; @p text says which. */
    void setMessage(const QString& text) {
        dropMovie();
        image_ = QImage();
        message_ = text;
        fit_ = true;
        update();
    }

    void setImage(const QImage& image) {
        dropMovie();
        image_ = image;
        message_.clear();
        fit_ = true;
        update();
    }

    /** @brief Plays an animation, which the canvas then owns along with its buffer. */
    void setMovie(QMovie* movie, QBuffer* buffer) {
        dropMovie();
        movie_ = movie;
        buffer_ = buffer;
        movie_->setParent(this);
        buffer_->setParent(this);

        message_.clear();
        fit_ = true;

        connect(movie_, &QMovie::frameChanged, this, [this] {
            image_ = movie_->currentImage();
            update();
        });

        movie_->start();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), QColor(17, 18, 20));

        if (image_.isNull()) {
            p.setPen(QColor(200, 200, 205));
            p.drawText(rect(), Qt::AlignCenter, message_);
            return;
        }

        p.setRenderHint(QPainter::SmoothPixmapTransform, scale() < 2.0);
        p.drawImage(target(), image_);
    }

    void wheelEvent(QWheelEvent* e) override {
        if (image_.isNull()) return;

        const qreal before = scale();
        const QPointF cursor = e->position();
        const QPointF topLeft = target().topLeft();
        const qreal step = e->angleDelta().y() > 0 ? 1.15 : 1 / 1.15;

        // Zoomed about the pointer: the pixel under it stays under it.
        scale_ = std::clamp(before * step, 0.05, 16.0);
        offset_ = cursor - (cursor - topLeft) * (scale_ / before);
        fit_ = false;
        update();
    }

    void mouseDoubleClickEvent(QMouseEvent* e) override {
        if (image_.isNull()) return;

        if (fit_) {
            scale_ = 1.0;
            offset_ = e->position() - (e->position() - target().topLeft()) / fitScale();
            fit_ = false;
        } else {
            fit_ = true;
        }
        update();
    }

    void mousePressEvent(QMouseEvent* e) override {
        dragFrom_ = e->position();
        if (!fit_) setCursor(Qt::ClosedHandCursor);
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        if ((e->buttons() & Qt::LeftButton) && !fit_) {
            offset_ = target().topLeft() + (e->position() - dragFrom_);
            dragFrom_ = e->position();
            update();
        }
    }

    void mouseReleaseEvent(QMouseEvent*) override { unsetCursor(); }

private:
    qreal fitScale() const {
        if (image_.isNull()) return 1.0;

        const QSizeF s = QSizeF(image_.size()) / image_.devicePixelRatio();
        return std::min({ width() / s.width(), height() / s.height(), 1.0 });
    }

    qreal scale() const { return fit_ ? fitScale() : scale_; }

    QRectF target() const {
        const QSizeF s = QSizeF(image_.size()) / image_.devicePixelRatio() * scale();
        if (fit_) return QRectF(QPointF((width() - s.width()) / 2, (height() - s.height()) / 2), s);

        QPointF at = offset_;

        // Smaller than the window along an axis: centred on it, nothing to pan.
        if (s.width() <= width()) at.setX((width() - s.width()) / 2);
        else at.setX(std::clamp(at.x(), width() - s.width(), 0.0));
        if (s.height() <= height()) at.setY((height() - s.height()) / 2);
        else at.setY(std::clamp(at.y(), height() - s.height(), 0.0));
        return QRectF(at, s);
    }

    void dropMovie() {
        if (movie_) { movie_->stop(); movie_->deleteLater(); movie_ = nullptr; }
        if (buffer_) { buffer_->deleteLater(); buffer_ = nullptr; }
    }

    QImage image_;
    QString message_;
    QMovie* movie_ = nullptr;
    QBuffer* buffer_ = nullptr;
    bool fit_ = true;
    qreal scale_ = 1.0;
    QPointF offset_;
    QPointF dragFrom_;
};

ImageViewerDialog::ImageViewerDialog(const QVector<Attachment>& images, int start, QWidget* parent)
    : QDialog(parent), images_(images)
{
    setObjectName("imageViewerDialog");
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("title.imageViewer"));

    // The name is whatever the sender called the file: text, never markup.
    title_ = synapsys::ui::plainLabel(new QLabel(this));
    title_->setObjectName("imageViewerTitle");
    title_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    details_ = synapsys::ui::plainLabel(new QLabel(this));
    details_->setObjectName("imageViewerDetails");

    save_ = new QPushButton(tr("button.saveImage"), this);
    copy_ = new QPushButton(tr("button.copyImage"), this);
    save_->setProperty("class", "secondary");
    copy_->setProperty("class", "secondary");

    previous_ = new QPushButton(QStringLiteral("\u2039"), this);
    next_ = new QPushButton(QStringLiteral("\u203A"), this);
    previous_->setToolTip(tr("tooltip.previousImage"));
    next_->setToolTip(tr("tooltip.nextImage"));
    previous_->setProperty("class", "secondary");
    next_->setProperty("class", "secondary");

    auto* header = new QHBoxLayout;
    auto* names = new QVBoxLayout;
    names->setSpacing(2);
    names->addWidget(title_);
    names->addWidget(details_);
    header->addLayout(names, 1);

    header->addWidget(previous_);
    header->addWidget(next_);
    header->addSpacing(8);
    header->addWidget(copy_);
    header->addWidget(save_);

    canvas_ = new ImageCanvas(this);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 10, 12, 12);
    layout->addLayout(header);
    layout->addWidget(canvas_, 1);

    connect(save_, &QPushButton::clicked, this, [this] { saveAs(images_[current_], this); });
    connect(copy_, &QPushButton::clicked, this, [this] { copy(images_[current_]); });
    connect(previous_, &QPushButton::clicked, this, [this] { showImage(current_ - 1); });
    connect(next_, &QPushButton::clicked, this, [this] { showImage(current_ + 1); });
    connect(&AttachmentImages::instance(), &AttachmentImages::changed, this, [this](const QString& id) {
        if (images_.value(current_).id == id && canvas_) refresh();
    });

    showImage(std::clamp(start, 0, int(images_.size()) - 1));
}

void ImageViewerDialog::showImage(int index) {
    if (index < 0 || index >= images_.size()) return;

    current_ = index;
    const Attachment& a = images_[current_];
    title_->setText(a.name.isEmpty() ? tr("label.untitledImage") : a.name);
    details_->setText(tr("label.imageDetails").arg(a.width).arg(a.height)
                          .arg(QLocale().formattedDataSize(a.bytes, 1, QLocale::DataSizeTraditionalFormat)));

    previous_->setVisible(images_.size() > 1);
    next_->setVisible(images_.size() > 1);
    previous_->setEnabled(current_ > 0);
    next_->setEnabled(current_ < images_.size() - 1);

    canvas_->setMessage(tr("label.imageLoading"));
    refresh();
}

void ImageViewerDialog::refresh() {
    const Attachment a = images_[current_];
    const QByteArray file = AttachmentImages::instance().fileFor(a);
    save_->setEnabled(!file.isEmpty());
    copy_->setEnabled(!file.isEmpty());

    if (file.isEmpty()) {
        if (AttachmentImages::instance().hasFailed(a)) canvas_->setMessage(tr("label.imageUnavailable"));
        return;
    }

    if (ImagePrep::isAnimated(file, a.type)) {
        auto* buffer = new QBuffer;
        buffer->setData(file);
        buffer->open(QIODevice::ReadOnly);
        canvas_->setMovie(new QMovie(buffer, a.type.toLatin1()), buffer);
        return;
    }

    // Full size, and a big photo takes a moment, so off the UI thread.
    auto* watcher = new QFutureWatcher<QImage>(this);
    const int shown = current_;

    connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, shown] {
        const QImage img = watcher->result();
        watcher->deleteLater();

        if (shown != current_) return;
        if (img.isNull()) canvas_->setMessage(tr("label.imageUnavailable"));
        else canvas_->setImage(img);
    });

    const QString type = a.type;
    watcher->setFuture(QtConcurrent::run([file, type] { return ImagePrep::decode(file, type); }));
}

void ImageViewerDialog::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Left)  { showImage(current_ - 1); return; }
    if (e->key() == Qt::Key_Right) { showImage(current_ + 1); return; }
    if (e->matches(QKeySequence::Copy)) { copy(images_[current_]); return; }
    if (e->matches(QKeySequence::Save)) { saveAs(images_[current_], this); return; }
    QDialog::keyPressEvent(e);
}

void ImageViewerDialog::saveAs(const Attachment& image, QWidget* parent) {
    const QByteArray file = AttachmentImages::instance().fileFor(image);
    if (file.isEmpty()) return;

    // The extension is the picture's own kind, whatever the name says: a
    // file that is both a picture and a program ("cat.hta") must not be one
    // double-click from running.
    static const QHash<QString, QStringList> kExtensions = {
        { QStringLiteral("png"),  { QStringLiteral("png") } },
        { QStringLiteral("jpeg"), { QStringLiteral("jpg"), QStringLiteral("jpeg") } },
        { QStringLiteral("webp"), { QStringLiteral("webp") } },
        { QStringLiteral("gif"),  { QStringLiteral("gif") } },
    };
    const QStringList extensions = kExtensions.value(image.type);
    if (extensions.isEmpty()) return;
    const QString ext = extensions.first();

    QSettings settings;
    const QString dir = settings.value(QStringLiteral("viewer/saveDir"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();

    // Somebody else chose this name; only a plain file name is put in front
    // of the user, and under the picture's own extension.
    QString name = MessageMarkup::safeFileName(image.name);
    if (!name.isEmpty() && !extensions.contains(QFileInfo(name).suffix().toLower()))
        name = QFileInfo(name).completeBaseName() + QLatin1Char('.') + ext;
    if (QFileInfo(name).completeBaseName().isEmpty()) name = QStringLiteral("image.") + ext;

    QString path = QFileDialog::getSaveFileName(parent, tr("dialog.saveImage.title"),
        dir + QLatin1Char('/') + name, QStringLiteral("*.") + ext);
    if (path.isEmpty()) return;

    // Typed over in the dialog: the kind's extension goes on the end.
    QString typed = path;
    while (typed.endsWith(QLatin1Char('.')) || typed.endsWith(QLatin1Char(' '))) typed.chop(1);
    const bool extended = !extensions.contains(QFileInfo(typed).suffix().toLower());
    if (extended) path = typed + QLatin1Char('.') + ext;

    settings.setValue(QStringLiteral("viewer/saveDir"), QFileInfo(path).absolutePath());

    // All or nothing, and marked as come from the internet, as a saved file is.
    QPointer<QWidget> over = parent;
    auto save = [file, path, over] {
        QSaveFile out(path);
        if (!out.open(QIODevice::WriteOnly) || out.write(file) != file.size() || !out.commit()) {
            if (over) synapsys::ui::showNotice(over, synapsys::ui::Notice::Warning, tr("messageBox.saveImageFailed.title"),
                                     tr("messageBox.saveImageFailed.body").arg(synapsys::text::withoutControls(path)));
            return;
        }
        synapsys::utils::AttachmentFiles::markFromInternet(path);
    };

    // The dialog asked about the name typed, not the one with the extension
    // on: a file already there under that one is not replaced unasked.
    if (extended && QFileInfo::exists(path)) {
        synapsys::ui::askToConfirm(parent, tr("messageBox.saveImageReplace.title"),
                                   tr("messageBox.saveImageReplace.body").arg(synapsys::text::withoutControls(QFileInfo(path).fileName())),
                                   save);
        return;
    }
    save();
}

void ImageViewerDialog::copy(const Attachment& image) {
    const QByteArray file = AttachmentImages::instance().fileFor(image);
    if (file.isEmpty()) return;

    const QImage img = ImagePrep::decode(file, image.type);
    if (!img.isNull()) QApplication::clipboard()->setImage(img);
}
