#include "DocsExport.h"

#include "src/utils/AttachmentImages.h"
#include "src/utils/DocsText.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QPageSize>
#include <QPdfWriter>
#include <QSaveFile>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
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
            for (const text_::Place& place : b.places)
                if (const text_::Media* m = text_::find(all, place.key); m && m->kind == text_::Media::Kind::Picture)
                    pictures_.insert(m->picture.id, m->picture);
        }
    }

    giveUp_.setSingleShot(true);
    giveUp_.setInterval(kWaitMs);
    connect(&giveUp_, &QTimer::timeout, this, [this] { writeIfReady(true); });
}

void DocsExport::start() {
    Images& images = Images::instance();
    connect(&images, &Images::changed, this, [this](const QString& id) {
        if (!waiting_.remove(id)) return;
        writeIfReady();
    });

    // Asked for as the page asks: one shown already is here at once.
    for (const auto& a : std::as_const(pictures_)) {
        if (!images.fileFor(a).isEmpty() || images.hasFailed(a)) continue;
        waiting_.insert(a.id);
        images.frameFor(a, QSize(64, 64), false, true);
    }

    giveUp_.start();
    writeIfReady();
}

void DocsExport::writeIfReady(bool timedOut) {
    if (done_ || (!waiting_.isEmpty() && !timedOut)) return;
    done_ = true;
    giveUp_.stop();

    QString error;
    const bool ok = format_ == Format::Pdf ? writePdf(&error) : writeMarkdown(&error);
    emit finished(ok, error);
}

QString DocsExport::markdown(const std::function<QString(const QString& id)>& pictureName) const {
    QString out;
    for (const Page& p : pages_) {
        if (!out.isEmpty()) out += QStringLiteral("\n\n");
        out += QString(std::min(6, p.depth + 1), QLatin1Char('#')) + QLatin1Char(' ') + p.title + QStringLiteral("\n\n");

        const QVector<text_::Media> all = text_::mediaOf(p.media);
        for (const text_::Block& b : text_::blocks(p.body)) {
            if (b.kind == text_::Block::Kind::Markdown) {
                out += text_::withoutPageLinks(b.markdown) + QStringLiteral("\n\n");
                continue;
            }

            // A row of files: each picture where it is, the rest by name.
            for (const text_::Place& place : b.places) {
                const text_::Media* m = text_::find(all, place.key);
                const QString name = m && m->kind == text_::Media::Kind::Picture ? pictureName(m->picture.id) : QString();
                if (!name.isEmpty()) out += QStringLiteral("![%1](%2)\n\n").arg(place.caption, name);
                else if (m) out += QStringLiteral("*%1*\n\n").arg(text("label.docsExportFileNamed").arg(m->kind == text_::Media::Kind::Picture
                                                                                          ? place.caption : m->file.name));
            }
        }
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

bool DocsExport::writePdf(QString* error) const {
    QTextDocument document;

    // The pictures as the document's own resources, no larger than a page needs.
    QHash<QString, QString> names;
    for (auto it = pictures_.constBegin(); it != pictures_.constEnd(); ++it) {
        QImage picture = QImage::fromData(Images::instance().fileFor(it.value()));
        if (picture.isNull()) continue;
        if (picture.width() > kPdfPictureEdge || picture.height() > kPdfPictureEdge)
            picture = picture.scaled(kPdfPictureEdge, kPdfPictureEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation);

        const QString name = QStringLiteral("picture-%1").arg(names.size() + 1);
        document.addResource(QTextDocument::ImageResource, QUrl(name), picture);
        names.insert(it.key(), name);
    }
    document.setMarkdown(markdown([&names](const QString& id) { return names.value(id); }));

    QPdfWriter writer(path_);
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setPageMargins(QMarginsF(18, 18, 18, 18), QPageLayout::Millimeter);
    writer.setResolution(144);
    writer.setTitle(pages_.isEmpty() ? QString() : pages_.first().title);
    document.setPageSize(writer.pageLayout().paintRectPixels(writer.resolution()).size());

    // Every picture as wide as the page at most: found first, changed after, the document left alone while it is read.
    const qreal width = document.pageSize().width();
    struct Fit { int position; int length; QTextImageFormat format; };
    QVector<Fit> fits;
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next())
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (!fragment.isValid() || !fragment.charFormat().isImageFormat()) continue;

            QTextImageFormat format = fragment.charFormat().toImageFormat();
            const QImage picture = document.resource(QTextDocument::ImageResource, QUrl(format.name())).value<QImage>();
            if (picture.isNull() || picture.width() <= width) continue;
            format.setWidth(width);
            format.setHeight(width * picture.height() / picture.width());
            fits.append({ fragment.position(), fragment.length(), format });
        }
    for (const Fit& fit : std::as_const(fits)) {
        QTextCursor cursor(&document);
        cursor.setPosition(fit.position);
        cursor.setPosition(fit.position + fit.length, QTextCursor::KeepAnchor);
        cursor.setCharFormat(fit.format);
    }

    document.print(&writer);
    if (!QFileInfo::exists(path_)) {
        *error = text("label.docsExportNotWritten");
        return false;
    }
    return true;
}
