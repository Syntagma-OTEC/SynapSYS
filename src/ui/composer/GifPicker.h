/**
 * @file GifPicker.h
 * @brief The GIF picker: favourites, trending, and search through KLIPY.
 * @author SashexSRB
 */

#pragma once

#include <QSize>
#include <QString>
#include <QVector>
#include "src/ui/base/popups/PickerPopup.h"

class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QTimer;
class GifGrid;

namespace synapsys::network { class GifService; }

/** @brief A popup for finding a GIF, and starring the ones worth keeping. */
class GifPicker : public synapsys::ui::PickerPopup {
    Q_OBJECT

public:
    /** @brief A GIF that was picked. */
    struct Choice {
        bool    favorite = false; ///< From favourites, so its file is already here.
        QString key;              ///< Favourite hash, or KLIPY id.
        QString name;             ///< File name to send it under.
        QSize   size;             ///< In pixels.
    };

    /** @brief Builds the picker, hidden. */
    explicit GifPicker(synapsys::network::GifService* gifs, QWidget* parent = nullptr);

    /** @brief Shows the picker above a widget, right-aligned with it. */
    void popUp(QWidget* anchor);

signals:
    /** @brief A GIF was clicked, to be sent. */
    void chosen(const GifPicker::Choice& choice);

protected:
    void keyPressEvent(QKeyEvent* e) override;

private:
    enum class Mode { Favorites, Trending, Search };

    /** @brief Switches what the grid shows, starting over from the first page. */
    void setMode(Mode mode);

    /** @brief Asks for the next page of trending or search results. */
    void loadMore();

    /** @brief Fills the grid from the favourites store. */
    void showFavorites();

    /** @brief Shows a line in place of the grid, or hides it when empty. */
    void setStatus(const QString& text);

    /** @brief Credits KLIPY, in the search box and below the grid, only when the server uses it. */
    void applyAvailability();

    /** @brief Stars or unstars a GIF; a search result is fetched whole first. */
    void toggleFavorite(int tile);

    synapsys::network::GifService* gifs_;
    QPushButton* favoritesChip_ = nullptr;
    QPushButton* trendingChip_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    GifGrid* grid_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* attribution_ = nullptr;
    QTimer* debounce_ = nullptr;

    Mode mode_ = Mode::Favorites;
    QString query_;
    QString pendingRef_;
    int page_ = 0;
    bool hasNext_ = false;
    QVector<QString> favoriting_;   ///< KLIPY ids fetched whole to be starred.
};
