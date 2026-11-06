/**
 * @file DocsExport.h
 * @brief A docs page, and the pages below it, written to a file on this device: Markdown or PDF.
 * @author SashexSRB
 *
 * Made from what the reader already has: the pages' words, opened, and their
 * pictures, fetched and decrypted as the page itself shows them. The server
 * is not asked for anything new. Links to other pages become their words;
 * videos and other files are named, not copied.
 */

#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>

#include <functional>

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

signals:
    /** @brief Written, or not, and why not in words to show. */
    void finished(bool ok, const QString& error);

private:
    /** @brief Writes once every picture is here, or failed, or the wait is over. */
    void writeIfReady(bool timedOut = false);

    /** @return The Markdown of every page, pictures named by @p pictureName. */
    QString markdown(const std::function<QString(const QString& id)>& pictureName) const;

    bool writeMarkdown(QString* error) const;
    bool writePdf(QString* error) const;

    QVector<Page> pages_;
    Format format_;
    QString path_;
    QHash<QString, synapsys::utils::MessageMarkup::Attachment> pictures_;   ///< By id: every picture placed.
    QSet<QString> waiting_;
    QTimer giveUp_;
    bool done_ = false;
};
