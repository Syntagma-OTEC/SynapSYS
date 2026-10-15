#include "SettingsPage.h"

#include "src/ui/PageShade.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/elements/Sidebar/PanelButton.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QFormLayout>
#include <QFrame>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>

using synapsys::ui::SettingsPage;

namespace {
    /** @brief How wide the list is. */
    constexpr int kNavWidth = 200;

    /** @brief Room kept right of a section for its scroll bar, so the bar never covers it. */
    constexpr int kScrollBarRoom = 14;

    /** @brief Under this width the list folds away behind a button by the title. */
    constexpr int kFoldListBelow = 720;

    /** @brief Under this width of the sections, every form's labels go over their fields. */
    constexpr int kWrapFormsBelow = 520;

    /** @brief Marks a widget whose least height or greatest width was changed for stacking, and what it was. */
    constexpr auto kStackedHeightProperty = "stackedMinimumHeight";
    constexpr auto kStackedWidthProperty = "stackedMaximumWidth";

    /** @brief The least height a stacked pane is held to, kept with it. */
    constexpr auto kPaneHeightProperty = "stackedPaneHeight";

    /**
     * @brief Holds a stacked pane to its least height, or to what its contents need when that is more.
     *
     * A least height set on a widget stands in for the one its layout works out, so the pane's
     * own need has to be in it: a pane held to less would have its contents drawn over each other.
     */
    void holdPaneHeight(QWidget* pane) {
        const int least = pane->property(kPaneHeightProperty).toInt();
        pane->setMinimumHeight(std::max(least, pane->minimumSizeHint().height()));
    }

    /**
     * @brief Fits one widget of a stacked row, or puts it back as it was beside the others.
     * @param widget The widget: a pane, or a widget straight inside a pane's layout.
     * @param stack Whether the row is stacked now.
     * @param paneHeight The least height a stacked pane gets; 0 for none.
     * @param watcher Told when a held pane's contents change, so its height follows them.
     */
    void fitStacked(QWidget* widget, bool stack, int paneHeight, QObject* watcher) {
        if (stack) {
            // Across the whole width, not the width it was held to beside the other.
            if (widget->maximumWidth() < QWIDGETSIZE_MAX && !widget->property(kStackedWidthProperty).isValid()) {
                widget->setProperty(kStackedWidthProperty, widget->maximumWidth());
                widget->setMaximumWidth(QWIDGETSIZE_MAX);
            }

            // Tall enough to be used, when it has no height of its own.
            if (paneHeight > 0 && widget->minimumHeight() == 0 && !widget->property(kStackedHeightProperty).isValid()) {
                widget->setProperty(kStackedHeightProperty, 0);
                widget->setProperty(kPaneHeightProperty, paneHeight);
                holdPaneHeight(widget);
                widget->installEventFilter(watcher);
            }
            return;
        }

        if (widget->property(kStackedWidthProperty).isValid()) {
            widget->setMaximumWidth(widget->property(kStackedWidthProperty).toInt());
            widget->setProperty(kStackedWidthProperty, QVariant());
        }
        if (widget->property(kStackedHeightProperty).isValid()) {
            widget->removeEventFilter(watcher);
            widget->setMinimumHeight(widget->property(kStackedHeightProperty).toInt());
            widget->setProperty(kStackedHeightProperty, QVariant());
            widget->setProperty(kPaneHeightProperty, QVariant());
        }
    }

    /**
     * @brief An entry of the list: a flat button, left-aligned.
     * @param text What it says.
     * @param parent The list.
     * @return The button.
     */
    QPushButton* makeEntry(const QString& text, QWidget* parent) {
        auto* button = new QPushButton(text, parent);
        button->setProperty("class", "navItem");
        button->setCursor(Qt::PointingHandCursor);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        return button;
    }
}

SettingsPage::SettingsPage(const QString& key, Scope scope, QWidget* parent)
    : Page(key, scope, parent) {
    // Settings are worked in, so they take the whole window, the list down its left edge.
    setFullWidth(true);

    nav_ = new QWidget;
    nav_->setObjectName("pageNav");
    navLayout_ = new QVBoxLayout(nav_);
    navLayout_->setContentsMargins(0, 0, 0, 0);
    navLayout_->setSpacing(2);
    navLayout_->setAlignment(Qt::AlignTop);

    // The list scrolls when the window is too short for it, as wide as it always was.
    navScroll_ = new QScrollArea;
    navScroll_->setObjectName("pageNavScroll");
    navScroll_->setWidgetResizable(true);
    navScroll_->setFrameShape(QFrame::NoFrame);
    navScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    navScroll_->setFixedWidth(kNavWidth);
    navScroll_->viewport()->setAutoFillBackground(false);
    navScroll_->setWidget(nav_);
    setNavigation(navScroll_);

    // Folded away in a narrow window, it opens from a button before the title, over a shade that closes it.
    listButton_ = new PanelButton(QStringLiteral(":/icons/assets/icons/menu.svg"), QStringLiteral("text-bright"), this);
    listButton_->setToolTip(QCoreApplication::translate("SettingsPage", "tooltip.showSections"));
    listButton_->setAccessibleName(listButton_->toolTip());
    listButton_->hide();
    setTitleButton(listButton_);
    connect(listButton_, &QToolButton::clicked, this, [this] { openList(!listOpen_); });

    shade_ = new PageShade(this);
    connect(shade_, &PageShade::clicked, this, [this] { openList(false); });

    entries_ = new QButtonGroup(this);
    entries_->setExclusive(true);
    connect(entries_, &QButtonGroup::idClicked, this, &SettingsPage::setCurrentSection);

    auto* bodyLayout = new QVBoxLayout(body());
    bodyLayout->setContentsMargins(0, 0, 0, 0);

    stack_ = new QStackedWidget(body());
    stack_->setObjectName("pageSections");
    bodyLayout->addWidget(stack_);

    // Fitted to the sections' own width, which a page opened just now gets only after the page has its size.
    stack_->installEventFilter(this);
}

int SettingsPage::addHeading(const QString& text) {
    // A heading can be a server's own name: shown as it is, never as markup.
    auto* heading = synapsys::ui::plainLabel(new QLabel(text, nav_));
    heading->setObjectName("navHeading");

    // Space above every heading but a first one.
    if (navLayout_->count() > 0) navLayout_->addSpacing(14);
    navLayout_->addWidget(heading);
    headings_.append(heading);
    return headings_.size() - 1;
}

int SettingsPage::addSection(QWidget* content, const QString& title) {
    // Each section scrolls by itself, so a tall one never pushes the page out of the window.
    auto* scroll = new QScrollArea(stack_);
    scroll->setObjectName("pageSection");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);

    // Across too, but only when even a narrow window leaves a section too little room: nothing is cut off.
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);

    auto* holder = new QWidget;
    auto* holderLayout = new QVBoxLayout(holder);
    holderLayout->setContentsMargins(0, 0, kScrollBarRoom, 0);
    holderLayout->addWidget(content);
    scroll->setWidget(holder);
    stack_->addWidget(scroll);

    const int section = sections_.size();
    QPushButton* entry = makeEntry(title, nav_);
    entry->setCheckable(true);
    entries_->addButton(entry, section);
    navLayout_->addWidget(entry);

    sections_.append(entry);
    titles_.append(title);
    listed_.append(true);

    if (current_ < 0) setCurrentSection(section);
    return section;
}

void SettingsPage::addSeparator() {
    auto* line = new QFrame(nav_);
    line->setObjectName("navSeparator");
    line->setFrameShape(QFrame::HLine);
    line->setFixedHeight(1);

    navLayout_->addSpacing(8);
    navLayout_->addWidget(line);
    navLayout_->addSpacing(8);
}

QPushButton* SettingsPage::addAction(const QString& text, bool destructive) {
    QPushButton* button = makeEntry(text, nav_);
    button->setProperty("destructive", destructive);
    navLayout_->addWidget(button);
    return button;
}

void SettingsPage::setHeadingText(int heading, const QString& text) {
    if (heading >= 0 && heading < headings_.size()) headings_[heading]->setText(text);
}

void SettingsPage::setSectionTitle(int section, const QString& title) {
    if (section < 0 || section >= sections_.size()) return;

    titles_[section] = title;
    sections_[section]->setText(title);
    if (section == current_) setTitle(title);
}

void SettingsPage::setSectionVisible(int section, bool visible) {
    if (section < 0 || section >= sections_.size() || listed_[section] == visible) return;

    listed_[section] = visible;
    sections_[section]->setVisible(visible);
    if (visible || section != current_) return;

    for (int other = 0; other < sections_.size(); ++other) {
        if (listed_[other]) {
            setCurrentSection(other);
            return;
        }
    }
}

bool SettingsPage::isSectionVisible(int section) const {
    return section >= 0 && section < listed_.size() && listed_[section];
}

bool SettingsPage::hasVisibleSection() const {
    return listed_.contains(true);
}

void SettingsPage::setCurrentSection(int section) {
    if (section < 0 || section >= sections_.size() || !listed_[section]) return;

    sections_[section]->setChecked(true);
    setTitle(titles_[section]);

    // Picked from the folded list, which goes away again.
    if (listOpen_) openList(false);
    if (section == current_) return;

    current_ = section;
    stack_->setCurrentIndex(section);

    // A section can build its forms late: they are fitted as it comes up.
    fitSections();
    emit currentSectionChanged(section);
}

void SettingsPage::resizeEvent(QResizeEvent* event) {
    Page::resizeEvent(event);
    fitToWidth();
}

bool SettingsPage::eventFilter(QObject* watched, QEvent* event) {
    if (watched == stack_ && event->type() == QEvent::Resize) {
        fitSections();
    } else if (event->type() == QEvent::LayoutRequest) {
        // A held pane's contents changed: its height follows what they need now.
        auto* pane = qobject_cast<QWidget*>(watched);
        if (pane && pane->property(kPaneHeightProperty).isValid()) holdPaneHeight(pane);
    }
    return Page::eventFilter(watched, event);
}

void SettingsPage::stackWhenNarrow(QBoxLayout* row, int below, int paneHeight) {
    stacking_.append({ row, below, paneHeight });
}

void SettingsPage::fitSections() {
    const int room = stack_->width();

    // Labels over their fields when a field beside its label would be squeezed.
    const bool wrap = room < kWrapFormsBelow;
    for (QFormLayout* form : stack_->findChildren<QFormLayout*>())
        form->setRowWrapPolicy(wrap ? QFormLayout::WrapAllRows : QFormLayout::DontWrapRows);
    formsWrapped_ = wrap;

    for (const StackingRow& entry : std::as_const(stacking_)) {
        if (!entry.row) continue;

        const bool stack = room < entry.below;
        const auto direction = stack ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
        if (entry.row->direction() == direction) continue;
        entry.row->setDirection(direction);

        // Each pane, or each widget of a pane that is a layout, across the width and tall enough to use.
        for (int i = 0; i < entry.row->count(); ++i) {
            QLayoutItem* item = entry.row->itemAt(i);
            if (QWidget* pane = item->widget()) {
                fitStacked(pane, stack, entry.paneHeight, this);
                continue;
            }

            if (QLayout* inner = item->layout())
                for (int j = 0; j < inner->count(); ++j)
                    if (QWidget* part = inner->itemAt(j)->widget()) fitStacked(part, stack, 0, this);
        }
    }
}

void SettingsPage::fitToWidth() {
    const bool fold = width() < kFoldListBelow;
    if (fold != listFolded_) {
        listFolded_ = fold;

        QWidget* panel = navigationPanel();
        auto* row = static_cast<QBoxLayout*>(layout());
        openList(false);

        if (fold) {
            row->removeWidget(panel);
            panel->hide();
        } else {
            row->insertWidget(0, panel, 1);
            panel->show();
        }

        listButton_->setVisible(fold);
    }

    if (listOpen_) openList(true);
}

void SettingsPage::openList(bool open) {
    if (open && !listFolded_) return;

    QWidget* panel = navigationPanel();
    listOpen_ = open;
    if (!open) {
        if (listFolded_) panel->hide();
        shade_->hide();
        return;
    }

    // Down the left edge, as tall as the page, as wide as it is beside the sections.
    panel->setGeometry(0, 0, panel->sizeHint().width(), height());
    panel->show();
    shade_->cover(panel);
    navScroll_->setFocus(Qt::PopupFocusReason);
}

void SettingsPage::keyPressEvent(QKeyEvent* event) {
    if (listOpen_ && event->key() == Qt::Key_Escape) {
        openList(false);
        event->accept();
        return;
    }

    Page::keyPressEvent(event);
}
