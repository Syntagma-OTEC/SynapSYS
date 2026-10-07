#include "Page.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/PlainText.h"

#include <QAbstractButton>
#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QPainter>
#include <QSpacerItem>
#include <QStyle>
#include <QVBoxLayout>

using synapsys::ui::Page;

namespace {
    /** @brief How wide a page's content grows unless the page says otherwise. */
    constexpr int kDefaultContentWidth = 960;

    /** @brief The close button's diameter. */
    constexpr int kCloseSize = 36;

    /** @brief Space between the close button and the column. */
    constexpr int kCloseGap = 24;

    /** @brief Space around the column and the close button. */
    constexpr int kSideMargin = 40;
    constexpr int kTopMargin = 36;
    constexpr int kBottomMargin = 24;

    /**
     * @brief How wide the column and the close button are at most, with their margins.
     * @param column The column's own maximum width.
     * @return The width.
     */
    int mainWidthFor(int column) {
        return column + kCloseGap + kCloseSize + 2 * kSideMargin;
    }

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
    : QWidget(parent), key_(key), scope_(scope), contentMaximumWidth_(kDefaultContentWidth) {
    setObjectName("page");
    // A subclass of QWidget paints no stylesheet background unless told to.
    setAttribute(Qt::WA_StyledBackground);

    // So it can hold the focus itself, and Esc reaches it, when nothing in it takes the focus.
    setFocusPolicy(Qt::ClickFocus);

    // Side panel, column with the close button, and space: the panel and
    // the space share what the column does not take, so the column stays
    // centred whether or not the panel holds anything.
    auto* outer = new QHBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    side_ = new QWidget(this);
    side_->setObjectName("pageSide");
    side_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto* sideLayout = new QVBoxLayout(side_);
    sideLayout->setContentsMargins(16, kTopMargin, 12, 16);
    sideLayout->setSpacing(0);

    main_ = new QWidget(this);
    main_->setObjectName("pageMain");
    main_->setMaximumWidth(mainWidthFor(kDefaultContentWidth));
    main_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto* mainLayout = new QHBoxLayout(main_);
    mainLayout->setContentsMargins(kSideMargin, kTopMargin, kSideMargin, kBottomMargin);
    mainLayout->setSpacing(kCloseGap);

    column_ = new QWidget(main_);
    column_->setObjectName("pageColumn");
    column_->setMaximumWidth(kDefaultContentWidth);
    column_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto* columnLayout = new QVBoxLayout(column_);
    columnLayout->setContentsMargins(0, 0, 0, 0);
    columnLayout->setSpacing(20);

    // A title can carry a name from a server or a peer; never shown as markup.
    title_ = synapsys::ui::plainLabel(new QLabel(column_));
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

    close_ = new CloseButton(main_);
    closeHint_ = new QLabel(main_);
    closeHint_->setObjectName("pageCloseHint");
    closeHint_->setAlignment(Qt::AlignHCenter);

    closeColumn->addWidget(close_, 0, Qt::AlignHCenter);
    closeColumn->addWidget(closeHint_, 0, Qt::AlignHCenter);
    closeColumn->addStretch(1);

    mainLayout->addWidget(column_, 1);
    mainLayout->addLayout(closeColumn);

    outer->addWidget(side_, 1);
    outer->addWidget(main_, 12);
    trailing_ = new QSpacerItem(0, 0, QSizePolicy::Expanding, QSizePolicy::Minimum);
    outer->addSpacerItem(trailing_);
    outer->setStretch(2, 1);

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
    contentMaximumWidth_ = width;
    if (fullWidth_) return;
    column_->setMaximumWidth(width);
    main_->setMaximumWidth(mainWidthFor(width));
}

void Page::setFullWidth(bool full) {
    fullWidth_ = full;
    column_->setMaximumWidth(full ? QWIDGETSIZE_MAX : contentMaximumWidth_);
    main_->setMaximumWidth(full ? QWIDGETSIZE_MAX : mainWidthFor(contentMaximumWidth_));

    // The panel and the space beside the main part no longer share what it leaves.
    side_->setSizePolicy(full ? QSizePolicy::Fixed : QSizePolicy::Expanding, QSizePolicy::Preferred);
    trailing_->changeSize(0, 0, full ? QSizePolicy::Fixed : QSizePolicy::Expanding, QSizePolicy::Minimum);
    layout()->invalidate();
}

void Page::setClosable(bool closable) {
    closable_ = closable;
    close_->setVisible(closable);
    closeHint_->setVisible(closable);
}

void Page::setNavigation(QWidget* navigation) {
    navigation->setParent(side_);
    side_->layout()->addWidget(navigation);
    static_cast<QVBoxLayout*>(side_->layout())->setAlignment(navigation, Qt::AlignTop | Qt::AlignRight);

    // The panel is drawn only once it holds something.
    side_->setProperty("navigation", true);
    side_->style()->unpolish(side_);
    side_->style()->polish(side_);
}

void Page::requestClose() {
    emit closeRequested();
}

void Page::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) {
        if (closable_) requestClose();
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
