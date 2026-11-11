#include "MediaView.h"
#include "src/ui/BoldSafe.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/CurrentPageStack.h"
#include "src/ui/components/elements/Media/CoverArt.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/dialogs/ImageViewerDialog.h"
#include "src/ui/components/dialogs/VideoPlayerDialog.h"
#include "src/ui/components/elements/Attachments/FileGlyph.h"
#include "src/ui/components/elements/Attachments/VideoPlayer.h"
#include "src/ui/components/elements/Media/MediaAlbums.h"
#include "src/ui/components/elements/Media/MediaDock.h"
#include "src/ui/components/elements/Media/SoundQueue.h"
#include "src/utils/AttachmentImages.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollBar>
#include <QStyle>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

using synapsys::utils::AttachmentImages;
using synapsys::utils::MessageMarkup::Attachment;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("MediaView", key); }

    constexpr int kIdRole = Qt::UserRole + 1;

    /** @brief The gallery's tiles: never narrower than this, and as tall as a picture four by three. */
    constexpr int kTileMinWidth = 170;
    constexpr int kTileGap = 10;

    /** @brief The strip's tiles, under the viewer: sharing its width, within these. */
    constexpr int kStripTileMinWidth = 110;
    constexpr int kStripTileWidth = 220;
    constexpr int kStripHeight = 92;

    /** @brief A reaction's chip, as messages have them. */
    constexpr int kChipHeight = 24;
    constexpr int kChipEmoji = 16;

    /** @brief From this height the viewer has its strip and a link's description; under it they fold away. */
    constexpr int kRoomyHeight = 520;

    /** @brief The least the view asks for while it has room: about what the viewer needs with those folded away. */
    constexpr int kShortHeight = 260;

    /** @brief The least height of a picture on the stage, with room and without. */
    constexpr int kStageMinimum = 120;
    constexpr int kStageMinimumShort = 60;

    const QLatin1String kPlayIcon(":/icons/assets/icons/media/play.svg");
    const QLatin1String kPauseIcon(":/icons/assets/icons/pause.svg");
    const QLatin1String kExternalIcon(":/icons/assets/icons/media/external.svg");
    const QLatin1String kBackIcon(":/icons/assets/icons/media/back.svg");
    const QLatin1String kPictureIcon(":/icons/assets/icons/media/picture.svg");
    const QLatin1String kWaveIcon(":/icons/assets/icons/media/wave.svg");
    const QLatin1String kReactIcon(":/icons/assets/icons/react.svg");
    const QLatin1String kMoreIcon(":/icons/assets/icons/more.svg");

    QColor themed(const char* role, const QColor& fallback = QColor(Qt::gray)) {
        const QColor c = synapsys::theme::ThemeColors::instance().color(QLatin1String(role));
        return c.isValid() ? c : fallback;
    }

    QPushButton* outlinedButton(const QString& words, const QString& icon, QWidget* parent) {
        auto* b = new QPushButton(words, parent);
        b->setObjectName(QStringLiteral("mediaOutlined"));
        b->setCursor(Qt::PointingHandCursor);
        if (!icon.isEmpty()) {
            b->setIcon(QIcon(UiMessageDelegate::tintedIcon(icon, 15, themed("text-primary"))));
            b->setIconSize(QSize(15, 15));
        }
        return b;
    }

    QLabel* plainLabel(const QString& words, const char* objectName, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        return l;
    }

    /** @return The size a picture of @p a is drawn at to fill @p box, cut to it, or to fit inside it whole. */
    QSize pictureSize(const Attachment& a, const QSize& box, bool fill) {
        const QSize natural(std::max(1, a.width), std::max(1, a.height));
        return natural.scaled(box, fill ? Qt::KeepAspectRatioByExpanding : Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    }
}

/**
 * @class MediaPictureStage
 * @brief One picture, shown whole in the room it has, on the stage's dark ground.
 */
class MediaPictureStage : public QWidget {
public:
    explicit MediaPictureStage(QWidget* parent) : QWidget(parent) {
        setMinimumHeight(kStageMinimum);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

        QObject::connect(&AttachmentImages::instance(), &AttachmentImages::changed, this, [this](const QString& id) {
            if (id == picture_.id) update();
        });
    }

    void setPicture(const Attachment& picture) {
        picture_ = picture;
        update();
    }

    /** @brief A play mark over the picture, for a video's poster or a sound's cover. */
    void setPlayMark(bool on) { playMark_ = on; update(); }

    /** @brief The glyph shown with no picture: a picture's, or a sound's. */
    void setGlyph(const QString& icon) { glyph_ = icon; update(); }

    /** @brief With no picture, its gradient instead of the glyph: a sound's own, by its file. */
    void setGradientSeed(const QString& seed) { seed_ = seed; update(); }

    /** @brief A sound's stage: whether it is the one in the dock, and whether it plays, for its glyph and its mark. */
    void setSoundState(bool current, bool playing) {
        current_ = current;
        playing_ = playing;
        update();
    }

    std::function<void()> onClick;

protected:
    void paintEvent(QPaintEvent*) override {
        // With reduce motion on, the picture moves while the pointer is over it.
        const synapsys::theme::DisplayPrefs::Play play(underMouse());

        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);

        QPainterPath ground;
        ground.addRoundedRect(QRectF(rect()), 8, 8);
        p.fillPath(ground, themed("bg-base"));
        p.setClipPath(ground);

        // The picture whole, in the middle; a glyph while it comes, or if it cannot.
        bool drawn = false;
        if (!picture_.id.isEmpty()) {
            const QSize shown = pictureSize(picture_, size(), false);
            const auto frame = AttachmentImages::instance().frameFor(picture_, shown, false);
            if (frame.state == AttachmentImages::State::Ready && !frame.pixmap.isNull()) {
                const QRect at(QPoint((width() - shown.width()) / 2, (height() - shown.height()) / 2), shown);
                p.drawPixmap(at, frame.pixmap);
                drawn = true;
            }
        }

        // No picture: its gradient, as a square cover would be.
        if (!drawn && !seed_.isEmpty()) {
            const int side = std::min(width(), height());
            const QRectF square((width() - side) / 2.0, (height() - side) / 2.0, side, side);
            QPainterPath round;
            round.addRoundedRect(square, 8, 8);
            p.save();
            p.setClipPath(round, Qt::IntersectClip);
            synapsys::ui::cover::paint(p, square, seed_);
            p.restore();
            drawn = true;
        }

        const bool sound = glyph_ != kPictureIcon;
        if (!drawn && (!playMark_ || sound)) {
            // A sound's glyph lights up while it is the one in the dock.
            const int glyph = sound ? 64 : 40;
            const int lift = playMark_ ? 84 : 0;
            p.drawPixmap(QRect((width() - glyph) / 2, (height() - glyph) / 2 - lift, glyph, glyph),
                         UiMessageDelegate::tintedIcon(glyph_, glyph, themed(sound && current_ ? "accent" : "text-faint")));
        }

        // A video's: the board's play mark, on a dark disc where there is a poster under it.
        // A sound's: always on a disc, and its pause mark while it plays.
        if (playMark_) {
            const int disc = 76;
            const QRectF circle((width() - disc) / 2.0, (height() - disc) / 2.0, disc, disc);
            const bool pointed = underMouse();
            if (drawn || sound) {
                QColor shade = themed(sound && !drawn ? (pointed ? "hover-surface" : "bg-elevated") : "bg-base");
                if (drawn) shade.setAlpha(170);
                p.setPen(sound && !drawn ? QPen(themed(pointed ? "border-hover" : "border"), 1) : QPen(Qt::NoPen));
                p.setBrush(shade);
                p.drawEllipse(circle);
            }

            const bool pause = sound && playing_;
            const int glyph = sound ? 40 : 56;
            p.drawPixmap(QRect((width() - glyph) / 2 + (pause ? 0 : glyph / 18), (height() - glyph) / 2, glyph, glyph),
                         UiMessageDelegate::tintedIcon(pause ? kPauseIcon : kPlayIcon, glyph,
                                                       themed(drawn || sound ? "text-bright" : "text-faint")));
        }
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()) && onClick) {
            // Later: what it does may take this widget away.
            QMetaObject::invokeMethod(this, [this] { if (onClick) onClick(); }, Qt::QueuedConnection);
        }
    }

    void enterEvent(QEnterEvent*) override {
        if (onClick) setCursor(Qt::PointingHandCursor);
        update();
    }
    void leaveEvent(QEvent*) override { update(); }

private:
    Attachment picture_;
    bool playMark_ = false;
    QString glyph_ = kPictureIcon;
    QString seed_;
    bool current_ = false;
    bool playing_ = false;
};

/**
 * @class MediaTileDelegate
 * @brief Draws an item as a tile: its picture filling it, its title along its foot, a mark for what it is.
 */
class MediaTileDelegate : public QStyledItemDelegate {
public:
    using Lookup = std::function<const MediaView::Item*(const QString&)>;

    MediaTileDelegate(Lookup lookup, const QString* current, const QString* playing, int gap, QObject* parent)
        : QStyledItemDelegate(parent), lookup_(std::move(lookup)), current_(current), playing_(playing), gap_(gap) {}

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const synapsys::theme::DisplayPrefs::Play play(option.state & QStyle::State_MouseOver);
        const MediaView::Item* item = lookup_(index.data(kIdRole).toString());
        if (!item) return;

        const QRect tile = option.rect.adjusted(0, 0, -gap_, -gap_);
        const bool current = (current_ && item->id == *current_) || (playing_ && item->id == *playing_);
        const bool pointed = option.state & QStyle::State_MouseOver;

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);

        QPainterPath shape;
        shape.addRoundedRect(QRectF(tile).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
        painter->fillPath(shape, themed("bg-elevated"));
        painter->setClipPath(shape);

        // Its picture, filling the tile and cut to it; a sound without one, its gradient.
        bool drawn = false;
        if (!item->picture.id.isEmpty()) {
            const QSize cover = pictureSize(item->picture, tile.size(), true);
            const auto frame = AttachmentImages::instance().frameFor(item->picture, cover, false);
            if (frame.state == AttachmentImages::State::Ready && !frame.pixmap.isNull()) {
                painter->drawPixmap(QRect(tile.center() - QPoint(cover.width() / 2, cover.height() / 2), cover), frame.pixmap);
                drawn = true;
            }
        }
        if (!drawn && item->kind == MediaView::Kind::Audio) {
            synapsys::ui::cover::paint(*painter, QRectF(tile), item->sound.id);
            drawn = true;
        }

        // What it is: a video's play mark always; a picture's or a link's glyph where it has no picture to show.
        const int glyph = 20;
        const QRect middle(tile.center().x() - glyph / 2, tile.center().y() - glyph / 2 - 8, glyph, glyph);
        if (item->kind == MediaView::Kind::Video) {
            if (drawn) {
                QColor shade = themed("bg-base");
                shade.setAlpha(170);
                painter->setPen(Qt::NoPen);
                painter->setBrush(shade);
                painter->drawEllipse(QRectF(middle).adjusted(-9, -9, 9, 9));
            }
            painter->drawPixmap(middle.translated(1, 0), UiMessageDelegate::tintedIcon(kPlayIcon, glyph, themed(drawn ? "text-bright" : "text-faint")));
        } else if (!drawn) {
            painter->drawPixmap(middle, UiMessageDelegate::tintedIcon(item->kind == MediaView::Kind::Link ? kExternalIcon : kPictureIcon,
                                                                     glyph, themed("text-faint")));
        }

        // A sound, on its cover or its gradient: its mark in a corner, so it is not taken for a picture.
        if (item->kind == MediaView::Kind::Audio && drawn) {
            const QRect badge(tile.left() + 6, tile.top() + 6, 20, 20);
            QColor shade = themed("bg-base");
            shade.setAlpha(200);
            painter->setPen(Qt::NoPen);
            painter->setBrush(shade);
            painter->drawRoundedRect(badge, 4, 4);
            painter->drawPixmap(badge.adjusted(3, 3, -3, -3), UiMessageDelegate::tintedIcon(kWaveIcon, 14, themed("text-bright")));
        }

        // A video's length, and a link's mark, in a corner.
        QFont small = option.font;
        small = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, small);
        const QFontMetrics sm(small);
        painter->setFont(small);

        const qint64 lengthMs = item->kind == MediaView::Kind::Video ? item->video.durationMs
                              : item->kind == MediaView::Kind::Audio ? item->sound.durationMs : 0;
        if (lengthMs > 0) {
            const QString length = FileGlyph::durationText(lengthMs);
            const QRect badge(tile.right() - sm.horizontalAdvance(length) - 14, tile.top() + 6, sm.horizontalAdvance(length) + 8, sm.height() + 2);
            QColor shade = themed("bg-base");
            shade.setAlpha(200);
            painter->setPen(Qt::NoPen);
            painter->setBrush(shade);
            painter->drawRoundedRect(badge, 4, 4);
            painter->setPen(themed("text-bright"));
            painter->drawText(badge, Qt::AlignCenter, length);
        }

        if (item->kind == MediaView::Kind::Link && drawn) {
            const QRect badge(tile.right() - 26, tile.top() + 6, 20, 20);
            QColor shade = themed("bg-base");
            shade.setAlpha(200);
            painter->setPen(Qt::NoPen);
            painter->setBrush(shade);
            painter->drawRoundedRect(badge, 4, 4);
            painter->drawPixmap(badge.adjusted(3, 3, -3, -3), UiMessageDelegate::tintedIcon(kExternalIcon, 14, themed("text-bright")));
        }

        // Its title, along its foot, as large as a list's words.
        QFont caption = option.font;
        caption = synapsys::theme::textFont(synapsys::theme::Text::Meta, caption);
        const QFontMetrics cm(caption);
        painter->setFont(caption);
        const int bar = cm.height() + 10;
        const QRect foot(tile.left(), tile.bottom() - bar + 1, tile.width(), bar);
        QColor shade = themed("bg-base");
        shade.setAlpha(205);
        painter->fillRect(foot, shade);
        painter->setPen(themed("text-primary"));
        painter->drawText(foot.adjusted(8, 0, -8, 0), Qt::AlignLeft | Qt::AlignVCenter,
                          cm.elidedText(item->title, Qt::ElideRight, foot.width() - 16));

        // Its edge: the accent for the one open, lighter for the one pointed at.
        painter->setClipping(false);
        painter->setBrush(Qt::NoBrush);
        if (current) {
            painter->setPen(QPen(themed("accent"), 2));
            painter->drawRoundedRect(QRectF(tile).adjusted(1, 1, -1, -1), 6, 6);
        } else {
            painter->setPen(QPen(themed(pointed ? "border-hover" : "border"), 1));
            painter->drawRoundedRect(QRectF(tile).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
        }
        painter->restore();
    }

private:
    Lookup lookup_;
    const QString* current_;
    const QString* playing_;
    int gap_;
};

/**
 * @class MediaTileList
 * @brief Tiles: a grid filling its width, or a strip scrolled across.
 */
class MediaTileList : public QListWidget {
public:
    MediaTileList(bool strip, QWidget* parent) : QListWidget(parent), strip_(strip) {
        setObjectName(strip ? QStringLiteral("mediaStrip") : QStringLiteral("mediaGrid"));
        setFrameShape(QFrame::NoFrame);
        setSelectionMode(QAbstractItemView::NoSelection);
        setMouseTracking(true);
        setMovement(QListView::Static);
        setUniformItemSizes(true);
        setSpacing(0);

        if (strip) {
            setViewMode(QListView::ListMode);
            setFlow(QListView::LeftToRight);
            setWrapping(false);
            setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
            setFixedHeight(kStripHeight + 12);
        } else {
            setViewMode(QListView::IconMode);
            setResizeMode(QListView::Adjust);
            setWrapping(true);
            setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        }

        QObject::connect(&AttachmentImages::instance(), &AttachmentImages::changed, viewport(), qOverload<>(&QWidget::update));
    }

    /** @return The size of one cell: a tile and the gap after it. */
    QSize cell() const { return cell_; }

    /** @brief Works out the cell for the width it has now, and sizes every item to it. */
    void relayout() {
        if (strip_) {
            // As the board has it: the tiles sharing the width, scrolled across only when there are too many to.
            const int across = std::max(1, viewport()->width());
            const int share = across / std::max(1, count());
            const int width = share >= kStripTileMinWidth ? std::min(share, kStripTileWidth) : kStripTileWidth;
            cell_ = QSize(width, kStripHeight);
        } else {
            // Measured as the view lays its rows out: the widest the viewport gets, less the room it keeps for a
            // scroll bar whether one shows or not. The viewport's own width has lost that room already once a bar
            // shows: taken off twice, the last column goes empty. A row ends at its last pixel, so one less.
            const bool keepsRoom = verticalScrollBarPolicy() != Qt::ScrollBarAlwaysOff
                                && !style()->pixelMetric(QStyle::PM_ScrollView_ScrollBarOverlap, nullptr, verticalScrollBar());
            const int frame = style()->styleHint(QStyle::SH_ScrollView_FrameOnlyAroundContents, nullptr, this)
                            ? 2 * style()->pixelMetric(QStyle::PM_DefaultFrameWidth, nullptr, this) : 0;
            const int bar = keepsRoom ? style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, verticalScrollBar()) + frame : 0;
            const int across = std::max(1, maximumViewportSize().width() - bar - 1);
            const int columns = std::max(1, (across + kTileGap) / (kTileMinWidth + kTileGap));
            const int width = std::max(80, across / columns);
            cell_ = QSize(width, int((width - kTileGap) * 0.75) + kTileGap);
            setGridSize(cell_);
        }

        for (int i = 0; i < count(); ++i) item(i)->setSizeHint(cell_);
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QListWidget::resizeEvent(event);
        if (event->size().width() != event->oldSize().width()) relayout();
    }

private:
    bool strip_;
    QSize cell_;
};

/**
 * @class MediaReactions
 * @brief An item's reactions as chips, as messages have them, and the chip that adds one.
 */
class MediaReactions : public QWidget {
public:
    explicit MediaReactions(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("mediaReactions"));
        setMouseTracking(true);
        setFixedHeight(kChipHeight + 2);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void setReactions(const QVector<synapsys::model::Reaction>& reactions, quint64 me, bool canReact) {
        reactions_ = reactions;
        me_ = me;
        canReact_ = canReact;
        layoutChips();
        update();
    }

    std::function<void(const QString& key, bool on)> onToggle;
    std::function<void(const QRect& anchor)> onAdd;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal ratio = devicePixelRatioF();
        QFont count = font();
        count.setBold(true);

        for (const Chip& chip : std::as_const(chips_)) {
            const bool over = chip.rect.contains(pointer_);
            const QRectF edge = QRectF(chip.rect).adjusted(0.5, 0.5, -0.5, -0.5);
            if (chip.key.isEmpty()) {
                p.setPen(QPen(themed(over ? "border-hover" : "border"), 1));
                p.setBrush(themed("bg-elevated"));
                p.drawRoundedRect(edge, kChipHeight / 2.0, kChipHeight / 2.0);
                QColor tint = themed("text-primary");
                tint.setAlpha(over ? 255 : 165);
                const int icon = kChipEmoji - 2;
                p.drawPixmap(QRect(chip.rect.center() - QPoint(icon / 2 - 1, icon / 2 - 1), QSize(icon, icon)),
                             UiMessageDelegate::tintedIcon(kReactIcon, icon, tint));
                continue;
            }

            QColor fill = chip.mine ? themed("accent") : themed("bg-elevated");
            if (chip.mine) fill.setAlpha(55);
            p.setPen(QPen(chip.mine ? themed("accent") : themed(over ? "border-hover" : "border"), 1));
            p.setBrush(fill);
            p.drawRoundedRect(edge, kChipHeight / 2.0, kChipHeight / 2.0);

            const qreal middle = QRectF(chip.rect).center().y();
            UiMessageDelegate::paintReactionEmoji(&p, QRect(chip.rect.left() + 8, qRound(middle - kChipEmoji / 2.0), kChipEmoji, kChipEmoji),
                                                  chip.key, ratio);

            p.setFont(count);
            p.setPen(themed(chip.mine ? "text-bright" : "text-primary"));
            p.drawText(QPointF(chip.rect.left() + 8 + kChipEmoji + 5, middle + QFontMetricsF(count).capHeight() / 2),
                       QString::number(chip.count));
        }
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        pointer_ = event->position().toPoint();
        const bool overChip = std::any_of(chips_.cbegin(), chips_.cend(), [this](const Chip& c) { return c.rect.contains(pointer_); });
        setCursor(overChip && canReact_ ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }

    void leaveEvent(QEvent*) override {
        pointer_ = QPoint(-1, -1);
        update();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton || !canReact_) return;

        const QPoint at = event->position().toPoint();
        for (const Chip& chip : std::as_const(chips_)) {
            if (!chip.rect.contains(at)) continue;

            if (chip.key.isEmpty()) {
                if (onAdd) onAdd(QRect(mapToGlobal(chip.rect.topLeft()), chip.rect.size()));
            } else if (onToggle) {
                onToggle(chip.key, !chip.mine);
            }
            return;
        }
    }

private:
    struct Chip {
        QString key;    ///< Empty for the chip that adds one.
        int count = 0;
        bool mine = false;
        QRect rect;
    };

    void layoutChips() {
        chips_.clear();
        QFont count = font();
        count.setBold(true);
        const QFontMetrics fm(count);

        int x = 0;
        for (const synapsys::model::Reaction& r : std::as_const(reactions_)) {
            if (r.users.isEmpty()) continue;

            Chip chip;
            chip.key = r.key;
            chip.count = int(r.users.size());
            chip.mine = me_ != 0 && r.users.contains(me_);

            const int width = 8 + kChipEmoji + 5 + fm.horizontalAdvance(QString::number(chip.count)) + 9;
            chip.rect = QRect(x, 1, width, kChipHeight);
            chips_.append(chip);
            x += width + 6;
        }

        if (canReact_) {
            Chip add;
            add.rect = QRect(x, 1, 34, kChipHeight);
            chips_.append(add);
        }
    }

    QVector<synapsys::model::Reaction> reactions_;
    QVector<Chip> chips_;
    quint64 me_ = 0;
    bool canReact_ = false;
    QPoint pointer_{ -1, -1 };
};

MediaView::MediaView(SoundQueue* sounds, QWidget* parent) : QWidget(parent), sounds_(sounds) {
    Q_ASSERT(sounds_);
    setObjectName(QStringLiteral("mediaView"));
    setAttribute(Qt::WA_StyledBackground, true);
    // A panel: with a wallpaper, it lets it through at the chosen opacity.
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    // The pages inside the panel's edge; the dock along its foot, edge to edge.
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    auto* inside = new QVBoxLayout;
    inside->setContentsMargins(12, 12, 12, 12);
    outer->addLayout(inside, 1);

    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("mediaPages"));
    inside->addWidget(pages_);

    dock_ = new MediaDock(sounds_, MediaDock::Place::Foot, this);
    dock_->hide();
    outer->addWidget(dock_);
    connect(sounds_, &SoundQueue::currentChanged, this, [this](const QString& itemId) {
        playing_ = itemId;
        refreshTiles();
        refreshSoundStage();
    });
    connect(sounds_, &SoundQueue::playingChanged, this, &MediaView::refreshSoundStage);

    auto lookup = [this](const QString& id) { return itemById(id); };

    // --- The gallery: its filters over its tiles. ---
    gallery_ = new QWidget(pages_);
    gallery_->setObjectName(QStringLiteral("mediaPage"));
    auto* galleryColumn = new QVBoxLayout(gallery_);
    galleryColumn->setContentsMargins(0, 0, 0, 0);
    galleryColumn->setSpacing(10);

    auto* head = new QHBoxLayout;
    head->setSpacing(10);
    auto* tabs = new QWidget(gallery_);
    tabs->setObjectName(QStringLiteral("channelBarTabs"));
    auto* tabRow = new QHBoxLayout(tabs);
    tabRow->setContentsMargins(3, 3, 3, 3);
    tabRow->setSpacing(2);

    filters_ = new QButtonGroup(this);
    filters_->setExclusive(true);
    const char* names[] = { "tab.mediaAll", "tab.mediaPictures", "tab.mediaVideos", "tab.mediaSounds", "tab.mediaLinks", "tab.mediaAlbums" };
    for (int i = 0; i < 6; ++i) {
        auto* tab = new synapsys::ui::BoldSafe<QPushButton>(text(names[i]), tabs);
        tab->setObjectName(QStringLiteral("channelBarTab"));
        tab->setCheckable(true);
        tab->setCursor(Qt::PointingHandCursor);
        filters_->addButton(tab, i);
        tabRow->addWidget(tab);
    }

    filters_->button(0)->setChecked(true);
    head->addWidget(tabs);
    head->addStretch(1);

    status_ = plainLabel(QString(), "mediaStatus", gallery_);
    status_->hide();
    head->addWidget(status_);
    galleryColumn->addLayout(head);

    galleryBody_ = new QStackedWidget(gallery_);
    galleryBody_->setObjectName(QStringLiteral("mediaPages"));
    grid_ = new MediaTileList(false, galleryBody_);
    grid_->setItemDelegate(new MediaTileDelegate(lookup, nullptr, &playing_, kTileGap, grid_));
    galleryBody_->addWidget(grid_);

    message_ = plainLabel(QString(), "mediaMessage", galleryBody_);
    message_->setAlignment(Qt::AlignCenter);
    message_->setWordWrap(true);
    galleryBody_->addWidget(message_);

    albumGrid_ = new MediaAlbumGrid(false, galleryBody_);
    galleryBody_->addWidget(albumGrid_);
    galleryColumn->addWidget(galleryBody_, 1);
    pages_->addWidget(gallery_);

    // --- The viewer: as the board has it. ---
    viewer_ = new QWidget(pages_);
    viewer_->setObjectName(QStringLiteral("mediaPage"));
    auto* viewerColumn = new QVBoxLayout(viewer_);
    viewerColumn->setContentsMargins(0, 0, 0, 0);
    viewerColumn->setSpacing(10);

    auto* bar = new QHBoxLayout;
    bar->setSpacing(10);
    auto* back = outlinedButton(text("button.mediaGallery"), kBackIcon, viewer_);

    auto* words = new QVBoxLayout;
    words->setSpacing(0);
    title_ = plainLabel(QString(), "mediaTitle", viewer_);
    meta_ = plainLabel(QString(), "mediaMeta", viewer_);
    for (QLabel* l : { title_, meta_ }) l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    words->addWidget(title_);
    words->addWidget(meta_);

    menu_ = new QPushButton(viewer_);
    menu_->setObjectName(QStringLiteral("mediaMenu"));
    menu_->setCursor(Qt::PointingHandCursor);
    menu_->setToolTip(text("tooltip.mediaMenu"));
    menu_->setIcon(QIcon(UiMessageDelegate::tintedIcon(kMoreIcon, 16, themed("text-muted"))));
    menu_->setIconSize(QSize(16, 16));

    popOut_ = outlinedButton(text("button.mediaPopOut"), kExternalIcon, viewer_);
    bar->addWidget(back);
    bar->addLayout(words, 1);
    bar->addWidget(menu_);
    bar->addWidget(popOut_);
    viewerColumn->addLayout(bar);

    // As tall as what it shows needs: a link's card asks more than a picture does.
    stage_ = new synapsys::ui::CurrentPageStack(viewer_);
    stage_->setObjectName(QStringLiteral("mediaPages"));

    picture_ = new MediaPictureStage(stage_);
    picture_->onClick = [this] {
        const Item* item = itemById(open_);
        if (item && !item->picture.id.isEmpty())
            (new ImageViewerDialog({ item->picture }, 0, window()))->show();
    };
    stage_->addWidget(picture_);

    poster_ = new QWidget(stage_);
    auto* posterColumn = new QVBoxLayout(poster_);
    posterColumn->setContentsMargins(0, 0, 0, 0);
    posterPicture_ = new MediaPictureStage(poster_);
    posterPicture_->setPlayMark(true);
    posterPicture_->setToolTip(text("tooltip.mediaPlay"));
    posterPicture_->onClick = [this] { play(); };
    posterColumn->addWidget(posterPicture_);
    stage_->addWidget(poster_);

    // A sound: its cover, or its glyph, to play it in the dock from.
    soundStage_ = new QWidget(stage_);
    auto* soundColumn = new QVBoxLayout(soundStage_);
    soundColumn->setContentsMargins(0, 0, 0, 0);
    soundPicture_ = new MediaPictureStage(soundStage_);
    soundPicture_->setPlayMark(true);
    soundPicture_->setGlyph(kWaveIcon);
    soundPicture_->setToolTip(text("tooltip.mediaPlaySound"));
    soundPicture_->onClick = [this] { play(); };
    soundColumn->addWidget(soundPicture_);
    stage_->addWidget(soundStage_);

    // The player's own controls lie on the panel, as the board has them; only its picture is dark.
    playerPage_ = new QWidget(stage_);
    playerPage_->setObjectName(QStringLiteral("mediaPage"));
    auto* playerColumn = new QVBoxLayout(playerPage_);
    playerColumn->setContentsMargins(0, 0, 0, 0);
    stage_->addWidget(playerPage_);

    poppedPage_ = new QWidget(stage_);
    poppedPage_->setObjectName(QStringLiteral("mediaPopped"));
    poppedPage_->setAttribute(Qt::WA_StyledBackground, true);
    auto* poppedColumn = new QVBoxLayout(poppedPage_);
    poppedColumn->setAlignment(Qt::AlignCenter);
    poppedColumn->setSpacing(10);

    auto* poppedWords = plainLabel(text("label.mediaPoppedOut"), "mediaMessage", poppedPage_);
    poppedWords->setAlignment(Qt::AlignCenter);

    auto* bringBack = outlinedButton(text("button.mediaBringBack"), QString(), poppedPage_);
    poppedColumn->addWidget(poppedWords);
    poppedColumn->addWidget(bringBack, 0, Qt::AlignHCenter);
    stage_->addWidget(poppedPage_);

    linkCard_ = new QWidget(stage_);
    linkCard_->setObjectName(QStringLiteral("mediaLinkCard"));
    linkCard_->setAttribute(Qt::WA_StyledBackground, true);
    auto* linkColumn = new QVBoxLayout(linkCard_);
    linkColumn->setContentsMargins(16, 16, 16, 16);
    linkColumn->setSpacing(8);

    linkPicture_ = new MediaPictureStage(linkCard_);
    linkSite_ = plainLabel(QString(), "mediaMeta", linkCard_);
    linkTitle_ = plainLabel(QString(), "mediaLinkTitle", linkCard_);
    linkDescription_ = plainLabel(QString(), "mediaLinkText", linkCard_);
    for (QLabel* l : { linkTitle_, linkDescription_ }) l->setWordWrap(true);
    auto* openLink = new QPushButton(text("button.mediaOpenLink"), linkCard_);
    openLink->setCursor(Qt::PointingHandCursor);
    openLink->setIcon(QIcon(UiMessageDelegate::tintedIcon(kExternalIcon, 15, Qt::white)));

    // Its picture taking the room; without one, its words in the middle.
    linkColumn->addStretch(1);
    linkColumn->addWidget(linkPicture_, 6);
    linkColumn->addWidget(linkSite_);
    linkColumn->addWidget(linkTitle_);
    linkColumn->addWidget(linkDescription_);
    linkColumn->addWidget(openLink, 0, Qt::AlignLeft);
    linkColumn->addStretch(1);
    for (QLabel* l : { linkSite_, linkTitle_, linkDescription_ }) l->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    stage_->addWidget(linkCard_);
    viewerColumn->addWidget(stage_, 1);

    auto* foot = new QHBoxLayout;
    foot->setSpacing(10);
    reactions_ = new MediaReactions(viewer_);
    comments_ = new QPushButton(viewer_);
    comments_->setObjectName(QStringLiteral("sidePanelLink"));
    comments_->setCursor(Qt::PointingHandCursor);
    foot->addWidget(reactions_, 1);
    foot->addWidget(comments_);
    viewerColumn->addLayout(foot);

    strip_ = new MediaTileList(true, viewer_);
    strip_->setItemDelegate(new MediaTileDelegate(lookup, &open_, nullptr, 8, strip_));
    viewerColumn->addWidget(strip_);
    pages_->addWidget(viewer_);

    // --- An album. ---
    albumPage_ = new MediaAlbumPage(pages_);
    pages_->addWidget(albumPage_);
    connect(sounds_, &SoundQueue::currentChanged, albumPage_, &MediaAlbumPage::setPlaying);

    // What is asked for here goes to the controller.
    connect(filters_, &QButtonGroup::idClicked, this, &MediaView::filterChanged);
    connect(grid_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (more_ && value >= grid_->verticalScrollBar()->maximum() - grid_->cell().height()) emit moreWanted();
    });
    connect(grid_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { emit itemActivated(item->data(kIdRole).toString()); });
    connect(strip_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { emit itemActivated(item->data(kIdRole).toString()); });

    connect(back, &QPushButton::clicked, this, &MediaView::backRequested);
    connect(popOut_, &QPushButton::clicked, this, &MediaView::popOut);
    connect(bringBack, &QPushButton::clicked, this, &MediaView::bringBack);

    connect(menu_, &QPushButton::clicked, this, [this] {
        if (!open_.isEmpty()) emit menuRequested(open_, menu_->mapToGlobal(QPoint(0, menu_->height())));
    });
    connect(openLink, &QPushButton::clicked, this, [this] {
        const Item* item = itemById(open_);
        if (item && !item->link.url.isEmpty()) emit linkOpenRequested(item->link.url, item->link.title);
    });

    linkPicture_->onClick = [openLink] { openLink->click(); };
    connect(comments_, &QPushButton::clicked, this, [this] { if (!open_.isEmpty()) emit commentsRequested(open_); });
    reactions_->onToggle = [this](const QString& key, bool on) { if (!open_.isEmpty()) emit reactionToggled(open_, key, on); };
    reactions_->onAdd = [this](const QRect& anchor) { if (!open_.isEmpty()) emit reactionPickerRequested(open_, anchor); };

    showMessage(QString());
}

QSize MediaView::minimumSizeHint() const {
    // With room, it asks only for what it needs once short; short, for what it needs as it is,
    // so a window too short even for that grows rather than cutting the viewer off.
    const QSize needed = QWidget::minimumSizeHint();
    return roomy_ ? QSize(needed.width(), std::min(needed.height(), kShortHeight)) : needed;
}

void MediaView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    fitToHeight();
}

void MediaView::fitToHeight() {
    const bool roomy = height() >= kRoomyHeight;
    if (roomy == roomy_) return;
    roomy_ = roomy;

    // Short of room, the other items' strip goes first, then a link's description; the pictures may get smaller.
    strip_->setVisible(roomy_);
    for (MediaPictureStage* stage : { picture_, posterPicture_, soundPicture_, linkPicture_ })
        stage->setMinimumHeight(roomy_ ? kStageMinimum : kStageMinimumShort);

    const Item* item = itemById(open_);
    if (item && item->kind == Kind::Link) linkDescription_->setVisible(roomy_ && !item->link.description.isEmpty());

    // What it asks for changed with it.
    updateGeometry();
}

MediaView::~MediaView() {
    // A player here goes with the view; one popped out keeps playing in its window.
    dropPlayer();
}

const MediaView::Item* MediaView::itemById(const QString& id) const {
    const auto it = rows_.constFind(id);
    if (it != rows_.constEnd()) return &items_[*it];

    // One of an album's that the gallery has not shown.
    for (const Item& item : albumItems_)
        if (item.id == id) return &item;
    return nullptr;
}

void MediaView::setItems(const QVector<Item>& items, bool more) {
    items_ = items;
    more_ = more;
    rows_.clear();
    for (int i = 0; i < items_.size(); ++i) rows_.insert(items_[i].id, i);

    // The tiles, kept where they were scrolled to.
    const int scrolled = grid_->verticalScrollBar()->value();
    const int across = strip_->horizontalScrollBar()->value();
    for (MediaTileList* list : { grid_, strip_ }) {
        list->clear();
        for (const Item& item : std::as_const(items_)) {
            auto* tile = new QListWidgetItem(list);
            tile->setData(kIdRole, item.id);
            // Somebody else's words: never taken for markup.
            tile->setToolTip(synapsys::ui::plainToolTip(item.title));
        }
        list->relayout();
    }

    grid_->verticalScrollBar()->setValue(scrolled);
    strip_->horizontalScrollBar()->setValue(across);

    // The one open, gone: back to the gallery.
    if (!open_.isEmpty() && !itemById(open_) && pages_->currentWidget() == viewer_) showGallery();
    else if (!open_.isEmpty()) showOpen();
}

void MediaView::appendItems(const QVector<Item>& items, bool more) {
    more_ = more;
    for (const Item& item : items) {
        if (rows_.contains(item.id)) continue;

        rows_.insert(item.id, int(items_.size()));
        items_.append(item);
        for (MediaTileList* list : { grid_, strip_ }) {
            auto* tile = new QListWidgetItem(list);
            tile->setData(kIdRole, item.id);
            tile->setToolTip(synapsys::ui::plainToolTip(item.title));
        }
    }

    for (MediaTileList* list : { grid_, strip_ }) list->relayout();
}

void MediaView::prependItem(const Item& item) {
    if (rows_.contains(item.id)) return;

    items_.prepend(item);
    rows_.clear();
    for (int i = 0; i < items_.size(); ++i) rows_.insert(items_[i].id, i);

    for (MediaTileList* list : { grid_, strip_ }) {
        auto* tile = new QListWidgetItem;
        tile->setData(kIdRole, item.id);
        tile->setToolTip(synapsys::ui::plainToolTip(item.title));
        list->insertItem(0, tile);
        list->relayout();
    }
}

void MediaView::removeItem(const QString& id) {
    const auto at = rows_.constFind(id);
    if (at == rows_.constEnd()) return;

    const int row = *at;
    items_.removeAt(row);
    rows_.clear();
    for (int i = 0; i < items_.size(); ++i) rows_.insert(items_[i].id, i);

    for (MediaTileList* list : { grid_, strip_ }) {
        delete list->takeItem(row);
        list->relayout();
    }

    // The one open, gone: back to the gallery.
    if (id == open_ && pages_->currentWidget() == viewer_ && !itemById(open_)) showGallery();
}

void MediaView::updateItem(const Item& item) {
    for (Item& kept : albumItems_)
        if (kept.id == item.id) kept = item;
    const auto it = rows_.constFind(item.id);
    if (it == rows_.constEnd()) {
        if (item.id == open_ && pages_->currentWidget() == viewer_) showOpen();
        return;
    }

    items_[*it] = item;
    refreshTiles();
    if (item.id == open_ && pages_->currentWidget() == viewer_) showOpen();
}

void MediaView::refreshTiles() {
    grid_->viewport()->update();
    strip_->viewport()->update();
}

void MediaView::showGallery() {
    dropPlayer();
    open_.clear();
    fromAlbum_ = false;
    albumItems_.clear();
    pages_->setCurrentWidget(gallery_);
    refreshTiles();
}

void MediaView::showAlbumGrid() {
    galleryBody_->setCurrentWidget(albumGrid_);
}

void MediaView::showAlbum(const QVector<Item>& items) {
    dropPlayer();
    open_.clear();
    albumItems_ = items;
    fromAlbum_ = true;
    albumPage_->setPlaying(sounds_->currentItemId());
    pages_->setCurrentWidget(albumPage_);
}

bool MediaView::albumOpen() const {
    return fromAlbum_ && (pages_->currentWidget() == albumPage_ || pages_->currentWidget() == viewer_);
}

void MediaView::goBack() {
    if (!fromAlbum_ || pages_->currentWidget() != viewer_) {
        showGallery();
        return;
    }
    dropPlayer();
    open_.clear();
    pages_->setCurrentWidget(albumPage_);
}

void MediaView::openItem(const QString& itemId) {
    if (!itemById(itemId)) return;

    // From the gallery's tiles, the album is left behind.
    if (pages_->currentWidget() == gallery_) {
        fromAlbum_ = false;
        albumItems_.clear();
    }
    if (itemId != open_) dropPlayer();
    open_ = itemId;
    pages_->setCurrentWidget(viewer_);
    showOpen();

    // The strip at the one open, where it has a tile there.
    if (rows_.contains(itemId))
        if (QListWidgetItem* tile = strip_->item(rows_.value(itemId))) strip_->scrollToItem(tile, QAbstractItemView::PositionAtCenter);
    refreshTiles();
}

void MediaView::showOpen() {
    const Item* item = itemById(open_);
    if (!item) return;

    title_->setText(item->title);
    meta_->setText(item->meta);
    menu_->setVisible(item->mayChange);
    popOut_->setVisible(item->kind == Kind::Video);
    popOut_->setEnabled(!(popped_ && poppedId_ == item->id));

    switch (item->kind) {
        case Kind::Picture:
            picture_->setPicture(item->picture);
            stage_->setCurrentWidget(picture_);
            break;

        case Kind::Video:
            // Playing here, playing in its window, or its poster until it is played.
            if (player_ && player_->video().id == item->video.id) {
                stage_->setCurrentWidget(playerPage_);
            } else if (popped_ && poppedId_ == item->id) {
                stage_->setCurrentWidget(poppedPage_);
            } else {
                posterPicture_->setPicture(item->picture);
                stage_->setCurrentWidget(poster_);
            }
            break;

        case Kind::Audio:
            soundPicture_->setPicture(item->picture);
            soundPicture_->setGradientSeed(item->sound.id);
            refreshSoundStage();
            stage_->setCurrentWidget(soundStage_);
            break;

        case Kind::Link:
            linkPicture_->setPicture(item->picture);
            linkPicture_->setVisible(!item->picture.id.isEmpty());
            linkSite_->setText(synapsys::utils::MessageMarkup::previewSiteLine(item->link));
            linkTitle_->setText(item->link.title);
            linkDescription_->setText(item->link.description);
            linkDescription_->setVisible(roomy_ && !item->link.description.isEmpty());
            stage_->setCurrentWidget(linkCard_);
            break;
    }

    reactions_->setReactions(item->reactions, me_, canReact_);
    comments_->setText(item->comments > 1 ? text("button.mediaComments").arg(item->comments)
                       : item->comments == 1 ? text("button.mediaCommentOne") : text("button.mediaComment"));
    comments_->setVisible(item->comments > 0 || !item->threadId.isEmpty() || canReact_);
}

void MediaView::play() {
    const Item* item = itemById(open_);
    if (item && item->kind == Kind::Audio && !item->sound.id.isEmpty()) {
        // The one in the queue already plays or pauses; another starts there.
        if (sounds_->currentItemId() == item->id) {
            sounds_->togglePause();
            return;
        }
        SoundQueue::Entry entry;
        entry.itemId = item->id;
        entry.title = item->title;
        entry.by = item->by;
        entry.channelId = channelId_;
        entry.file = item->sound;
        entry.picture = item->picture;
        sounds_->play({ entry }, 0);
        return;
    }
    if (!item || item->kind != Kind::Video || item->video.id.isEmpty()) return;

    dropPlayer();
    player_ = new VideoPlayer(item->video, item->picture, false, playerPage_);
    playerPage_->layout()->addWidget(player_);
    stage_->setCurrentWidget(playerPage_);
    player_->setFocus();
}

void MediaView::popOut() {
    const Item* item = itemById(open_);
    if (!item || item->kind != Kind::Video) return;

    // Not playing yet: it starts in its window.
    if (!player_) {
        if (popped_) popped_->close();
        popped_ = new VideoPlayerDialog(item->video, item->picture, false, window());
        poppedId_ = item->id;
        popped_->show();
        watchPopped();
        popOut_->setEnabled(false);
        stage_->setCurrentWidget(poppedPage_);
        return;
    }

    // The player itself moves, still playing, into a window of its own.
    VideoPlayer* moving = player_;
    player_ = nullptr;
    playerPage_->layout()->removeWidget(moving);
    if (popped_) popped_->close();
    popped_ = new VideoPlayerDialog(moving, item->title, window());
    poppedId_ = item->id;
    popped_->show();
    watchPopped();
    popOut_->setEnabled(false);
    stage_->setCurrentWidget(poppedPage_);
}

void MediaView::watchPopped() {
    // Its window closed: the item shows its poster again, to play here.
    connect(popped_, &QObject::destroyed, this, [this, id = poppedId_] {
        if (poppedId_ == id) poppedId_.clear();
        if (open_ == id && pages_->currentWidget() == viewer_) showOpen();
    });
}

void MediaView::bringBack() {
    if (!popped_ || poppedId_ != open_) return;

    VideoPlayer* coming = popped_->takePlayer();
    popped_ = nullptr;
    poppedId_.clear();
    if (!coming) {
        showOpen();
        return;
    }

    dropPlayer();
    player_ = coming;
    coming->setParent(playerPage_);
    playerPage_->layout()->addWidget(coming);
    coming->show();
    stage_->setCurrentWidget(playerPage_);
    popOut_->setEnabled(true);
}

void MediaView::dropPlayer() {
    if (!player_) return;

    // Later, not now: this can run from a click inside it.
    VideoPlayer* going = player_;
    player_ = nullptr;
    playerPage_->layout()->removeWidget(going);
    going->pause();
    going->hide();
    going->deleteLater();

    // Its width goes with it: the stage no longer holds the view as wide as the player's controls.
    playerPage_->layout()->invalidate();
    stage_->updateGeometry();
}

void MediaView::showMessage(const QString& words) {
    message_->setText(words);
    galleryBody_->setCurrentWidget(words.isEmpty() ? static_cast<QWidget*>(grid_) : static_cast<QWidget*>(message_));
}

void MediaView::setFilter(int filter) {
    if (QAbstractButton* tab = filters_->button(std::clamp(filter, 0, 5))) tab->setChecked(true);
}

void MediaView::setStatus(const QString& words) {
    status_->setText(words);
    status_->setVisible(!words.isEmpty());
}

void MediaView::setCanReact(bool canReact) {
    canReact_ = canReact;
    if (!open_.isEmpty() && pages_->currentWidget() == viewer_) showOpen();
}

void MediaView::refreshSoundStage() {
    const bool current = !open_.isEmpty() && sounds_->currentItemId() == open_;
    soundPicture_->setSoundState(current, current && sounds_->isPlaying());
    soundPicture_->setToolTip(current && sounds_->isPlaying() ? text("tooltip.mediaPauseSound") : text("tooltip.mediaPlaySound"));
}

void MediaView::setDockShown(bool shown) {
    dock_->setVisible(shown);
}

void MediaView::clear() {
    dropPlayer();
    if (popped_) popped_->close();
    popped_ = nullptr;
    poppedId_.clear();
    open_.clear();
    items_.clear();
    rows_.clear();
    albumItems_.clear();
    fromAlbum_ = false;
    grid_->clear();
    strip_->clear();
    pages_->setCurrentWidget(gallery_);
}
