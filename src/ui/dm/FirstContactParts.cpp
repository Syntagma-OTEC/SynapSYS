/**
 * @file FirstContactParts.cpp
 * @brief Implementation of FirstContactParts.h.
 * @author SashexSRB
 */

#include "FirstContactParts.h"

#include "src/theme/Typography.h"

#include <qrcodegen.hpp>

#include <QCoreApplication>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <vector>

namespace synapsys::ui {

namespace {
    /** @brief A cell's height and the gap between cells (boards SafetyWords, CallCompare). */
    constexpr int kCell = 44;
    constexpr int kGap = 8;

    /** @brief The smallest a word is drawn, against the body text, before it would be cut. */
    constexpr qreal kSmallestWord = 12.0 / 16.0;

    /** @brief The white margin around the code, as the board's (ShareContact). */
    constexpr int kQrPadding = 10;

    /** @return The monospace face words and codes are shown in, at @p px pixels, medium. */
    QFont monoFont(int px) {
        QFont mono(QStringLiteral("monospace"));
        mono.setStyleHint(QFont::Monospace);
        mono.setPixelSize(std::max(8, px));
        mono.setWeight(QFont::Medium);
        return mono;
    }
}

// --- The words -----------------------------------------------------------------------------

SafetyWordsGrid::SafetyWordsGrid(int columns, qreal wordScale, QWidget* parent)
    : QWidget(parent), columns_(std::max(1, columns)), wordScale_(wordScale) {
    setObjectName(QStringLiteral("safetyWordsGrid"));
    setAccessibleName(QCoreApplication::translate("SafetyWords", "label.safetyWordsList"));
    auto* grid = new QGridLayout(this);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(kGap);
}

void SafetyWordsGrid::setWords(const QStringList& words) {
    if (words == words_) return;
    words_ = words;
    rebuild();
}

void SafetyWordsGrid::setColumns(int columns) {
    columns = std::max(1, columns);
    if (columns == columns_) return;
    columns_ = columns;
    rebuild();
}

void SafetyWordsGrid::rebuild() {
    auto* grid = static_cast<QGridLayout*>(layout());

    // Out of the grid at once, not when deleted: until then the grid would be measured with them.
    while (QLayoutItem* item = grid->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    wordLabels_.clear();

    for (int i = 0; i < words_.size(); ++i) {
        // 0 12 px inside, the number and the word 10 px apart.
        auto* cell = new QFrame(this);
        cell->setObjectName(QStringLiteral("safetyWordCell"));
        cell->setFixedHeight(kCell);
        auto* row = new QHBoxLayout(cell);
        row->setContentsMargins(12, 0, 12, 0);
        row->setSpacing(10);

        auto* number = new QLabel(QString::number(i + 1), cell);
        number->setObjectName(QStringLiteral("safetyWordNumber"));
        number->setFixedWidth(QFontMetrics(theme::textFont(theme::Text::FinePrint, font())).horizontalAdvance(QStringLiteral("8")) + 1);

        // Words from a fixed list, never someone's text; plain all the same.
        auto* word = new QLabel(words_.at(i), cell);
        word->setObjectName(QStringLiteral("safetyWord"));
        word->setTextFormat(Qt::PlainText);
        word->setMinimumWidth(0);
        word->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

        row->addWidget(number);
        row->addWidget(word, 1);
        grid->addWidget(cell, i / columns_, i % columns_);
        // Shown now, not on the next turn of the event loop: measured at once by whoever holds the grid.
        cell->show();
        wordLabels_.append(word);
    }
    // Every column as wide as the next; none left over from a layout with more of them.
    for (int c = 0; c < std::max(grid->columnCount(), 8); ++c) grid->setColumnStretch(c, c < columns_ ? 1 : 0);

    fitWords();
}

void SafetyWordsGrid::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    fitWords();
}

void SafetyWordsGrid::fitWords() {
    if (wordLabels_.isEmpty()) return;

    // One size for all of them, the largest at which the longest still fits its cell.
    const int columns = std::max(1, columns_);
    const int cellWidth = (width() - (columns - 1) * kGap) / columns;
    const int numberWidth = QFontMetrics(theme::textFont(theme::Text::FinePrint, font())).horizontalAdvance(QStringLiteral("8")) + 1;
    // A cell's 12 px either side, its 1 px border either side, the number and the 10 px after it.
    const int room = std::max(0, cellWidth - 24 - 2 - 10 - numberWidth);

    const int body = theme::textSize(theme::Text::Body);
    int px = qRound(body * wordScale_);
    const int smallest = qRound(body * kSmallestWord);
    for (; px > smallest; --px) {
        const QFontMetrics fm(monoFont(px));
        int widest = 0;
        for (const QString& w : std::as_const(words_)) widest = std::max(widest, fm.horizontalAdvance(w));
        if (widest <= room) break;
    }

    const QFont f = monoFont(px);
    for (QLabel* label : std::as_const(wordLabels_)) label->setFont(f);
}

// --- The QR code ---------------------------------------------------------------------------

QrCodeView::QrCodeView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("qrCodeView"));
    setAccessibleName(QCoreApplication::translate("ShareContactDialog", "label.qrCodeAccessible"));
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

bool QrCodeView::setText(const QString& text) {
    size_ = 0;
    cells_.clear();

    // One byte segment at level M, the level held (not raised): the code a scanner expects for a link.
    const QByteArray utf8 = text.toUtf8();
    try {
        const std::vector<std::uint8_t> bytes(utf8.cbegin(), utf8.cend());
        const qrcodegen::QrCode code = qrcodegen::QrCode::encodeSegments(
            { qrcodegen::QrSegment::makeBytes(bytes) }, qrcodegen::QrCode::Ecc::MEDIUM, 1, 40, -1, false);
        size_ = code.getSize();
        cells_.resize(size_ * size_);
        for (int y = 0; y < size_; ++y)
            for (int x = 0; x < size_; ++x) cells_[y * size_ + x] = code.getModule(x, y);
    } catch (const std::exception&) {
        size_ = 0;
        cells_.clear();
    }

    updateGeometry();
    update();
    return size_ > 0;
}

bool QrCodeView::dark(int x, int y) const {
    return x >= 0 && y >= 0 && x < size_ && y < size_ && cells_.at(y * size_ + x);
}

int QrCodeView::modulePx() const {
    // Whole pixels a module, as large as fits the board's square of about 215 px.
    if (size_ <= 0) return 4;
    return std::clamp(212 / size_, 2, 4);
}

QSize QrCodeView::sizeHint() const {
    const int side = (size_ > 0 ? size_ : 25) * modulePx() + 2 * kQrPadding;
    return { side, side };
}

QSize QrCodeView::minimumSizeHint() const {
    return sizeHint();
}

void QrCodeView::paintEvent(QPaintEvent*) {
    QPainter p(this);

    // Dark on white whatever the theme: a scanner reads nothing else.
    p.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath card;
    card.addRoundedRect(QRectF(rect()), 8, 8);
    p.fillPath(card, Qt::white);
    p.setRenderHint(QPainter::Antialiasing, false);

    const int m = modulePx();
    const int side = size_ * m;
    const QPoint origin((width() - side) / 2, (height() - side) / 2);
    for (int y = 0; y < size_; ++y)
        for (int x = 0; x < size_; ++x)
            if (cells_.at(y * size_ + x)) p.fillRect(origin.x() + x * m, origin.y() + y * m, m, m, Qt::black);
}

QImage QrCodeView::image(int modulePx) const {
    if (size_ <= 0 || modulePx <= 0) return {};

    // The standard's quiet zone, four modules wide, white all round.
    const int quiet = 4;
    const int side = (size_ + 2 * quiet) * modulePx;
    QImage out(side, side, QImage::Format_Grayscale8);
    out.fill(Qt::white);

    QPainter p(&out);
    for (int y = 0; y < size_; ++y)
        for (int x = 0; x < size_; ++x)
            if (cells_.at(y * size_ + x))
                p.fillRect((x + quiet) * modulePx, (y + quiet) * modulePx, modulePx, modulePx, Qt::black);
    p.end();
    return out;
}

}
