#include "PinsPanel.h"
#include "src/theme/DisplayPrefs.h"

#include "src/ui/PopupArea.h"
#include "src/theme/ThemeColors.h"
#include "src/utils/DateTimeFormat.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QScrollBar>
#include <QTimer>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QStyledItemDelegate>
#include <QTextLayout>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    constexpr int kWidth = 420;
    constexpr int kRowHeight = 64;
    constexpr int kRadius = 10;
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
        const int i = index.row();
        if (i < 0 || i >= panel_->pins_.size()) return;

        const PinsPanel::Entry& e = panel_->pins_.at(i);
        const auto& colors = synapsys::theme::ThemeColors::instance();
        const bool hovered = option.state & QStyle::State_MouseOver;

        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        if (hovered) {
            p->setPen(Qt::NoPen);
            p->setBrush(colors.surface(QStringLiteral("hover-surface")));
            p->drawRoundedRect(QRectF(option.rect).adjusted(4, 2, -4, -2), 6, 6);
        }

        const QRect r = option.rect.adjusted(14, 8, -14 - (panel_->mayUnpin_ ? kCross + 4 : 0), -8);

        QFont name = option.font;
        name.setBold(true);
        const QFontMetrics nfm(name);
        const QString author = nfm.elidedText(e.author, Qt::ElideRight, r.width() / 2);
        p->setFont(name);
        p->setPen(colors.color(QStringLiteral("text-bright")));
        p->drawText(QRect(r.left(), r.top(), r.width(), nfm.height()), Qt::AlignLeft | Qt::AlignVCenter, author);

        QFont small = option.font;
        small.setPointSizeF(std::max(7.0, option.font.pointSizeF() - 1.5));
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

        if (hovered && panel_->mayUnpin_) {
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
        if (me->button() != Qt::LeftButton || index.row() >= panel_->pins_.size()) return false;

        const QString id = panel_->pins_.at(index.row()).messageId;
        if (panel_->mayUnpin_ && crossRect(option.rect).contains(me->position().toPoint())) {
            emit panel_->unpinRequested(id);
            return true;
        }

        emit panel_->jumpRequested(id);
        panel_->hide();
        return true;
    }

private:
    PinsPanel* panel_;
};

PinsPanel::PinsPanel(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("pinsPanel"));
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setFixedWidth(kWidth);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(6, 12, 6, 8);
    column->setSpacing(6);

    auto* head = new QHBoxLayout;
    head->setContentsMargins(10, 0, 10, 0);

    title_ = new QLabel(QCoreApplication::translate("PinsPanel", "label.pinnedMessages"), this);
    QFont bold = title_->font();
    bold.setBold(true);
    title_->setFont(bold);

    count_ = new QLabel(this);
    count_->setObjectName(QStringLiteral("pinsPanelCount"));
    QFont small = count_->font();
    small.setPointSizeF(std::max(7.0, small.pointSizeF() - 1.5));
    count_->setFont(small);

    head->addWidget(title_);
    head->addStretch(1);
    head->addWidget(count_, 0, Qt::AlignVCenter);
    column->addLayout(head);

    // Words among the pins, looked for once the typing pauses.
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("pinsPanelSearch"));
    search_->setPlaceholderText(QCoreApplication::translate("PinsPanel", "placeholder.searchPins"));
    search_->setClearButtonEnabled(true);
    search_->setMaxLength(200);

    auto* searchRow = new QHBoxLayout;
    searchRow->setContentsMargins(8, 0, 8, 0);
    searchRow->addWidget(search_);
    column->addLayout(searchRow);

    searchPause_ = new QTimer(this);
    searchPause_->setSingleShot(true);
    searchPause_->setInterval(350);

    connect(search_, &QLineEdit::textEdited, searchPause_, qOverload<>(&QTimer::start));
    connect(search_, &QLineEdit::returnPressed, this, [this] { searchPause_->stop(); emit searchChanged(searchText()); });
    connect(searchPause_, &QTimer::timeout, this, [this] { emit searchChanged(searchText()); });

    // Read from the left like everything else on the card: what is (not)
    // here, and under it, muted, how to change that.
    empty_ = new QWidget(this);
    empty_->setObjectName(QStringLiteral("pinsPanelEmpty"));
    auto* emptyColumn = new QVBoxLayout(empty_);
    emptyColumn->setContentsMargins(10, 10, 10, 12);
    emptyColumn->setSpacing(3);
    emptyTitle_ = new QLabel(empty_);
    emptyTitle_->setWordWrap(true);
    emptyHint_ = new QLabel(empty_);
    emptyHint_->setWordWrap(true);
    for (QLabel* l : { emptyTitle_, emptyHint_ }) l->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    emptyColumn->addWidget(emptyTitle_);
    emptyColumn->addWidget(emptyHint_);
    column->addWidget(empty_);

    auto restyle = [this] {
        const auto& colors = synapsys::theme::ThemeColors::instance();
        count_->setStyleSheet(QStringLiteral("color: %1;").arg(colors.color(QStringLiteral("text-faint")).name()));
        emptyTitle_->setStyleSheet(QStringLiteral("color: %1;").arg(colors.color(QStringLiteral("text-primary")).name()));
        emptyHint_->setStyleSheet(QStringLiteral("color: %1;").arg(colors.color(QStringLiteral("text-muted")).name()));
    };
    restyle();
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed, this, restyle);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("pinsPanelList"));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMouseTracking(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setUniformItemSizes(true);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    // Rows fit the card's width; nothing to scroll across to.
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setItemDelegate(new PinRowDelegate(this));

    // On the card, not in boxes of their own: the theme frames lists and some labels.
    setStyleSheet(QStringLiteral("#pinsPanel QLabel, #pinsPanelEmpty { background: transparent; border: none; }"
                                 "#pinsPanelList { background: transparent; border: none; }"));
    column->addWidget(list_, 1);

    // The next page once the end is near, one at a time.
    connect(list_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (!more_ || loadingMore_ || value < list_->verticalScrollBar()->maximum() - synapsys::theme::DisplayPrefs::textPx(kRowHeight)) return;
        loadingMore_ = true;
        emit moreWanted();
    });

    setLoading();
}

QString PinsPanel::searchText() const {
    return search_->text().trimmed();
}

void PinsPanel::clearSearch() {
    searchPause_->stop();
    search_->clear();
}

void PinsPanel::setLoading() {
    pins_.clear();
    more_ = false;
    loadingMore_ = false;
    total_ = -1;

    list_->clear();
    list_->hide();
    count_->clear();

    emptyTitle_->setText(QCoreApplication::translate("PinsPanel", "label.pinsLoading"));
    emptyHint_->hide();
    empty_->show();
    adjustSize();
}

void PinsPanel::setPins(const QVector<Entry>& pins, int total, bool more, bool mayUnpin) {
    pins_ = pins;
    total_ = total;
    mayUnpin_ = mayUnpin;
    more_ = more;
    loadingMore_ = false;

    list_->clear();
    for (int i = 0; i < pins_.size(); ++i) list_->addItem(QString());
    refresh();
}

void PinsPanel::appendPins(const QVector<Entry>& pins, bool more) {
    more_ = more;
    loadingMore_ = false;

    for (const Entry& e : pins) {
        pins_.append(e);
        list_->addItem(QString());
    }

    refresh();
}

void PinsPanel::refresh() {
    const bool searching = !searchText().isEmpty();
    const int count = total_ >= 0 ? total_ : int(pins_.size());
    count_->setText(QCoreApplication::translate("PinsPanel", searching ? "label.pinsFound" : "label.pinsTotal").arg(count));

    if (searching) {
        emptyTitle_->setText(QCoreApplication::translate("PinsPanel", "label.pinsNoMatchTitle"));
        emptyHint_->setText(QCoreApplication::translate("PinsPanel", "label.pinsNoMatchHint"));
    } else {
        emptyTitle_->setText(QCoreApplication::translate("PinsPanel", "label.noPinsTitle"));
        emptyHint_->setText(QCoreApplication::translate("PinsPanel", "label.noPinsHint"));
    }

    emptyHint_->show();
    empty_->setVisible(pins_.isEmpty());
    list_->setVisible(!pins_.isEmpty());

    // As tall as its rows, up to eight of them; the rest scroll.
    list_->setFixedHeight(std::min<int>(int(pins_.size()), 8) * synapsys::theme::DisplayPrefs::textPx(kRowHeight) + 2);
    adjustSize();
}

void PinsPanel::popUp(const QRect& anchor) {
    adjustSize();
    QPoint pos(anchor.right() - width(), anchor.bottom() + 6);

    {
        // Inside the window it opens over, and no larger than it.
        const QRect avail = synapsys::ui::popupArea(this, anchor.center());
        synapsys::ui::fitInto(this, avail);
        pos.setX(std::clamp(pos.x(), avail.left(), std::max(avail.left(), avail.right() - width())));
        pos.setY(std::clamp(pos.y(), avail.top(), std::max(avail.top(), avail.bottom() - height())));
    }

    move(pos);
    show();
    raise();
}

void PinsPanel::paintEvent(QPaintEvent* event) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const auto& colors = synapsys::theme::ThemeColors::instance();

    QPainterPath card;
    card.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), kRadius, kRadius);
    p.fillPath(card, colors.surface(QStringLiteral("bg-panel")));
    p.setPen(QPen(colors.color(QStringLiteral("border"))));
    p.drawPath(card);

    QFrame::paintEvent(event);
}
