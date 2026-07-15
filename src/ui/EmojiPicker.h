/**
 * @file EmojiPicker.h
 * @brief Widget for browsing and selecting emojis from categorized tabs.
 * @author SashexSRB
 *
 * EmojiPicker displays emojis in a QTabWidget, allowing filtering via a search bar.
 * Each emoji is represented by an SVG rendered into a QPushButton.
 */

#pragma once

#include <QWidget>
#include <QTabWidget>
#include <QLineEdit>
#include <QPushButton>
#include <QGridLayout>
#include <QVBoxLayout>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QFile>
#include <QVector>
#include <QIcon>
#include <QSvgRenderer>
#include <QPixmap>
#include <QPainter>
#include <QVector>

/**
 * @struct EmojiEntry
 * @brief Represents a single emoji with a shortcode and SVG path.
 */
struct EmojiEntry {
    QString shortcode;  ///< Text shortcode, e.g., ":smile:"
    QString svgPath;    ///< File path to the SVG asset.
};

/**
 * @class EmojiPicker
 * @brief Widget to browse and select emojis organized into categories.
 *
 * Provides a searchable interface where emojis are displayed in tabbed categories.
 * Emits a signal when an emoji is selected.
 */
class EmojiPicker : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Constructs the emoji picker widget.
     * @param parent Optional parent widget.
     */
    explicit EmojiPicker(QWidget *parent = nullptr);

signals:
    /**
     * @brief Emitted when an emoji is selected by the user.
     * @param shortcode The shortcode of the selected emoji.
     */
    void emojiSelected(const QString &shortcode);

private slots:
    /**
     * @brief Filters visible emojis based on search text.
     * @param text Text to filter emojis by shortcode.
     */
    void filterEmojis(const QString &text);

private:
    /**
     * @brief Builds the category tabs and populates them with emoji buttons.
     */
    void buildTabs();

    /** @brief Tab widget holding categories. */
    QTabWidget *tabs;

    /** @brief Icons for each tab/category. */
    QMap<QString, QIcon> tabIcons;

    /** @brief Text input for filtering emojis. */
    QLineEdit *searchEdit;

    /** @brief All emoji buttons for easy filtering. */
    QVector<QPushButton*> allButtons;

    /** @brief Loaded emoji JSON. */
    QJsonDocument jsonDoc;

    /**
     * @struct Category
     * @brief Represents a category of emojis.
     */
    struct Category {
        QString name;               ///< Category name
        QList<EmojiEntry> emojis;   ///< Emojis in the category.
    };

    /** @brief All categories with emojis. */
    QVector<Category> categories;
};
