#include "Page.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/base/PlainText.h"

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

    /** @brief Under this width the side margins narrow, the close button joins the title and the main part takes all the width. */
    constexpr int kNarrowBelow = 720;
    constexpr int kNarrowSideMargin = 16;

    /** @brief Under this height the margins above and below narrow. */
    constexpr int kShortBelow = 520;
    constexpr int kShortTopMargin = 16;
    constexpr int kShortBottomMargin = 12;

    /** @brief The panel frame: the gap around and between the panels, and the room inside the main one. */
    constexpr int kPanelGap = 8;
    constexpr int kPanelSide = 28;
    constexpr int kPanelTop = 24;
    constexpr int kPanelBottom = 14;

    /** @brief The panel frame's list: the room inside it. */
    constexpr int kPanelListSide = 10;
    constexpr int kPanelListTop = 12;

    /** @brief The panel frame: from the title to the line under it. */
    constexpr int kPanelTitleGap = 4;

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

    // After a button of the page's own, when it has one.
    titleRow_ = new QHBoxLayout;
    titleRow_->setContentsMargins(0, 0, 0, 0);
    titleRow_->setSpacing(10);
    titleRow_->addWidget(title_, 1);
    columnLayout->addLayout(titleRow_);

    body_ = new QWidget(column_);
    body_->setObjectName("pageBody");
    body_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    columnLayout->addWidget(body_, 1);

    auto* closeColumn = new QVBoxLayout;
    closeColumn->setContentsMargins(0, 0, 0, 0);
    closeColumn->setSpacing(6);
    closeColumn_ = closeColumn;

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
    title_->setVisible(titleShown_ && !title.isEmpty());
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
    fitMargins();
    layout()->invalidate();
}

void Page::setClosable(bool closable) {
    closable_ = closable;
    close_->setVisible(closable);
    closeHint_->setVisible(closable && !closeInTitle_);
}

void Page::setNavigation(QWidget* navigation) {
    navigation->setParent(side_);
    side_->layout()->addWidget(navigation);
    // As tall as the panel, so a list that scrolls has all the height there is.
    static_cast<QVBoxLayout*>(side_->layout())->setAlignment(navigation, Qt::AlignRight);

    // The panel is drawn only once it holds something.
    side_->setProperty("navigation", true);
    side_->style()->unpolish(side_);
    side_->style()->polish(side_);
}

void Page::setTitleButton(QWidget* button) {
    button->setParent(column_);
    titleRow_->insertWidget(0, button, 0, Qt::AlignVCenter);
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

void Page::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    fitMargins();
}

void Page::setTitleShown(bool shown) {
    titleShown_ = shown;
    title_->setVisible(shown && !title_->text().isEmpty());
}

void Page::setPanelFrame() {
    panelFrame_ = true;
    setProperty("panelFrame", true);

    auto* outer = static_cast<QBoxLayout*>(layout());
    outer->setContentsMargins(kPanelGap, kPanelGap, kPanelGap, kPanelGap);
    outer->setSpacing(kPanelGap);
    side_->layout()->setContentsMargins(kPanelListSide, kPanelListTop, kPanelListSide, kPanelListTop);
    static_cast<QBoxLayout*>(column_->layout())->setSpacing(kPanelTitleGap);
    fitMargins();
}

void Page::fitMargins() {
    const bool narrow = width() < kNarrowBelow;
    const bool low = height() < kShortBelow;

    auto* mainLayout = static_cast<QBoxLayout*>(main_->layout());
    const int side = narrow ? kNarrowSideMargin : (panelFrame_ ? kPanelSide : kSideMargin);
    const int top = low ? kShortTopMargin : (panelFrame_ ? kPanelTop : kTopMargin);
    const int bottom = low ? kShortBottomMargin : (panelFrame_ ? kPanelBottom : kBottomMargin);
    mainLayout->setContentsMargins(side, top, side, bottom);

    // Narrow, the close button leaves its column down the right side for the end of the title's row,
    // without the key hint under it: the width is all the content's.
    if (narrow != closeInTitle_) {
        closeInTitle_ = narrow;
        if (narrow) {
            closeColumn_->removeWidget(close_);
            titleRow_->addWidget(close_, 0, Qt::AlignTop | Qt::AlignRight);
        } else {
            titleRow_->removeWidget(close_);
            closeColumn_->insertWidget(0, close_, 0, Qt::AlignHCenter);
        }
        closeHint_->setVisible(closable_ && !narrow);
    }
    mainLayout->setSpacing(narrow ? 0 : kCloseGap);

    // Narrow, the panel and the space after the main part take no share of what is left: it is all the main part's.
    if (fullWidth_) return;
    auto* outer = static_cast<QBoxLayout*>(layout());
    outer->setStretch(0, narrow ? 0 : 1);
    outer->setStretch(2, narrow ? 0 : 1);
}

void Page::retranslateFrame() {
    close_->setToolTip(QCoreApplication::translate("Page", "tooltip.pageClose"));
    close_->setAccessibleName(QCoreApplication::translate("Page", "tooltip.pageClose"));

    // Named as the keyboard in use names it.
    closeHint_->setText(QKeySequence(Qt::Key_Escape).toString(QKeySequence::NativeText).toUpper());
}
