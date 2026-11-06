#include "DocsText.h"

#include "src/model/Docs.h"

#include <QRegularExpression>

namespace synapsys::utils::docs {

namespace {
    namespace model = synapsys::model::docs;

    /** @return The fence a line opens or closes, "```" or "~~~" at least, after up to three spaces; empty for none. */
    QString fenceOf(const QString& line) {
        int i = 0;
        while (i < line.size() && i < 3 && line[i] == QLatin1Char(' ')) ++i;
        if (i >= line.size() || (line[i] != QLatin1Char('`') && line[i] != QLatin1Char('~'))) return {};

        const QChar mark = line[i];
        int n = 0;
        while (i + n < line.size() && line[i + n] == mark) ++n;
        return n >= 3 ? QString(n, mark) : QString();
    }

    const QRegularExpression& placeRx() {
        static const QRegularExpression rx(QStringLiteral(R"(!\[([^\]\n]*)\]\(media:([0-9a-f]{8,32})\))"));
        return rx;
    }

    const QRegularExpression& onlyPlacesRx() {
        static const QRegularExpression rx(QStringLiteral(R"(^\s*(?:!\[[^\]\n]*\]\(media:[0-9a-f]{8,32}\)\s*)+$)"));
        return rx;
    }

    /** @return Words fit to go between brackets: on one line, without brackets of their own, not too long. */
    QString bracketed(const QString& words, int max) {
        QString out = words;
        out.replace(QLatin1Char('['), QLatin1Char('('));
        out.replace(QLatin1Char(']'), QLatin1Char(')'));
        return out.simplified().left(max);
    }

    /** @brief Builds the blocks of a page, one line at a time. */
    struct Splitter {
        QVector<Block> out;
        QStringList markdown;   ///< Lines of the Markdown block being gathered.
        QStringList paragraph;  ///< Lines of the paragraph being read, outside any fence.

        void flushMarkdown() {
            while (!markdown.isEmpty() && markdown.first().trimmed().isEmpty()) markdown.removeFirst();
            while (!markdown.isEmpty() && markdown.last().trimmed().isEmpty()) markdown.removeLast();
            if (markdown.isEmpty()) return;

            Block b;
            b.kind = Block::Kind::Markdown;
            b.markdown = markdown.join(QLatin1Char('\n'));
            out.append(b);
            markdown.clear();
        }

        void flushParagraph() {
            if (paragraph.isEmpty()) return;

            const QString joined = paragraph.join(QLatin1Char(' '));
            if (!onlyPlacesRx().match(joined).hasMatch()) {
                markdown += paragraph;
                paragraph.clear();
                return;
            }

            flushMarkdown();
            Block row;
            row.kind = Block::Kind::Media;
            auto it = placeRx().globalMatch(joined);
            while (it.hasNext()) {
                const auto m = it.next();
                row.places.append(Place{ m.captured(2), m.captured(1).simplified() });
            }
            out.append(row);
            paragraph.clear();
        }
    };
}

QVector<Block> blocks(const QString& body) {
    Splitter s;
    QString fence;

    for (const QString& line : body.split(QLatin1Char('\n'))) {
        // Inside a fence, everything is the code's, up to the fence that closes it.
        if (!fence.isEmpty()) {
            s.markdown << line;
            const QString closing = fenceOf(line);
            if (!closing.isEmpty() && closing[0] == fence[0] && closing.size() >= fence.size()
                && line.trimmed().size() == closing.size())
                fence.clear();
            continue;
        }

        const QString opening = fenceOf(line);
        if (!opening.isEmpty()) {
            s.flushParagraph();
            s.markdown << line;
            fence = opening;
            continue;
        }

        if (line.trimmed().isEmpty()) {
            s.flushParagraph();
            s.markdown << line;
            continue;
        }
        s.paragraph << line;
    }

    s.flushParagraph();
    s.flushMarkdown();
    return s.out;
}

QVector<Media> mediaOf(const QStringList& tokens) {
    QVector<MessageMarkup::Attachment> pictures;
    QVector<MessageMarkup::FileAttachment> files;
    QSet<QString> posters;
    // In the order listed: a picture or a file each, as its token says.
    QVector<QPair<bool, int>> order;

    for (const QString& token : tokens) {
        const auto asPictures = MessageMarkup::attachments(token);
        if (asPictures.size() == 1) {
            order.append({ true, int(pictures.size()) });
            pictures.append(asPictures.first());
            continue;
        }

        const auto asFiles = MessageMarkup::files(token);
        if (asFiles.size() == 1) {
            order.append({ false, int(files.size()) });
            files.append(asFiles.first());
            if (!asFiles.first().posterId.isEmpty()) posters.insert(asFiles.first().posterId);
        }
    }

    QVector<Media> out;
    for (const auto& [isPicture, i] : order) {
        Media m;
        if (isPicture) {
            if (posters.contains(pictures[i].id)) continue;
            m.kind = Media::Kind::Picture;
            m.picture = pictures[i];
        } else {
            m.file = files[i];
            m.kind = files[i].kind == MessageMarkup::FileAttachment::Kind::Video ? Media::Kind::Video : Media::Kind::File;
            for (const auto& p : pictures)
                if (!m.file.posterId.isEmpty() && p.id == m.file.posterId) m.picture = p;
        }
        out.append(m);
    }
    return out;
}

const Media* find(const QVector<Media>& media, const QString& key) {
    if (!model::isMediaKey(key)) return nullptr;

    for (const Media& m : media)
        if (m.id().startsWith(key)) return &m;
    return nullptr;
}

QString keyFor(const QString& id, const QVector<Media>& before) {
    for (int n = model::kMediaKeyChars; n < id.size(); ++n) {
        const QString key = id.left(n);
        bool shared = false;
        for (const Media& m : before)
            if (m.id().startsWith(key)) { shared = true; break; }
        if (!shared) return key;
    }
    return id;
}

QString placeText(const QString& key, const QString& caption) {
    return QStringLiteral("![%1](%2%3)").arg(bracketed(caption, 200), model::kMediaScheme, key);
}

QString pageLinkText(const QString& pageId, const QString& title) {
    return QStringLiteral("[%1](%2%3)").arg(bracketed(title, model::kMaxTitleChars), model::kPageScheme, pageId);
}

QString pageOfLink(const QString& href) {
    if (!href.startsWith(model::kPageScheme)) return {};

    const QString id = href.mid(model::kPageScheme.size());
    bool ok = false;
    const quint64 n = id.toULongLong(&ok);
    return ok && n != 0 && id.size() <= 20 ? QString::number(n) : QString();
}

QStringList tokensOf(const QVector<MessageMarkup::Attachment>& pictures, const QVector<MessageMarkup::FileAttachment>& files) {
    QStringList out;
    for (const auto& p : pictures) out << MessageMarkup::withAttachments({ p }, QString());
    for (const auto& f : files) out << MessageMarkup::withFiles({ f }, QString());
    return out;
}

QSet<QString> placedKeys(const QString& body) {
    QSet<QString> keys;
    for (const Block& b : blocks(body))
        for (const Place& p : b.places) keys.insert(p.key);
    return keys;
}


QStringList linkedPages(const QString& body) {
    // In its Markdown stretches, not its rows of files.
    QStringList out;
    static const QRegularExpression link(QStringLiteral("\\]\\(page:(\\d{1,20})\\)"));
    for (const Block& b : blocks(body)) {
        if (b.kind != Block::Kind::Markdown) continue;
        auto it = link.globalMatch(b.markdown);
        while (it.hasNext() && out.size() < model::kMaxLinks) {
            const QString id = pageOfLink(model::kPageScheme + it.next().captured(1));
            if (!id.isEmpty() && !out.contains(id)) out << id;
        }
    }
    return out;
}

QString withoutPageLinks(const QString& markdown) {
    static const QRegularExpression link(QStringLiteral("\\[((?:[^\\]\\\\]|\\\\.)*)\\]\\(page:\\d{1,20}\\)"));
    QString out = markdown;
    out.replace(link, QStringLiteral("\\1"));
    return out;
}
}
