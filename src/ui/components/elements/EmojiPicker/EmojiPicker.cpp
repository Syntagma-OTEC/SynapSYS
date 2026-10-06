#include "EmojiPicker.h"
#include "EmojiFilterProxy.h"
#include "EmojiDelegate.h"
#include "EmojiFont.h"
#include "src/ui/components/models/EmojiModel.h"
#include "src/utils/ExpressionCatalog.h"

#include <QPainter>
#include <QStyleOption>
#include <QEvent>
#include <QScrollBar>

EmojiPicker::EmojiPicker(QWidget *parent, const QString &jsonResourcePath)
    : QWidget(parent) {

    setObjectName("emojiPicker");
    // Without this a plain QWidget ignores the theme's background, border and
    // corners, and the picker showed as a bare square.
    setAttribute(Qt::WA_StyledBackground, true);
    // It shows as a popup window; translucent, so what is outside its rounded
    // corners is not painted. Asked for now, before the window is made.
    setAttribute(Qt::WA_TranslucentBackground, true);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(8);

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
    layout->addWidget(view, 1);

    refreshServerEmoji();
    if (!categories.isEmpty()) {
        tabBar->setCurrentIndex(0);
        proxy->setCategory(categories.first());
    }

    fitToCategories();

    connect(searchEdit, &QLineEdit::textChanged, this, &EmojiPicker::onSearchTextChanged);
    connect(tabBar, &QTabBar::currentChanged, this, &EmojiPicker::onTabChanged);
    connect(view, &QListView::clicked, this, &EmojiPicker::onItemClicked);

    auto& catalog = synapsys::utils::ExpressionCatalog::instance();
    connect(&catalog, &synapsys::utils::ExpressionCatalog::changed, this, &EmojiPicker::refreshServerEmoji);
    connect(&catalog, &synapsys::utils::ExpressionCatalog::framesAdvanced, view->viewport(), [this] {
        if (isVisible()) view->viewport()->update();
    });
}

void EmojiPicker::setStickersShown(bool shown) {
    if (stickersShown_ == shown) return;
    stickersShown_ = shown;
    refreshServerEmoji();
}

void EmojiPicker::refreshServerEmoji() {
    QVector<QPair<quint64, QString>> mine;
    for (const auto& e : synapsys::utils::ExpressionCatalog::instance().ofKind(synapsys::model::expressions::Kind::Emoji))
        mine.append({ e.id, e.name });
    model->setServerEmoji(mine, tr("label.serverEmoji"));
    QVector<QPair<quint64, QString>> stickers;
    if (stickersShown_)
        for (const auto& e : synapsys::utils::ExpressionCatalog::instance().ofKind(synapsys::model::expressions::Kind::Sticker))
            stickers.append({ e.id, e.name });
    model->setServerStickers(stickers, tr("label.serverStickers"));
    tabBar->blockSignals(true);
    while (tabBar->count() > 0) tabBar->removeTab(0);
    buildTabBar();
    tabBar->setCurrentIndex(categories.isEmpty() ? -1 : 0);
    tabBar->blockSignals(false);
    if (!categories.isEmpty()) proxy->setCategory(categories.first());
}

void EmojiPicker::buildTabBar() {
    categories = model->orderedCategories();
    for (const QString &category : categories) {
        const QString glyph = model->representativeGlyph(category);
        QIcon icon;
        if (glyph.isEmpty()) {
            // The server's: shown by the first of them.
            quint64 id = 0;
            for (int row = 0; row < model->rowCount() && id == 0; ++row) {
                const QModelIndex i = model->index(row, 0);
                if (i.data(EmojiModel::CategoryRole).toString() == category) id = i.data(EmojiModel::CustomIdRole).toULongLong();
            }
            icon = QIcon(synapsys::utils::ExpressionCatalog::instance().picture(id, 22, devicePixelRatioF()));
        } else {
            icon = renderTabIcon(glyph);
        }
        const int index = tabBar->addTab(icon, QString());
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
    if (const quint64 custom = index.data(EmojiModel::CustomIdRole).toULongLong()) {
        if (index.data(EmojiModel::StickerRole).toBool()) emit stickerSelected(custom);
        else emit customEmojiSelected(custom);
    }
    else emit emojiSelected(index.data(EmojiModel::GlyphRole).toString());
}

void EmojiPicker::fitToCategories() {
    // As wide as the row of categories, so they span the picker instead of
    // stopping short of its edge; measured with the theme applied, since the
    // theme sets the tabs' size. The GIF picker's height, so the two pair up.
    tabBar->ensurePolished();
    const QMargins m = layout()->contentsMargins();
    setFixedSize(tabBar->sizeHint().width() + m.left() + m.right(), 480);
}

void EmojiPicker::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::StyleChange) fitToCategories();
}

void EmojiPicker::paintEvent(QPaintEvent *event) {
    // A translucent window skips the styled background, so it is drawn here.
    QStyleOption option;
    option.initFrom(this);
    QPainter painter(this);
    style()->drawPrimitive(QStyle::PE_Widget, &option, &painter, this);
    QWidget::paintEvent(event);
}
