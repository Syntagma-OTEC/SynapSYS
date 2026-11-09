/**
 * @file ExportDocument.h
 * @brief The text document a docs page is laid out in for a PDF: it reads nothing from this device or the network.
 * @author SashexSRB
 *
 * A page's Markdown is written by other people. A plain document would load
 * a local file or a network share named in an image, so this one never loads a
 * resource, takes no HTML, and keeps only the pictures the export added itself.
 */

#pragma once

#include <QString>
#include <QTextDocument>

#include <memory>

namespace synapsys::ui::docsexport {

    /** @brief The name every picture the export adds to a document starts with. */
    inline const QString kPicturePrefix = QStringLiteral("picture-");

    /** @return A document whose loadResource finds nothing; only resources added to it are found. */
    std::unique_ptr<QTextDocument> makeDocument();

    /** @brief Sets @p markdown as GitHub-style Markdown without HTML, then drops every image that is not one of the export's own. */
    void setMarkdown(QTextDocument& document, const QString& markdown);

    /** @brief Scales every image wider than @p width down to it, keeping its shape. */
    void fitPictures(QTextDocument& document, qreal width);

}
