#include "DialogFitter.h"

#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QFileDialog>
#include <QLayout>
#include <QPointer>
#include <QScreen>

#include <algorithm>

using synapsys::ui::DialogFitter;

namespace {
    /** @brief Space left around a dialog that has grown to the screen's size. */
    constexpr int kScreenMargin = 40;

    bool isFittable(QObject* object) {
        auto* dialog = qobject_cast<QDialog*>(object);
        // A native file dialog is not ours to lay out.
        return dialog && dialog->isWindow() && !qobject_cast<QFileDialog*>(dialog);
    }
}

void DialogFitter::install(QObject* app) {
    app->installEventFilter(new DialogFitter(app));
}

void DialogFitter::fit(QWidget* dialog, bool preferred) {
    QLayout* layout = dialog ? dialog->layout() : nullptr;
    if (!layout) return;

    layout->activate();

    const QSize needed = layout->totalMinimumSize();
    const QSize wanted = preferred ? layout->totalSizeHint().expandedTo(needed) : needed;

    QScreen* screen = dialog->screen() ? dialog->screen() : QGuiApplication::primaryScreen();
    const QRect available = screen ? screen->availableGeometry() : QRect();

    int width = std::max(dialog->width(), wanted.width());
    if (available.isValid()) width = std::min(width, available.width() - kScreenMargin);

    // Wrapped text: how tall it is depends on how wide it is, and neither the
    // minimum size nor the size hint says so for this width - the hint's
    // height belongs to the hint's own, narrower width. Asked at the width the
    // dialog will actually have.
    int height = layout->hasHeightForWidth() ? layout->totalHeightForWidth(width) : wanted.height();
    height = std::max(height, dialog->height());
    if (available.isValid()) height = std::min(height, available.height() - kScreenMargin);

    // Never smaller than it is: the clamp above only stops the growing.
    const QSize before = dialog->size();
    const QSize grown = QSize(width, height).expandedTo(before);
    if (grown == before) return;

    // A fixed size, like QMessageBox gives itself, has to be moved as a whole.
    if (dialog->minimumSize() == dialog->maximumSize()) dialog->setFixedSize(grown);
    else dialog->resize(grown);

    // Grown about its centre, so it stays where it was placed, and on screen.
    if (dialog->isVisible() && available.isValid()) {
        const QPoint frameOffset = dialog->geometry().topLeft() - dialog->pos();
        QRect area = dialog->geometry();
        area.translate(-(grown.width() - before.width()) / 2, -(grown.height() - before.height()) / 2);
        area.moveLeft(std::clamp(area.left(), available.left(), std::max(available.left(), available.right() - area.width())));
        area.moveTop(std::clamp(area.top(), available.top(), std::max(available.top(), available.bottom() - area.height())));
        dialog->move(area.topLeft() - frameOffset);
    }
}

bool DialogFitter::eventFilter(QObject* watched, QEvent* event) {
    const QEvent::Type type = event->type();
    if ((type == QEvent::Show || type == QEvent::LayoutRequest) && isFittable(watched)) {
        // Queued: a dialog finishes sizing itself in its own show handling,
        // QMessageBox included, and the layout only has its new sizes once
        // the request has been processed.
        QPointer<QWidget> dialog = static_cast<QWidget*>(watched);
        const bool preferred = type == QEvent::Show;
        QMetaObject::invokeMethod(this, [dialog, preferred] {
            if (dialog && dialog->isVisible()) fit(dialog, preferred);
        }, Qt::QueuedConnection);
    }

    return QObject::eventFilter(watched, event);
}
