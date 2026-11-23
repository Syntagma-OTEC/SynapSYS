#include "ExportDocument.h"

#include <QImage>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextFragment>
#include <QTextImageFormat>
#include <QUrl>
#include <QVariant>
#include <QVector>

namespace synapsys::ui::docsexport {

    namespace {
        /** @brief A document that never loads a resource: the backstop behind dropping foreign images. */
        class NoLoadDocument : public QTextDocument {
        protected:
            QVariant loadResource(int, const QUrl&) override { return {}; }
        };

        struct Span { int position; int length; QTextImageFormat format; };
    }

    std::unique_ptr<QTextDocument> makeDocument() {
        return std::make_unique<NoLoadDocument>();
    }

    void setMarkdown(QTextDocument& document, const QString& markdown) {
        document.setMarkdown(markdown, QTextDocument::MarkdownFeatures(
            QTextDocument::MarkdownDialectGitHub | QTextDocument::MarkdownNoHTML));

        // Found first, removed from the end, so the positions stay true.
        QVector<Span> foreign;
        for (QTextBlock block = document.begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QTextFragment fragment = it.fragment();
                if (!fragment.isValid() || !fragment.charFormat().isImageFormat()) continue;

                const QTextImageFormat format = fragment.charFormat().toImageFormat();
                if (!format.name().startsWith(kPicturePrefix)) foreign.append({ fragment.position(), fragment.length(), format });
            }

        for (int i = int(foreign.size()) - 1; i >= 0; --i) {
            QTextCursor cursor(&document);
            cursor.setPosition(foreign[i].position);
            cursor.setPosition(foreign[i].position + foreign[i].length, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
        }
    }

    void fitPictures(QTextDocument& document, qreal width) {
        QVector<Span> fits;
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

        for (const Span& fit : std::as_const(fits)) {
            QTextCursor cursor(&document);
            cursor.setPosition(fit.position);
            cursor.setPosition(fit.position + fit.length, QTextCursor::KeepAnchor);
            cursor.setCharFormat(fit.format);
        }
    }

}
