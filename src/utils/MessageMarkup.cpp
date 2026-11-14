#include "MessageMarkup.h"
#include "src/utils/TextSanitize.h"

#include "src/model/Forward.h"

#include <QRegularExpression>
#include <QUrl>
#include <algorithm>
#include <utility>

namespace synapsys::utils::MessageMarkup {

namespace {
    /**
     * @brief Whether claimed picture dimensions are ones a picture here can have.
     *
     * The numbers come from the message, and they size layouts and buffers
     * before any pixel is decoded; past what ImagePrep would ever produce,
     * or absurdly thin, they are a lie and the token is dropped.
     */
    bool plausibleDimensions(int width, int height) {
        // The same bound as ImagePrep::kMaxEdge, which needs QtGui and so is
        // not included here.
        constexpr int kMaxEdge = 16384;
        if (width <= 0 || height <= 0) return false;
        if (width > kMaxEdge || height > kMaxEdge) return false;
        return width <= 20 * height && height <= 20 * width;
    }
}

namespace {
    const QRegularExpression& replyHeader() {
        static const QRegularExpression re(QStringLiteral("\\A<reply:([0-9]{1,20})(?:@([0-9]{1,20}))?>"));
        return re;
    }

    // <img:id:key:type:WxH:bytes:name>, the key base64url without padding and
    // the name percent-encoded, so neither can contain ':' or '>'.
    const QRegularExpression& imageToken() {
        static const QRegularExpression re(QStringLiteral(
            "<img:([0-9a-f]{32}):([A-Za-z0-9_-]{43}):(png|jpeg|webp|gif):([0-9]{1,5})x([0-9]{1,5}):([0-9]{1,9}):([A-Za-z0-9%._~-]{0,300})>"));
        return re;
    }

    // <file:id:key:bytes:name>, <video:id:key:WxH:ms:bytes:posterId:name> and
    // <audio:id:key:ms:bytes:coverId:name>, the same encodings as an image's;
    // a video without a poster, or a sound without a cover, leaves its id
    // empty. They sit after the images.
    const QRegularExpression& fileToken() {
        static const QRegularExpression re(QStringLiteral(
            "<file:([0-9a-f]{32}):([A-Za-z0-9_-]{43}):([0-9]{1,13}):([A-Za-z0-9%._~-]{0,1600})>"));
        return re;
    }

    const QRegularExpression& videoToken() {
        static const QRegularExpression re(QStringLiteral(
            "<video:([0-9a-f]{32}):([A-Za-z0-9_-]{43}):([0-9]{1,5})x([0-9]{1,5}):([0-9]{1,10}):([0-9]{1,13}):"
            "([0-9a-f]{32})?:([A-Za-z0-9%._~-]{0,1600})>"));
        return re;
    }

    const QRegularExpression& audioToken() {
        static const QRegularExpression re(QStringLiteral(
            "<audio:([0-9a-f]{32}):([A-Za-z0-9_-]{43}):([0-9]{1,10}):([0-9]{1,13}):([0-9a-f]{32})?:([A-Za-z0-9%._~-]{0,1600})>"));
        return re;
    }

    // <link:url:site:title:description:imageId>, each field percent-encoded, so
    // none can contain ':' or '>'. Sits after the files, before the body.
    const QRegularExpression& linkToken() {
        static const QRegularExpression re(QStringLiteral(
            "<link:([A-Za-z0-9%._~-]{1,6200}):([A-Za-z0-9%._~-]{0,300}):([A-Za-z0-9%._~-]{0,1800}):"
            "([A-Za-z0-9%._~-]{0,2700}):([0-9a-f]{32})?>"));
        return re;
    }

    // Where the image tokens start, and every token from there on: after a
    // reply's header, or a forward's, which takes its place (model/Forward.h).
    int imagesStart(const QString& text) {
        int forwarded = 0;
        if (synapsys::model::forward::header(text, &forwarded)) return forwarded;

        const QRegularExpressionMatch m = replyHeader().match(text);
        return m.hasMatch() ? static_cast<int>(m.capturedEnd(0)) : 0;
    }

    template <typename F>
    int eachImageToken(const QString& text, F&& visit) {
        int pos = imagesStart(text);
        while (true) {
            const QRegularExpressionMatch m = imageToken().match(text, pos, QRegularExpression::NormalMatch,
                                                                 QRegularExpression::AnchorAtOffsetMatchOption);
            if (!m.hasMatch()) return pos;
            visit(m);
            pos = static_cast<int>(m.capturedEnd(0));
        }
    }

    QByteArray keyFrom(const QString& text) {
        return QByteArray::fromBase64(text.toLatin1(), QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    }

    QString keyText(const QByteArray& key) {
        return QString::fromLatin1(key.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    }

    // Every file, video and sound token after the images, in order; returns where they end.
    template <typename F>
    int eachFileToken(const QString& text, F&& visit) {
        using Kind = synapsys::utils::MessageMarkup::FileAttachment::Kind;
        int pos = eachImageToken(text, [](const QRegularExpressionMatch&) {});
        while (true) {
            QRegularExpressionMatch m;
            Kind kind = Kind::File;
            for (const auto& [re, k] : { std::pair{ &fileToken(), Kind::File }, std::pair{ &videoToken(), Kind::Video },
                                         std::pair{ &audioToken(), Kind::Audio } }) {
                m = re->match(text, pos, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
                kind = k;
                if (m.hasMatch()) break;
            }

            if (!m.hasMatch()) return pos;
            visit(m, kind);
            pos = static_cast<int>(m.capturedEnd(0));
        }
    }

    // A mention, a channel or a role: one pass over all three keeps their spans in order.
    const QRegularExpression& anyToken() {
        static const QRegularExpression re(QStringLiteral("<@([0-9]{1,20}|everyone|here)>|<#([0-9]{1,20})>|<@&([0-9]{1,20})>"));
        return re;
    }

    const QRegularExpression& roleToken() {
        static const QRegularExpression re(QStringLiteral("<@&([0-9]{1,20})>"));
        return re;
    }

    const QRegularExpression& mentionToken() {
        static const QRegularExpression re(QStringLiteral("<@([0-9]{1,20}|everyone|here)>"));
        return re;
    }

    // The username policy's shape: letters, digits, dot, underscore and hyphen,
    // starting and ending on a letter or digit. Not preceded by a name
    // character, so an address like a@b.c is left alone.
    const QRegularExpression& typedMention() {
        static const QRegularExpression re(QStringLiteral(
            "(?<![A-Za-z0-9._@<-])@([A-Za-z0-9](?:[A-Za-z0-9._-]{0,30}[A-Za-z0-9])?)"));
        return re;
    }
}

bool isForward(const QString& text) {
    return synapsys::model::forward::header(text).has_value();
}

QString replyRef(const QString& text) {
    const QRegularExpressionMatch m = replyHeader().match(text);
    return m.hasMatch() ? m.captured(1) : QString();
}

quint64 replyPing(const QString& text) {
    const QRegularExpressionMatch m = replyHeader().match(text);
    return m.hasMatch() ? m.captured(2).toULongLong() : 0;
}

namespace {
    // Where the body begins: after the reply header, the images, the files and a preview.
    int bodyStart(const QString& text) {
        const int pos = eachFileToken(text, [](const QRegularExpressionMatch&, FileAttachment::Kind) {});
        const QRegularExpressionMatch m = linkToken().match(text, pos, QRegularExpression::NormalMatch,
                                                            QRegularExpression::AnchorAtOffsetMatchOption);
        return m.hasMatch() ? static_cast<int>(m.capturedEnd(0)) : pos;
    }

    QString encodeField(const QString& value, int max) {
        QString v = value;
        v.replace(QRegularExpression(QStringLiteral("[\\x00-\\x1f\\x7f]")), QStringLiteral(" "));
        return QString::fromLatin1(QUrl::toPercentEncoding(v.simplified().left(max)));
    }

    // Someone else's words: nothing that breaks the line or hides, C1 and
    // bidirectional controls included, cut between characters.
    QString decodeField(const QString& value, int max) {
        const QString v = QUrl::fromPercentEncoding(value.toLatin1());
        return synapsys::text::displayName(v, max);
    }

    bool isHttpsLink(const QString& link) {
        const QUrl url(link);
        return url.isValid() && url.scheme() == QLatin1String("https") && !url.host().isEmpty();
    }
}

QString body(const QString& text) {
    return text.mid(bodyStart(text));
}

QString withLinkPreview(const LinkPreview& preview, const QString& body) {
    if (!preview.isValid() || preview.url.size() > kPreviewUrlMax || !isHttpsLink(preview.url)) return body;

    static const QRegularExpression imageId(QStringLiteral("\\A[0-9a-f]{32}\\z"));
    return QStringLiteral("<link:%1:%2:%3:%4:%5>")
               .arg(QString::fromLatin1(QUrl::toPercentEncoding(preview.url)),
                    encodeField(preview.site, kPreviewSiteMax),
                    encodeField(preview.title, kPreviewTitleMax),
                    encodeField(preview.description, kPreviewDescriptionMax),
                    imageId.match(preview.imageId).hasMatch() ? preview.imageId : QString())
           + body;
}

LinkPreview linkPreview(const QString& text) {
    const int pos = eachFileToken(text, [](const QRegularExpressionMatch&, FileAttachment::Kind) {});
    const QRegularExpressionMatch m = linkToken().match(text, pos, QRegularExpression::NormalMatch,
                                                        QRegularExpression::AnchorAtOffsetMatchOption);
    if (!m.hasMatch()) return {};

    LinkPreview p;
    p.url = QUrl::fromPercentEncoding(m.captured(1).toLatin1());
    if (p.url.size() > kPreviewUrlMax || !isHttpsLink(p.url)) return {};

    p.site = decodeField(m.captured(2), kPreviewSiteMax);
    p.title = decodeField(m.captured(3), kPreviewTitleMax);
    p.description = decodeField(m.captured(4), kPreviewDescriptionMax);
    p.imageId = m.captured(5);
    return p.isValid() ? p : LinkPreview{};
}

bool previewFitsBody(const LinkPreview& preview, const QString& body) {
    const QString host = QUrl(preview.url).host(QUrl::FullyEncoded);
    if (host.isEmpty()) return false;

    static const QRegularExpression link(QStringLiteral("(?<![A-Za-z0-9])https://[^\\s<>\"'`]+"), QRegularExpression::CaseInsensitiveOption);
    auto it = link.globalMatch(body);
    while (it.hasNext())
        if (QUrl(it.next().captured(0)).host(QUrl::FullyEncoded).compare(host, Qt::CaseInsensitive) == 0) return true;
    return false;
}

QString previewSiteLine(const LinkPreview& preview) {
    const QString host = QUrl(preview.url).host(QUrl::FullyEncoded);
    const QString claimed = preview.site;

    if (claimed.isEmpty() || claimed.compare(host, Qt::CaseInsensitive) == 0) return host;
    return host + QStringLiteral(" \u00B7 ") + claimed;
}

QString firstPreviewableLink(const QString& body) {
    // Code is left out: a link in a snippet is part of the snippet.
    QString plain = body;
    static const QRegularExpression fenced(QStringLiteral("```.*?(```|\\z)"), QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression inlineCode(QStringLiteral("`[^`\\n]*`"));
    plain.replace(fenced, QStringLiteral(" "));
    plain.replace(inlineCode, QStringLiteral(" "));

    static const QRegularExpression link(QStringLiteral("(?<![A-Za-z0-9])https://[^\\s<>\"'`]+"), QRegularExpression::CaseInsensitiveOption);
    auto it = link.globalMatch(plain);
    while (it.hasNext()) {
        QString candidate = it.next().captured(0);

        // A sentence's punctuation is not the link's, nor an unbalanced bracket.
        while (!candidate.isEmpty() && QStringLiteral(".,;:!?*_~").contains(candidate.back())) candidate.chop(1);
        if (candidate.endsWith(QLatin1Char(')')) && candidate.count(QLatin1Char('(')) < candidate.count(QLatin1Char(')')))
            candidate.chop(1);

        if (candidate.size() <= kPreviewUrlMax && isHttpsLink(candidate)) return candidate;
    }
    return QString();
}

QString safeFileName(const QString& name, int max) {
    // The last path component only, so a name cannot reach outside whatever
    // folder it is saved into; and nothing a shell or a file browser treats
    // specially at the front.
    QString out = name;
    out.replace(QLatin1Char('\\'), QLatin1Char('/'));
    out = out.section(QLatin1Char('/'), -1);

    // Controls (C0 and C1, and the line and paragraph separators), what no
    // file system or shell takes in a name, and every invisible format
    // character (Unicode Cf: the bidi marks and overrides, U+061C, the zero
    // widths) that reorders or hides what a name looks like: "gpj.exe" shown
    // as "exe.jpg" is a name, not a picture.
    QString visible;
    visible.reserve(out.size());
    for (qsizetype i = 0; i < out.size(); ++i) {
        const bool pair = out.at(i).isHighSurrogate() && i + 1 < out.size() && out.at(i + 1).isLowSurrogate();
        const char32_t c = pair ? QChar::surrogateToUcs4(out.at(i), out.at(i + 1)) : out.at(i).unicode();
        if (!synapsys::text::isLineControl(c) && !synapsys::text::isFormatChar(c)) {
            visible += out.at(i);
            if (pair) visible += out.at(i + 1);
        }
        if (pair) ++i;
    }

    out = visible;
    out.remove(QRegularExpression(QStringLiteral("[<>:\"|?*]")));

    // Trimmed and stripped in turn until neither changes it: " .bashrc"
    // trimmed after the dots were taken would be ".bashrc" again.
    for (QString before; before != out;) {
        before = out;
        out = out.trimmed();
        while (out.startsWith(QLatin1Char('.')) || out.startsWith(QLatin1Char('-')) || out.startsWith(QLatin1Char('~')))
            out.remove(0, 1);
    }

    // Windows drops trailing dots and spaces, which would leave "con" or ".exe" behind.
    while (out.endsWith(QLatin1Char('.')) || out.endsWith(QLatin1Char(' '))) out.chop(1);

    // The device names Windows reserves whatever the extension.
    static const QRegularExpression reserved(QStringLiteral("\\A(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(\\..*)?\\z"),
                                             QRegularExpression::CaseInsensitiveOption);
    if (reserved.match(out).hasMatch()) out.prepend(QLatin1Char('_'));
    if (out.size() <= max) return out;

    // Cut from the middle of the name, not off its end: "report.pdf" stays a PDF.
    // Cut by whole characters: half a surrogate pair is not a character any
    // file system has to take.
    const int dot = static_cast<int>(out.lastIndexOf(QLatin1Char('.')));
    const QString ext = dot > 0 && out.size() - dot <= 12 ? out.mid(dot) : QString();
    QString head = out.left(std::max(1, max - static_cast<int>(ext.size())));
    if (!head.isEmpty() && head.back().isHighSurrogate()) head.chop(1);
    QString cut = head.trimmed() + ext;
    if (cut.size() > max) {
        cut.truncate(max);
        if (!cut.isEmpty() && cut.back().isHighSurrogate()) cut.chop(1);
    }
    return cut;
}

QVector<Attachment> attachments(const QString& text) {
    QVector<Attachment> out;
    eachImageToken(text, [&out](const QRegularExpressionMatch& m) {
        Attachment a;
        a.id     = m.captured(1);
        a.key    = QByteArray::fromBase64(m.captured(2).toLatin1(), QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        a.type   = m.captured(3);
        a.width  = m.captured(4).toInt();
        a.height = m.captured(5).toInt();
        a.bytes  = m.captured(6).toLongLong();
        a.name   = safeFileName(QUrl::fromPercentEncoding(m.captured(7).toLatin1()));
        if (a.key.size() == 32 && plausibleDimensions(a.width, a.height) && out.size() < kMaxPerMessage) out.append(a);
    });
    return out;
}

QString withAttachments(const QVector<Attachment>& attachments, const QString& body) {
    QString tokens;
    for (const Attachment& a : attachments) {
        // One call: an id holding "%4" must not take the width's place.
        tokens += QStringLiteral("<img:%1:%2:%3:%4x%5:%6:%7>")
            .arg(a.id,
                 QString::fromLatin1(a.key.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)),
                 a.type, QString::number(a.width), QString::number(a.height), QString::number(a.bytes),
                 QString::fromLatin1(QUrl::toPercentEncoding(a.name.left(64))));
    }
    return tokens + body;
}

QVector<FileAttachment> files(const QString& text) {
    QVector<FileAttachment> out;
    eachFileToken(text, [&out](const QRegularExpressionMatch& m, FileAttachment::Kind kind) {
        FileAttachment f;
        f.id  = m.captured(1);
        f.key = keyFrom(m.captured(2));

        if (kind == FileAttachment::Kind::Audio) {
            f.kind       = FileAttachment::Kind::Audio;
            f.durationMs = m.captured(3).toLongLong();
            f.bytes      = m.captured(4).toLongLong();
            f.posterId   = m.captured(5);
            f.name       = safeFileName(QUrl::fromPercentEncoding(m.captured(6).toLatin1()), kFileNameMax);
        } else if (kind == FileAttachment::Kind::Video) {
            f.kind       = FileAttachment::Kind::Video;
            f.width      = m.captured(3).toInt();
            f.height     = m.captured(4).toInt();
            f.durationMs = m.captured(5).toLongLong();
            f.bytes      = m.captured(6).toLongLong();
            f.posterId   = m.captured(7);
            f.name       = safeFileName(QUrl::fromPercentEncoding(m.captured(8).toLatin1()), kFileNameMax);
            // A video may not know its size; one that claims a size claims a possible one.
            if ((f.width || f.height) && !plausibleDimensions(f.width, f.height)) return;
        } else {
            f.bytes = m.captured(3).toLongLong();
            f.name  = safeFileName(QUrl::fromPercentEncoding(m.captured(4).toLatin1()), kFileNameMax);
        }
        if (f.key.size() == 32 && f.bytes >= 0 && out.size() < kMaxPerMessage) out.append(f);
    });
    return out;
}

namespace {
    // Where each attachment id of the tokens at the start sits, in order: images, files with their posters and
    // covers, then a preview's picture. Exactly the tokens the readers above take, so nothing else is touched.
    QVector<int> attachmentIdSpans(const QString& text) {
        QVector<int> spans;
        const int afterFiles = eachFileToken(text, [&spans](const QRegularExpressionMatch& m, FileAttachment::Kind kind) {
            spans.append(static_cast<int>(m.capturedStart(1)));
            const int poster = kind == FileAttachment::Kind::Video ? 7 : kind == FileAttachment::Kind::Audio ? 5 : 0;
            if (poster > 0 && m.capturedLength(poster) == 32) spans.append(static_cast<int>(m.capturedStart(poster)));
        });

        // The images come first in the text: read again, so the order is the text's.
        QVector<int> images;
        eachImageToken(text, [&images](const QRegularExpressionMatch& m) { images.append(static_cast<int>(m.capturedStart(1))); });

        const QRegularExpressionMatch link = linkToken().match(text, afterFiles, QRegularExpression::NormalMatch,
                                                               QRegularExpression::AnchorAtOffsetMatchOption);
        if (link.hasMatch() && link.capturedLength(5) == 32) spans.append(static_cast<int>(link.capturedStart(5)));
        return images + spans;
    }

    bool isLowerHexId(const QString& id) {
        static const QRegularExpression shape(QStringLiteral("\\A[0-9a-f]{32}\\z"));
        return shape.match(id).hasMatch();
    }
}

QStringList attachmentIds(const QString& text) {
    QStringList ids;
    for (const int at : attachmentIdSpans(text)) {
        const QString id = text.mid(at, 32);
        if (!ids.contains(id)) ids.append(id);
    }
    return ids;
}

QString rewriteAttachmentIds(const QString& text, const std::function<QString(const QString&)>& map) {
    QString out = text;
    for (const int at : attachmentIdSpans(text)) {
        const QString mapped = map ? map(text.mid(at, 32)) : QString();
        out.replace(at, 32, isLowerHexId(mapped) ? mapped : QString(32, QLatin1Char('0')));
    }
    return out;
}

QString withFiles(const QVector<FileAttachment>& files, const QString& body) {
    static const QRegularExpression posterId(QStringLiteral("\\A[0-9a-f]{32}\\z"));
    QString tokens;
    for (const FileAttachment& f : files) {
        const QString name = QString::fromLatin1(QUrl::toPercentEncoding(safeFileName(f.name, kFileNameMax)));
        if (f.kind == FileAttachment::Kind::Audio) {
            tokens += QStringLiteral("<audio:%1:%2:%3:%4:%5:%6>")
                .arg(f.id, keyText(f.key), QString::number(std::clamp<qint64>(f.durationMs, 0, 9999999999ll)),
                     QString::number(std::max<qint64>(0, f.bytes)),
                     posterId.match(f.posterId).hasMatch() ? f.posterId : QString(), name);
        } else if (f.kind == FileAttachment::Kind::Video) {
            tokens += QStringLiteral("<video:%1:%2:%3x%4:%5:%6:%7:%8>")
                .arg(f.id, keyText(f.key),
                     QString::number(std::clamp(f.width, 0, 99999)), QString::number(std::clamp(f.height, 0, 99999)),
                     QString::number(std::clamp<qint64>(f.durationMs, 0, 9999999999ll)),
                     QString::number(std::max<qint64>(0, f.bytes)),
                     posterId.match(f.posterId).hasMatch() ? f.posterId : QString(), name);
        } else {
            tokens += QStringLiteral("<file:%1:%2:%3:%4>")
                .arg(f.id, keyText(f.key), QString::number(std::max<qint64>(0, f.bytes)), name);
        }
    }
    return tokens + body;
}

QString withReply(const QString& ref, const QString& body, quint64 pingUserId) {
    if (ref.isEmpty()) return body;

    QString header = QStringLiteral("<reply:") + ref;
    if (pingUserId != 0) header += QLatin1Char('@') + QString::number(pingUserId);
    return header + QLatin1Char('>') + body;
}

bool mentions(const QString& text, quint64 userId) {
    // A forward's mentions were someone else's, somewhere else.
    if (userId == 0 || isForward(text)) return false;
    return replyPing(text) == userId || mentionedUsers(body(text)).contains(userId);
}

QString encodeMentions(const QString& text, const IdForName& idForName, bool allowEveryone) {
    QString out;
    int last = 0;
    auto it = typedMention().globalMatch(text);

    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const QString word = m.captured(1);

        QString token;
        if (allowEveryone && (word == QLatin1String("everyone") || word == QLatin1String("here"))) {
            token = QStringLiteral("<@") + word + QLatin1Char('>');
        } else {
            const quint64 id = idForName ? idForName(word) : 0;
            if (id == 0) continue;
            token = QStringLiteral("<@") + QString::number(id) + QLatin1Char('>');
        }

        out += text.mid(last, m.capturedStart(0) - last);
        out += token;
        last = m.capturedEnd(0);
    }
    out += text.mid(last);
    return out;
}

QString decodeMentions(const QString& body, const NameForId& nameForId, const NameForId& nameForChannel,
                       const NameForId& nameForRole) {
    return render(body, nameForId, nameForChannel, nameForRole).text;
}

Rendered render(const QString& body, const NameForId& nameForId, const NameForId& nameForChannel,
                const NameForId& nameForRole) {
    Rendered r;
    int last = 0;
    auto it = anyToken().globalMatch(body);

    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        QString shown;

        if (m.capturedLength(3) > 0) {
            // A role, shown only when it can be named; otherwise as it is.
            if (!nameForRole) continue;

            Mention mention;
            mention.kind = Mention::Kind::Role;
            mention.userId = m.captured(3).toULongLong();
            shown = QLatin1Char('@') + nameForRole(mention.userId);
            r.text += body.mid(last, m.capturedStart(0) - last);
            mention.start  = static_cast<int>(r.text.size());
            mention.length = static_cast<int>(shown.size());
            r.mentions.append(mention);
            r.text += shown;
            last = m.capturedEnd(0);
            continue;
        }

        if (m.capturedLength(2) > 0) {
            // A channel, shown only when it can be named; otherwise as it is.
            if (!nameForChannel) continue;

            shown = QLatin1Char('#') + nameForChannel(m.captured(2).toULongLong());
            r.text += body.mid(last, m.capturedStart(0) - last);
            r.text += shown;
            last = m.capturedEnd(0);
            continue;
        }

        const QString target = m.captured(1);
        Mention mention;
        if (target == QLatin1String("everyone") || target == QLatin1String("here")) {
            mention.kind = target == QLatin1String("everyone") ? Mention::Kind::Everyone : Mention::Kind::Here;
            shown = QLatin1Char('@') + target;
        } else {
            bool ok = false;
            mention.userId = target.toULongLong(&ok);
            if (!ok || mention.userId == 0) continue;

            // Someone with no name to give stays a token, as it was sent.
            const QString name = nameForId ? nameForId(mention.userId) : QString();
            if (name.isEmpty()) continue;
            shown = QLatin1Char('@') + name;
        }

        r.text += body.mid(last, m.capturedStart(0) - last);
        mention.start  = static_cast<int>(r.text.size());
        mention.length = static_cast<int>(shown.size());
        r.mentions.append(mention);
        r.text += shown;
        last = m.capturedEnd(0);
    }
    r.text += body.mid(last);
    return r;
}

QString encodeChannelMentions(const QString& text, const QVector<QPair<QString, quint64>>& channels) {
    QVector<QPair<QString, quint64>> byLength = channels;
    std::sort(byLength.begin(), byLength.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
    auto isNameChar = [](QChar c) { return c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'); };

    QString out;
    int last = 0;
    for (int pos = text.indexOf(QLatin1Char('#')); pos >= 0; pos = text.indexOf(QLatin1Char('#'), pos + 1)) {
        // Not in the middle of a word, a token ("<#1>") or an entity ("&#39;").
        if (pos > 0 && (isNameChar(text[pos - 1]) || text[pos - 1] == QLatin1Char('&')
                        || text[pos - 1] == QLatin1Char('<') || text[pos - 1] == QLatin1Char('#')))
            continue;

        for (const auto& [name, id] : byLength) {
            if (name.isEmpty() || id == 0) continue;
            if (text.mid(pos + 1, name.size()).compare(name, Qt::CaseInsensitive) != 0) continue;
            const int end = pos + 1 + static_cast<int>(name.size());
            if (end < text.size() && isNameChar(text[end])) continue;

            out += text.mid(last, pos - last);
            out += QStringLiteral("<#") + QString::number(id) + QLatin1Char('>');
            last = end;
            pos = end - 1;
            break;
        }
    }
    out += text.mid(last);
    return out;
}

QString encodeRoleMentions(const QString& text, const QVector<QPair<QString, quint64>>& roles) {
    QVector<QPair<QString, quint64>> byLength = roles;
    std::sort(byLength.begin(), byLength.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
    auto isNameChar = [](QChar c) { return c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-') || c == QLatin1Char('.'); };

    QString out;
    int last = 0;
    for (int pos = text.indexOf(QLatin1Char('@')); pos >= 0; pos = text.indexOf(QLatin1Char('@'), pos + 1)) {
        // Not in the middle of a word or an address, and not a token's own '@' ("<@1>").
        if (pos > 0 && (isNameChar(text[pos - 1]) || text[pos - 1] == QLatin1Char('<') || text[pos - 1] == QLatin1Char('@')))
            continue;

        for (const auto& [name, id] : byLength) {
            if (name.isEmpty() || id == 0) continue;
            if (text.mid(pos + 1, name.size()).compare(name, Qt::CaseInsensitive) != 0) continue;
            const int end = pos + 1 + static_cast<int>(name.size());
            // A full stop ends the name unless a name character follows it, as in "@team.lead".
            const bool continues = end < text.size() && isNameChar(text[end])
                && !(text[end] == QLatin1Char('.') && (end + 1 >= text.size() || !isNameChar(text[end + 1])));
            if (continues) continue;

            out += text.mid(last, pos - last);
            out += QStringLiteral("<@&") + QString::number(id) + QLatin1Char('>');
            last = end;
            pos = end - 1;
            break;
        }
    }
    out += text.mid(last);
    return out;
}

QVector<quint64> mentionedRoles(const QString& body) {
    QVector<quint64> ids;
    auto it = roleToken().globalMatch(body);
    while (it.hasNext()) {
        bool ok = false;
        const quint64 id = it.next().captured(1).toULongLong(&ok);
        if (ok && id != 0 && !ids.contains(id)) ids.append(id);
    }
    return ids;
}

QSet<quint64> mentionedUsers(const QString& body) {
    QSet<quint64> ids;
    auto it = mentionToken().globalMatch(body);
    while (it.hasNext()) {
        bool ok = false;
        const quint64 id = it.next().captured(1).toULongLong(&ok);
        if (ok && id != 0) ids.insert(id);
    }
    return ids;
}

bool mentionsEveryone(const QString& body) {
    return body.contains(QLatin1String("<@everyone>"));
}

bool mentionsHere(const QString& body) {
    return body.contains(QLatin1String("<@here>"));
}

namespace {
    // A fence opens with three or more backticks or tildes and closes with the
    // same character, at least as many times.
    const QRegularExpression& fenceLine() {
        static const QRegularExpression re(QStringLiteral("\\A {0,3}(`{3,}|~{3,})"));
        return re;
    }

    // "- [ ] ", "* [x] ", "1. [X] ", also inside quotes.
    const QRegularExpression& taskLine() {
        static const QRegularExpression re(QStringLiteral("\\A(\\s*(?:>\\s*)*(?:[-*+]|[0-9]{1,9}[.)])\\s+\\[)([ xX])(\\](?:\\s|\\z))"));
        return re;
    }

    // Calls visit(line, inFence) for every line; returns the lines, possibly changed.
    template <typename F>
    QStringList eachLine(const QString& text, F&& visit) {
        QStringList lines = text.split(QLatin1Char('\n'));
        QString fence;
        for (QString& line : lines) {
            const QRegularExpressionMatch m = fenceLine().match(line);
            if (m.hasMatch()) {
                const QString marker = m.captured(1);
                if (fence.isEmpty())                                           fence = marker;
                else if (marker[0] == fence[0] && marker.size() >= fence.size()) fence.clear();
                continue;
            }
            visit(line, !fence.isEmpty());
        }
        return lines;
    }
}

QString withHardLineBreaks(const QString& body) {
    static const QRegularExpression quoted(QStringLiteral("\\A {0,3}>"));

    bool previousQuoted = false;
    QStringList lines = eachLine(body, [&previousQuoted](QString& line, bool inFence) {
        const bool isQuoted = !inFence && quoted.match(line).hasMatch();
        const bool blank = line.trimmed().isEmpty();

        // Chat quotes what starts with '>', and only that: a blank line after
        // the quote stops Markdown's lazy continuation pulling the next line in.
        if (previousQuoted && !isQuoted && !blank) line.prepend(QLatin1Char('\n'));
        // The importer puts two quotes' paragraphs side by side with nothing
        // between; a paragraph holding a zero-width space keeps them apart.
        if (previousQuoted && blank && !inFence) line = QStringLiteral("\n\u200B\n");
        previousQuoted = isQuoted;

        if (inFence || blank || line.endsWith(QLatin1String("  "))) return;
        line += QLatin1String("  ");
    });
    return lines.join(QLatin1Char('\n'));
}

// Both over the body only: the reply header and image tokens sit on its first
// line, where they would stop a task there from being seen as one.
int taskCount(const QString& text) {
    int count = 0;
    eachLine(body(text), [&count](QString& line, bool inFence) {
        if (!inFence && taskLine().match(line).hasMatch()) ++count;
    });
    return count;
}

QString toggleTask(const QString& text, int taskIndex) {
    if (taskIndex < 0) return text;

    const QString typed = body(text);
    const QString header = text.left(text.size() - typed.size());
    int seen = 0;
    bool changed = false;
    QStringList lines = eachLine(typed, [&](QString& line, bool inFence) {
        if (inFence || changed) return;
        const QRegularExpressionMatch m = taskLine().match(line);
        if (!m.hasMatch()) return;
        if (seen++ != taskIndex) return;

        const bool ticked = m.captured(2) != QLatin1String(" ");
        line.replace(m.capturedStart(2), 1, ticked ? QStringLiteral(" ") : QStringLiteral("x"));
        changed = true;
    });
    return changed ? header + lines.join(QLatin1Char('\n')) : text;
}

}
