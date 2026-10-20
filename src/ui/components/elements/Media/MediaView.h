/**
 * @file MediaView.h
 * @brief What a media channel shows in the middle: its gallery, and one item open in a viewer.
 * @author SashexSRB
 *
 * The gallery is a grid of tiles, all of the channel's items or one kind of
 * them, newest first, more coming as it is scrolled to its end. An item
 * opens in the viewer, inside the channel: back to the gallery, its title
 * and who added it, the item itself, its reactions and comments, and a strip
 * of the other items. A picture is shown whole and opens at full size; a
 * video shows its poster until it is played, then plays here, or popped out
 * into a window of its own; a link is its preview's card, and opens in the
 * browser after the usual question. What to show comes from the controller;
 * what is done here is only asked for, apart from playing.
 */

#pragma once

#include "src/model/Message.h"
#include "src/utils/MessageMarkup.h"

#include <QHash>
#include <QPointer>
#include <QString>
#include <QVector>
#include <QWidget>

class QButtonGroup;
class QLabel;
class QListWidget;
class QPushButton;
class QStackedWidget;
class MediaPictureStage;
class MediaReactions;
class MediaTileList;
class VideoPlayer;
class VideoPlayerDialog;

/**
 * @class MediaView
 * @brief A media channel's gallery and viewer.
 */
class MediaView : public QWidget {
    Q_OBJECT
public:
    /** @brief What an item is. */
    enum class Kind { Picture, Video, Link };

    /** @brief An item as a tile and the viewer show it. */
    struct Item {
        QString id;
        Kind kind = Kind::Picture;
        QString title;
        QString meta;                                           ///< Under the title: who added it, how long, how large.
        synapsys::utils::MessageMarkup::Attachment picture;     ///< The picture; a video's poster; a link's picture.
        synapsys::utils::MessageMarkup::FileAttachment video;   ///< A video.
        synapsys::utils::MessageMarkup::LinkPreview link;       ///< A link.
        QVector<synapsys::model::Reaction> reactions;
        QString threadId;
        int comments = 0;
        bool mayChange = false;                                 ///< Its title edited or it deleted, by this account.
    };

    explicit MediaView(QWidget* parent = nullptr);
    ~MediaView() override;

    /** @brief The items the gallery shows, in order, and whether there are more to come. */
    void setItems(const QVector<Item>& items, bool more);

    /** @brief One item changed: its title, reactions or comments. The viewer shows it at once if it is open. */
    void updateItem(const Item& item);

    /** @brief The gallery, with nothing open; a player in it stops. */
    void showGallery();

    /** @brief Opens an item in the viewer. */
    void openItem(const QString& itemId);

    /** @return The item open in the viewer; empty for none. */
    QString openItemId() const { return open_; }

    /** @brief Words in place of the gallery's tiles: why there are none to show. Empty shows the tiles. */
    void showMessage(const QString& words);

    /** @brief The filter the gallery shows as chosen: 0 all, 1 pictures, 2 videos, 3 links. */
    void setFilter(int filter);

    /** @brief A line beside the filters: what is being uploaded. Empty for none. */
    void setStatus(const QString& words);

    /** @brief Offers reacting and commenting, or not. */
    void setCanReact(bool canReact);

    /** @brief Whose account this is, to tell its own reactions. */
    void setOwnUserId(quint64 userId) { me_ = userId; }

    /** @brief Stops and lets go of every player, as at the end of a login. */
    void clear();

signals:
    /** @brief Another filter was chosen: 0 all, 1 pictures, 2 videos, 3 links. */
    void filterChanged(int filter);

    /** @brief The gallery was scrolled to its end, and there are more. */
    void moreWanted();

    /** @brief An item was clicked, in the gallery or the strip. */
    void itemActivated(const QString& itemId);

    /** @brief "Gallery" was clicked. */
    void backRequested();

    /** @brief A link's card was clicked through. */
    void linkOpenRequested(const QString& url, const QString& title);

    /** @brief One of the item's reactions was clicked: @p on is whether this account's is to be added. */
    void reactionToggled(const QString& itemId, const QString& key, bool on);

    /** @brief The chip that adds a reaction was clicked, at @p anchor on the screen. */
    void reactionPickerRequested(const QString& itemId, const QRect& anchor);

    /** @brief The item's comments were asked for. */
    void commentsRequested(const QString& itemId);

    /** @brief The item's menu was asked for, at @p at on the screen. */
    void menuRequested(const QString& itemId, const QPoint& at);

protected:
    /** @return As short as the viewer gets with its strip folded away, so a short window can fit it. */
    QSize minimumSizeHint() const override;

    /** @brief Folds the strip away, or brings it back, for the height there is. */
    void resizeEvent(QResizeEvent* event) override;

private:
    /** @brief The strip, a link's description and the pictures' least height, for how tall the view is. */
    void fitToHeight();

    /** @brief Shows the open item in the viewer, as it stands now. */
    void showOpen();

    /** @brief The video, played here in place of its poster. */
    void play();

    /** @brief The video playing here, moved into a window of its own; or back from there. */
    void popOut();
    void bringBack();

    /** @brief Notices the window a video went to closing. */
    void watchPopped();

    /** @brief Lets go of the player here; one popped out keeps playing. */
    void dropPlayer();

    /** @brief The tiles of the gallery and the strip, drawn again as they are. */
    void refreshTiles();

    const Item* itemById(const QString& id) const;

    QStackedWidget* pages_ = nullptr;

    // The gallery.
    QWidget*       gallery_ = nullptr;
    QButtonGroup*  filters_ = nullptr;
    QLabel*        status_ = nullptr;
    QStackedWidget* galleryBody_ = nullptr;
    MediaTileList* grid_ = nullptr;
    QLabel*        message_ = nullptr;

    // The viewer.
    QWidget*        viewer_ = nullptr;
    QLabel*         title_ = nullptr;
    QLabel*         meta_ = nullptr;
    QPushButton*    menu_ = nullptr;
    QPushButton*    popOut_ = nullptr;
    QStackedWidget* stage_ = nullptr;
    MediaPictureStage* picture_ = nullptr;
    QWidget*        poster_ = nullptr;
    MediaPictureStage* posterPicture_ = nullptr;
    QWidget*        playerPage_ = nullptr;
    QWidget*        poppedPage_ = nullptr;
    QWidget*        linkCard_ = nullptr;
    MediaPictureStage* linkPicture_ = nullptr;
    QLabel*         linkSite_ = nullptr;
    QLabel*         linkTitle_ = nullptr;
    QLabel*         linkDescription_ = nullptr;
    MediaReactions* reactions_ = nullptr;
    QPushButton*    comments_ = nullptr;
    MediaTileList*  strip_ = nullptr;

    QVector<Item> items_;
    QHash<QString, int> rows_;
    QString open_;
    bool more_ = false;
    bool roomy_ = true;   ///< Tall enough for the strip and a link's description; see fitToHeight().
    bool canReact_ = false;
    quint64 me_ = 0;

    /** @brief The video playing here, and the window one went to. */
    QPointer<VideoPlayer> player_;
    QPointer<VideoPlayerDialog> popped_;
    QString poppedId_;
};
