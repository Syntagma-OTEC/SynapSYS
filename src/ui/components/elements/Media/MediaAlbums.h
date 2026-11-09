/**
 * @file MediaAlbums.h
 * @brief A media channel's albums: their cards, and one album open as a list of its items.
 * @author SashexSRB
 *
 * What an album is called comes opened from the controller; what it holds
 * comes as the gallery's own items. Nothing here changes anything: every
 * button only asks, and the controller asks the server.
 */

#pragma once

#include "src/ui/components/elements/Media/MediaView.h"

#include <QFrame>
#include <QPointer>
#include <QVector>
#include <QWidget>

class ElidedLabel;
class QGridLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;
class MediaAlbumCover;

/** @brief An album as its card and its page show it. */
struct MediaAlbum {
    QString id;
    QString name;           ///< Opened; a stand-in where it cannot be.
    QString maker;          ///< Who made it, by name.
    quint64 makerId = 0;
    QString coverId;        ///< An item in it, or a picture of the channel; empty for none.
    synapsys::utils::MessageMarkup::Attachment cover;   ///< The picture it is shown by; an empty id for its gradient.
    int count = 0;
    int pictures = 0;
    int videos = 0;
    int sounds = 0;
    int links = 0;
};

/**
 * @class MediaAlbumGrid
 * @brief Cards for albums, and one to make a new album; in rows filling the width, or in one row.
 */
class MediaAlbumGrid : public QWidget {
    Q_OBJECT
public:
    /** @param oneRow Only as many as fit in one row: under an album, for the others. */
    explicit MediaAlbumGrid(bool oneRow, QWidget* parent = nullptr);

    /** @brief The albums shown, and whether the card that makes one is offered. */
    void setAlbums(const QVector<MediaAlbum>& albums, bool mayCreate);

signals:
    void albumActivated(const QString& albumId);
    void newRequested();

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void rebuild();

    bool oneRow_;
    QVector<MediaAlbum> albums_;
    bool mayCreate_ = false;
    int columns_ = 0;
    QGridLayout* grid_ = nullptr;
};

/**
 * @class MediaAlbumPage
 * @brief One album: its pictures, name and buttons, its items in order, and the other albums under it.
 */
class MediaAlbumPage : public QWidget {
    Q_OBJECT
public:
    explicit MediaAlbumPage(QWidget* parent = nullptr);

    /**
     * @brief Shows an album.
     * @param album It.
     * @param items Its items in order, as the gallery's.
     * @param mayEdit Whether this account may change it.
     * @param mayAdd Whether it may add items to it too.
     */
    void setAlbum(const MediaAlbum& album, const QVector<MediaView::Item>& items, bool mayEdit, bool mayAdd);

    /** @brief The others, for the row under it. */
    void setOthers(const QVector<MediaAlbum>& others, bool mayCreate);

    /** @brief Which item plays in the dock, for its row's mark. */
    void setPlaying(const QString& itemId);

    /** @return The album shown; empty for none. */
    QString albumId() const { return album_.id; }

signals:
    void backRequested();
    void playAllRequested();
    void shuffleRequested();
    void itemActivated(const QString& itemId);
    void itemMenuRequested(const QString& itemId, const QPoint& at);
    void addRequested();
    void coverRequested(const QPoint& at);
    void renameRequested();
    void deleteRequested();
    void albumActivated(const QString& albumId);
    void newRequested();

protected:
    /** @brief The mosaic goes where the name and buttons need its room. */
    void resizeEvent(QResizeEvent* event) override;

private:
    void rebuildRows();

    /** @brief Row @p n as it is now: marked while it plays, its number otherwise. */
    void markRow(int n);

    /** @brief The other albums' row, where there are any and there is the height for it. */
    void fitOthers();

    MediaAlbum album_;
    QVector<MediaView::Item> items_;
    QString playing_;
    bool mayEdit_ = false;
    bool anyOthers_ = false;

    MediaAlbumCover* mosaic_ = nullptr;
    ElidedLabel* name_ = nullptr;
    ElidedLabel* meta_ = nullptr;
    QPushButton* playAll_ = nullptr;
    QPushButton* shuffle_ = nullptr;
    QPushButton* add_ = nullptr;
    QPushButton* cover_ = nullptr;
    QPushButton* rename_ = nullptr;
    QPushButton* delete_ = nullptr;
    QLabel* empty_ = nullptr;
    QVBoxLayout* rows_ = nullptr;
    QVector<QPointer<QWidget>> rowBoxes_;   ///< Each row, and the label of its place, in the order of items_.
    QVector<QPointer<QLabel>> places_;
    QLabel* othersHead_ = nullptr;
    MediaAlbumGrid* others_ = nullptr;
};
