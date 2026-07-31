/**
* @file EmojiPicker.h
 * @brief Widget for browsing and selecting emojis via system-rendered glyphs.
 * @author SashexSRB
 *
 * EmojiPicker displays emojis in a QListView backed by an EmojiModel and
 * EmojiFilterProxy, with a QTabBar for category selection and a search box
 * that filters across all categories. Glyphs are painted with the system
 * emoji font rather than loaded as individual SVG assets.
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

class EmojiPicker : public QWidget {
    Q_OBJECT

public:
    /**
     * @brief Constructs the emoji picker widget.
     * @param parent Optional parent widget.
     * @param jsonResourcePath Qt resource path to the emoji dataset JSON.
     */
    explicit EmojiPicker(QWidget *parent = nullptr,
                          const QString &jsonResourcePath = ":/jsonResources/assets/emojis.json");

    signals:
        /**
         * @brief Emitted when the user clicks an emoji.
         * @param glyph The actual Unicode emoji character(s) selected, ready to insert directly.
         */
        void emojiSelected(const QString &glyph);

private slots:
    void onSearchTextChanged(const QString &text);
    void onTabChanged(int index);
    void onItemClicked(const QModelIndex &index);

private:
    void buildTabBar();
    QIcon renderTabIcon(const QString &glyph) const;

    QLineEdit *searchEdit = nullptr;
    CenteredIconTabBar *tabBar = nullptr;
    QListView *view = nullptr;

    EmojiModel *model = nullptr;
    EmojiFilterProxy *proxy = nullptr;

    QStringList categories;
};