#include "SettingsPage.h"
#include "src/ui/base/panels/SettingsSection.h"

#include "src/ui/base/Icons.h"
#include "src/ui/base/Style.h"
#include "src/ui/shell/PageShade.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/widgets/PanelButton.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QTextDocumentFragment>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

using synapsys::ui::SettingsPage;

namespace {
    /** @brief How wide the list is. */
    constexpr int kNavWidth = 200;

    /** @brief Between a section's title and its intro line, and from them to its first card. */
    constexpr int kIntroAbove = 6;
    constexpr int kContentBelow = 24;

    /** @brief Every section's column takes two thirds of the room beside the list... */
    constexpr int kColumnShareNum = 2;
    constexpr int kColumnShareDen = 3;

    /** @brief ...but never less than this, nor more than the room when the window is narrower. */
    constexpr int kColumnWidth = 760;

    /** @return How wide a section's column may be in @p room. */
    int columnWidth(int room) {
        return std::max(std::min(room, kColumnWidth), room * kColumnShareNum / kColumnShareDen);
    }

    /** @brief Marks a section's column that takes all the room; see setSectionWide(). */
    constexpr auto kWideColumnProperty = "wideColumn";

    /** @brief The column's share of the room against the stretch beside it: all of it, up to its width. */
    constexpr int kColumnStretch = 1000;

    /** @brief How long something a search found stays lit up. */
    constexpr int kFoundLitMs = 1600;

    /** @brief How big the icons in the list are. */
    constexpr int kEntryIconSize = 18;

    /** @brief Between the last entry of a group and the next group's heading. */
    constexpr int kHeadingAbove = 6;

    /** @brief How tall the search field over the list is. */
    constexpr int kSearchHeight = 34;

    /** @brief Between an entry's icon and its name: the button's own gap is a few pixels, the list's is wider. */
    const QString kIconGap = QStringLiteral("\u2002");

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
    // Settings are worked in, so they take the whole window: the list and the sections as two panels.
    setFullWidth(true);
    setPanelFrame();

    // Each section shows its own title at the top of its column; the frame's stays its name only.
    setTitleShown(false);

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

    // A field over the list finds any setting by its words; Enter opens the first section it is in.
    search_ = new QLineEdit;
    search_->setObjectName("navSearch");
    search_->setClearButtonEnabled(true);
    search_->setFixedHeight(kSearchHeight);
    search_->addAction(synapsys::ui::themedIcon(u"search"), QLineEdit::LeadingPosition);
    searchDelay_ = new QTimer(this);
    searchDelay_->setSingleShot(true);
    searchDelay_->setInterval(120);
    connect(searchDelay_, &QTimer::timeout, this, [this] { filterSections(search_->text()); });
    connect(search_, &QLineEdit::textChanged, searchDelay_, qOverload<>(&QTimer::start));
    connect(search_, &QLineEdit::returnPressed, this, [this] {
        // Enter finds what is typed now, not what was typed before the pause.
        if (searchDelay_->isActive()) {
            searchDelay_->stop();
            filterSections(search_->text());
        }
        openFirstFound();
    });
    retranslateNav();

    auto* side = new QWidget;
    side->setObjectName("pageNavSide");
    auto* sideLayout = new QVBoxLayout(side);
    navSideLayout_ = sideLayout;
    sideLayout->setContentsMargins(0, 0, 0, 0);
    sideLayout->setSpacing(10);
    sideLayout->addWidget(search_);
    sideLayout->addWidget(navScroll_, 1);
    side->setFixedWidth(kNavWidth);
    setNavigation(side);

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

void SettingsPage::setNavHeader(QWidget* header) {
    navSideLayout_->insertWidget(0, header);
}

void SettingsPage::addHeading(const char* key) {
    auto* heading = synapsys::ui::plainLabel(new QLabel(pageText(key), nav_));
    heading->setObjectName("navHeading");

    // In capitals, written in sentence case.
    QFont capitals = heading->font();
    capitals.setCapitalization(QFont::AllUppercase);
    heading->setFont(capitals);

    // Space above every heading but a first one.
    if (navLayout_->count() > 0) navLayout_->addSpacing(kHeadingAbove);
    navLayout_->addWidget(heading);
    headings_.append(heading);
    headingKeys_.append(key);
}

int SettingsPage::addSection(QWidget* content, const char* key, const QString& icon, const char* introKey) {
    BusyScope::breathe();
    const QString title = pageText(key);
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
    holderLayout->setSpacing(0);

    // The section's column: its title, the line that says what it is for, then its content.
    // Against the left, two thirds of the room (see columnWidth()); the rest to its right stays empty.
    auto* column = new QWidget(holder);
    column->setObjectName("settingsColumn");
    auto* columnLayout = new QVBoxLayout(column);
    columnLayout->setContentsMargins(0, 0, 0, 0);
    columnLayout->setSpacing(0);

    auto* heading = new QLabel(title, column);
    heading->setObjectName("settingsHeading");
    heading->setWordWrap(true);
    auto* intro = new QLabel(column);
    intro->setObjectName("settingsIntro");
    intro->setWordWrap(true);
    intro->setContentsMargins(0, kIntroAbove, 0, 0);
    intro->hide();
    columnLayout->addWidget(heading);
    columnLayout->addWidget(intro);
    columnLayout->addSpacing(kContentBelow);
    columnLayout->addWidget(content, 1);

    auto* row = new QHBoxLayout;
    row->setSpacing(0);
    row->addWidget(column, kColumnStretch);
    row->addStretch(1);
    holderLayout->addLayout(row, 1);
    column->setMaximumWidth(columnWidth(stack_->width()));
    columns_.append(column);
    sectionHeadings_.append(heading);
    scroll->setWidget(holder);
    stack_->addWidget(scroll);

    const int section = sections_.size();
    QPushButton* entry = makeEntry(icon.isEmpty() ? title : kIconGap + title, nav_);
    entry->setAccessibleName(title);
    entry->setCheckable(true);
    if (!icon.isEmpty()) {
        entry->setIcon(synapsys::ui::themedIcon(icon));
        entry->setIconSize(QSize(kEntryIconSize, kEntryIconSize));
    }
    entries_->addButton(entry, section);
    navLayout_->addWidget(entry);

    sections_.append(entry);
    titles_.append(title);
    listed_.append(true);
    headingOf_.append(headings_.size() - 1);
    intros_.append(intro);
    keys_.append({ key, introKey, qobject_cast<SettingsSection*>(content) });
    refreshIntro(section);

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

void SettingsPage::setSectionTitle(int section, const QString& title) {
    if (section < 0 || section >= sections_.size()) return;

    titles_[section] = title;
    sectionHeadings_[section]->setText(title);
    sections_[section]->setText(sections_[section]->icon().isNull() ? title : kIconGap + title);
    sections_[section]->setAccessibleName(title);
    if (section == current_) setTitle(title);
}

void SettingsPage::setSectionVisible(int section, bool visible) {
    if (section < 0 || section >= sections_.size() || listed_[section] == visible) return;

    listed_[section] = visible;
    filterSections(search_->text());
    if (visible || section != current_) return;

    for (int other = 0; other < sections_.size(); ++other) {
        if (listed_[other]) {
            setCurrentSection(other);
            return;
        }
    }
}

void SettingsPage::setSectionWide(int section) {
    if (section < 0 || section >= columns_.size()) return;
    columns_[section]->setProperty(kWideColumnProperty, true);
    columns_[section]->setMaximumWidth(stack_->width());
}

void SettingsPage::setSectionIntro(int section, const QString& text) {
    if (section < 0 || section >= intros_.size()) return;

    intros_[section]->setText(text);
    intros_[section]->setVisible(!text.isEmpty());
}

void SettingsPage::retranslateNav() {
    searchTexts_.clear();
    search_->setPlaceholderText(QCoreApplication::translate("SettingsPage", "placeholder.searchSettings"));
    search_->setAccessibleName(search_->placeholderText());

    for (int heading = 0; heading < headings_.size(); ++heading) headings_[heading]->setText(pageText(headingKeys_[heading]));
    for (int section = 0; section < keys_.size(); ++section) {
        if (keys_[section].part) keys_[section].part->retranslate();
        setSectionTitle(section, pageText(keys_[section].title));
        refreshIntro(section);
    }
}

bool SettingsPage::hasUnsavedChanges() const {
    return std::any_of(keys_.cbegin(), keys_.cend(), [](const SectionKeys& k) { return k.part && k.part->hasUnsavedChanges(); });
}

void SettingsPage::onConnectionEnded() {
    for (const SectionKeys& k : std::as_const(keys_))
        if (k.part) k.part->onConnectionEnded();
}

QString SettingsPage::pageText(const char* key) const {
    return QCoreApplication::translate(metaObject()->className(), key);
}

void SettingsPage::refreshIntro(int section) {
    const SectionKeys& k = keys_.at(section);
    const QString own = k.part ? k.part->intro() : QString();
    setSectionIntro(section, !own.isEmpty() ? own : k.intro ? pageText(k.intro) : QString());
}

QString SettingsPage::searchableText(const QWidget* widget) {
    QString text;
    if (const auto* label = qobject_cast<const QLabel*>(widget)) text = label->text();
    else if (const auto* button = qobject_cast<const QAbstractButton*>(widget)) text = button->text();
    else if (const auto* field = qobject_cast<const QLineEdit*>(widget)) text = field->placeholderText();
    else if (const auto* box = qobject_cast<const QGroupBox*>(widget)) text = box->title();

    // Rich text counts by its words, not its markup.
    if (text.contains(QLatin1Char('<'))) text = QTextDocumentFragment::fromHtml(text).toPlainText();
    return text;
}

bool SettingsPage::matches(const QWidget* widget, const QStringList& words) {
    const QString text = searchableText(widget);
    if (text.isEmpty()) return false;

    // Every word somewhere in it, in any case.
    for (const QString& word : words) {
        if (!text.contains(word, Qt::CaseInsensitive)) return false;
    }
    return true;
}

void SettingsPage::filterSections(const QString& text) {
    searchWords_ = text.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);

    // Every section's words, read once per search rather than once per key.
    if (searchWords_.isEmpty()) {
        searchTexts_.clear();
    } else if (searchTexts_.size() != sections_.size()) {
        searchTexts_.clear();
        for (int section = 0; section < sections_.size(); ++section) {
            QStringList texts{ searchableText(sections_[section]) };
            for (const QWidget* part : stack_->widget(section)->findChildren<QWidget*>())
                if (QString words = searchableText(part); !words.isEmpty()) texts.append(words);
            searchTexts_.append(texts);
        }
    }

    // A section is found by its name or by anything shown in it, as a setting's name or hint.
    const auto holdsEvery = [this](const QString& words) {
        return std::all_of(searchWords_.cbegin(), searchWords_.cend(),
                           [&](const QString& word) { return words.contains(word, Qt::CaseInsensitive); });
    };
    QVector<bool> headingUsed(headings_.size(), false);
    for (int section = 0; section < sections_.size(); ++section) {
        bool found = listed_[section];
        if (found && !searchWords_.isEmpty()) {
            const QStringList& texts = searchTexts_[section];
            found = std::any_of(texts.cbegin(), texts.cend(), holdsEvery);
        }

        sections_[section]->setVisible(found);
        if (found && headingOf_[section] >= 0) headingUsed[headingOf_[section]] = true;
    }

    // A heading with nothing listed or found under it goes too, but never the list's own title.
    for (int heading = 0; heading < headings_.size(); ++heading) {
        const bool title = headings_[heading]->objectName() == QLatin1String("navTitle");
        headings_[heading]->setVisible(title || headingUsed[heading]);
    }
}

void SettingsPage::openFirstFound() {
    if (searchWords_.isEmpty()) return;

    for (int section = 0; section < sections_.size(); ++section) {
        if (!sections_[section]->isVisible()) continue;
        setCurrentSection(section);

        // Scrolled to the first visible thing that matched, which lights up for a moment.
        auto* scroll = qobject_cast<QScrollArea*>(stack_->widget(section));
        const auto parts = scroll->widget()->findChildren<QWidget*>();
        for (QWidget* part : parts) {
            if (!part->isVisibleTo(scroll->widget()) || !matches(part, searchWords_)) continue;

            scroll->ensureWidgetVisible(part, 0, 40);
            QPointer<QWidget> lit = part;
            synapsys::ui::setStyleProperty(lit, "searchFound", true);
            QTimer::singleShot(kFoundLitMs, this, [lit] {
                if (!lit) return;
                synapsys::ui::setStyleProperty(lit, "searchFound", false);
            });
            break;
        }
        return;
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

    // Every section's column follows the room: two thirds of it, at least a line's width.
    for (QWidget* column : std::as_const(columns_))
        column->setMaximumWidth(column->property(kWideColumnProperty).toBool() ? room : columnWidth(room));

    // And each section lays its column out again. The scroll area resizes its content for the new width
    // before this runs; that layout may then keep the column at the height it had at the old width.
    for (QWidget* column : std::as_const(columns_))
        if (QWidget* holder = column->parentWidget(); holder && holder->layout()) holder->layout()->invalidate();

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

    // Esc first empties the search, then closes the page.
    if (event->key() == Qt::Key_Escape && search_->hasFocus() && !search_->text().isEmpty()) {
        search_->clear();
        event->accept();
        return;
    }

    Page::keyPressEvent(event);
}
