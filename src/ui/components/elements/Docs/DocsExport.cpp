#include "DocsExport.h"

#include "ExportDocument.h"

#include "src/utils/AttachmentImages.h"
#include "src/utils/DocsText.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QMarginsF>
#include <QPageLayout>
#include <QPageSize>
#include <QPdfWriter>
#include <QSaveFile>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QAbstractTextDocumentLayout>
#include <QTextImageFormat>
#include <QUrl>

#include <functional>

namespace text_ = synapsys::utils::docs;
using Images = synapsys::utils::AttachmentImages;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("DocsExport", key); }

    /** @brief How long the pictures still on their way are waited for before they are left out. */
    constexpr int kWaitMs = 60 * 1000;

    /** @brief The widest a picture is put in a PDF, in pixels: the page is narrower than that anyway. */
    constexpr int kPdfPictureEdge = 1600;

    /** @brief The most a PDF holds: words (about thirty full pages) and pictures; more is a job for Markdown. */
    constexpr int kPdfMaxChars = 2'000'000;
    constexpr int kPdfMaxPictures = 300;

    /** @brief How many pictures are on their way at once. */
    constexpr int kPicturesAtOnce = 4;

    /** @return What a picture's bytes are, as a file's ending: png, jpg, gif or webp. */
    QString endingOf(const QByteArray& bytes) {
        QBuffer buffer;
        buffer.setData(bytes);
        const QByteArray format = QImageReader::imageFormat(&buffer).toLower();
        if (format == "jpeg" || format == "jpg") return QStringLiteral("jpg");
        if (format == "gif" || format == "webp") return QString::fromLatin1(format);
        return QStringLiteral("png");
    }
}

DocsExport::DocsExport(const QVector<Page>& pages, Format format, const QString& path, QObject* parent)
    : QObject(parent), pages_(pages), format_(format), path_(path) {
    // Every picture placed, by id, once: a video's poster is not one.
    for (const Page& p : pages_) {
        const QVector<text_::Media> all = text_::mediaOf(p.media);
        for (const text_::Block& b : text_::blocks(p.body)) {
            if (b.kind != text_::Block::Kind::Media) continue;
            for (const text_::FileSlot& place : b.places)
                if (const text_::Media* m = text_::find(all, place.key); m && m->kind == text_::Media::Kind::Picture)
                    pictures_.insert(m->picture.id, m->picture);
        }
    }

    giveUp_.setSingleShot(true);
    giveUp_.setInterval(kWaitMs);
    connect(&giveUp_, &QTimer::timeout, this, [this] { writeIfReady(true); });
}

int DocsExport::maxPdfChars() { return kPdfMaxChars; }
int DocsExport::maxPdfPictures() { return kPdfMaxPictures; }

QVector<synapsys::utils::MessageMarkup::Attachment> DocsExport::picturesOf(const Page& page) const {
    QVector<synapsys::utils::MessageMarkup::Attachment> out;
    QSet<QString> seen;
    const QVector<text_::Media> all = text_::mediaOf(page.media);
    for (const text_::Block& b : text_::blocks(page.body)) {
        if (b.kind != text_::Block::Kind::Media) continue;
        for (const text_::FileSlot& place : b.places)
            if (const text_::Media* m = text_::find(all, place.key); m && m->kind == text_::Media::Kind::Picture && !seen.contains(m->picture.id)) {
                seen.insert(m->picture.id);
                out.append(m->picture);
            }
    }
    return out;
}

void DocsExport::start() {
    // A PDF is laid out in memory: past the bounds it is refused, in words, before anything is fetched.
    if (format_ == Format::Pdf) {
        qint64 chars = 0;
        for (const Page& p : std::as_const(pages_)) chars += p.title.size() + p.body.size();
        if (chars > kPdfMaxChars || pictures_.size() > kPdfMaxPictures) {
            done_ = true;
            emit finished(false, text("label.docsExportTooBig").arg(kPdfMaxChars).arg(kPdfMaxPictures));
            return;
        }
    }

    Images& images = Images::instance();
    connect(&images, &Images::changed, this, [this](const QString& id) {
        if (!waiting_.remove(id)) return;

        // Still alive while pictures keep coming: the wait is for one that stalls.
        giveUp_.start();
        requestMore();
        writeIfReady();
    });

    // Asked for as the page asks: one shown already is here at once.
    for (const auto& a : std::as_const(pictures_)) {
        if (!images.fileFor(a).isEmpty() || images.hasFailed(a)) continue;
        queue_.append(a);
    }

    giveUp_.start();
    requestMore();
    writeIfReady();
}

void DocsExport::requestMore() {
    Images& images = Images::instance();
    while (!done_ && waiting_.size() < kPicturesAtOnce && !queue_.isEmpty()) {
        const auto a = queue_.takeFirst();
        if (!images.fileFor(a).isEmpty() || images.hasFailed(a)) continue;
        waiting_.insert(a.id);
        images.frameFor(a, QSize(64, 64), false, true);
    }
}

void DocsExport::writeIfReady(bool timedOut) {
    if (done_ || (!timedOut && (!waiting_.isEmpty() || !queue_.isEmpty()))) return;
    done_ = true;
    giveUp_.stop();

    if (format_ == Format::Pdf) {
        QString error;
        if (!beginPdf(&error)) emit finished(false, error);
        return;
    }

    QString error;
    const bool ok = writeMarkdown(&error);
    emit finished(ok, error);
}

QString DocsExport::markdownOf(const Page& p, const std::function<QString(const QString& id)>& pictureName) const {
    QString out = QString(std::min(6, p.depth + 1), QLatin1Char('#')) + QLatin1Char(' ') + p.title + QStringLiteral("\n\n");

    const QVector<text_::Media> all = text_::mediaOf(p.media);
    for (const text_::Block& b : text_::blocks(p.body)) {
        if (b.kind == text_::Block::Kind::Markdown) {
            out += text_::withoutPageLinks(b.markdown) + QStringLiteral("\n\n");
            continue;
        }

        // A row of files: each picture where it is, the rest by name.
        for (const text_::FileSlot& place : b.places) {
            const text_::Media* m = text_::find(all, place.key);
            const QString name = m && m->kind == text_::Media::Kind::Picture ? pictureName(m->picture.id) : QString();
            if (!name.isEmpty()) out += QStringLiteral("![%1](%2)\n\n").arg(place.caption, name);
            else if (m) out += QStringLiteral("*%1*\n\n").arg(text("label.docsExportFileNamed").arg(m->kind == text_::Media::Kind::Picture
                                                                                      ? place.caption : m->file.name));
        }
    }
    return out;
}

QString DocsExport::markdown(const std::function<QString(const QString& id)>& pictureName) const {
    QString out;
    for (const Page& p : pages_) {
        if (!out.isEmpty()) out += QStringLiteral("\n\n");
        out += markdownOf(p, pictureName);
    }
    return out;
}

bool DocsExport::writeMarkdown(QString* error) const {
    // The pictures in a folder beside the file, named in order.
    const QFileInfo file(path_);
    const QString folderName = file.completeBaseName() + QStringLiteral("_files");
    QDir folder(file.absolutePath());

    QHash<QString, QString> names;
    int n = 0;
    for (auto it = pictures_.constBegin(); it != pictures_.constEnd(); ++it) {
        const QByteArray bytes = Images::instance().fileFor(it.value());
        if (bytes.isEmpty()) continue;
        if (names.isEmpty() && !folder.mkpath(folderName)) {
            *error = text("label.docsExportNoFolder");
            return false;
        }

        const QString name = QStringLiteral("%1.%2").arg(++n, 3, 10, QLatin1Char('0')).arg(endingOf(bytes));
        QSaveFile picture(folder.filePath(folderName + QLatin1Char('/') + name));
        if (!picture.open(QIODevice::WriteOnly) || picture.write(bytes) != bytes.size() || !picture.commit()) {
            *error = text("label.docsExportNotWritten");
            return false;
        }
        names.insert(it.key(), folderName + QLatin1Char('/') + name);
    }

    const QByteArray words = markdown([&names](const QString& id) { return names.value(id); }).toUtf8();
    QSaveFile out(path_);
    if (!out.open(QIODevice::WriteOnly) || out.write(words) != words.size() || !out.commit()) {
        *error = text("label.docsExportNotWritten");
        return false;
    }
    return true;
}

bool DocsExport::beginPdf(QString* error) {
    // Into a file beside the target, which replaces it only when all of it is written.
    pdfFile_ = std::make_unique<QSaveFile>(path_);
    if (!pdfFile_->open(QIODevice::WriteOnly)) {
        pdfFile_.reset();
        *error = text("label.docsExportNotWritten");
        return false;
    }

    pdfWriter_ = std::make_unique<QPdfWriter>(pdfFile_.get());
    pdfWriter_->setPageSize(QPageSize(QPageSize::A4));
    pdfWriter_->setPageMargins(QMarginsF(18, 18, 18, 18), QPageLayout::Millimeter);
    pdfWriter_->setResolution(144);
    pdfWriter_->setTitle(pages_.isEmpty() ? QString() : pages_.first().title);

    pdfPainter_ = std::make_unique<QPainter>();
    if (!pdfPainter_->begin(pdfWriter_.get())) {
        pdfPainter_.reset();
        pdfWriter_.reset();
        pdfFile_->cancelWriting();
        pdfFile_.reset();
        *error = text("label.docsExportNotWritten");
        return false;
    }

    pdfNext_ = 0;
    pdfSheetDrawn_ = false;
    emit progress(0, int(pages_.size()));
    QTimer::singleShot(0, this, &DocsExport::stepPdf);
    return true;
}

void DocsExport::stepPdf() {
    if (!pdfFile_) return;
    if (pdfNext_ >= pages_.size()) {
        // The painter ends the PDF; the file takes its place only when every byte went in.
        pdfPainter_->end();
        pdfPainter_.reset();
        pdfWriter_.reset();
        const bool ok = pdfFile_->commit();
        pdfFile_.reset();
        emit finished(ok, ok ? QString() : text("label.docsExportNotWritten"));
        return;
    }

    const Page& page = pages_[pdfNext_];

    // This page's pictures, no larger than a page needs, named as the Markdown will call them.
    auto document = synapsys::ui::docsexport::makeDocument();
    QHash<QString, QString> names;
    QVector<QPair<QString, QImage>> loaded;
    for (const auto& a : picturesOf(page)) {
        QImage picture = QImage::fromData(Images::instance().fileFor(a));
        if (picture.isNull()) continue;
        if (picture.width() > kPdfPictureEdge || picture.height() > kPdfPictureEdge)
            picture = picture.scaled(kPdfPictureEdge, kPdfPictureEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation);

        const QString name = synapsys::ui::docsexport::kPicturePrefix + QString::number(names.size() + 1);
        loaded.append({ name, picture });
        names.insert(a.id, name);
    }
    synapsys::ui::docsexport::setMarkdown(*document, markdownOf(page, [&names](const QString& id) { return names.value(id); }));

    // Added after the words: setting them clears a document's resources.
    for (const auto& [name, picture] : std::as_const(loaded))
        document->addResource(QTextDocument::ImageResource, QUrl(name), picture);

    // Laid out for the PDF's own resolution, a sheet at a time.
    document->documentLayout()->setPaintDevice(pdfWriter_.get());
    const QSizeF sheet = pdfWriter_->pageLayout().paintRectPixels(pdfWriter_->resolution()).size();
    document->setPageSize(sheet);
    synapsys::ui::docsexport::fitPictures(*document, sheet.width());

    // Each docs page starts a new sheet.
    const int sheets = std::max(1, document->pageCount());
    for (int n = 0; n < sheets; ++n) {
        if (pdfSheetDrawn_) pdfWriter_->newPage();
        pdfSheetDrawn_ = true;

        pdfPainter_->save();
        pdfPainter_->translate(0, -n * sheet.height());
        document->drawContents(pdfPainter_.get(), QRectF(0, n * sheet.height(), sheet.width(), sheet.height()));
        pdfPainter_->restore();
    }

    ++pdfNext_;
    emit progress(pdfNext_, int(pages_.size()));
    QTimer::singleShot(0, this, &DocsExport::stepPdf);
}
