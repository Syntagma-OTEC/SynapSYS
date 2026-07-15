#include "DynQTextEdit.h"

#include <QTextCursor>
#include <QApplication>
#include <QPainter>
#include <QSvgRenderer>
#include <QResizeEvent>
#include <QKeyEvent>
#include <QDebug>

DynQTextEdit::DynQTextEdit(QWidget* parent)
    : QTextEdit(parent), emojiButton(new QPushButton(this)) {
    setAcceptRichText(false);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setTabChangesFocus(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    emojiButton->setFlat(true);
    emojiButton->setStyleSheet(
        "QPushButton {"
        "    background: transparent;"
        "    border: none;"
        "    padding: 0px;"
        "}"
        "QPushButton:hover {"
        "    background: rgba(100, 100, 100, 30);"
        "    border-radius: 4px;"
        "}"
        "QPushButton:pressed {"
        "    background: rgba(80, 80, 80, 60);"
        "}"
    );

    const int iconSize = 32;
    const int buttonSize = iconSize + 4;

    emojiButton->setFixedSize(buttonSize, buttonSize);
    emojiButton->setIconSize(QSize(iconSize, iconSize));
    emojiButton->setFocusPolicy(Qt::NoFocus);

    QPixmap pixmap(iconSize, iconSize);
    pixmap.fill(Qt::transparent);

    QSvgRenderer renderer(QLatin1String(":/emojiIcon/assets/emoji/people/smile.svg"));
    if (renderer.isValid()) {
        QPainter painter(&pixmap);
        renderer.render(&painter, pixmap.rect());
    } else {
        qWarning() << "Failed to load SVG emoji icon";
    }

    emojiButton->setIcon(QIcon(pixmap));
    setViewportMargins(0, 0, 0, 0);

    connect(emojiButton, &QPushButton::clicked, this, [this] {
        emit emojiButtonClicked(this);
    });

    connect(this, &QTextEdit::textChanged, this, [this] {
        updateGeometry();
        emit geometryAdjusted();
    });
}

QSize DynQTextEdit::sizeHint() const {
    int h = document()->size().height() + 12;
    return QSize(width(), qBound(48, h, 300));
}

void DynQTextEdit::resizeEvent(QResizeEvent* e) {
    QTextEdit::resizeEvent(e);

    constexpr int offsetFromEdge = 0;

    int x = viewport()->geometry().right() - emojiButton->width() - offsetFromEdge;
    int y = (height() - emojiButton->height()) / 2;

    emojiButton->move(x, y);
}

void DynQTextEdit::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Return && !(e->modifiers() & Qt::ShiftModifier)) {
        emit enterPressed();
        e->accept();
        return;
    }
    QTextEdit::keyPressEvent(e);
}