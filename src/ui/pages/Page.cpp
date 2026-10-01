#include "Page.h"

#include "src/theme/ThemeColors.h"

#include <QAbstractButton>
#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QPainter>
#include <QVBoxLayout>

using synapsys::ui::Page;

namespace {
    /** @brief How wide a page's content grows unless the page says otherwise. */
    constexpr int kDefaultContentWidth = 960;

    /** @brief The close button's diameter. */
    constexpr int kCloseSize = 36;

    /**
     * @class CloseButton
     * @brief A round button with a cross, painted in the theme's colours.
     */
    class CloseButton : public QAbstractButton {
    public:
        explicit CloseButton(QWidget* parent) : QAbstractButton(parent) {
            setObjectName("pageClose");
            setFixedSize(kCloseSize, kCloseSize);
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::NoFocus);
            setAttribute(Qt::WA_Hover);
            connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed,
                    this, qOverload<>(&QWidget::update));
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            const auto& colors = synapsys::theme::ThemeColors::instance();
            const bool hot = underMouse() || isDown();
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);

            const QRectF circle = QRectF(rect()).adjusted(1, 1, -1, -1);
            p.setPen(QPen(colors.color(hot ? "text-muted" : "border-hover"), 2));
            p.setBrush(hot ? colors.color("hover-surface") : Qt::transparent);
            p.drawEllipse(circle);

            const qreal arm = kCloseSize * 0.16;
            const QPointF c = circle.center();
            p.setPen(QPen(colors.color(hot ? "text-bright" : "text-muted"), 2, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(c + QPointF(-arm, -arm), c + QPointF(arm, arm));
            p.drawLine(c + QPointF(-arm, arm), c + QPointF(arm, -arm));
        }
    };
}

Page::Page(const QString& key, Scope scope, QWidget* parent)
    : QWidget(parent), key_(key), scope_(scope) {
    setObjectName("page");
    // A subclass of QWidget paints no stylesheet background unless told to.
    setAttribute(Qt::WA_StyledBackground);
    // So it can hold the focus itself, and Esc reaches it, when nothing in it takes the focus.
    setFocusPolicy(Qt::ClickFocus);

    auto* outer = new QHBoxLayout(this);
    outer->setContentsMargins(40, 56, 40, 40);
    outer->setSpacing(24);

    column_ = new QWidget(this);
    column_->setObjectName("pageColumn");
    column_->setMaximumWidth(kDefaultContentWidth);
    column_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto* columnLayout = new QVBoxLayout(column_);
    columnLayout->setContentsMargins(0, 0, 0, 0);
    columnLayout->setSpacing(20);

    title_ = new QLabel(column_);
    title_->setObjectName("pageTitle");
    title_->setWordWrap(true);
    title_->hide();
    columnLayout->addWidget(title_);

    body_ = new QWidget(column_);
    body_->setObjectName("pageBody");
    body_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    columnLayout->addWidget(body_, 1);

    auto* closeColumn = new QVBoxLayout;
    closeColumn->setContentsMargins(0, 0, 0, 0);
    closeColumn->setSpacing(6);
    close_ = new CloseButton(this);
    closeHint_ = new QLabel(this);
    closeHint_->setObjectName("pageCloseHint");
    closeHint_->setAlignment(Qt::AlignHCenter);
    closeColumn->addWidget(close_, 0, Qt::AlignHCenter);
    closeColumn->addWidget(closeHint_, 0, Qt::AlignHCenter);
    closeColumn->addStretch(1);

    // The column takes the width up to its maximum, the space either side the rest.
    outer->addStretch(1);
    outer->addWidget(column_, 12);
    outer->addLayout(closeColumn);
    outer->addStretch(1);

    connect(close_, &QAbstractButton::clicked, this, &Page::requestClose);
    retranslateFrame();
}

void Page::setTitle(const QString& title) {
    title_->setText(title);
    title_->setVisible(!title.isEmpty());
}

QString Page::title() const {
    return title_->text();
}

void Page::setContentMaximumWidth(int width) {
    column_->setMaximumWidth(width);
}

void Page::requestClose() {
    emit closeRequested();
}

void Page::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) {
        requestClose();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void Page::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        retranslateFrame();
        retranslate();
    }
    QWidget::changeEvent(event);
}

void Page::retranslateFrame() {
    close_->setToolTip(QCoreApplication::translate("Page", "tooltip.pageClose"));
    close_->setAccessibleName(QCoreApplication::translate("Page", "tooltip.pageClose"));
    // Named as the keyboard in use names it.
    closeHint_->setText(QKeySequence(Qt::Key_Escape).toString(QKeySequence::NativeText).toUpper());
}
