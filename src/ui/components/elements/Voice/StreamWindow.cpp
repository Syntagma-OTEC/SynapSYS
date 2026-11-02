#include "StreamWindow.h"

#include "StreamGrid.h"
#include "StreamPaint.h"

#include <QCloseEvent>
#include <QKeyEvent>
#include <QScreen>
#include <QVBoxLayout>
#include <QWindow>

StreamWindow::StreamWindow(Mode mode, quint64 userId, synapsys::voice::VideoFrames* frames, QWidget* owner)
    : QWidget(owner, Qt::Window), mode_(mode), userId_(userId), owner_(owner) {
    setObjectName(QStringLiteral("streamWindow"));
    setAttribute(Qt::WA_DeleteOnClose);
    setMinimumSize(320, 180);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    grid_ = new StreamGrid(this);
    grid_->setFrames(frames);
    grid_->setLayout(StreamPanel::Layout::Focus, userId);
    column->addWidget(grid_);

    // Leaving full screen by a double-click, as entering it.
    if (mode_ == Mode::FullScreen) connect(grid_, &StreamGrid::tileDoubleClicked, this, &QWidget::close);
}

void StreamWindow::setStream(const StreamView& view, const QString& channel) {
    grid_->setTiles({ view });
    setWindowTitle(streampaint::t("label.streamWindowTitle").arg(view.name, channel));
}

void StreamWindow::present() {
    if (mode_ == Mode::FullScreen) {
        // On the screen the app is on.
        if (owner_ && owner_->screen()) setGeometry(owner_->screen()->geometry());
        showFullScreen();
    } else {
        resize(960, 540);
        if (owner_) move(owner_->geometry().center() - rect().center());
        show();
    }
    raise();
    activateWindow();
}

void StreamWindow::closeEvent(QCloseEvent* event) {
    emit closed(userId_);
    QWidget::closeEvent(event);
}

void StreamWindow::keyPressEvent(QKeyEvent* event) {
    if (mode_ == Mode::FullScreen && (event->key() == Qt::Key_Escape || event->key() == Qt::Key_F11)) {
        close();
        return;
    }
    QWidget::keyPressEvent(event);
}
