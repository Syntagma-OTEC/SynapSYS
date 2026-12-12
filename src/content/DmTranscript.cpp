#include "DmTranscript.h"

#include "src/theme/Typography.h"
#include "src/prefs/DateTimeFormat.h"
#include "src/ui/chat/markdown/MessageDocument.h"
#include "src/ui/chat/markdown/MathFormula.h"

#include <QCoreApplication>
#include <QHash>
#include <QLocale>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTextDocument>

#include <algorithm>

namespace DmTranscript = synapsys::utils::DmTranscript;
namespace MessageMarkup = synapsys::utils::MessageMarkup;

namespace {
    QString tr(const char* key) { return QCoreApplication::translate("DmTranscript", key); }

    /** @brief Longest side an embedded image is shown at, in CSS pixels. */
    constexpr int kImageMax = 480;

    QString esc(const QString& s) { return s.toHtmlEscaped(); }

    /** @brief One run of Markdown as HTML: the app's own rendering, in the app's dark colours. */
    QString documentHtml(const QString& body, const MessageMarkup::NameForId& names) {
        if (body.trimmed().isEmpty()) return {};

        // The colours the app draws a message with on its dark theme.
        MessageDocument::Style style;
        style.text           = QColor(0xe0, 0xe0, 0xe4);
        style.link           = QColor(0x00, 0xa8, 0xfc);
        style.mention        = QColor(0x3a, 0x1e, 0x22);
        style.mentionText    = QColor(0xc3, 0x99, 0x9d);
        style.codeBackground = QColor(0x22, 0x26, 0x2e);
        style.codeBorder     = QColor(0x2a, 0x2e, 0x36);
        style.rule           = QColor(0x4a, 0x4e, 0x56);
        style.spoiler        = QColor(0x55, 0x58, 0x5f);
        style.dark           = true;

        const MessageDocument::Built built = MessageDocument::build(body, names, false, style, 640);

        // Only what is inside <body>: the page has its own.
        const QString doc = built.doc->toHtml();
        static const QRegularExpression inner(QStringLiteral("<body[^>]*>(.*)</body>"),
                                              QRegularExpression::DotMatchesEverythingOption);
        const QRegularExpressionMatch m = inner.match(doc);
        if (!m.hasMatch()) return esc(body);
        QString html = m.captured(1);

        // Opened in a browser, a message may not act: no picture fetched from
        // anywhere as the page loads, and no link that runs anything.
        static const QRegularExpression image(QStringLiteral("<img\\b[^>]*>"), QRegularExpression::CaseInsensitiveOption);
        html.remove(image);

        static const QRegularExpression href(QStringLiteral("href=\"([^\"]*)\""), QRegularExpression::CaseInsensitiveOption);
        QString safe;
        qsizetype last = 0;

        for (auto it = href.globalMatch(html); it.hasNext();) {
            const QRegularExpressionMatch link = it.next();
            const QString target = link.captured(1).trimmed().toLower();
            const bool allowed = target.startsWith(QLatin1String("https://")) || target.startsWith(QLatin1String("http://"))
                              || target.startsWith(QLatin1String("mailto:"));
            safe += html.mid(last, link.capturedStart() - last);
            safe += allowed ? link.captured(0) : QStringLiteral("href=\"#\"");
            last = link.capturedEnd();
        }
        safe += html.mid(last);

        // Sizes are the page's to set; Qt writes the ones it laid out with.
        static const QRegularExpression fontSize(QStringLiteral("font-size:[^;\"]*;?"));
        safe.remove(fontSize);
        return safe;
    }

    /** @brief A fenced code block as one box, highlighted as the app highlights it. */
    QString codeHtml(const QString& fence, const MessageMarkup::NameForId& names) {
        const QString doc = documentHtml(fence, names);
        static const QRegularExpression line(QStringLiteral("<p[^>]*>(.*?)</p>"), QRegularExpression::DotMatchesEverythingOption);
        QStringList lines;
        for (auto it = line.globalMatch(doc); it.hasNext();) {
            QString inner = it.next().captured(1);
            inner.remove(QStringLiteral("<br />"));
            lines << inner;
        }

        if (lines.isEmpty()) return doc;
        return QStringLiteral("<pre class=\"code\">%1</pre>").arg(lines.join(QLatin1Char('\n')));
    }

    /** @brief Formulas are drawn in the page's text colour, a little larger than its 15px text, as in the app. */
    const QColor kMathColour(0xe0, 0xe0, 0xe4);
    constexpr qreal kMathPixels = 17;

    /** @brief A formula as an inline SVG element, empty if it does not render or @p budget is spent (each try takes one). */
    QString mathSvg(const QString& tex, bool display, int& budget, qreal* descent = nullptr) {
        if (budget-- <= 0) return {};
        const MathFormula::Handle f = MathFormula::render(tex, kMathPixels, kMathColour, display);
        if (!f) return {};
        if (descent) *descent = MathFormula::descent(f);
        return QString::fromUtf8(MathFormula::toSvg(f));
    }

    /** @brief Markdown between fences, each inline formula that renders swapped for a marker and back for our own SVG after. */
    QString textHtml(const QString& text, const MessageMarkup::NameForId& names, int& budget) {
        static const QRegularExpression inlineMath(QStringLiteral("\\$`([^`\n]+)`\\$"));
        QString token;
        do token = QStringLiteral("M%1x").arg(QRandomGenerator::global()->generate64(), 16, 16, QLatin1Char('0'));
        while (text.contains(token));
        const auto mark = [&](qsizetype i) { return token + QString::number(i) + QLatin1Char('x'); };
        QString marked;
        QStringList formulas;
        qsizetype last = 0;

        for (auto it = inlineMath.globalMatch(text); it.hasNext();) {
            const QRegularExpressionMatch m = it.next();
            qreal descent = 0;
            const QString svg = mathSvg(m.captured(1), false, budget, &descent);
            if (svg.isEmpty()) continue;

            marked += text.mid(last, m.capturedStart(0) - last) + mark(formulas.size());
            formulas << QStringLiteral("<span class=\"math\" style=\"vertical-align: -%1px\">%2</span>").arg(descent).arg(svg);
            last = m.capturedEnd(0);
        }
        marked += text.mid(last);

        // Each marker once, in order.
        QString html = documentHtml(marked, names);
        qsizetype from = 0;
        for (qsizetype i = 0; i < formulas.size(); ++i) {
            const qsizetype at = html.indexOf(mark(i), from);
            if (at < 0) break;
            html.replace(at, mark(i).size(), formulas[i]);
            from = at + formulas[i].size();
        }
        return html;
    }

    /** @brief A message body as HTML, fenced code and math set apart from the rest. */
    QString bodyHtml(const QString& body, const MessageMarkup::NameForId& names) {
        static const QRegularExpression fence(QStringLiteral("(^|\n)(```([^\n]*)\n(.*?)\n```)(?=\n|$)"),
                                              QRegularExpression::DotMatchesEverythingOption);
        QString out;
        qsizetype last = 0;
        int budget = MessageDocument::kMaxFormulas;

        for (auto it = fence.globalMatch(body); it.hasNext();) {
            const QRegularExpressionMatch m = it.next();
            out += textHtml(body.mid(last, m.capturedStart(2) - last), names, budget);
            // A math block is drawn, as in the app; one that does not render stays code.
            const QString svg = m.captured(3).trimmed().compare(QLatin1String("math"), Qt::CaseInsensitive) == 0
                                ? mathSvg(m.captured(4), true, budget) : QString();
            out += svg.isEmpty() ? codeHtml(m.captured(2), names) : QStringLiteral("<div class=\"math\">%1</div>").arg(svg);
            last = m.capturedEnd(2);
        }
        out += textHtml(body.mid(last), names, budget);
        return out;
    }

    QString imageHtml(const MessageMarkup::Attachment& a, const DmTranscript::ImageSource& images) {
        const QByteArray file = images ? images(a) : QByteArray();
        const QString name = MessageMarkup::safeFileName(a.name);
        if (file.isEmpty())
            return QStringLiteral("<div class=\"missing\">%1</div>")
                .arg(esc(tr("label.transcriptImageMissing").arg(name.isEmpty() ? a.id : name)));

        int w = a.width, h = a.height;
        if (w > kImageMax || h > kImageMax) {
            const double scale = double(kImageMax) / std::max(w, h);
            w = int(w * scale); h = int(h * scale);
        }

        // The type is the sender's word; only the four the app accepts are written.
        static const QStringList types = { QStringLiteral("png"), QStringLiteral("jpeg"), QStringLiteral("webp"), QStringLiteral("gif") };
        if (!types.contains(a.type))
            return QStringLiteral("<div class=\"missing\">%1</div>")
                .arg(esc(tr("label.transcriptImageMissing").arg(name.isEmpty() ? a.id : name)));

        const QString type = a.type;
        return QStringLiteral("<img src=\"data:image/%1;base64,%2\" width=\"%3\" height=\"%4\" alt=\"%5\">")
            .arg(type, QString::fromLatin1(file.toBase64()), QString::number(w), QString::number(h), esc(name));
    }

    /** @return The client's text styles as the page's own sizes, --type-body, --type-meta and the rest, at 100 %. */
    QString typeSizes() {
        using synapsys::theme::Text;
        const QPair<const char*, Text> styles[] = { { "title", Text::Title }, { "body", Text::Body }, { "meta", Text::Meta },
                                                    { "label", Text::Label }, { "fine", Text::FinePrint } };
        QString line = QStringLiteral(":root {");
        for (const auto& [name, style] : styles)
            line += QStringLiteral(" --type-%1: %2px;").arg(QLatin1String(name)).arg(synapsys::theme::textStyle(style).px);
        return line + QStringLiteral(" }\n");
    }
}

QString DmTranscript::html(const Header& header, const QVector<Entry>& entries,
                           const ImageSource& images, const MessageMarkup::NameForId& names) {
    const DateTimeFormat& fmt = DateTimeFormat::instance();
    QHash<QString, const Entry*> byId;
    for (const Entry& e : entries) if (!e.divider && !e.id.isEmpty()) byId.insert(e.id, &e);

    QString out;
    out += QStringLiteral("<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\">\n<title>%1</title>\n")
               .arg(esc(tr("label.transcriptTitle").arg(header.peerName)));
    // SynapSYS's own dark theme, from fallback-palette.ini, and its text styles, so a saved
    // conversation looks like the one it came from.
    out += QStringLiteral(
        "<meta name=\"color-scheme\" content=\"dark\">\n"
        "<style>\n"
        ":root { --bg-base: #0f1115; --bg-panel: #16191f; --bg-elevated: #1c2027; --bar: #22262e;\n"
        "  --border: #2a2e36; --border-subtle: #1f232b; --hover: #242830; --accent: #8c1418; --accent-hover: #b01e23;\n"
        "  --text: #e0e0e4; --text-bright: #f0f0f5; --text-muted: #a0a4ac; --text-faint: #72767d; --link: #00a8fc;\n"
        "  --warning: #faa61a; }\n"
        "%1"
        "* { box-sizing: border-box; }\n"
        "html { background: var(--bg-base); }\n"
        "body { margin: 0; color: var(--text); background: var(--bg-base);\n"
        "  font: var(--type-body)/1.45 'IBM Plex Sans', system-ui, -apple-system, 'Segoe UI', sans-serif; }\n"
        "main { max-width: 820px; margin: 0 auto; padding: 32px 16px 64px; }\n"
        "header { background: var(--bg-panel); border: 1px solid var(--border); border-radius: 12px;\n"
        "  padding: 18px 20px; margin-bottom: 20px; border-top: 3px solid var(--accent); }\n"
        "h1 { font-size: var(--type-title); margin: 0 0 6px; color: var(--text-bright); font-weight: 600; }\n"
        ".meta { color: var(--text-muted); font-size: var(--type-meta); margin: 2px 0; }\n"
        ".note { color: var(--text-faint); font-size: var(--type-fine); margin: 8px 0 0; }\n"
        ".log { background: var(--bg-panel); border: 1px solid var(--border); border-radius: 12px; padding: 8px 0; }\n"
        ".day { display: flex; align-items: center; gap: 12px; color: var(--text-faint); font-size: var(--type-label);\n"
        "  font-weight: 600; margin: 14px 16px 6px; }\n"
        ".day::before, .day::after { content: ''; flex: 1; border-top: 1px solid var(--border); }\n"
        ".msg { padding: 6px 16px 6px 13px; border-left: 3px solid transparent; }\n"
        ".msg:hover { background: var(--hover); }\n"
        ".msg.mine { border-left-color: var(--accent); }\n"
        ".who { font-weight: 600; color: var(--text-bright); }\n"
        ".when { color: var(--text-faint); font-size: var(--type-meta); margin-left: 8px; }\n"
        ".edited { color: var(--text-faint); font-size: var(--type-fine); margin-left: 6px; }\n"
        ".reply { color: var(--text-muted); font-size: var(--type-meta); border-left: 2px solid var(--border-hover, #3a3f49);\n"
        "  padding-left: 8px; margin: 2px 0 4px; }\n"
        ".body { margin-top: 2px; overflow-wrap: anywhere; } .body p { margin: 0; }\n"
        ".body a, .card a { color: var(--link); text-decoration: none; } .body a:hover, .card a:hover { text-decoration: underline; }\n"
        ".body p, .body li { margin: 2px 0 !important; }\n"
        ".body ul, .body ol { margin: 2px 0 !important; padding-left: 22px; }\n"
        ".body table { border-collapse: collapse; }\n"
        ".body span[style*=\"monospace\"] { font-family: 'IBM Plex Mono', ui-monospace, monospace;\n"
        "  font-size: 0.88em; background: var(--bar); }\n"
        "pre.code { background: var(--bar); border: 1px solid var(--border); border-radius: 6px; padding: 10px 12px;\n"
        "  margin: 6px 0; overflow-x: auto; font-family: 'IBM Plex Mono', ui-monospace, monospace;\n"
        "  font-size: var(--type-meta); line-height: 1.5; }\n"
        "pre.code span[style*=\"monospace\"] { background: none; border: none; padding: 0; font-size: inherit; }\n"
        ".msg img { display: block; max-width: 100%; height: auto; border-radius: 8px; margin-top: 6px;\n"
        "  border: 1px solid var(--border); }\n"
        ".card { background: var(--bg-elevated); border-left: 4px solid var(--accent); border-radius: 6px;\n"
        "  padding: 8px 12px; margin-top: 6px; font-size: var(--type-meta); color: var(--text-muted); max-width: 520px; }\n"
        ".divider { display: flex; align-items: center; gap: 12px; color: var(--text-muted); font-size: var(--type-label);\n"
        "  font-style: italic; margin: 12px 16px; }\n"
        ".divider::before, .divider::after { content: ''; flex: 1; border-top: 1px dashed var(--border); }\n"
        ".missing { color: var(--warning); font-size: var(--type-fine); margin-top: 6px; }\n"
        ".file { display: inline-block; margin-top: 6px; padding: 8px 12px; border: 1px solid var(--border);"
        " border-radius: 6px; background: var(--bg-elevated); font-size: var(--type-meta); }\n"
        ".file .size { color: var(--text-muted); }\n"
        "div.math { margin: 6px 0; overflow-x: auto; }\n"
        "span.math svg, div.math svg { display: inline-block; }\n"
        "</style></head><body><main>\n").arg(typeSizes());

    out += QStringLiteral("<header><h1>%1</h1>\n<p class=\"meta\">%2</p>\n<p class=\"note\">%3</p></header>\n")
               .arg(esc(tr("label.transcriptTitle").arg(header.peerName)),
                    esc(tr("label.transcriptSaved").arg(fmt.formatDate(header.savedAt.date()),
                                                       fmt.formatTime(header.savedAt.time()), header.savedBy)),
                    esc(tr("label.transcriptNote")));

    out += QStringLiteral("<section class=\"log\">\n");
    QDate day;
    for (const Entry& e : entries) {
        const QDateTime local = e.when.toLocalTime();
        if (local.date() != day) {
            day = local.date();
            // A date, not "Today": the file is read later than it was written.
            out += QStringLiteral("<div class=\"day\">%1</div>\n")
                       .arg(esc(QLocale().dayName(day.dayOfWeek()) + QStringLiteral(", ") + fmt.formatDate(day)));
        }

        if (e.divider) {
            out += QStringLiteral("<div class=\"divider\">%1</div>\n").arg(esc(e.text));
            continue;
        }

        out += QStringLiteral("<div class=\"msg%1\"><span class=\"who\">%2</span><span class=\"when\">%3</span>%4\n")
                   .arg(e.mine ? QStringLiteral(" mine") : QString(), esc(e.author), esc(fmt.formatTime(local.time())),
                        e.edited ? QStringLiteral("<span class=\"edited\">%1</span>").arg(esc(tr("label.transcriptEdited"))) : QString());

        const QString ref = MessageMarkup::replyRef(e.text);
        if (!ref.isEmpty()) {
            const Entry* parent = byId.value(ref, nullptr);
            const QString excerpt = parent ? MessageDocument::plainExcerpt(parent->text, names, 120) : QString();
            out += QStringLiteral("<div class=\"reply\">%1</div>\n")
                       .arg(esc(parent ? tr("label.transcriptReplyTo").arg(parent->author) + QStringLiteral(": ") + excerpt
                                       : tr("label.transcriptReplyMissing")));
        }

        const MessageMarkup::LinkPreview preview = MessageMarkup::linkPreview(e.text);
        const QString body = bodyHtml(MessageMarkup::body(e.text), names);
        if (!body.isEmpty()) out += QStringLiteral("<div class=\"body\">%1</div>\n").arg(body);

        for (const MessageMarkup::Attachment& a : MessageMarkup::attachments(e.text))
            out += imageHtml(a, images) + QLatin1Char('\n');

        // Files are named, not carried: the copy stays one page, and a file the
        // other person sent stays theirs to share.
        for (const MessageMarkup::FileAttachment& f : MessageMarkup::files(e.text)) {
            QString size = QLocale().formattedDataSize(f.bytes, 1, QLocale::DataSizeTraditionalFormat);
            out += QStringLiteral("<div class=\"file\">%1 <span class=\"size\">%2</span></div>\n")
                       .arg(esc(f.name.isEmpty() ? f.id : f.name), esc(tr("label.transcriptFileNotIncluded").arg(size)));
        }

        // As in the conversation: only a card for a link the message shows.
        if (preview.isValid() && MessageMarkup::previewFitsBody(preview, MessageMarkup::body(e.text)))
            out += QStringLiteral("<div class=\"card\"><a href=\"%1\">%2</a><br>%3</div>\n")
                       .arg(esc(preview.url), esc(preview.title.isEmpty() ? preview.url : preview.title), esc(preview.description));
        out += QStringLiteral("</div>\n");
    }

    out += QStringLiteral("</section>\n</main></body></html>\n");
    return out;
}

