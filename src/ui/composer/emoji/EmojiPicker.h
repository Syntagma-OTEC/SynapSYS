/**
* @file EmojiPicker.h
 * @brief The popup emoji and stickers are picked from.
 * @author SashexSRB
 *
 * At the top a switch between stickers and emoji, where stickers are
 * offered at all; under it a search across everything of that kind. Down
 * the left a column of the sections, the server's own first under its icon;
 * beside it every section in one scrolling grid, under its heading. Along
 * the bottom whatever the pointer is on, larger, with its name.
 *
 * Written emoji are painted with the system emoji font rather than shipped
 * as individual pictures.
 */

#pragma once

#include "EmojiGrid.h"

#include <QHash>
#include <QPixmap>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

class EmojiModel;
class EmojiRail;
class QLabel;
class QLineEdit;
class QPushButton;

/**
 * @class EmojiPicker
 * @brief The popup the user picks an emoji or a sticker from.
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

    /** @brief Whether the server's stickers are offered too, behind the switch: in the composer, not for a reaction. */
    void setStickersShown(bool shown);

    /**
     * @brief The server whose emoji these are, to head them with.
     * @param name Its name.
     * @param iconBase64 Its icon as base64; empty for its initial instead.
     */
    void setServer(const QString &name, const QString &iconBase64);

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

protected:
    /** @brief Refits the size when the theme changes. */
    void changeEvent(QEvent *event) override;

    /** @brief Paints the theme's rounded card, which a translucent window leaves out. */
    void paintEvent(QPaintEvent *event) override;

    /** @brief Puts the cursor in the search. */
    void showEvent(QShowEvent *event) override;

    /** @brief Starts afresh the next time: no search, from the top. */
    void hideEvent(QHideEvent *event) override;

private:
    enum class Mode { Emoji, Stickers };

    /** @brief Shows emoji or stickers. */
    void setMode(Mode mode);

    /** @brief Fills the rail and the grid again, for the mode and the search. */
    void rebuild();

    /** @brief Emits what was picked. */
    void pick(const EmojiGrid::Item &item);

    /** @brief Shows @p item along the bottom. */
    void preview(const EmojiGrid::Item &item);

    /** @brief Fits the size to the grid's columns, with the theme applied. */
    void fitSize();

    /** @return The heading of the server's own: its name. */
    QString serverTitle() const;

    /** @return The server's icon, round, @p edge across. */
    QPixmap serverIcon(int edge) const;

    /** @return @p glyph drawn @p edge across, for the preview. */
    QPixmap glyphPixmap(const QString &glyph, int edge) const;

    /** @return A category of the dataset, as it is headed. */
    static QString categoryTitle(const QString &category);

    /** @return The resource path of a category's icon on the rail. */
    static QString categoryIcon(const QString &category);

    QWidget     *modeRow = nullptr;
    QPushButton *stickersTab = nullptr;
    QPushButton *emojiTab = nullptr;
    QLineEdit   *searchEdit = nullptr;
    EmojiRail   *rail = nullptr;
    EmojiGrid   *grid = nullptr;
    QLabel      *previewIcon = nullptr;
    QLabel      *previewName = nullptr;

    /** @brief Every written emoji in the dataset. */
    EmojiModel *model = nullptr;

    /** @brief The dataset's categories, in order, each with its rows. */
    QStringList categories;
    QHash<QString, QVector<int>> rowsOf;

    Mode mode = Mode::Emoji;
    bool stickersShown_ = false;
    QString serverName_;
    QString serverIconBase64_;
};
