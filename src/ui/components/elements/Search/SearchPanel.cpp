#include "SearchPanel.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"
#include "src/ui/PlainText.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/components/elements/BusyOverlay/BusyOverlay.h"
#include "src/utils/DateTimeFormat.h"

#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPainter>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTextLayout>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace search = synapsys::model::search;

namespace {
    constexpr int kPad = 10;
    constexpr int kMaxLines = 3;
    constexpr int kHintHeight = 34;
    /** @brief Characters kept before the first marked word, when it is far into the text. */
    constexpr int kLeadIn = 32;

    /** @brief A text of this panel, in the language chosen. */
    QString text(const char* key) { return QCoreApplication::translate("SearchPanel", key); }

    /** @brief The words of @p text a term asks for, as ranges to mark. */
    QList<QTextLayout::FormatRange> marksIn(const QString& text, const QVector<search::Term>& terms) {
        QList<QTextLayout::FormatRange> out;
        if (terms.isEmpty()) return out;

        const auto& colors = synapsys::theme::ThemeColors::instance();
        QColor wash = colors.color(QStringLiteral("accent"));
        wash.setAlpha(90);
        QTextCharFormat marked;
        marked.setBackground(wash);
        marked.setForeground(colors.color(QStringLiteral("text-bright")));

        search::eachWord(text, [&](int start, int length) {
            const QString word = search::fold(text.mid(start, length));
            for (const search::Term& t : terms)
                if (search::matches(word, t)) {
                    QTextLayout::FormatRange range;
                    range.start = start;
                    range.length = length;
                    range.format = marked;
                    out.append(range);
                    return;
                }
        });
        return out;
    }

    /** @brief Lays out at most kMaxLines lines; the last one leaves room for an ellipsis when more text follows. */
    int layOut(QTextLayout& layout, int width, int ellipsis, bool* cut) {
        auto run = [&](bool roomForEllipsis) {
            layout.clearLayout();
            layout.beginLayout();
            int lines = 0, y = 0, end = 0;
            for (; lines < kMaxLines; ++lines) {
                QTextLine line = layout.createLine();
                if (!line.isValid()) break;
                line.setLineWidth(roomForEllipsis && lines == kMaxLines - 1 ? std::max(10, width - ellipsis) : width);
                line.setPosition(QPointF(0, y));
                y += qRound(line.height());
                end = line.textStart() + line.textLength();
            }
            layout.endLayout();
            return std::pair<int, int>{ lines, end };
        };

        auto [lines, end] = run(false);
        *cut = end < layout.text().size();
        if (*cut) std::tie(lines, end) = run(true);
        return lines;
    }
}

/**
 * @class SearchResultDelegate
 * @brief Author, time and channel on top; what it says under them, with the words found marked.
 */
class SearchResultDelegate : public QStyledItemDelegate {
public:
    explicit SearchResultDelegate(SearchPanel* panel) : QStyledItemDelegate(panel), panel_(panel) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.row();
        if (i < 0 || i >= panel_->results_.size()) return {};

        // As wide as the list is now: the rect a list passes here may not say.
        const int rowWidth = panel_->resultList_->viewport()->width();
        const int width = std::max(60, rowWidth - 2 * (kPad + 4));
        QTextLayout layout(panel_->results_.at(i).text, option.font);
        bool cut = false;
        const int lines = std::max(1, layOut(layout, width, QFontMetrics(option.font).horizontalAdvance(QStringLiteral(" …")), &cut));
        return QSize(rowWidth, 8 + headerHeight(option.font) + 3 + lines * QFontMetrics(option.font).lineSpacing() + 10);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.row();
        if (i < 0 || i >= panel_->results_.size()) return;

        const SearchPanel::Result& r = panel_->results_.at(i);
        const auto& colors = synapsys::theme::ThemeColors::instance();

        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        if (option.state & QStyle::State_MouseOver) {
            p->setPen(Qt::NoPen);
            p->setBrush(colors.surface(QStringLiteral("hover-surface")));
            p->drawRoundedRect(QRectF(option.rect).adjusted(4, 2, -4, -2), 6, 6);
        }

        const QRect area = option.rect.adjusted(kPad + 4, 8, -kPad - 4, -8);

        // Author, then when, then where, the last two muted and smaller.
        QFont name = option.font;
        name.setBold(true);
        QFont small = option.font;
        small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
        const QFontMetrics nfm(name), sfm(small);

        const int head = headerHeight(option.font);
        const QString channel = r.channelName.isEmpty() ? QString() : QStringLiteral("# ") + r.channelName;
        // A pixel or two over its width, which is rounded: otherwise it is cut short for nothing.
        const int channelWidth = channel.isEmpty() ? 0 : std::min(sfm.horizontalAdvance(channel) + 2, area.width() / 3);
        const QString author = nfm.elidedText(r.author, Qt::ElideRight, std::max(20, area.width() / 2));

        p->setFont(name);
        p->setPen(colors.color(QStringLiteral("text-bright")));
        p->drawText(QRect(area.left(), area.top(), area.width(), head), Qt::AlignLeft | Qt::AlignVCenter, author);

        p->setFont(small);
        p->setPen(colors.color(QStringLiteral("text-faint")));
        const int timeX = area.left() + nfm.horizontalAdvance(author) + 8;
        const int timeWidth = std::max(0, area.right() - channelWidth - 8 - timeX);
        p->drawText(QRect(timeX, area.top(), timeWidth, head), Qt::AlignLeft | Qt::AlignVCenter,
                    sfm.elidedText(DateTimeFormat::instance().messageTimestamp(r.sent.toLocalTime()), Qt::ElideRight, timeWidth));
        if (!channel.isEmpty()) {
            p->setPen(colors.color(QStringLiteral("text-muted")));
            p->drawText(QRect(area.right() - channelWidth, area.top(), channelWidth, head), Qt::AlignRight | Qt::AlignVCenter,
                        sfm.elidedText(channel, Qt::ElideRight, channelWidth));
        }

        // What it says, marked where it matched.
        QTextLayout layout(r.text, option.font);
        layout.setFormats(marksIn(r.text, panel_->terms_));
        const QString ellipsis = QStringLiteral(" …");
        bool cut = false;
        const int lines = layOut(layout, area.width(), QFontMetrics(option.font).horizontalAdvance(ellipsis), &cut);
        const QPointF origin(area.left(), area.top() + head + 3);
        p->setFont(option.font);
        p->setPen(colors.color(QStringLiteral("text-primary")));
        layout.draw(p, origin);

        if (cut && lines > 0) {
            const QTextLine last = layout.lineAt(lines - 1);
            p->drawText(QPointF(origin.x() + last.naturalTextWidth(), origin.y() + last.y() + last.ascent()), ellipsis);
        }

        p->restore();
    }

private:
    static int headerHeight(const QFont& font) {
        QFont name = font;
        name.setBold(true);
        return QFontMetrics(name).height();
    }

    SearchPanel* panel_;
};

/**
 * @class SearchHintDelegate
 * @brief A suggestion: what it fills in, and what that means, muted.
 */
class SearchHintDelegate : public QStyledItemDelegate {
public:
    explicit SearchHintDelegate(SearchPanel* panel) : QStyledItemDelegate(panel), panel_(panel) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
        return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(kHintHeight));
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.row();
        if (i < 0 || i >= panel_->hints_.size()) return;

        const SearchPanel::Hint& h = panel_->hints_.at(i);
        const auto& colors = synapsys::theme::ThemeColors::instance();

        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        if (option.state & (QStyle::State_MouseOver | QStyle::State_Selected)) {
            p->setPen(Qt::NoPen);
            p->setBrush(colors.surface(QStringLiteral("hover-surface")));
            p->drawRoundedRect(QRectF(option.rect).adjusted(4, 1, -4, -1), 6, 6);
        }

        const QRect area = option.rect.adjusted(kPad + 4, 0, -kPad - 4, 0);

        QFont label = option.font;
        label.setBold(true);
        const QFontMetrics lfm(label);
        const QString shown = lfm.elidedText(h.label, Qt::ElideRight, area.width() * 2 / 3);
        p->setFont(label);
        p->setPen(colors.color(QStringLiteral("text-bright")));
        p->drawText(area, Qt::AlignLeft | Qt::AlignVCenter, shown);

        const int x = area.left() + lfm.horizontalAdvance(shown) + 10;

        p->setFont(option.font);
        p->setPen(colors.color(QStringLiteral("text-muted")));
        const QFontMetrics fm(option.font);
        p->drawText(QRect(x, area.top(), std::max(0, area.right() - x), area.height()), Qt::AlignLeft | Qt::AlignVCenter,
                    fm.elidedText(h.detail, Qt::ElideRight, std::max(0, area.right() - x)));
        p->restore();
    }

private:
    SearchPanel* panel_;
};

SearchPanel::SearchPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("searchPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(8, 8, 8, 6);
    column->setSpacing(6);

    auto* top = new QHBoxLayout;
    top->setSpacing(4);

    field_ = new QLineEdit(this);
    field_->setObjectName(QStringLiteral("searchPanelField"));
    field_->setClearButtonEnabled(true);
    field_->installEventFilter(this);

    close_ = new QToolButton(this);
    close_->setObjectName(QStringLiteral("searchPanelClose"));
    close_->setText(QStringLiteral("✕"));
    close_->setAutoRaise(true);
    close_->setCursor(Qt::PointingHandCursor);
    top->addWidget(field_, 1);
    top->addWidget(close_);
    column->addLayout(top);

    // What was searched for, names and words in it included: plain text.
    summary_ = synapsys::ui::plainLabel(new QLabel(this));
    summary_->setObjectName(QStringLiteral("searchPanelSummary"));
    summary_->setContentsMargins(6, 0, 6, 0);
    column->addWidget(summary_);

    stack_ = new QStackedWidget(this);
    stack_->setObjectName(QStringLiteral("searchPanelPages"));

    hintList_ = new QListWidget(stack_);
    resultList_ = new QListWidget(stack_);

    for (QListWidget* list : { hintList_, resultList_ }) {
        list->setFrameShape(QFrame::NoFrame);
        list->setMouseTracking(true);
        list->setFocusPolicy(Qt::NoFocus);
        list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setCursor(Qt::PointingHandCursor);
    }

    hintList_->setObjectName(QStringLiteral("searchPanelHints"));
    resultList_->setObjectName(QStringLiteral("searchPanelResults"));
    hintList_->setUniformItemSizes(true);
    hintList_->setItemDelegate(new SearchHintDelegate(this));
    resultList_->setItemDelegate(new SearchResultDelegate(this));

    // Rows wrap their text, so a new width lays them out again.
    resultList_->setResizeMode(QListView::Adjust);

    message_ = synapsys::ui::plainLabel(new QLabel(stack_));
    message_->setObjectName(QStringLiteral("searchPanelMessage"));
    message_->setWordWrap(true);
    message_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    message_->setContentsMargins(8, 6, 8, 6);

    stack_->addWidget(hintList_);
    stack_->addWidget(resultList_);
    stack_->addWidget(message_);
    column->addWidget(stack_, 1);

    // On the panel, not in frames of their own: the theme frames lists and labels.
    setStyleSheet(QStringLiteral("#searchPanelHints, #searchPanelResults, #searchPanelPages { background: transparent; border: none; }"
                                 "#searchPanel QLabel { background: transparent; border: none; }"));

    spinner_ = new BusyOverlay(stack_, BusyOverlay::Backdrop::Panel);

    auto restyle = [this] {
        const auto& colors = synapsys::theme::ThemeColors::instance();
        summary_->setStyleSheet(QStringLiteral("color: %1;").arg(colors.color(QStringLiteral("text-muted")).name()));
        message_->setStyleSheet(QStringLiteral("color: %1;").arg(colors.color(QStringLiteral("text-muted")).name()));
    };
    restyle();
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, restyle);

    connect(field_, &QLineEdit::textEdited, this, &SearchPanel::queryEdited);
    connect(field_, &QLineEdit::cursorPositionChanged, this, [this] { if (field_->hasFocus()) emit queryEdited(); });
    connect(field_, &QLineEdit::returnPressed, this, [this] {
        if (stack_->currentWidget() == hintList_ && hintList_->currentRow() >= 0) emit hintChosen(hintList_->currentRow());
        else emit submitted();
    });
    connect(close_, &QToolButton::clicked, this, &SearchPanel::closeRequested);
    connect(hintList_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        emit hintChosen(hintList_->row(item));
    });
    connect(resultList_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        emit resultActivated(resultList_->row(item));
    });
    connect(resultList_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (!more_ || loadingMore_ || value < resultList_->verticalScrollBar()->maximum() - 40) return;
        loadingMore_ = true;
        emit moreWanted();
    });

    retranslate();
    showHints({});
}

void SearchPanel::retranslate() {
    close_->setToolTip(text("tooltip.closeSearch"));
    close_->setAccessibleName(text("tooltip.closeSearch"));
}

void SearchPanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(event);
}

bool SearchPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == field_ && event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);

        if (key->key() == Qt::Key_Escape) {
            emit closeRequested();
            return true;
        }

        if (stack_->currentWidget() == hintList_ && hintList_->count() > 0
            && (key->key() == Qt::Key_Down || key->key() == Qt::Key_Up)) {
            const int step = key->key() == Qt::Key_Down ? 1 : -1;
            const int row = std::clamp(hintList_->currentRow() + step, -1, hintList_->count() - 1);
            hintList_->setCurrentRow(row);
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void SearchPanel::showHints(const QVector<Hint>& hints) {
    stopSpinner();

    hints_ = hints;
    hintList_->clear();
    for (int i = 0; i < hints_.size(); ++i) hintList_->addItem(QString());
    hintList_->setCurrentRow(-1);

    summary_->setText(hints_.isEmpty() ? QString() : text("label.searchHintsTitle"));
    summary_->setVisible(!summary_->text().isEmpty());
    stack_->setCurrentWidget(hintList_);
}

void SearchPanel::setSearching() {
    // Only if it takes long enough to notice; most answers come before.
    spinner_->start(QString(), 200, true);
}

void SearchPanel::stopSpinner() {
    spinner_->stop();
    loadingMore_ = false;
}

void SearchPanel::setResults(const QVector<Result>& results, qint64 total, bool more, bool append,
                             const QVector<search::Term>& terms) {
    stopSpinner();
    terms_ = terms;

    if (!append) {
        results_.clear();
        resultList_->clear();
    }

    for (Result r : results) {
        // On one line, starting near the first word found if that is far in.
        r.text = r.text.simplified();
        int first = -1;

        search::eachWord(r.text, [&](int start, int length) {
            if (first >= 0) return;
            const QString word = search::fold(r.text.mid(start, length));
            for (const search::Term& t : terms)
                if (search::matches(word, t)) { first = start; return; }
        });

        if (first > kLeadIn * 2) {
            int from = first - kLeadIn;
            const int space = static_cast<int>(r.text.lastIndexOf(QLatin1Char(' '), from));
            if (space > 0 && first - space < kLeadIn * 2) from = space + 1;
            r.text = QStringLiteral("… ") + r.text.mid(from);
        }

        results_.append(r);
        resultList_->addItem(QString());
    }

    total_ = total;
    more_ = more;

    if (results_.isEmpty()) {
        setMessage(text("label.searchNoResults"));
        return;
    }

    // A message shown before (offline, a failure) is not left behind the results.
    message_->clear();
    summary_->setWordWrap(false);
    summary_->setText(total_ == 1 ? text("label.searchResultOne")
                                  : text("label.searchResultsMany").arg(QLocale().toString(total_)));
    summary_->setVisible(true);
    stack_->setCurrentWidget(resultList_);
    if (!append) resultList_->scrollToTop();
}

void SearchPanel::setNote(const QString& note) {
    // Under the count, what was found stays: a later page did not come (17g-6b).
    stopSpinner();
    more_ = false;
    if (results_.isEmpty()) {
        setMessage(note);
        return;
    }
    const QString count = total_ == 1 ? text("label.searchResultOne") : text("label.searchResultsMany").arg(QLocale().toString(total_));
    summary_->setWordWrap(true);
    summary_->setText(count + QStringLiteral(" · ") + note);
    summary_->setVisible(true);
}

void SearchPanel::setMessage(const QString& text) {
    stopSpinner();
    results_.clear();
    resultList_->clear();
    more_ = false;

    summary_->clear();
    summary_->hide();
    message_->setText(text);
    stack_->setCurrentWidget(message_);
}
