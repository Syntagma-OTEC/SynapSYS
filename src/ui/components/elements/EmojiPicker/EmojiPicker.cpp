#include "EmojiPicker.h"
#include "src/ui/BoldSafe.h"
#include "src/content/EmojiFont.h"
#include "EmojiRail.h"
#include "src/ui/components/delegates/MemberItemDelegate.h"
#include "src/ui/components/models/EmojiModel.h"
#include "src/media/ExpressionCatalog.h"

#include <QButtonGroup>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QStyleOption>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    constexpr int kColumns = 9;      ///< Emoji to a row.
    constexpr int kCell = 40;        ///< One emoji's cell.
    constexpr int kStickerColumns = 3;
    constexpr int kHeight = 480;     ///< The GIF picker's height, so the two pair up.
    constexpr int kHeadingIcon = 16;
    constexpr int kRailIcon = 24;
    constexpr int kPreview = 28;
}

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

    // Stickers or emoji, where stickers are offered at all.
    modeRow = new QWidget(this);
    modeRow->setObjectName("emojiModeSwitch");
    auto *modeLayout = new QHBoxLayout(modeRow);
    modeLayout->setContentsMargins(0, 0, 0, 0);
    modeLayout->setSpacing(4);

    auto *modes = new QButtonGroup(this);
    for (QPushButton **tab : { &stickersTab, &emojiTab }) {
        *tab = new synapsys::ui::BoldSafe<QPushButton>(modeRow);
        (*tab)->setProperty("class", "sidebarTab");
        (*tab)->setCheckable(true);
        (*tab)->setFocusPolicy(Qt::NoFocus);
        (*tab)->setCursor(Qt::PointingHandCursor);
        modes->addButton(*tab);
        modeLayout->addWidget(*tab);
    }

    modeLayout->addStretch(1);
    stickersTab->setText(tr("tab.stickers"));
    emojiTab->setText(tr("tab.emoji"));
    emojiTab->setChecked(true);

    modeRow->setVisible(false);
    layout->addWidget(modeRow);

    connect(stickersTab, &QPushButton::clicked, this, [this] { setMode(Mode::Stickers); });
    connect(emojiTab, &QPushButton::clicked, this, [this] { setMode(Mode::Emoji); });

    searchEdit = new QLineEdit(this);
    searchEdit->setObjectName("emojiSearchEdit");
    searchEdit->setPlaceholderText(tr("placeholder.searchEmojis"));
    searchEdit->setClearButtonEnabled(true);
    layout->addWidget(searchEdit);

    auto *body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(4);

    rail = new EmojiRail(this);
    grid = new EmojiGrid(this);

    body->addWidget(rail);
    body->addWidget(grid, 1);
    layout->addLayout(body, 1);

    auto *previewRow = new QWidget(this);
    previewRow->setObjectName("emojiPreview");
    previewRow->setAttribute(Qt::WA_StyledBackground, true);

    auto *previewLayout = new QHBoxLayout(previewRow);
    previewLayout->setContentsMargins(10, 6, 10, 6);
    previewLayout->setSpacing(10);

    previewIcon = new QLabel(previewRow);
    previewIcon->setFixedSize(kPreview, kPreview);
    previewIcon->setAlignment(Qt::AlignCenter);

    previewName = new QLabel(previewRow);
    previewName->setObjectName("emojiPreviewName");
    previewName->setTextFormat(Qt::PlainText);

    previewLayout->addWidget(previewIcon);
    previewLayout->addWidget(previewName, 1);
    layout->addWidget(previewRow);

    model = new EmojiModel(this);
    if (!model->loadFromJsonResource(jsonResourcePath)) {
        qWarning("EmojiPicker: failed to load emoji dataset from %s",
                 qPrintable(jsonResourcePath));
    }

    categories = model->orderedCategories();
    for (int row = 0; row < model->rowCount(); ++row)
        rowsOf[model->index(row, 0).data(EmojiModel::CategoryRole).toString()].append(row);

    connect(searchEdit, &QLineEdit::textChanged, this, &EmojiPicker::rebuild);

    // Enter takes the first of what was found.
    connect(searchEdit, &QLineEdit::returnPressed, this, [this] {
        if (const EmojiGrid::Item *first = grid->firstItem()) pick(*first);
    });

    connect(rail, &EmojiRail::chosen, grid, &EmojiGrid::scrollToSection);
    connect(grid, &EmojiGrid::currentSectionChanged, rail, &EmojiRail::setCurrent);
    connect(grid, &EmojiGrid::activated, this, &EmojiPicker::pick);
    connect(grid, &EmojiGrid::hovered, this, &EmojiPicker::preview);

    auto& catalog = synapsys::utils::ExpressionCatalog::instance();
    connect(&catalog, &synapsys::utils::ExpressionCatalog::changed, this, &EmojiPicker::rebuild);
    connect(&catalog, &synapsys::utils::ExpressionCatalog::framesAdvanced, grid->viewport(), [this] {
        if (isVisible()) grid->viewport()->update();
    });

    rebuild();
    fitSize();
}

void EmojiPicker::setStickersShown(bool shown) {
    if (stickersShown_ == shown) return;

    stickersShown_ = shown;
    modeRow->setVisible(shown);
    if (!shown && mode == Mode::Stickers) setMode(Mode::Emoji);
}

void EmojiPicker::setServer(const QString &name, const QString &iconBase64) {
    if (name == serverName_ && iconBase64 == serverIconBase64_) return;

    serverName_ = name;
    serverIconBase64_ = iconBase64;
    rebuild();
}

void EmojiPicker::setMode(Mode next) {
    (next == Mode::Stickers ? stickersTab : emojiTab)->setChecked(true);
    if (mode == next) return;

    mode = next;

    searchEdit->blockSignals(true);
    searchEdit->clear();
    searchEdit->blockSignals(false);
    searchEdit->setPlaceholderText(mode == Mode::Stickers ? tr("placeholder.searchStickers") : tr("placeholder.searchEmojis"));
    rebuild();
    searchEdit->setFocus();
}

void EmojiPicker::rebuild() {
    using Kind = synapsys::model::expressions::Kind;
    const QString query = searchEdit->text().trimmed().toLower();
    const auto matches = [&query](const QString &name) { return query.isEmpty() || name.toLower().contains(query); };

    QVector<EmojiGrid::Section> sections;
    QVector<EmojiRail::Entry> entries;
    const auto& catalog = synapsys::utils::ExpressionCatalog::instance();

    // The server's own first, under its name and icon.
    const bool stickers = mode == Mode::Stickers;
    EmojiGrid::Section mine{ serverTitle(), serverIcon(kHeadingIcon), {} };

    for (const auto &e : catalog.ofKind(stickers ? Kind::Sticker : Kind::Emoji))
        if (matches(e.name)) mine.items.append({ QString(), e.id, stickers, e.name });

    if (!mine.items.isEmpty()) {
        sections.append(mine);
        entries.append({ serverIcon(kRailIcon), QString(), mine.title });
    }

    if (stickers) {
        grid->setEmptyText(query.isEmpty() ? tr("label.noStickers") : tr("label.nothingFound"));
        rail->setEntries(entries);
        grid->setSections(sections, 0, kStickerColumns);
    } else {
        for (const QString &category : categories) {
            EmojiGrid::Section section{ categoryTitle(category), QPixmap(), {} };

            for (int row : rowsOf.value(category)) {
                const QModelIndex index = model->index(row, 0);
                const QStringList names = index.data(EmojiModel::KeywordsRole).toStringList();
                if (!query.isEmpty() && std::none_of(names.cbegin(), names.cend(), matches)) continue;
                section.items.append({ index.data(EmojiModel::GlyphRole).toString(), 0, false, names.value(0) });
            }

            if (section.items.isEmpty()) continue;
            entries.append({ QPixmap(), categoryIcon(category), section.title });
            sections.append(std::move(section));
        }
        grid->setEmptyText(tr("label.nothingFound"));
        rail->setEntries(entries);
        grid->setSections(sections, kCell);
    }

    rail->setCurrent(sections.isEmpty() ? -1 : 0);
    if (const EmojiGrid::Item *first = grid->firstItem()) preview(*first);
    else { previewIcon->clear(); previewName->clear(); }
}

void EmojiPicker::pick(const EmojiGrid::Item &item) {
    if (item.customId == 0) emit emojiSelected(item.glyph);
    else if (item.sticker) emit stickerSelected(item.customId);
    else emit customEmojiSelected(item.customId);
}

void EmojiPicker::preview(const EmojiGrid::Item &item) {
    if (item.customId != 0) {
        previewIcon->setPixmap(synapsys::utils::ExpressionCatalog::instance().picture(item.customId, kPreview, devicePixelRatioF(), item.sticker));
    } else {
        previewIcon->setPixmap(glyphPixmap(item.glyph, kPreview));
    }
    previewName->setText(QLatin1Char(':') + item.name + QLatin1Char(':'));
}

void EmojiPicker::fitSize() {
    ensurePolished();
    const QMargins m = layout()->contentsMargins();
    setFixedSize(m.left() + m.right() + rail->sizeHint().width() + 4 + grid->widthFor(kColumns, kCell), kHeight);
}

QString EmojiPicker::serverTitle() const {
    return serverName_.isEmpty() ? tr("label.serverEmoji") : serverName_;
}

QPixmap EmojiPicker::serverIcon(int edge) const {
    return MemberItemDelegate::avatarFor(serverTitle(), serverIconBase64_, edge, QColor(), QColor());
}

QPixmap EmojiPicker::glyphPixmap(const QString &glyph, int edge) const {
    const qreal ratio = devicePixelRatioF();
    QPixmap pixmap(QSize(edge, edge) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);

    QFont font = EmojiFont::font(18);
    font.setPixelSize(qRound(edge * 0.8));
    painter.setFont(font);
    painter.drawText(QRect(0, 0, edge, edge), Qt::AlignCenter, glyph);
    return pixmap;
}

namespace {
    /** @brief One of the dataset's groups: how it is headed, and its icon on the rail. */
    struct CategoryLook {
        const char *title; ///< Translation key.
        const char *icon;  ///< Resource path.
    };

    const QHash<QString, CategoryLook> &categoryLooks() {
        static const QHash<QString, CategoryLook> looks = {
            { QStringLiteral("Smileys & Emotion"), { QT_TRANSLATE_NOOP("EmojiPicker", "category.smileys"),    ":/icons/assets/icons/react.svg" } },
            { QStringLiteral("People & Body"),     { QT_TRANSLATE_NOOP("EmojiPicker", "category.people"),     ":/icons/assets/icons/emoji-categories/people.svg" } },
            { QStringLiteral("Animals & Nature"),  { QT_TRANSLATE_NOOP("EmojiPicker", "category.nature"),     ":/icons/assets/icons/emoji-categories/nature.svg" } },
            { QStringLiteral("Food & Drink"),      { QT_TRANSLATE_NOOP("EmojiPicker", "category.food"),       ":/icons/assets/icons/emoji-categories/food.svg" } },
            { QStringLiteral("Travel & Places"),   { QT_TRANSLATE_NOOP("EmojiPicker", "category.travel"),     ":/icons/assets/icons/emoji-categories/travel.svg" } },
            { QStringLiteral("Activities"),        { QT_TRANSLATE_NOOP("EmojiPicker", "category.activities"), ":/icons/assets/icons/emoji-categories/activities.svg" } },
            { QStringLiteral("Objects"),           { QT_TRANSLATE_NOOP("EmojiPicker", "category.objects"),    ":/icons/assets/icons/emoji-categories/objects.svg" } },
            { QStringLiteral("Symbols"),           { QT_TRANSLATE_NOOP("EmojiPicker", "category.symbols"),    ":/icons/assets/icons/emoji-categories/symbols.svg" } },
            { QStringLiteral("Flags"),             { QT_TRANSLATE_NOOP("EmojiPicker", "category.flags"),      ":/icons/assets/icons/emoji-categories/flags.svg" } },
        };
        return looks;
    }
}

QString EmojiPicker::categoryTitle(const QString &category) {
    // The dataset's groups, headed in the language of the interface.
    const auto it = categoryLooks().constFind(category);
    return it == categoryLooks().constEnd() ? category : tr(it->title);
}

QString EmojiPicker::categoryIcon(const QString &category) {
    // A group the dataset adds later is shown by the smiley until it has its own.
    const auto it = categoryLooks().constFind(category);
    return QLatin1String(it == categoryLooks().constEnd() ? ":/icons/assets/icons/react.svg" : it->icon);
}

void EmojiPicker::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::StyleChange) fitSize();

    if (event->type() == QEvent::LanguageChange) {
        stickersTab->setText(tr("tab.stickers"));
        emojiTab->setText(tr("tab.emoji"));
        searchEdit->setPlaceholderText(mode == Mode::Stickers ? tr("placeholder.searchStickers") : tr("placeholder.searchEmojis"));
        rebuild();
    }
}

void EmojiPicker::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    searchEdit->setFocus();
}

void EmojiPicker::hideEvent(QHideEvent *event) {
    QWidget::hideEvent(event);
    if (searchEdit->text().isEmpty()) grid->scrollToSection(0);
    else searchEdit->clear();   // which rebuilds, from the top
}

void EmojiPicker::paintEvent(QPaintEvent *event) {
    // A translucent window skips the styled background, so it is drawn here.
    QStyleOption option;
    option.initFrom(this);

    QPainter painter(this);
    style()->drawPrimitive(QStyle::PE_Widget, &option, &painter, this);
    QWidget::paintEvent(event);
}
