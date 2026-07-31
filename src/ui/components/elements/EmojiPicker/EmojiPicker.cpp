#include "src/ui/components/elements/EmojiPicker/EmojiPicker.h"
#include "src/ui/components/models/EmojiModel.h"
#include "src/ui/components/elements/EmojiPicker/EmojiFilterProxy.h"
#include "src/ui/components/delegates/EmojiDelegate.h"
#include "src/ui/components/elements/EmojiPicker/EmojiFont.h"

#include <QPainter>
#include <QScrollBar>

EmojiPicker::EmojiPicker(QWidget *parent, const QString &jsonResourcePath)
    : QWidget(parent) {

    setObjectName("emojiPicker");

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(4);

    searchEdit = new QLineEdit(this);
    searchEdit->setObjectName("emojiSearchEdit");
    searchEdit->setPlaceholderText(tr("placeholder.searchEmojis"));
    layout->addWidget(searchEdit);

    tabBar = new CenteredIconTabBar(this);
    tabBar->setObjectName("emojiCategoryTabBar");
    tabBar->setExpanding(false);
    tabBar->setDrawBase(false);
    tabBar->setIconSize(QSize(24, 24));
    layout->addWidget(tabBar);

    model = new EmojiModel(this);
    if (!model->loadFromJsonResource(jsonResourcePath)) {
        qWarning("EmojiPicker: failed to load emoji dataset from %s",
                 qPrintable(jsonResourcePath));
    }

    proxy = new EmojiFilterProxy(this);
    proxy->setSourceModel(model);

    view = new QListView(this);
    view->setObjectName("emojiListView");
    view->setModel(proxy);
    view->setItemDelegate(new EmojiDelegate(view));
    view->setViewMode(QListView::IconMode);
    view->setResizeMode(QListView::Adjust);
    view->setFlow(QListView::LeftToRight);
    view->setWrapping(true);
    view->setUniformItemSizes(true);
    view->setSpacing(2);
    view->setSelectionMode(QAbstractItemView::NoSelection);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setFrameShape(QFrame::NoFrame);
    view->setMouseTracking(true); // needed for hover highlight in the delegate
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setFixedHeight(360);
    view->setMinimumWidth(320);

    layout->addWidget(view);

    buildTabBar();
    if (!categories.isEmpty()) {
        tabBar->setCurrentIndex(0);
        proxy->setCategory(categories.first());
    }

    connect(searchEdit, &QLineEdit::textChanged, this, &EmojiPicker::onSearchTextChanged);
    connect(tabBar, &QTabBar::currentChanged, this, &EmojiPicker::onTabChanged);
    connect(view, &QListView::clicked, this, &EmojiPicker::onItemClicked);
}

void EmojiPicker::buildTabBar() {
    categories = model->orderedCategories();
    for (const QString &category : categories) {
        const QString glyph = model->representativeGlyph(category);
        const int index = tabBar->addTab(renderTabIcon(glyph), QString());
        tabBar->setTabToolTip(index, category);
    }
}

QIcon EmojiPicker::renderTabIcon(const QString &glyph) const {
    QPixmap pixmap(28, 28);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setFont(EmojiFont::font(18));
    painter.drawText(pixmap.rect(), Qt::AlignCenter, glyph);

    return QIcon(pixmap);
}

void EmojiPicker::onSearchTextChanged(const QString &text) {
    proxy->setSearchText(text);

    // While actively searching, category filtering is bypassed by the proxy,
    // so visually deselect the tab bar to avoid implying a category is active.
    if (proxy->isSearching()) {
        tabBar->blockSignals(true);
        tabBar->setCurrentIndex(-1);
        tabBar->blockSignals(false);
    } else if (tabBar->currentIndex() == -1 && !categories.isEmpty()) {
        tabBar->blockSignals(true);
        tabBar->setCurrentIndex(0);
        tabBar->blockSignals(false);
        proxy->setCategory(categories.first());
    }

    view->scrollToTop();
}

void EmojiPicker::onTabChanged(int index) {
    if (index < 0 || index >= categories.size())
        return;

    // Selecting a tab implicitly clears any active search so the category
    // filter actually takes effect.
    if (!searchEdit->text().isEmpty()) {
        searchEdit->blockSignals(true);
        searchEdit->clear();
        searchEdit->blockSignals(false);
        proxy->setSearchText(QString());
    }

    proxy->setCategory(categories.at(index));
    view->scrollToTop();
}

void EmojiPicker::onItemClicked(const QModelIndex &index) {
    if (!index.isValid())
        return;
    emit emojiSelected(index.data(EmojiModel::GlyphRole).toString());
}