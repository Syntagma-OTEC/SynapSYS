#include "SettingsPage.h"

#include "src/ui/PlainText.h"

#include <QButtonGroup>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>

using synapsys::ui::SettingsPage;

namespace {
    /** @brief How wide the list is. */
    constexpr int kNavWidth = 200;

    /** @brief Room kept right of a section for its scroll bar, so the bar never covers it. */
    constexpr int kScrollBarRoom = 14;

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
    nav_->setFixedWidth(kNavWidth);
    navLayout_ = new QVBoxLayout(nav_);
    navLayout_->setContentsMargins(0, 0, 0, 0);
    navLayout_->setSpacing(2);
    setNavigation(nav_);

    entries_ = new QButtonGroup(this);
    entries_->setExclusive(true);
    connect(entries_, &QButtonGroup::idClicked, this, &SettingsPage::setCurrentSection);

    auto* bodyLayout = new QVBoxLayout(body());
    bodyLayout->setContentsMargins(0, 0, 0, 0);

    stack_ = new QStackedWidget(body());
    stack_->setObjectName("pageSections");
    bodyLayout->addWidget(stack_);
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
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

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
    if (section == current_) return;

    current_ = section;
    stack_->setCurrentIndex(section);
    emit currentSectionChanged(section);
}
