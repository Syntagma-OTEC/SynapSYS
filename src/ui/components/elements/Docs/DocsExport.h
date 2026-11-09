/**
 * @file DocsExport.h
 * @brief A docs page, and the pages below it, written to a file on this device: Markdown or PDF.
 * @author SashexSRB
 *
 * Made from what the reader already has: the pages' words, opened, and their
 * pictures, fetched and decrypted as the page itself shows them. The server
 * is not asked for anything new. Links to other pages become their words;
 * videos and other files are named, not copied.
 *
 * A PDF is bounded (characters, pictures) and written one docs page at a time
 * from the event loop, so the window stays alive and progress() can say how
 * far it is; its pictures are fetched a few at a time. A Markdown file is
 * streamed as before.
 */

#pragma once

#include <QHash>
#include <QObject>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>

#include <functional>
#include <memory>

#include "src/utils/MessageMarkup.h"

class DocsExport : public QObject {
    Q_OBJECT
public:
    enum class Format { Markdown, Pdf };

    /** @brief One page to write: where it sits under the first, its title, its words and its files' tokens. */
    struct Page {
        int depth = 0;
        QString title;
        QString body;
        QStringList media;
    };

    /**
     * @param pages The page first, then the pages below it in tree order.
     * @param path The file to write; a Markdown file's pictures go in a folder beside it.
     */
    DocsExport(const QVector<Page>& pages, Format format, const QString& path, QObject* parent = nullptr);

    /** @brief Fetches what pictures are not here yet, then writes; finished() says how it went. */
    void start();

    /** @return How many characters of words a PDF takes at most. */
    static int maxPdfChars();

    /** @return How many pictures a PDF takes at most. */
    static int maxPdfPictures();

signals:
    /** @brief A PDF's pages written so far, of all of them. */
    void progress(int done, int total);

    /** @brief Written, or not, and why not in words to show. */
    void finished(bool ok, const QString& error);

private:
    /** @brief Asks for the next pictures, a few at a time. */
    void requestMore();

    /** @brief Writes once every picture is here, or failed, or the wait is over. */
    void writeIfReady(bool timedOut = false);

    /** @return The Markdown of one page, pictures named by @p pictureName. */
    QString markdownOf(const Page& page, const std::function<QString(const QString& id)>& pictureName) const;

    /** @return The Markdown of every page, pictures named by @p pictureName. */
    QString markdown(const std::function<QString(const QString& id)>& pictureName) const;

    /** @return The pictures one page places, each once. */
    QVector<synapsys::utils::MessageMarkup::Attachment> picturesOf(const Page& page) const;

    bool writeMarkdown(QString* error) const;

    /** @brief Opens the PDF and starts writing its pages; false, with @p error, when it cannot. */
    bool beginPdf(QString* error);

    /** @brief Lays out and draws the next page, then comes back; commits the file after the last. */
    void stepPdf();

    QVector<Page> pages_;
    Format format_;
    QString path_;
    QHash<QString, synapsys::utils::MessageMarkup::Attachment> pictures_;   ///< By id: every picture placed.
    QVector<synapsys::utils::MessageMarkup::Attachment> queue_;   ///< Pictures not asked for yet.
    QSet<QString> waiting_;                                        ///< Pictures asked for and not here yet.
    QTimer giveUp_;
    bool done_ = false;

    // The PDF in the making; the painter is declared last so it ends first.
    std::unique_ptr<QSaveFile> pdfFile_;
    std::unique_ptr<QPdfWriter> pdfWriter_;
    std::unique_ptr<QPainter> pdfPainter_;
    int pdfNext_ = 0;
    bool pdfSheetDrawn_ = false;
};
