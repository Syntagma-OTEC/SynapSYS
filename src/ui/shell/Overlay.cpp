#include "Overlay.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QColorDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QMessageBox>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>

using synapsys::ui::CardScroll;
using synapsys::ui::Overlay;
using synapsys::ui::OverlayOptions;
using synapsys::ui::Scope;

namespace {
    /** @brief Space kept between the card and the window's edges, and in a small window. */
    constexpr int kWindowMargin = 32;
    constexpr int kSmallWindowMargin = 8;

    /** @brief Under these the window counts as small, across and down. */
    constexpr int kSmallWidth = 720;
    constexpr int kSmallHeight = 520;

    /** @brief Space between the card's edge and its content, and the stylesheet's border round it. */
    constexpr int kCardPadding = 8;
    constexpr int kCardBorder = 1;

    /** @brief How far in the heading starts over content without a layout of its own. */
    constexpr int kTitleInset = 10;

    /** @brief Space above the heading, from the card's edge, and between it and the content. */
    constexpr int kTitleAbove = 12;
    constexpr int kTitleBelow = 6;

    /** @brief How dark the dimming is, out of 255. */
    constexpr int kDimAlpha = 150;

    /** @brief How many rounds of layout requests are settled when a card opens: content, scroll, card, overlay. */
    constexpr int kSettlePasses = 4;

    /**
     * @brief Whether a widget takes the focus from Tab.
     * @param w The widget.
     * @param within What it has to be shown in.
     * @return true if it is shown, enabled and tab-focusable.
     */
    bool tabbable(const QWidget* w, const QWidget* within) {
        return w->isVisibleTo(within) && w->isEnabled() && (w->focusPolicy() & Qt::TabFocus);
    }
}

namespace synapsys::ui {

    /**
     * @class CardScroll
     * @brief Holds a card's content: as large as it asks for while the window has room, given less while it
     *        can do with less, and scrolled only when it cannot.
     *
     * A scroll area otherwise asks for a size of its own choosing, and holds a content whose lines wrap to
     * the height they make: a dialog that could have given way, its own list shorter, would scroll as a
     * whole instead. So the content is placed here, not by the scroll area.
     */
    class CardScroll : public QScrollArea {
    public:
        explicit CardScroll(QWidget* parent) : QScrollArea(parent) {
            setObjectName(QStringLiteral("overlayScroll"));
            setFrameShape(QFrame::NoFrame);
            setWidgetResizable(false);
            setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            viewport()->setAutoFillBackground(false);

            // Tab goes round the content, never to what scrolls it.
            setFocusPolicy(Qt::NoFocus);
        }

        /** @return The content's own size, with room for a scroll bar when even its least is too tall. */
        QSize sizeHint() const override {
            const QWidget* content = widget();
            if (!content) return QScrollArea::sizeHint();

            const int wide = std::max(content->sizeHint().width(), content->minimumWidth());
            QSize wanted(wide, wantedHeight(wide));
            if (leastHeight(wide) > maximumHeight()) wanted.rwidth() += barWidth();
            return wanted;
        }

        QSize minimumSizeHint() const override { return QSize(0, 0); }

        /** @return Whether the content's height follows its width, as a dialog with wrapped lines does. */
        bool hasHeightForWidth() const override { return widget() && widget()->hasHeightForWidth(); }

        /** @return The content's height at @p width, no more than the card allows. */
        int heightForWidth(int width) const override {
            if (!widget()) return QScrollArea::heightForWidth(width);
            return std::min(wantedHeight(width), maximumHeight());
        }

        /** @brief The content across the card and as tall as the card; taller, and scrolled, when it needs more. */
        void place();

    protected:
        void resizeEvent(QResizeEvent* event) override {
            QScrollArea::resizeEvent(event);
            place();
        }

        /** @brief The content laid out anew asks the card again, and is placed again. */
        bool eventFilter(QObject* watched, QEvent* event) override {
            if (watched == widget() && event->type() == QEvent::LayoutRequest) {
                updateGeometry();
                place();
            }
            return QScrollArea::eventFilter(watched, event);
        }

    private:
        int barWidth() const { return style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, this); }

        /** @return The least the content can be drawn in at @p width: what its layout needs, or what it was given. */
        int leastHeight(int width) const {
            const QWidget* content = widget();
            width = std::min(width, content->maximumWidth());  // a fixed-width pop-up wraps at its own width
            const QLayout* layout = content->layout();
            int least = content->minimumSizeHint().height();
            if (layout && layout->hasHeightForWidth()) least = layout->totalMinimumHeightForWidth(width);
            return std::max(least, content->minimumHeight());
        }

        /** @return The height the content asks for at @p width, never under its least. */
        int wantedHeight(int width) const {
            const QWidget* content = widget();
            width = std::min(width, content->maximumWidth());
            const int natural = content->hasHeightForWidth() ? content->heightForWidth(width) : content->sizeHint().height();
            return std::max(natural, leastHeight(width));
        }
    };

    /**
     * @class OverlayGuard
     * @brief While any overlay is open: keeps the focus in the front one, and
     *        shortcuts from behind it from firing.
     *
     * One for the application, so a stack of overlays has one judge, who
     * only ever asks the front one.
     */
    class OverlayGuard : public QObject {
    public:
        static OverlayGuard& instance() {
            static auto* guard = new OverlayGuard(qApp);
            return *guard;
        }

        void add() {
            if (count_++ > 0) return;
            qApp->installEventFilter(this);
            focusConnection_ = connect(qApp, &QApplication::focusChanged, this, &OverlayGuard::onFocusChanged);
        }

        void remove() {
            if (count_ == 0 || --count_ > 0) return;
            qApp->removeEventFilter(this);
            disconnect(focusConnection_);
        }

    protected:
        bool eventFilter(QObject* watched, QEvent* event) override {
            if (event->type() != QEvent::Shortcut) return false;
            Overlay* top = Overlay::topmost(QApplication::activeWindow());
            return top && !belongsTo(watched, top);
        }

    private:
        explicit OverlayGuard(QObject* parent) : QObject(parent) {}

        /** @brief Whatever a shortcut was delivered to: its widget, or the widget it acts in. */
        static bool belongsTo(QObject* target, const Overlay* top) {
            if (auto* w = qobject_cast<QWidget*>(target)) return top->holds(w);
            if (auto* s = qobject_cast<QShortcut*>(target)) return top->holds(qobject_cast<QWidget*>(s->parent()));
            if (auto* a = qobject_cast<QAction*>(target)) {
                for (QObject* o : a->associatedObjects())
                    if (top->holds(qobject_cast<QWidget*>(o))) return true;
            }
            return false;
        }

        /** @brief Something behind the front overlay took the focus; it goes back in. */
        void onFocusChanged(QWidget*, QWidget* now) {
            if (!now) return;
            QPointer<Overlay> top = Overlay::topmost(now->window());
            if (!top || top->holds(now)) return;

            // Not from inside the focus change itself.
            QMetaObject::invokeMethod(this, [top] {
                if (top && !top->finishing_ && !top->holds(QApplication::focusWidget())) top->focusFirst();
            }, Qt::QueuedConnection);
        }

        int count_ = 0;
        QMetaObject::Connection focusConnection_;
    };

}

using synapsys::ui::OverlayGuard;

Overlay* Overlay::open(QWidget* content, QWidget* over, const OverlayOptions& options) {
    Q_ASSERT(content && over);
    return new Overlay(over->window(), content, options);
}

Overlay* Overlay::topmost(QWidget* window) {
    if (!window) return nullptr;

    const QObjectList& children = window->children();
    // Children are kept in stacking order, the one raised last at the end.
    for (auto it = children.crbegin(); it != children.crend(); ++it) {
        auto* overlay = qobject_cast<Overlay*>(*it);
        if (overlay && !overlay->finishing_ && !overlay->isHidden()) return overlay;
    }
    return nullptr;
}

void Overlay::closeAll(QWidget* window, Scope scope) {
    if (!window) return;
    for (Overlay* overlay : window->findChildren<Overlay*>(Qt::FindDirectChildrenOnly))
        if (overlay->scope() == scope) overlay->finish();
}

void CardScroll::place() {
    QWidget* content = widget();
    if (!content) return;

    const bool scrolls = height() < leastHeight(width());
    const Qt::ScrollBarPolicy bar = scrolls ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff;
    if (verticalScrollBarPolicy() != bar) setVerticalScrollBarPolicy(bar);

    const int wide = viewport()->width();
    content->resize(wide, scrolls ? wantedHeight(wide) : viewport()->height());
}

Overlay::Overlay(QWidget* window, QWidget* content, const OverlayOptions& options)
    : QWidget(window), window_(window), content_(content), focusBefore_(QApplication::focusWidget()), options_(options) {
    setObjectName("overlay");
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::ClickFocus);

    card_ = new QFrame(this);
    card_->setObjectName("overlayCard");
    auto* cardLayout = new QVBoxLayout(card_);
    // Inside the rounded corners, which square content would paint over.
    cardLayout->setContentsMargins(kCardPadding, kCardPadding, kCardPadding, kCardPadding);
    cardLayout->setSpacing(0);

    title_ = new QLabel(card_);
    title_->setObjectName("overlayTitle");
    title_->setWordWrap(true);

    // Titles and message boxes can carry names and text from a server or a
    // peer; as markup they could show links and formatting nobody wrote here.
    title_->setTextFormat(Qt::PlainText);
    title_->setText(content->windowTitle());
    title_->setVisible(options_.heading && !title_->text().isEmpty());
    cardLayout->addWidget(title_);

    // A platform's own dialog would open in a window of its own, whatever its parent.
    if (auto* box = qobject_cast<QMessageBox*>(content)) {
        box->setOption(QMessageBox::Option::DontUseNativeDialog);
        box->setTextFormat(Qt::PlainText);
    }
    if (auto* colour = qobject_cast<QColorDialog*>(content)) colour->setOption(QColorDialog::DontUseNativeDialog);
    if (auto* files = qobject_cast<QFileDialog*>(content)) files->setOption(QFileDialog::DontUseNativeDialog);

    // Asked before the move: a dialog's chosen control is forgotten with its window.
    initialFocus_ = content->focusWidget();
    // A dialog stops being a window here; everything QDialog does besides stays.
    content->setParent(card_, Qt::Widget);

    // Words alone on a dialog's standard buttons, as on every other button here:
    // the platform's theme can hand them icons whatever the style says.
    for (QDialogButtonBox* box : content->findChildren<QDialogButtonBox*>())
        for (QAbstractButton* button : box->buttons()) button->setIcon(QIcon());

    // The heading starts where the content does: at its layout's own left margin.
    const int inset = content->layout() ? content->layout()->contentsMargins().left() : kTitleInset;
    title_->setContentsMargins(inset, kTitleAbove, inset, kTitleBelow);
    title_->setIndent(0);
    title_->setMargin(0);

    // In a scroll area, which shows nothing of its own until the content is larger than the window allows.
    contentMinimum_ = content->minimumSize();
    const bool filled = content->autoFillBackground();
    scroll_ = new CardScroll(card_);
    scroll_->setWidget(content);
    content->setAutoFillBackground(filled);
    cardLayout->addWidget(scroll_);

    auto* layout = new QGridLayout(this);
    layout->setContentsMargins(kWindowMargin, kWindowMargin, kWindowMargin, kWindowMargin);
    if (options_.fill) layout->addWidget(card_, 0, 0);
    else layout->addWidget(card_, 0, 0, Qt::AlignCenter);
    fitToWindow();

    content->installEventFilter(this);
    connect(content, &QObject::destroyed, this, &Overlay::finish);
    window->installEventFilter(this);

    setGeometry(window->rect());
    raise();
    show();
    content->show();


    // Settled before the first paint. A content that sizes itself once shown, as a message box does, tells
    // nobody (it drops its own layout request), and each layout up to the card asks the next only on a
    // later turn of the event loop: it would be drawn first at the size it asked for before, then jump.
    fitToWindow();
    for (int pass = 0; pass < kSettlePasses; ++pass) QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);

    OverlayGuard::instance().add();
    focusFirst();
}

Overlay::~Overlay() {
    // Deleted with its window, never closed: it still has to leave the guard,
    // and the content's destroyed() must not call back into it half-gone.
    if (!finishing_) {
        finishing_ = true;
        OverlayGuard::instance().remove();
    }

    if (content_) disconnect(content_, nullptr, this, nullptr);
}

void Overlay::dismiss() {
    if (finishing_ || !content_) return;
    if (auto* dialog = qobject_cast<QDialog*>(content_.data())) dialog->reject();
    else content_->close();
}

void Overlay::finish() {
    if (finishing_) return;

    finishing_ = true;
    OverlayGuard::instance().remove();
    if (window_) window_->removeEventFilter(this);
    hide();

    if (focusBefore_ && focusBefore_->isVisible()) focusBefore_->setFocus(Qt::OtherFocusReason);
    else if (Overlay* below = topmost(window_)) below->focusFirst();

    emit closed();

    // Later, not now: a dialog hides before it emits finished(), and its
    // result has to reach whoever is waiting for it.
    deleteLater();
}

bool Overlay::eventFilter(QObject* watched, QEvent* event) {
    if (watched == window_ && event->type() == QEvent::Resize) {
        // The content's least width for the new size first, so the card lays it out within it.
        fitToWindow();
        setGeometry(window_->rect());
    } else if (watched == content_ && event->type() == QEvent::WindowTitleChange) {
        title_->setText(content_->windowTitle());
        title_->setVisible(options_.heading && !title_->text().isEmpty());
    } else if (watched == content_ && event->type() == QEvent::Hide && !finishing_) {
        // Hidden by itself, closed or done; not merely minimised with the window.
        if (content_->isHidden()) finish();
    }
    return QWidget::eventFilter(watched, event);
}

void Overlay::fitToWindow() {
    if (!window_ || !content_) return;

    // Closer to the edges in a small window.
    const QSize window = window_->size();
    const int across = window.width() < kSmallWidth ? kSmallWindowMargin : kWindowMargin;
    const int down = window.height() < kSmallHeight ? kSmallWindowMargin : kWindowMargin;
    layout()->setContentsMargins(across, down, across, down);

    // The card no larger than that leaves, the content's own least size no larger than the card's inside.
    const QSize card(std::max(0, window.width() - 2 * across), std::max(0, window.height() - 2 * down));
    card_->setMaximumSize(card);

    // Inside the card's border and padding, and beside the scroll bar that a content too tall for it brings.
    const int heading = title_->isVisible() ? title_->sizeHint().height() : 0;
    const int edges = 2 * (kCardPadding + kCardBorder);
    const QSize inside(std::max(0, card.width() - edges), std::max(0, card.height() - edges - heading));
    scroll_->setMaximumHeight(inside.height());

    // Only its width is bounded, to beside the scroll bar: a content taller than the card scrolls.
    const int bar = scroll_->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, scroll_);
    // A message box fixes its own size once shown: a least size set since, by the content, is its own.
    if (content_->minimumSize() != heldMinimum_) contentMinimum_ = content_->minimumSize();
    const int wide = std::min(contentMinimum_.width(), std::max(0, inside.width() - bar));
    heldMinimum_ = QSize(wide, contentMinimum_.height());
    content_->setMinimumSize(heldMinimum_);
    scroll_->updateGeometry();
    scroll_->place();
}

void Overlay::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(0, 0, 0, kDimAlpha));
}

void Overlay::mousePressEvent(QMouseEvent* event) {
    event->accept();
    if (options_.dismissible && !card_->geometry().contains(event->position().toPoint())) dismiss();
}

void Overlay::keyPressEvent(QKeyEvent* event) {
    event->accept();
    if (options_.dismissible && event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) dismiss();
}

bool Overlay::focusNextPrevChild(bool next) {
    QWidget* start = QApplication::focusWidget();
    if (!holds(start)) start = card_;
    QWidget* w = start;

    for (int guard = 0; guard < 10000; ++guard) {
        w = next ? w->nextInFocusChain() : w->previousInFocusChain();
        if (!w || w == start) break;
        if (card_->isAncestorOf(w) && tabbable(w, card_)) {
            w->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);

            // Scrolled to, in a content taller than the card.
            if (scroll_->isAncestorOf(w)) scroll_->ensureWidgetVisible(w);
            return true;
        }
    }

    // Nothing else in the card to go to: it stays where it is.
    return true;
}

void Overlay::focusFirst() {
    QWidget* focus = QApplication::focusWidget();
    if (focus && card_->isAncestorOf(focus)) return;

    if (initialFocus_ && card_->isAncestorOf(initialFocus_) && tabbable(initialFocus_, card_)) {
        initialFocus_->setFocus(Qt::OtherFocusReason);
        return;
    }

    QWidget* w = card_;
    for (int guard = 0; guard < 10000; ++guard) {
        w = w->nextInFocusChain();
        if (!w || w == card_) break;
        if (card_->isAncestorOf(w) && tabbable(w, card_)) {
            w->setFocus(Qt::TabFocusReason);
            return;
        }
    }

    setFocus(Qt::OtherFocusReason);
}

bool Overlay::holds(const QWidget* widget) const {
    return widget && (widget == this || isAncestorOf(widget));
}
