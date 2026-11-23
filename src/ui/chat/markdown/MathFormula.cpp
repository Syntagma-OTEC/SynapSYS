#include "MathFormula.h"

#include <QBuffer>
#include <QCache>
#include <QDebug>
#include <QFile>
#include <QPainter>
#include <QRegularExpression>
#include <QSet>
#include <QSvgGenerator>

#include <mutex>

#include "microtex.h"
#include "graphic_qt.h"

namespace MathFormula {

struct Formula {
    std::unique_ptr<microtex::Render> render;
    QSizeF size;
    qreal descent = 0;
};

namespace {
    /** @brief Widest and tallest a formula may lay out to, in pixels. */
    constexpr int kMaxWidth  = 4000;
    constexpr int kMaxHeight = 2000;

    /**
     * @brief Commands never handed to the parser.
     *
     * Definitions persist in MicroTeX's one global table, so they would carry
     * from one message into every other, and can expand forever; the rest
     * change global state, reach for files, or open up internal commands.
     */
    const QSet<QString>& refused() {
        static const QSet<QString> names = {
            QStringLiteral("newcommand"), QStringLiteral("renewcommand"),
            QStringLiteral("newenvironment"), QStringLiteral("renewenvironment"),
            QStringLiteral("DeclareMathOperator"), QStringLiteral("newcolumntype"),
            QStringLiteral("definecolor"), QStringLiteral("DeclareMathSizes"),
            QStringLiteral("magnification"), QStringLiteral("mathversion"), QStringLiteral("everymath"),
            QStringLiteral("includegraphics"), QStringLiteral("addfont"),
            QStringLiteral("makeatletter"), QStringLiteral("makeatother"),
            QStringLiteral("fatalIfCmdConflict"), QStringLiteral("breakEverywhere"),
            QStringLiteral("debug"), QStringLiteral("undebug"),
            // A span or a count the parser takes at its word: \multirow and
            // \multicolumn allocate and lay out as many cells as they are
            // told, \hdotsfor fills as many columns, and \roman / \Roman
            // write out a numeral of millions of characters before any size
            // is checked.
            QStringLiteral("multirow"), QStringLiteral("multicolumn"), QStringLiteral("hdotsfor"),
            QStringLiteral("roman"), QStringLiteral("Roman"),
        };
        return names;
    }

    /** @brief Brings MicroTeX up once, from the math font in the resources. */
    bool ready() {
        static bool ok = false;
        static std::once_flag once;
        std::call_once(once, [] {
            // Kept for the life of the process: the context reads from it.
            static QByteArray clm;
            QFile f(QStringLiteral(":/math/latinmodern-math.clm2"));
            if (!f.open(QIODevice::ReadOnly)) {
                qWarning() << "Math font data is missing; formulas stay as code";
                return;
            }

            clm = f.readAll();
            try {
                const microtex::FontSrcData font(static_cast<size_t>(clm.size()),
                                                 reinterpret_cast<const microtex::u8*>(clm.constData()));
                microtex::MicroTeX::init(font);
                microtex::PlatformFactory::registerFactory("qt", std::make_unique<microtex::PlatformFactory_qt>());
                microtex::PlatformFactory::activate("qt");
                ok = true;
            } catch (const std::exception& e) {
                qWarning() << "MicroTeX could not start; formulas stay as code:" << e.what();
            }
        });
        return ok;
    }

    microtex::color argb(const QColor& c) {
        return (static_cast<microtex::color>(c.alpha()) << 24) | (static_cast<microtex::color>(c.red()) << 16)
             | (static_cast<microtex::color>(c.green()) << 8) | static_cast<microtex::color>(c.blue());
    }
}

bool acceptable(const QString& tex) {
    if (tex.trimmed().isEmpty() || tex.size() > kMaxLength) return false;

    static const QRegularExpression command(QStringLiteral("\\\\([A-Za-z@]+)"));
    for (auto it = command.globalMatch(tex); it.hasNext();) {
        const QString name = it.next().captured(1);
        if (name.contains(QLatin1Char('@')) || refused().contains(name)) return false;
    }

    // Nesting, which the parser follows by recursion: braces and \left ...
    // \right, counted outside escapes such as "\{", and balanced. Brackets
    // are not counted: an interval such as [0, 1) is not a group.
    auto word = [&tex](int at, QLatin1String name) {
        const int end = at + int(name.size());
        return tex.mid(at, name.size()) == name && (end >= tex.size() || !tex.at(end).isLetter());
    };

    int depth = 0;
    for (int i = 0; i < tex.size(); ++i) {
        const QChar c = tex.at(i);
        if (c == QLatin1Char('\\')) {
            // Whole words only: \leftarrow is not a \left.
            if (word(i + 1, QLatin1String("left"))) ++depth;
            else if (word(i + 1, QLatin1String("right"))) --depth;
            ++i;
        } else if (c == QLatin1Char('{')) {
            ++depth;
        } else if (c == QLatin1Char('}')) {
            --depth;
        }

        if (depth > kMaxDepth || depth < 0) return false;
    }

    // MicroTeX lays out an unclosed group as best it can; half a fraction is
    // worse than the code it came from.
    return depth == 0;
}

Handle render(const QString& tex, qreal pixelSize, const QColor& colour, bool display) {
    if (!acceptable(tex) || !ready()) return {};

    // The same formula comes back with every relayout and every message
    // quoting it; laid out once per size and colour.
    static QCache<QString, Handle> cache(256);
    const QString key = QStringLiteral("%1|%2|%3|").arg(pixelSize).arg(colour.rgba()).arg(display) + tex;
    if (Handle* hit = cache.object(key)) return *hit;

    auto formula = std::make_shared<Formula>();
    try {
        formula->render.reset(microtex::MicroTeX::parse(
            tex.toStdString(), 0, static_cast<float>(pixelSize), static_cast<float>(pixelSize) / 3, argb(colour), false,
            { true, display ? microtex::TexStyle::display : microtex::TexStyle::text }));
    } catch (const std::exception& e) {
        qDebug() << "Formula left as code:" << e.what();
        return {};
    } catch (...) {
        return {};
    }

    if (!formula->render) return {};

    const int width = formula->render->getWidth();
    const int height = formula->render->getHeight();   // above and below the baseline
    if (width <= 0 || height <= 0 || width > kMaxWidth || height > kMaxHeight) return {};
    formula->size = QSizeF(width, height);
    formula->descent = formula->render->getDepth();

    Handle handle = formula;
    cache.insert(key, new Handle(handle));
    return handle;
}

QSizeF size(const Handle& formula) { return formula ? formula->size : QSizeF(); }

qreal descent(const Handle& formula) { return formula ? formula->descent : 0; }

void paint(QPainter* painter, const Handle& formula, const QPointF& topLeft) {
    if (!formula || !formula->render) return;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->translate(topLeft);
    microtex::Graphics2D_qt g2(painter);
    formula->render->draw(g2, 0, 0);
    painter->restore();
}

QByteArray toSvg(const Handle& formula) {
    if (!formula) return {};

    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    QSvgGenerator svg;
    svg.setOutputDevice(&buffer);

    const QSize box = formula->size.toSize();
    svg.setSize(box);
    svg.setViewBox(QRect(QPoint(0, 0), box));

    {
        QPainter p(&svg);
        paint(&p, formula, QPointF(0, 0));
    }

    // Made to sit inside a page: no prolog, sized in pixels rather than the
    // millimetres Qt writes, and without Qt's title and description.
    QString text = QString::fromUtf8(buffer.data());
    text = text.mid(text.indexOf(QLatin1String("<svg")));

    static const QRegularExpression dims(QStringLiteral("width=\"[^\"]*\" height=\"[^\"]*\""));
    text.replace(dims, QStringLiteral("width=\"%1\" height=\"%2\"").arg(box.width()).arg(box.height()));

    static const QRegularExpression meta(QStringLiteral("<title>[^<]*</title>\\s*<desc>[^<]*</desc>\\s*"));
    text.remove(meta);
    return text.toUtf8();
}

}
