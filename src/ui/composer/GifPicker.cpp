#include "GifPicker.h"
#include "src/theme/DisplayPrefs.h"

#include "src/ui/shell/PopupArea.h"
#include "src/store/GifFavorites.h"
#include "src/network/GifService.h"
#include "src/ui/base/PlainText.h"
#include "src/media/PictureMovie.h"

#include <QBuffer>
#include <QDateTime>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QMovie>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QStyleOption>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <cmath>
#include <functional>

using synapsys::network::GifFavorites;
using synapsys::network::GifService;

/**
 * @class GifGrid
 * @brief Two columns of GIFs, each as tall as its shape, playing while in view.
 */
class GifGrid : public QWidget {
public:
    struct Tile {
        QString key;              ///< Favourite hash or KLIPY id.
        bool    favorite = false; ///< From the favourites store.
        QString title;
        QString name;             ///< File name to send it under.
        QSize   size;             ///< Of the file that is sent.
    };

    std::function<QByteArray(const Tile&)> bytesFor;   ///< The file to play, empty until there is one.
    std::function<bool(const Tile&)> isStarred;
    std::function<void(int)> onChosen;
    std::function<void(int)> onStar;

    explicit GifGrid(QWidget* parent) : QWidget(parent) {
        setObjectName("gifGrid");
        setMouseTracking(true);

        sweep_.setInterval(1000);
        QObject::connect(&sweep_, &QTimer::timeout, this, [this] { sweep(); });
    }

    ~GifGrid() override { clear(); }

    void clear() {
        for (Movie& m : movies_) {
            m.movie->deleteLater();
            m.buffer->deleteLater();
        }

        movies_.clear();
        tiles_.clear();
        rects_.clear();
        hover_ = -1;
        relayout();
    }

    void append(const QVector<Tile>& tiles) {
        tiles_ += tiles;
        relayout();
    }

    const QVector<Tile>& tiles() const { return tiles_; }

    /** @brief Something about a tile changed: its file arrived, or its star. */
    void refresh(const QString& key) {
        for (int i = 0; i < tiles_.size(); ++i)
            if (tiles_[i].key == key) update(rects_.value(i));
    }

protected:
    void resizeEvent(QResizeEvent* e) override {
        QWidget::resizeEvent(e);
        if (e->oldSize().width() != width()) relayout();
    }

    void paintEvent(QPaintEvent* e) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const QColor text = palette().text().color();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();

        for (int i = 0; i < tiles_.size(); ++i) {
            const QRect r = rects_.value(i);
            if (!r.intersects(e->rect())) continue;

            QPainterPath clip;
            clip.addRoundedRect(QRectF(r), 6, 6);
            p.save();
            p.setClipPath(clip);

            QColor fill = text;
            fill.setAlpha(18);
            p.fillRect(r, fill);

            if (QMovie* movie = movieFor(i, r.size(), now)) {
                QPixmap frame = movie->currentPixmap();
                if (!frame.isNull()) {
                    frame.setDevicePixelRatio(devicePixelRatioF());
                    QRect target(QPoint(0, 0), frame.deviceIndependentSize().toSize());
                    target.moveCenter(r.center());
                    p.drawPixmap(target, frame);
                }
            }

            if (i == hover_) {
                p.fillRect(r, QColor(0, 0, 0, 40));
                const QRectF star = starRect(i);
                const bool starred = isStarred && isStarred(tiles_[i]);

                p.setPen(Qt::NoPen);
                p.setBrush(QColor(0, 0, 0, star.contains(hoverPos_) ? 170 : 120));
                p.drawEllipse(star);
                p.setBrush(starred ? QColor(250, 190, 40) : Qt::NoBrush);
                p.setPen(QPen(starred ? QColor(250, 190, 40) : QColor(255, 255, 255), 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p.drawPolygon(starShape(star.adjusted(5, 5, -5, -5)));
            }

            p.restore();
        }
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        hoverPos_ = e->position();
        const int at = tileAt(hoverPos_.toPoint());
        if (at != hover_) {
            if (hover_ >= 0) update(rects_.value(hover_));
            hover_ = at;
        }

        if (hover_ >= 0) update(rects_.value(hover_));
        setCursor(hover_ >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }

    void leaveEvent(QEvent*) override {
        if (hover_ >= 0) update(rects_.value(hover_));
        hover_ = -1;
    }

    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton) return;
        const int at = tileAt(e->position().toPoint());
        if (at < 0) return;

        if (starRect(at).contains(e->position())) { if (onStar) onStar(at); }
        else if (onChosen) onChosen(at);
    }

    bool event(QEvent* e) override {
        if (e->type() == QEvent::ToolTip) {
            auto* help = static_cast<QHelpEvent*>(e);
            const int at = tileAt(help->pos());
            // The provider's title, as text: never markup.
            if (at >= 0 && !tiles_[at].title.isEmpty())
                QToolTip::showText(help->globalPos(), synapsys::ui::plainToolTip(tiles_[at].title), this);
            else QToolTip::hideText();
            return true;
        }
        return QWidget::event(e);
    }

private:
    struct Movie {
        QMovie* movie = nullptr;
        QBuffer* buffer = nullptr;
        QSize size;
        qint64 lastShown = 0;
    };

    static constexpr int kMargin = 6;
    static constexpr int kGap = 6;

    void relayout() {
        rects_.clear();
        const int colW = std::max(40, (width() - 2 * kMargin - kGap) / 2);
        int heights[2] = { kMargin, kMargin };

        for (const Tile& t : tiles_) {
            const int h = std::clamp(int(std::lround(double(colW) * t.size.height() / std::max(1, t.size.width()))), 60, 260);
            const int col = heights[0] <= heights[1] ? 0 : 1;
            rects_.append(QRect(kMargin + col * (colW + kGap), heights[col], colW, h));
            heights[col] += h + kGap;
        }

        setMinimumHeight(std::max(heights[0], heights[1]) + kMargin);
        updateGeometry();
        update();
    }

    int tileAt(const QPoint& pos) const {
        for (int i = 0; i < rects_.size(); ++i) if (rects_[i].contains(pos)) return i;
        return -1;
    }

    QRectF starRect(int i) const {
        const QRect r = rects_.value(i);
        return QRectF(r.right() - 30, r.top() + 6, 24, 24);
    }

    static QPolygonF starShape(const QRectF& box) {
        QPolygonF star;
        const QPointF c = box.center();
        const qreal outer = box.width() / 2, inner = outer * 0.45;

        for (int k = 0; k < 10; ++k) {
            const qreal a = -M_PI / 2 + k * M_PI / 5;
            const qreal radius = (k % 2 == 0) ? outer : inner;
            star << QPointF(c.x() + std::cos(a) * radius, c.y() + std::sin(a) * radius);
        }
        return star;
    }

    /** @brief The tile's animation, started on first sight of its file. */
    QMovie* movieFor(int i, const QSize& box, qint64 now) {
        const Tile& t = tiles_[i];
        auto it = movies_.find(t.key);
        if (it == movies_.end()) {
            if (refused_.contains(t.key)) return nullptr;
            const QByteArray bytes = bytesFor ? bytesFor(t) : QByteArray();
            if (bytes.isEmpty()) return nullptr;

            // Previews were checked as they came. A favourite may have been
            // kept before that was so, and is checked here, once.
            if (t.favorite && !PictureMovie::decodable(bytes, GifFavorites::kMaxCanvas)) {
                refused_.insert(t.key);
                return nullptr;
            }

            Movie m;
            m.buffer = new QBuffer(this);
            m.buffer->setData(bytes);
            m.buffer->open(QIODevice::ReadOnly);
            m.movie = new QMovie(m.buffer, "gif", this);
            // Frames decoded as they play: a favourite is the whole file, and
            // keeping every frame of a dozen of them decoded is a lot of memory.
            m.movie->setCacheMode(QMovie::CacheNone);

            const QString key = t.key;
            QObject::connect(m.movie, &QMovie::frameChanged, this, [this, key] { refresh(key); });
            it = movies_.insert(t.key, m);
        }

        if (it->size != box) {
            it->size = box;
            const QSize natural = t.size.isEmpty() ? box : t.size;
            it->movie->setScaledSize(natural.scaled(box, Qt::KeepAspectRatioByExpanding) * devicePixelRatioF());
        }

        it->lastShown = now;

        // With reduce motion on, only the tile under the pointer plays; the rest show their first frame.
        if (synapsys::theme::DisplayPrefs::frozen() && i != hover_) {
            if (it->movie->state() == QMovie::Running) it->movie->stop();
            if (it->movie->currentFrameNumber() != 0) it->movie->jumpToFrame(0);
        } else if (it->movie->state() != QMovie::Running) {
            it->movie->start();
        }
        if (!sweep_.isActive()) sweep_.start();
        return it->movie;
    }

    /** @brief Stops what has scrolled out of sight. */
    void sweep() {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (auto it = movies_.begin(); it != movies_.end();) {
            if (now - it->lastShown > 1500) {
                it->movie->deleteLater();
                it->buffer->deleteLater();
                it = movies_.erase(it);
            } else {
                ++it;
            }
        }

        if (movies_.isEmpty()) sweep_.stop();
    }

    QVector<Tile> tiles_;
    QVector<QRect> rects_;
    QHash<QString, Movie> movies_;
    QSet<QString> refused_;   ///< Files that failed the check: not played, not checked again.
    QTimer sweep_;
    int hover_ = -1;
    QPointF hoverPos_;
};

namespace {
    QString fileNameFor(const QString& title) {
        static const QRegularExpression unsafe(QStringLiteral("[^A-Za-z0-9]+"));
        QString name = title.simplified().toLower().replace(unsafe, QStringLiteral("-"));

        name = name.left(40);
        while (name.startsWith(QLatin1Char('-'))) name.remove(0, 1);
        while (name.endsWith(QLatin1Char('-'))) name.chop(1);
        return (name.isEmpty() ? QStringLiteral("gif") : name) + QStringLiteral(".gif");
    }
}

GifPicker::GifPicker(GifService* gifs, QWidget* parent)
    : QWidget(parent, Qt::Popup), gifs_(gifs)
{
    setObjectName("gifPicker");
    setAttribute(Qt::WA_StyledBackground, true);
    // Translucent, so what is outside its rounded corners is not painted.
    // Asked for now: it is shown before it is ever polished.
    setAttribute(Qt::WA_TranslucentBackground, true);
    resize(420, 480);

    search_ = new QLineEdit(this);
    search_->setObjectName("gifSearchEdit");
    search_->setClearButtonEnabled(true);

    favoritesChip_ = new QPushButton(tr("label.favorites"), this);
    trendingChip_ = new QPushButton(tr("label.trending"), this);
    for (QPushButton* chip : { favoritesChip_, trendingChip_ }) {
        chip->setProperty("class", "chip");
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setFocusPolicy(Qt::NoFocus);
    }

    grid_ = new GifGrid(this);

    scroll_ = new QScrollArea(this);
    scroll_->setObjectName("gifScroll");
    scroll_->setWidget(grid_);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    status_ = new QLabel(this);
    status_->setObjectName("gifStatus");
    status_->setAlignment(Qt::AlignCenter);
    status_->setWordWrap(true);
    status_->hide();

    attribution_ = new QLabel(tr("label.poweredByKlipy"), this);
    attribution_->setObjectName("gifAttribution");
    attribution_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    auto* chips = new QHBoxLayout;
    chips->setSpacing(6);
    chips->addWidget(favoritesChip_);
    chips->addWidget(trendingChip_);
    chips->addStretch(1);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 10, 10, 6);
    layout->setSpacing(8);
    layout->addWidget(search_);
    layout->addLayout(chips);
    layout->addWidget(status_);
    layout->addWidget(scroll_, 1);
    layout->addWidget(attribution_);

    grid_->bytesFor = [this](const GifGrid::Tile& t) {
        return t.favorite ? GifFavorites::instance().file(t.key) : gifs_->preview(t.key);
    };
    grid_->isStarred = [](const GifGrid::Tile& t) {
        return t.favorite || !GifFavorites::instance().hashForSource(t.key).isEmpty();
    };
    grid_->onChosen = [this](int i) {
        const GifGrid::Tile& t = grid_->tiles()[i];
        emit chosen({ t.favorite, t.key, t.name, t.size });
        hide();
    };
    grid_->onStar = [this](int i) { toggleFavorite(i); };

    debounce_ = new QTimer(this);
    debounce_->setSingleShot(true);
    debounce_->setInterval(350);

    connect(search_, &QLineEdit::textChanged, debounce_, qOverload<>(&QTimer::start));
    connect(debounce_, &QTimer::timeout, this, [this] {
        query_ = search_->text().simplified();
        if (!query_.isEmpty()) setMode(Mode::Search);
        else setMode(GifFavorites::instance().entries().isEmpty() && gifs_->available() ? Mode::Trending : Mode::Favorites);
    });

    connect(favoritesChip_, &QPushButton::clicked, this, [this] { search_->clear(); debounce_->stop(); setMode(Mode::Favorites); });
    connect(trendingChip_, &QPushButton::clicked, this, [this] { search_->clear(); debounce_->stop(); setMode(Mode::Trending); });

    connect(scroll_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (value > scroll_->verticalScrollBar()->maximum() - 300) loadMore();
    });

    connect(gifs_, &GifService::resultsReady, this,
            [this](const QString& ref, int page, bool hasNext, const QVector<GifService::Result>& results) {
        if (ref != pendingRef_) return;
        pendingRef_.clear();

        page_ = page;
        hasNext_ = hasNext && !results.isEmpty();

        QVector<GifGrid::Tile> tiles;
        QStringList ids;
        for (const auto& r : results) {
            tiles.append({ r.id, false, r.title, fileNameFor(r.title), r.size });
            ids << r.id;
        }

        grid_->append(tiles);
        gifs_->fetchPreviews(ids);
        setStatus(grid_->tiles().isEmpty() ? tr("label.noGifsFound") : QString());
    });
    connect(gifs_, &GifService::searchFailed, this, [this](const QString& ref, const QString& error) {
        if (ref != pendingRef_) return;
        pendingRef_.clear();
        hasNext_ = false;

        if (!grid_->tiles().isEmpty()) return;

        if (error == QLatin1String("GIFS_DISABLED"))     setStatus(tr("label.gifsDisabled"));
        else if (error == QLatin1String("RATE_LIMITED")) setStatus(tr("label.gifsRateLimited"));
        else if (error == QLatin1String("DISCONNECTED")) setStatus(tr("label.gifsDisconnected"));
        else                                             setStatus(tr("label.gifsProviderError"));
    });
    connect(gifs_, &GifService::previewReady, grid_, [this](const QString& id) { grid_->refresh(id); });
    connect(gifs_, &GifService::fullReady, this, [this](const QString& id, const QByteArray& file) {
        if (!favoriting_.removeOne(id)) return;
        for (const auto& t : grid_->tiles())
            if (t.key == id) GifFavorites::instance().add(file, t.name, t.size, id);
    });
    connect(gifs_, &GifService::fullFailed, this, [this](const QString& id, const QString&) { favoriting_.removeOne(id); });
    connect(gifs_, &GifService::availabilityChanged, this, &GifPicker::applyAvailability);
    applyAvailability();

    connect(&GifFavorites::instance(), &GifFavorites::changed, this, [this] {
        if (mode_ == Mode::Favorites && isVisible()) showFavorites();
        else grid_->update();
    });
}

void GifPicker::popUp(QWidget* anchor) {
    // Inside the window it opens over, and no larger than it.
    const QRect area = synapsys::ui::popupArea(this, anchor->mapToGlobal(anchor->rect().center()));
    synapsys::ui::fitInto(this, area);
    QPoint at = anchor->mapToGlobal(QPoint(anchor->width() - width(), -height() - 4));
    at.setX(std::clamp(at.x(), area.left(), std::max(area.left(), area.right() - width())));
    at.setY(std::max(at.y(), area.top()));

    move(at);
    show();
    raise();
    search_->setFocus();

    // Favourites first when there are any, and
    // always when the server has no search to show instead.
    if (search_->text().isEmpty())
        setMode(GifFavorites::instance().entries().isEmpty() && gifs_->available() ? Mode::Trending : Mode::Favorites);
}

void GifPicker::applyAvailability() {
    const bool klipy = gifs_->available();

    // KLIPY's wording, which its terms ask every app that shows its results
    // to use; without KLIPY there is nothing to credit.
    search_->setPlaceholderText(klipy ? tr("placeholder.searchKlipy") : tr("placeholder.searchGifs"));
    attribution_->setVisible(klipy);
}

void GifPicker::paintEvent(QPaintEvent* event) {
    // A translucent window skips the styled background, so it is drawn here.
    QStyleOption option;
    option.initFrom(this);
    QPainter painter(this);
    style()->drawPrimitive(QStyle::PE_Widget, &option, &painter, this);
    QWidget::paintEvent(event);
}

void GifPicker::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape) {
        hide();
        return;
    }
    QWidget::keyPressEvent(e);
}

void GifPicker::setMode(Mode mode) {
    mode_ = mode;
    favoritesChip_->setChecked(mode == Mode::Favorites);
    trendingChip_->setChecked(mode == Mode::Trending);

    grid_->clear();
    scroll_->verticalScrollBar()->setValue(0);

    pendingRef_.clear();
    page_ = 0;
    hasNext_ = true;

    if (mode == Mode::Favorites) showFavorites();
    else loadMore();
}

void GifPicker::loadMore() {
    if (mode_ == Mode::Favorites || !pendingRef_.isEmpty() || !hasNext_) return;

    if (page_ == 0) setStatus(tr("label.loadingGifs"));
    pendingRef_ = gifs_->search(mode_ == Mode::Search ? query_ : QString(), page_ + 1);
}

void GifPicker::showFavorites() {
    grid_->clear();
    QVector<GifGrid::Tile> tiles;
    for (const auto& e : GifFavorites::instance().entries())
        tiles.append({ e.hash, true, QString(), e.name, e.size });

    grid_->append(tiles);
    setStatus(tiles.isEmpty() ? tr("label.favoritesEmpty") : QString());
}

void GifPicker::setStatus(const QString& text) {
    status_->setText(text);
    status_->setVisible(!text.isEmpty());
}

void GifPicker::toggleFavorite(int tile) {
    const GifGrid::Tile t = grid_->tiles()[tile];

    if (t.favorite) {
        GifFavorites::instance().remove(t.key);
        return;
    }

    if (const QString hash = GifFavorites::instance().hashForSource(t.key); !hash.isEmpty()) {
        GifFavorites::instance().remove(hash);
        return;
    }

    // A search result is starred by its file, which has to be fetched whole.
    if (!favoriting_.contains(t.key)) {
        favoriting_.append(t.key);
        gifs_->fetchFull(t.key);
    }
}
