#include "Overlay.h"

#include <QAction>
#include <QApplication>
#include <QColorDialog>
#include <QDialog>
#include <QFileDialog>
#include <QMessageBox>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QShortcut>
#include <QVBoxLayout>

using synapsys::ui::Overlay;
using synapsys::ui::OverlayOptions;
using synapsys::ui::Scope;

namespace {
    /** @brief Space kept between the card and the window's edges. */
    constexpr int kWindowMargin = 32;

    /** @brief Space between the card's edge and its content. */
    constexpr int kCardPadding = 8;

    /** @brief How dark the dimming is, out of 255. */
    constexpr int kDimAlpha = 150;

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
    cardLayout->addWidget(content);

    auto* layout = new QGridLayout(this);
    layout->setContentsMargins(kWindowMargin, kWindowMargin, kWindowMargin, kWindowMargin);
    if (options_.fill) layout->addWidget(card_, 0, 0);
    else layout->addWidget(card_, 0, 0, Qt::AlignCenter);

    content->installEventFilter(this);
    connect(content, &QObject::destroyed, this, &Overlay::finish);
    window->installEventFilter(this);

    setGeometry(window->rect());
    raise();
    show();
    content->show();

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
