/**
* @file EmojiPicker.h
 * @brief Widget for browsing and selecting emojis via system-rendered glyphs.
 * @author SashexSRB
 *
 * A grid of emoji with a category tab bar and a search box that cuts across
 * every category. Glyphs are painted with the system emoji font rather than
 * shipped as individual assets.
 */

#pragma once

#include <QWidget>
#include "src/ui/components/elements/CenteredIconTabBar/CenteredIconTabBar.h"
#include <QListView>
#include <QLineEdit>
#include <QVBoxLayout>
#include <QString>
#include <QStringList>

class EmojiModel;
class EmojiFilterProxy;

/**
 * @class EmojiPicker
 * @brief The popup the user picks an emoji from.
 */
class EmojiPicker : public QWidget {
    Q_OBJECT

public:
    /**
     * @brief Builds the picker and loads the dataset.
     * @param parent Parent widget.
     * @param jsonResourcePath Qt resource path to the emoji dataset JSON.
     */
    explicit EmojiPicker(QWidget *parent = nullptr,
                          const QString &jsonResourcePath = ":/jsonResources/assets/emojis.json");

    /** @brief Whether the server's stickers are offered too, after its emoji: in the composer, not for a reaction. */
    void setStickersShown(bool shown);

    signals:
        /**
         * @brief The user clicked an emoji.
         * @param glyph The Unicode character or characters, ready to insert.
         */
        void emojiSelected(const QString &glyph);

        /** @brief One of the server's emoji was chosen. */
        void customEmojiSelected(quint64 id);

        /** @brief One of the server's stickers was chosen; see setStickersShown(). */
        void stickerSelected(quint64 id);

private slots:
    /**
     * @brief Narrows the grid to the search text.
     * @param text What the user typed.
     */
    void onSearchTextChanged(const QString &text);

    /**
     * @brief Narrows the grid to one category.
     * @param index The tab that was selected.
     */
    void onTabChanged(int index);

    /**
     * @brief Emits the clicked emoji and closes the popup.
     * @param index The emoji that was clicked.
     */
    void onItemClicked(const QModelIndex &index);

protected:
    /**
     * @brief Refits the width when the theme changes, which can resize the tabs.
     * @param event The change event.
     */
    void changeEvent(QEvent *event) override;

    /**
     * @brief Paints the theme's rounded card, which a translucent window leaves out.
     * @param event The paint event.
     */
    void paintEvent(QPaintEvent *event) override;

private:
    /** @brief Makes the picker exactly as wide as its row of category tabs. */
    void fitToCategories();

    /** @brief Takes the server's emoji from the catalog, first among the categories. */
    void refreshServerEmoji();

    /** @brief Builds one tab per category, each with a representative glyph. */
    void buildTabBar();

    /**
     * @brief Draws one glyph into an icon for its category tab.
     * @param glyph The glyph to render.
     * @return The icon.
     */
    QIcon renderTabIcon(const QString &glyph) const;

    /** @brief The search box above the grid. */
    QLineEdit *searchEdit = nullptr;

    /** @brief The category tabs. */
    CenteredIconTabBar *tabBar = nullptr;

    /** @brief The grid of emoji. */
    QListView *view = nullptr;

    /** @brief Every emoji in the dataset. */
    EmojiModel *model = nullptr;

    /** @brief Narrows the model to the current category or search. */
    EmojiFilterProxy *proxy = nullptr;

    /** @brief Category names, in tab order. */
    QStringList categories;
    bool stickersShown_ = false;
};