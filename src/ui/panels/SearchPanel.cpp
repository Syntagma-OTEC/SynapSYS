#include "SearchPanel.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"
#include "src/ui/base/PlainText.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/base/widgets/BusyOverlay.h"
#include "src/prefs/DateTimeFormat.h"
#include "src/ui/base/panels/MessageCardDelegate.h"

#include <QCoreApplication>
#include <QEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QLocale>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QTextLayout>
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

    /** @return How many lines of @p layout, at most kMaxLines; @p cut whether words were left over. */
    int layOut(QTextLayout& layout, int width, int ellipsis, bool* cut) {
        *cut = synapsys::ui::layOutLines(layout, width, ellipsis, kMaxLines);
        return layout.lineCount();
    }
}

/** @brief Author, time and channel on top; what it says under them, with the words found marked. */
class SearchResultDelegate : public QStyledItemDelegate {
public:
    explicit SearchResultDelegate(SearchPanel* panel) : QStyledItemDelegate(panel), panel_(panel) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.row();
        if (i < 0 || i >= panel_->results().size()) return {};

        // As wide as the list is now: the rect a list passes here may not say.
        const int rowWidth = static_cast<const QAbstractItemView*>(option.widget)->viewport()->width();
        const int width = std::max(60, rowWidth - 2 * (kPad + 4));
        QTextLayout layout(panel_->results().at(i).text, option.font);
        bool cut = false;
        const int lines = std::max(1, layOut(layout, width, QFontMetrics(option.font).horizontalAdvance(QStringLiteral(" …")), &cut));
        return QSize(rowWidth, 8 + headerHeight(option.font) + 3 + lines * QFontMetrics(option.font).lineSpacing() + 10);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.row();
        if (i < 0 || i >= panel_->results().size()) return;

        const SearchPanel::Result& r = panel_->results().at(i);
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
        const QString channel = r.where.isEmpty() ? QString() : QStringLiteral("# ") + r.where;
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
        layout.setFormats(marksIn(r.text, panel_->terms()));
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

/** @brief A suggestion: what it fills in, and what that means, muted. */
class SearchHintDelegate : public QStyledItemDelegate {
public:
    explicit SearchHintDelegate(SearchPanel* panel) : QStyledItemDelegate(panel), panel_(panel) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
        return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(kHintHeight));
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int i = index.row();
        if (i < 0 || i >= panel_->hints().size()) return;

        const SearchPanel::Hint& h = panel_->hints().at(i);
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

SearchPanel::SearchPanel(QWidget* parent)
    : PagedListPanel(QStringLiteral("searchPanel"), QString(), text("tooltip.closeSearch"), parent) {
    field_ = new QLineEdit(this);
    field_->setObjectName(QStringLiteral("searchPanelField"));
    field_->setClearButtonEnabled(true);
    field_->installEventFilter(this);
    addHeaderWidget(field_, 1);

    // What was searched for, names and words in it included: plain text.
    summary_ = synapsys::ui::plainLabel(new QLabel(this));
    summary_->setObjectName(QStringLiteral("searchPanelSummary"));
    summary_->setContentsMargins(6, 0, 6, 0);
    column()->insertWidget(0, summary_);

    hints_ = new synapsys::ui::RowsModel<Hint>(this);
    hintList_ = new QListView(this);
    hintList_->setObjectName(QStringLiteral("searchPanelHints"));
    column()->insertWidget(1, hintList_, 1);
    results_ = new synapsys::ui::RowsModel<Result>(this);
    list()->setObjectName(QStringLiteral("searchPanelResults"));
    for (QListView* l : { hintList_, list() }) {
        l->setFrameShape(QFrame::NoFrame);
        l->setMouseTracking(true);
        l->setFocusPolicy(Qt::NoFocus);
        l->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        l->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        l->setCursor(Qt::PointingHandCursor);
        l->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    }
    hintList_->setUniformItemSizes(true);
    hintList_->setModel(hints_);
    hintList_->setItemDelegate(new SearchHintDelegate(this));
    list()->setModel(results_);
    list()->setItemDelegate(new SearchResultDelegate(this));
    // Rows wrap their text, so a new width lays them out again.
    list()->setResizeMode(QListView::Adjust);
    setRowStep(40);

    spinner_ = new BusyOverlay(list()->parentWidget(), BusyOverlay::Backdrop::Panel);
    auto restyle = [this] {
        summary_->setStyleSheet(QStringLiteral("color: %1;").arg(synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")).name()));
    };
    restyle();
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, restyle);

    connect(field_, &QLineEdit::textEdited, this, &SearchPanel::queryEdited);
    connect(field_, &QLineEdit::cursorPositionChanged, this, [this] { if (field_->hasFocus()) emit queryEdited(); });
    connect(field_, &QLineEdit::returnPressed, this, [this] {
        if (hintList_->isVisible() && hintList_->currentIndex().isValid()) emit hintChosen(hintList_->currentIndex().row());
        else emit submitted();
    });
    connect(hintList_, &QListView::clicked, this, [this](const QModelIndex& index) { emit hintChosen(index.row()); });
    connect(list(), &QListView::clicked, this, [this](const QModelIndex& index) { emit resultActivated(index.row()); });

    showHints({});
}

void SearchPanel::retranslate() {
    setClosable(true, text("tooltip.closeSearch"));
}

void SearchPanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    PagedListPanel::changeEvent(event);
}

bool SearchPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == field_ && event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);

        if (key->key() == Qt::Key_Escape) {
            emit closeRequested();
            return true;
        }

        if (hintList_->isVisible() && hints_->rowCount() > 0 && (key->key() == Qt::Key_Down || key->key() == Qt::Key_Up)) {
            const int step = key->key() == Qt::Key_Down ? 1 : -1;
            const int row = std::clamp(hintList_->currentIndex().row() + step, -1, hints_->rowCount() - 1);
            hintList_->setCurrentIndex(hints_->index(row));
            return true;
        }
    }
    return PagedListPanel::eventFilter(watched, event);
}

void SearchPanel::showHints(const QVector<Hint>& hints) {
    stopSpinner();

    hints_->set(hints);
    hintList_->setCurrentIndex(QModelIndex());

    summary_->setText(hints.isEmpty() ? QString() : text("label.searchHintsTitle"));
    summary_->setVisible(!summary_->text().isEmpty());
    hideRows();
    hintList_->show();
}

void SearchPanel::setSearching() {
    // Only if it takes long enough to notice; most answers come before.
    spinner_->start(QString(), 200, true);
}

void SearchPanel::stopSpinner() {
    spinner_->stop();
    setMore(more_);
}

void SearchPanel::setResults(const QVector<Result>& results, qint64 total, bool more, bool append,
                             const QVector<search::Term>& terms) {
    stopSpinner();
    terms_ = terms;

    QVector<Result> page;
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

        page.append(r);
    }
    if (append) results_->append(page);
    else results_->set(page);

    total_ = total;
    more_ = more;
    setMore(more);

    if (results_->rowCount() == 0) {
        setMessage(text("label.searchNoResults"));
        return;
    }

    summary_->setWordWrap(false);
    summary_->setText(total_ == 1 ? text("label.searchResultOne")
                                  : text("label.searchResultsMany").arg(QLocale().toString(total_)));
    summary_->setVisible(true);
    hintList_->hide();
    showRows();
    if (!append) list()->scrollToTop();
}

void SearchPanel::setNote(const QString& note) {
    // Under the count, what was found stays: a later page did not come (17g-6b).
    more_ = false;
    stopSpinner();
    if (results_->rowCount() == 0) {
        setMessage(note);
        return;
    }
    const QString count = total_ == 1 ? text("label.searchResultOne") : text("label.searchResultsMany").arg(QLocale().toString(total_));
    summary_->setWordWrap(true);
    summary_->setText(count + QStringLiteral(" · ") + note);
    summary_->setVisible(true);
}

void SearchPanel::setMessage(const QString& text) {
    more_ = false;
    stopSpinner();
    results_->set({});

    summary_->clear();
    summary_->hide();
    hintList_->hide();
    showEmpty(text);
}
