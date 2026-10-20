#include "SchedulingView.h"
#include "src/theme/DisplayPrefs.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/utils/DateTimeFormat.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTimeZone>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>

namespace sc = synapsys::model::scheduling;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("SchedulingView", key); }

    QColor themed(const char* role, const QColor& fallback = QColor(Qt::gray)) {
        const QColor c = synapsys::theme::ThemeColors::instance().color(QLatin1String(role));
        return c.isValid() ? c : fallback;
    }

    QFont sized(const QFont& base, int px, QFont::Weight weight = QFont::Normal) {
        QFont f = base;
        f.setPixelSize(synapsys::theme::DisplayPrefs::textPx(px));
        f.setWeight(weight);
        return f;
    }

    /** @brief The board's measures: the column of times, the row of days, the gap between cells, a row at its least. */
    constexpr int kTimeColumn = 52;
    constexpr int kHeader = 22;
    constexpr int kGap = 3;
    constexpr int kMinRow = 18;

    /** @return A cell's colour for @p n free of @p of: faint for some, strong for all. */
    QColor heat(int n, int of) {
        QColor c = themed("accent");
        c.setAlphaF(0.18 + 0.77 * std::clamp(double(n) / std::max(1, of), 0.0, 1.0));
        return c;
    }
}

// --- The grid ----------------------------------------------------------------------

/**
 * @class AvailabilityGrid
 * @brief The days across, the half hours down: painted, and painted on.
 */
class AvailabilityGrid : public QWidget {
public:
    explicit AvailabilityGrid(SchedulingView* view) : QWidget(view), view_(view) {
        setObjectName(QStringLiteral("availabilityGrid"));
        setMouseTracking(true);
    }

    void refresh() {
        setMinimumHeight(kHeader + int(view_->times_.size()) * (kMinRow + kGap));
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const int columns = int(view_->days_.size());
        const int rows = int(view_->times_.size());
        if (columns == 0 || rows == 0) return;

        // The days' names across the top.
        const QLocale locale;
        p.setFont(sized(font(), 12, QFont::DemiBold));
        p.setPen(themed("text-muted"));
        for (int c = 0; c < columns; ++c) {
            const QDate day = view_->days_[c];
            const QString name = locale.dayName(day.dayOfWeek(), QLocale::ShortFormat) + QLatin1Char(' ') + QString::number(day.day());
            p.drawText(QRect(column(c).left(), 0, column(c).width(), kHeader), Qt::AlignCenter, name);
        }

        // The times down the side, on the hour; then the cells.
        const QFont small = sized(font(), 11);
        const QFont count = sized(font(), 11, QFont::DemiBold);
        const bool everyone = view_->mode_ == SchedulingView::Mode::Everyone;
        for (int r = 0; r < rows; ++r) {
            const QTime time = view_->times_[r];
            if (time.minute() == 0) {
                p.setFont(small);
                p.setPen(themed("text-muted"));
                p.drawText(QRect(0, row(r).top(), kTimeColumn - 6, row(r).height()), Qt::AlignLeft | Qt::AlignTop,
                           DateTimeFormat::instance().formatTime(time));
            }

            for (int c = 0; c < columns; ++c) {
                const int slot = view_->cells_.value(r * columns + c, -1);
                const QRectF cell = QRectF(QRect(column(c).left(), row(r).top(), column(c).width(), row(r).height())).adjusted(0.5, 0.5, -0.5, -0.5);
                QPainterPath shape;
                shape.addRoundedRect(cell, 4, 4);

                // No such half hour here: only the gap where it would be.
                if (slot < 0) continue;

                if (everyone) {
                    const int n = view_->counts_.value(slot);
                    if (n == 0) {
                        p.fillPath(shape, themed("bg-elevated"));
                        p.setPen(QPen(themed("border"), 1));
                        p.drawPath(shape);
                    } else {
                        p.fillPath(shape, heat(n, view_->answered_));
                        p.setFont(count);
                        p.setPen(n * 2 >= std::max(1, view_->answered_) ? QColor(Qt::white) : themed("text-primary"));
                        if (cell.height() >= 14) p.drawText(cell, Qt::AlignCenter, QString::number(n));
                    }

                    // The best stretch, outlined.
                    const sc::Best& best = view_->best_;
                    if (best.length > 0 && slot >= best.first && slot < best.first + best.length) {
                        p.setPen(QPen(themed("text-bright"), 1));
                        p.setBrush(Qt::NoBrush);
                        p.drawPath(shape);
                    }
                } else {
                    const bool free = sc::isSet(view_->mine_, slot);
                    QColor fill = free ? themed("accent") : themed("bg-elevated");
                    if (free) fill.setAlphaF(0.85);
                    p.fillPath(shape, fill);

                    if (!free) {
                        p.setPen(QPen(themed("border"), 1));
                        p.drawPath(shape);
                    }

                    if (slot == hovered_ && view_->editable_) {
                        p.setPen(QPen(themed("text-bright"), 1));
                        p.setBrush(Qt::NoBrush);
                        p.drawPath(shape);
                    }
                }
            }
        }
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton || view_->mode_ != SchedulingView::Mode::Mine || !view_->editable_) return;

        // Pressing on a free half hour clears; on any other, marks. Dragging does the same to each it passes.
        const int slot = slotAt(event->position().toPoint());
        if (slot < 0) return;

        painting_ = true;
        paintFree_ = !sc::isSet(view_->mine_, slot);
        changed_ = false;
        paintSlot(slot);
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        const QPoint pos = event->position().toPoint();
        const int slot = slotAt(pos);
        if (slot != hovered_) {
            hovered_ = slot;
            update();
        }

        if (painting_) {
            paintSlot(slot);
            return;
        }

        // Everyone: how many, and when.
        if (view_->mode_ == SchedulingView::Mode::Everyone && slot >= 0) {
            const QDateTime from = QDateTime::fromMSecsSinceEpoch(sc::slotStart(view_->runs_, slot));
            const QDateTime to = from.addMSecs(sc::kSlotMs);
            const QString when = QLocale().toString(from.date(), QStringLiteral("ddd d MMM")) + QStringLiteral(", ")
                               + DateTimeFormat::instance().formatTime(from.time()) + QStringLiteral("–")
                               + DateTimeFormat::instance().formatTime(to.time());
            QToolTip::showText(event->globalPosition().toPoint(),
                               when + QStringLiteral(" · ") + text("tooltip.availabilityFree").arg(view_->counts_.value(slot)), this);
        } else {
            QToolTip::hideText();
        }
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton || !painting_) return;
        painting_ = false;
        if (changed_) emit view_->mineChanged(view_->mine_);
    }

    void leaveEvent(QEvent*) override {
        hovered_ = -1;
        update();
    }

private:
    QRect column(int c) const {
        const int columns = std::max(1, int(view_->days_.size()));
        const int room = width() - kTimeColumn;
        const int left = kTimeColumn + c * room / columns;
        const int right = kTimeColumn + (c + 1) * room / columns;
        return QRect(left, 0, right - left - kGap, height());
    }

    QRect row(int r) const {
        const int rows = std::max(1, int(view_->times_.size()));
        const int room = height() - kHeader;
        const int top = kHeader + r * room / rows;
        const int bottom = kHeader + (r + 1) * room / rows;
        return QRect(0, top, width(), bottom - top - kGap);
    }

    /** @return The half hour at @p pos; -1 for none. */
    int slotAt(const QPoint& pos) const {
        const int columns = int(view_->days_.size());
        const int rows = int(view_->times_.size());
        if (columns == 0 || rows == 0 || pos.x() < kTimeColumn || pos.y() < kHeader) return -1;
        const int c = std::clamp((pos.x() - kTimeColumn) * columns / std::max(1, width() - kTimeColumn), 0, columns - 1);
        const int r = std::clamp((pos.y() - kHeader) * rows / std::max(1, height() - kHeader), 0, rows - 1);
        return view_->cells_.value(r * columns + c, -1);
    }

    void paintSlot(int slot) {
        if (slot < 0 || sc::isSet(view_->mine_, slot) == paintFree_) return;
        sc::setBit(view_->mine_, slot, paintFree_);
        changed_ = true;
        update();
    }

    SchedulingView* view_;
    int  hovered_ = -1;
    bool painting_ = false;
    bool paintFree_ = true;
    bool changed_ = false;
};

// --- The legend --------------------------------------------------------------------

/**
 * @class AvailabilityLegend
 * @brief Under the grid: what its colours say, or how to paint it; and whose time it is in.
 */
class AvailabilityLegend : public QWidget {
public:
    explicit AvailabilityLegend(SchedulingView* view) : QWidget(view), view_(view) {
        setObjectName(QStringLiteral("availabilityLegend"));
        setFixedHeight(28);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QFont small = sized(font(), 12);
        const QFontMetrics fm(small);
        p.setFont(small);
        p.setPen(themed("text-muted"));
        const int mid = height() / 2 + 2;
        int x = kTimeColumn;

        auto words = [&](const QString& s) {
            p.setPen(themed("text-muted"));
            p.drawText(QRect(x, 0, fm.horizontalAdvance(s) + 2, height()), Qt::AlignLeft | Qt::AlignVCenter, s);
            x += fm.horizontalAdvance(s) + 8;
        };
        auto swatch = [&](const QColor& fill, bool outlined) {
            QPainterPath shape;
            shape.addRoundedRect(QRectF(x, mid - 7, 18, 12), 3, 3);
            p.fillPath(shape, fill);
            if (outlined) {
                p.setPen(QPen(themed("border"), 1));
                p.drawPath(shape);
            }
            x += 18 + 6;
        };

        if (view_->mode_ == SchedulingView::Mode::Everyone) {
            words(text("label.availabilityFree"));
            swatch(themed("bg-elevated"), true);
            words(QStringLiteral("0"));
            swatch(heat(1, 3), false);
            words(text("label.availabilitySome"));
            swatch(heat(1, 1), false);
            words(text("label.availabilityAll").arg(view_->answered_));
        } else {
            words(view_->editable_ ? text("label.availabilityPaint") : text("label.availabilityReadOnly"));
        }

        // Whose time: this device's.
        const QString zone = text("label.availabilityZone").arg(QTimeZone::systemTimeZone().abbreviation(QDateTime::currentDateTime()));
        p.setPen(themed("text-muted"));
        p.drawText(QRect(0, 0, width() - 2, height()), Qt::AlignRight | Qt::AlignVCenter, zone);
    }

private:
    SchedulingView* view_;
};

// --- The view -----------------------------------------------------------------------

SchedulingView::SchedulingView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("schedulingView"));
    setAttribute(Qt::WA_StyledBackground, true);
    // A panel: with a wallpaper, it lets it through at the chosen opacity.
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(16, 14, 16, 8);

    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("schedulingPages"));
    outer->addWidget(pages_);

    // The grid, scrolled when its half hours do not fit; the legend under it.
    gridPage_ = new QWidget(this);
    gridPage_->setObjectName(QStringLiteral("schedulingPage"));
    auto* column = new QVBoxLayout(gridPage_);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(4);

    scroll_ = new QScrollArea(gridPage_);
    scroll_->setObjectName(QStringLiteral("schedulingScroll"));
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    grid_ = new AvailabilityGrid(this);
    scroll_->setWidget(grid_);
    column->addWidget(scroll_, 1);

    legend_ = new AvailabilityLegend(this);
    column->addWidget(legend_);
    pages_->addWidget(gridPage_);

    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("schedulingMessage"));
    message_->setAlignment(Qt::AlignCenter);
    message_->setWordWrap(true);
    message_->setTextFormat(Qt::PlainText);
    pages_->addWidget(message_);
    pages_->setCurrentWidget(message_);
}

void SchedulingView::setPoll(const QVector<sc::Run>& runs) {
    runs_ = runs;
    const int total = sc::slotCount(runs);

    // The days and the times of day the half hours fall on here.
    QVector<QDateTime> starts;
    starts.reserve(total);
    for (int i = 0; i < total; ++i) starts.append(QDateTime::fromMSecsSinceEpoch(sc::slotStart(runs, i)));

    days_.clear();
    times_.clear();
    for (const QDateTime& at : std::as_const(starts)) {
        if (!days_.contains(at.date())) days_.append(at.date());
        if (!times_.contains(at.time())) times_.append(at.time());
    }
    std::sort(days_.begin(), days_.end());
    std::sort(times_.begin(), times_.end());

    // Each cell's half hour, where there is one.
    cells_.fill(-1, days_.size() * times_.size());
    for (int i = 0; i < total; ++i) {
        const int c = int(days_.indexOf(starts[i].date()));
        const int r = int(times_.indexOf(starts[i].time()));
        cells_[r * int(days_.size()) + c] = i;
    }

    counts_ = QVector<int>(total, 0);
    answered_ = 0;
    mine_ = QByteArray(sc::bitmapBytes(total), '\0');
    best_ = sc::Best{};

    grid_->refresh();
    legend_->update();
}

void SchedulingView::setCounts(const QVector<int>& counts, int answered) {
    counts_ = counts;
    answered_ = answered;
    grid_->update();
    legend_->update();
}

void SchedulingView::setMine(const QByteArray& bitmap) {
    if (bitmap.size() != sc::bitmapBytes(sc::slotCount(runs_))) return;

    mine_ = bitmap;
    grid_->update();
}

void SchedulingView::setBest(const sc::Best& best) {
    best_ = best;
    grid_->update();
}

void SchedulingView::setMode(Mode mode) {
    mode_ = mode;
    grid_->setCursor(editable_ && mode_ == Mode::Mine ? Qt::PointingHandCursor : Qt::ArrowCursor);
    grid_->update();
    legend_->update();
}

void SchedulingView::setEditable(bool editable) {
    editable_ = editable;
    grid_->setCursor(editable_ && mode_ == Mode::Mine ? Qt::PointingHandCursor : Qt::ArrowCursor);
    grid_->update();
    legend_->update();
}

void SchedulingView::showMessage(const QString& words) {
    message_->setText(words);
    pages_->setCurrentWidget(words.isEmpty() ? gridPage_ : static_cast<QWidget*>(message_));
}
