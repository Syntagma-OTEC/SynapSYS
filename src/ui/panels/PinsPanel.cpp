#include "PinsPanel.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"

#include "src/theme/ThemeColors.h"
#include "src/prefs/DateTimeFormat.h"

#include <QCoreApplication>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QTimer>
#include <QVBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QTextLayout>

#include <algorithm>

namespace {
    constexpr int kRowHeight = 72;
    constexpr int kCross = 18;

    /** @return Where a row's cross is drawn. */
    QRect crossRect(const QRect& row) {
        return QRect(row.right() - kCross - 10, row.top() + 10, kCross, kCross);
    }
}

/**
 * @class PinRowDelegate
 * @brief Author and time on top, the excerpt under them, a cross while pointed at.
 */
class PinRowDelegate : public QStyledItemDelegate {
public:
    explicit PinRowDelegate(PinsPanel* panel) : QStyledItemDelegate(panel), panel_(panel) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
        return QSize(option.rect.width(), synapsys::theme::DisplayPrefs::textPx(kRowHeight));
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const auto* rows = static_cast<const synapsys::ui::RowsModel<PinsPanel::Entry>*>(index.model());
        if (index.row() < 0 || index.row() >= rows->rowCount()) return;

        const PinsPanel::Entry& e = rows->at(index.row());
        const auto& colors = synapsys::theme::ThemeColors::instance();
        const bool hovered = option.state & QStyle::State_MouseOver;

        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        if (hovered) {
            p->setPen(Qt::NoPen);
            p->setBrush(colors.surface(QStringLiteral("hover-surface")));
            p->drawRoundedRect(QRectF(option.rect).adjusted(4, 2, -4, -2), 6, 6);
        } else {
            p->setPen(colors.color(QStringLiteral("border-subtle")));
            p->drawLine(option.rect.left() + 14, option.rect.bottom(), option.rect.right() - 14, option.rect.bottom());
        }

        const QRect r = option.rect.adjusted(14, 8, -14 - (panel_->mayUnpin() ? kCross + 4 : 0), -8);

        QFont name = option.font;
        name.setBold(true);
        const QFontMetrics nfm(name);
        const QString author = nfm.elidedText(e.author, Qt::ElideRight, r.width() / 2);
        p->setFont(name);
        p->setPen(colors.color(QStringLiteral("text-bright")));
        p->drawText(QRect(r.left(), r.top(), r.width(), nfm.height()), Qt::AlignLeft | Qt::AlignVCenter, author);

        QFont small = option.font;
        small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
        p->setFont(small);
        p->setPen(colors.color(QStringLiteral("text-faint")));
        const int timeX = r.left() + nfm.horizontalAdvance(author) + 8;
        p->drawText(QRect(timeX, r.top(), std::max(0, r.right() - timeX), nfm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                    DateTimeFormat::instance().messageTimestamp(e.sent.toLocalTime()));

        // Two lines of the text at most.
        p->setFont(option.font);
        p->setPen(colors.color(QStringLiteral("text-primary")));
        const QFontMetrics fm(option.font);
        const QRect body(r.left(), r.top() + nfm.height() + 2, r.width(), r.bottom() - r.top() - nfm.height() - 2);

        QString text = e.excerpt;
        text.replace(QLatin1Char('\n'), QLatin1Char(' '));
        QTextLayout layout(text, option.font);
        layout.beginLayout();
        int y = body.top();
        QStringList lines;
        for (int n = 0; n < 2; ++n) {
            QTextLine line = layout.createLine();
            if (!line.isValid()) break;
            line.setLineWidth(body.width());
            lines << text.mid(line.textStart(), line.textLength());
        }
        layout.endLayout();

        if (!lines.isEmpty() && lines.join(QString()).size() < text.size())
            lines.last() = fm.elidedText(lines.last() + QStringLiteral(" …"), Qt::ElideRight, body.width());

        for (const QString& line : lines) {
            p->drawText(QRect(body.left(), y, body.width(), fm.height()), Qt::AlignLeft | Qt::AlignVCenter, line.trimmed());
            y += fm.height();
        }

        if (hovered && panel_->mayUnpin()) {
            const QRect x = crossRect(option.rect);
            p->setPen(QPen(colors.color(QStringLiteral("text-muted")), 1.6));
            p->drawLine(x.topLeft() + QPoint(5, 5), x.bottomRight() - QPoint(5, 5));
            p->drawLine(QPoint(x.right() - 5, x.top() + 5), QPoint(x.left() + 5, x.bottom() - 5));
        }

        p->restore();
    }

    bool editorEvent(QEvent* event, QAbstractItemModel*, const QStyleOptionViewItem& option, const QModelIndex& index) override {
        if (event->type() != QEvent::MouseButtonRelease) return false;

        const auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() != Qt::LeftButton || index.row() >= panel_->pins().size()) return false;

        const QString id = panel_->pins().at(index.row()).messageId;
        if (panel_->mayUnpin() && crossRect(option.rect).contains(me->position().toPoint())) {
            emit panel_->unpinRequested(id);
            return true;
        }

        emit panel_->jumpRequested(id);
        return true;
    }

private:
    PinsPanel* panel_;
};

PinsPanel::PinsPanel(QWidget* parent)
    : PagedListPanel(QStringLiteral("pinsPanel"), QCoreApplication::translate("PinsPanel", "label.pinnedMessages"),
                     QCoreApplication::translate("PinsPanel", "tooltip.closePins"), parent) {
    count_ = new QLabel(this);
    count_->setObjectName(QStringLiteral("pinsPanelCount"));
    count_->setFont(synapsys::theme::textFont(synapsys::theme::Text::Meta, count_->font()));
    addHeaderWidget(count_);
    auto restyle = [this] {
        count_->setStyleSheet(QStringLiteral("color: %1;").arg(synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-faint")).name()));
    };
    restyle();
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, restyle);

    // Words among the pins, looked for once the typing pauses.
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("pinsPanelSearch"));
    search_->setPlaceholderText(QCoreApplication::translate("PinsPanel", "placeholder.searchPins"));
    search_->setClearButtonEnabled(true);
    search_->setMaxLength(200);
    column()->insertWidget(0, search_);

    searchPause_ = new QTimer(this);
    searchPause_->setSingleShot(true);
    searchPause_->setInterval(350);
    connect(search_, &QLineEdit::textEdited, searchPause_, qOverload<>(&QTimer::start));
    connect(search_, &QLineEdit::returnPressed, this, [this] { searchPause_->stop(); emit searchChanged(searchText()); });
    connect(searchPause_, &QTimer::timeout, this, [this] { emit searchChanged(searchText()); });

    model_ = new synapsys::ui::RowsModel<Entry>(this);
    list()->setUniformItemSizes(true);
    list()->setModel(model_);
    list()->setItemDelegate(new PinRowDelegate(this));
    setRowStep(synapsys::theme::DisplayPrefs::textPx(kRowHeight));

    setLoading();
}

QString PinsPanel::searchText() const {
    return search_->text().trimmed();
}

void PinsPanel::clearSearch() {
    searchPause_->stop();
    search_->clear();
}

void PinsPanel::setSearchShown(bool shown) {
    if (!shown) clearSearch();
    search_->setVisible(shown);
}

void PinsPanel::setLoading() {
    model_->set({});
    setMore(false);
    total_ = -1;
    count_->clear();
    showEmpty(QCoreApplication::translate("PinsPanel", "label.pinsLoading"));
}

void PinsPanel::setPins(const QVector<Entry>& pins, int total, bool more, bool mayUnpin) {
    total_ = total;
    mayUnpin_ = mayUnpin;
    setMore(more);
    model_->set(pins);
    refresh();
}

void PinsPanel::appendPins(const QVector<Entry>& pins, bool more) {
    setMore(more);
    model_->append(pins);
    refresh();
}

void PinsPanel::refresh() {
    const bool searching = !searchText().isEmpty();
    const int count = total_ >= 0 ? total_ : int(pins().size());
    count_->setText(QCoreApplication::translate("PinsPanel", searching ? "label.pinsFound" : "label.pinsTotal").arg(count));

    if (!pins().isEmpty()) showRows();
    else if (searching) showEmpty(QCoreApplication::translate("PinsPanel", "label.pinsNoMatchTitle"),
                                  QCoreApplication::translate("PinsPanel", "label.pinsNoMatchHint"));
    else showEmpty(QCoreApplication::translate("PinsPanel", "label.noPinsTitle"), QCoreApplication::translate("PinsPanel", "label.noPinsHint"));
}
