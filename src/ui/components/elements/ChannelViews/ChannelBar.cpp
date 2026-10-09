#include "ChannelBar.h"

#include "src/theme/WallpaperSurface.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"
#include "src/ui/components/elements/ModerationNotice/ModerationNotice.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>

#include <algorithm>

namespace {
    constexpr int kPad   = 14;
    constexpr int kGlyph = 18;

    /** @brief The name's widest while a navigator follows it, and the gap either side of the line between them. */
    constexpr int kNavigatedName = 200;
    constexpr int kSeparatorGap = 10;
}

ChannelBar::ChannelBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("channelBar"));
    setAttribute(Qt::WA_StyledBackground, true);

    // Framed like the panels around it, so a wallpaper shows through it the same way.
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(kPad, 0, 8, 0);

    // A navigator, after the name painted under where it is left room.
    nameRoom_ = new QSpacerItem(0, 0, QSizePolicy::Fixed, QSizePolicy::Minimum);
    row->addSpacerItem(nameRoom_);

    navigator_ = new QWidget(this);
    navigator_->setObjectName(QStringLiteral("channelBarNavigator"));
    auto* nav = new QHBoxLayout(navigator_);
    nav->setContentsMargins(0, 0, 0, 0);
    nav->setSpacing(4);

    auto navButton = [this](const QString& glyph, const char* tip) {
        auto* b = new QPushButton(glyph, navigator_);
        b->setObjectName(QStringLiteral("channelBarStep"));
        b->setCursor(Qt::PointingHandCursor);
        b->setToolTip(QCoreApplication::translate("ChannelBar", tip));
        b->setFocusPolicy(Qt::NoFocus);
        return b;
    };

    auto* previous = navButton(QStringLiteral("‹"), "tooltip.navigatePrevious");

    span_ = new QLabel(navigator_);
    span_->setObjectName(QStringLiteral("channelBarSpan"));
    span_->setTextFormat(Qt::PlainText);

    auto* next = navButton(QStringLiteral("›"), "tooltip.navigateNext");

    auto* today = new QPushButton(QCoreApplication::translate("ChannelBar", "button.navigateToday"), navigator_);
    today->setObjectName(QStringLiteral("channelBarToday"));
    today->setCursor(Qt::PointingHandCursor);
    today->setFocusPolicy(Qt::NoFocus);

    nav->addWidget(previous);
    nav->addWidget(span_);
    nav->addWidget(next);
    nav->addSpacing(4);
    nav->addWidget(today);

    connect(previous, &QPushButton::clicked, this, &ChannelBar::navigatePrevious);
    connect(next, &QPushButton::clicked, this, &ChannelBar::navigateNext);
    connect(today, &QPushButton::clicked, this, &ChannelBar::navigateToday);

    navigator_->hide();
    row->addWidget(navigator_, 0, Qt::AlignVCenter);
    row->addStretch(1);

    // Slow mode and a lock, where everyone in the channel sees them.
    chips_ = new QWidget(this);
    chips_->setProperty("paintsItself", true);
    auto* chipRow = new QHBoxLayout(chips_);
    chipRow->setContentsMargins(0, 0, 0, 0);
    chipRow->setSpacing(6);
    slowChip_ = new synapsys::ui::ModerationChip(synapsys::ui::ModerationTone::Slow, chips_);
    lockChip_ = new synapsys::ui::ModerationChip(synapsys::ui::ModerationTone::Lock, chips_);
    for (QWidget* chip : { static_cast<QWidget*>(slowChip_), static_cast<QWidget*>(lockChip_) }) {
        chip->hide();
        chipRow->addWidget(chip, 0, Qt::AlignVCenter);
    }
    chips_->hide();
    row->addWidget(chips_, 0, Qt::AlignVCenter);
    row->addSpacing(8);

    // Views of the channel to switch between, as a row of tabs.
    tabs_ = new QWidget(this);
    tabs_->setObjectName(QStringLiteral("channelBarTabs"));
    tabs_->setAttribute(Qt::WA_StyledBackground, true);
    auto* tabRow = new QHBoxLayout(tabs_);
    tabRow->setContentsMargins(3, 3, 3, 3);
    tabRow->setSpacing(2);

    tabGroup_ = new QButtonGroup(this);
    tabGroup_->setExclusive(true);
    connect(tabGroup_, &QButtonGroup::idClicked, this, &ChannelBar::tabClicked);

    tabs_->hide();
    row->addWidget(tabs_, 0, Qt::AlignVCenter);
    row->addSpacing(8);

    // A quieter one before it, for what is offered beside the main thing.
    secondary_ = new QPushButton(this);
    secondary_->setObjectName(QStringLiteral("channelBarSecondary"));
    secondary_->setCursor(Qt::PointingHandCursor);
    secondary_->hide();
    row->addWidget(secondary_, 0, Qt::AlignVCenter);
    row->addSpacing(8);

    action_ = new QPushButton(this);
    action_->setObjectName(QStringLiteral("channelBarAction"));
    action_->setCursor(Qt::PointingHandCursor);
    action_->hide();
    row->addWidget(action_, 0, Qt::AlignVCenter);
}

void ChannelBar::setChannel(synapsys::model::ChannelType type, const QString& name) {
    shows_ = Shows::Channel;
    type_ = type;
    name_ = name;

    trail_.clear();
    note_.clear();
    path_.clear();
    pathBoxes_.clear();

    setTabs({}, -1);
    setNavigator(QString());
    setToolTip(synapsys::ui::plainToolTip(name_));
    update();
}

void ChannelBar::setModeration(const QString& slow, const QString& lock, bool lockedOut) {
    slowChip_->setText(slow);
    slowChip_->setVisible(!slow.isEmpty());
    lockChip_->setText(lock);
    lockChip_->setVisible(!lock.isEmpty());

    lockChip_->setTone(lockedOut ? synapsys::ui::ModerationTone::Locked : synapsys::ui::ModerationTone::Lock);

    chips_->setVisible(!slow.isEmpty() || !lock.isEmpty());
    update();
}

void ChannelBar::setConversation(const QString& peerName) {
    shows_ = Shows::Conversation;
    name_ = peerName;

    trail_.clear();
    note_.clear();
    path_.clear();
    pathBoxes_.clear();

    setTabs({}, -1);
    setNavigator(QString());
    setModeration(QString(), QString(), false);
    setToolTip(synapsys::ui::plainToolTip(name_));
    update();
}

void ChannelBar::clear() {
    shows_ = Shows::Nothing;

    name_.clear();
    trail_.clear();
    note_.clear();
    path_.clear();
    pathBoxes_.clear();

    setTabs({}, -1);
    setNavigator(QString());
    setModeration(QString(), QString(), false);
    setToolTip(QString());
    update();
}

void ChannelBar::setTrail(const QString& place) {
    if (place == trail_) return;

    trail_ = place;
    setToolTip(synapsys::ui::plainToolTip(trail_.isEmpty() ? name_ : trail_));
    setMouseTracking(!trail_.isEmpty());
    if (trail_.isEmpty()) unsetCursor();
    back_ = QRect();
    update();
}

void ChannelBar::setTabs(const QStringList& names, int current) {
    if (names != tabNames_) {
        tabNames_ = names;
        for (QAbstractButton* b : tabGroup_->buttons()) {
            tabGroup_->removeButton(b);
            b->deleteLater();
        }

        for (int i = 0; i < names.size(); ++i) {
            auto* tab = new QPushButton(names[i], tabs_);
            tab->setObjectName(QStringLiteral("channelBarTab"));
            tab->setCheckable(true);
            tab->setCursor(Qt::PointingHandCursor);
            tab->setFocusPolicy(Qt::NoFocus);
            tabGroup_->addButton(tab, i);
            tabs_->layout()->addWidget(tab);
        }
    }

    if (QAbstractButton* picked = tabGroup_->button(current)) picked->setChecked(true);
    tabs_->setVisible(!names.isEmpty());
    update();
}

void ChannelBar::setNavigator(const QString& span) {
    span_->setText(span);
    navigator_->setVisible(!span.isEmpty() && shows_ == Shows::Channel);
    placeNavigator();
    update();
}

void ChannelBar::setNote(const QString& note) {
    if (note == note_) return;
    note_ = note;

    // Cut short where it does not fit: whole on hover.
    setToolTip(synapsys::ui::plainToolTip(note_.isEmpty() ? name_ : name_ + QLatin1Char('\n') + note_));
    update();
}

int ChannelBar::nameWidth() const {
    QFont nameFont = font();
    nameFont.setWeight(QFont::DemiBold);
    const QFontMetrics fm(nameFont);
    return fm.horizontalAdvance(fm.elidedText(name_, Qt::ElideRight, kNavigatedName));
}

void ChannelBar::placeNavigator() {
    // The glyph, the name, and a line between gaps, before it.
    const int room = navigator_->isVisible() ? kGlyph + 9 + nameWidth() + 2 * kSeparatorGap + 1 : 0;
    nameRoom_->changeSize(room, 0, QSizePolicy::Fixed, QSizePolicy::Minimum);
    if (layout()) layout()->invalidate();
}

int ChannelBar::currentTab() const {
    return tabNames_.isEmpty() ? -1 : tabGroup_->checkedId();
}

void ChannelBar::setPath(const QStringList& places) {
    if (places == path_) return;

    path_ = places;
    pathBoxes_.clear();
    setToolTip(synapsys::ui::plainToolTip(path_.isEmpty() ? name_ : name_ + QStringLiteral(" / ") + path_.join(QStringLiteral(" / "))));
    setMouseTracking(!path_.isEmpty() || !trail_.isEmpty());
    if (path_.isEmpty()) unsetCursor();
    update();
}

void ChannelBar::mousePressEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    if (!trail_.isEmpty() && event->button() == Qt::LeftButton && back_.contains(pos)) {
        emit backRequested();
        event->accept();
        return;
    }

    for (int i = 0; i < pathBoxes_.size(); ++i) {
        if (event->button() != Qt::LeftButton || !pathBoxes_[i].contains(pos)) continue;
        emit pathClicked(i);
        event->accept();
        return;
    }

    QWidget::mousePressEvent(event);
}

void ChannelBar::mouseMoveEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    bool leads = !trail_.isEmpty() && back_.contains(pos);
    for (const QRect& box : std::as_const(pathBoxes_)) leads = leads || box.contains(pos);

    if (!trail_.isEmpty() || !path_.isEmpty()) setCursor(leads ? Qt::PointingHandCursor : Qt::ArrowCursor);
    QWidget::mouseMoveEvent(event);
}

void ChannelBar::paintEvent(QPaintEvent* event) {
    QWidget::paintEvent(event);
    if (shows_ == Shows::Nothing) return;

    // Inside a channel: the way back to it, by its name, then where.
    if (!trail_.isEmpty() && shows_ == Shows::Channel) {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        QColor muted = palette().text().color();
        muted.setAlpha(160);
        const int mid = height() / 2;
        int x = kPad;

        p.setPen(QPen(muted, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(QPolygon({ QPoint(x + 9, mid - 6), QPoint(x + 3, mid), QPoint(x + 9, mid + 6) }));
        x += 16;

        QFont small = font();
        small.setPointSizeF(std::max(7.0, font().pointSizeF() - 1.0));
        const QFontMetrics sm(small);
        const QString name = sm.elidedText(name_, Qt::ElideRight, 160);
        p.setFont(small);
        p.drawText(QRect(x, 0, sm.horizontalAdvance(name), height()), Qt::AlignLeft | Qt::AlignVCenter, name);
        back_ = QRect(kPad - 4, 0, x + sm.horizontalAdvance(name) - kPad + 8, height());
        x += sm.horizontalAdvance(name) + 8;

        QColor faint = muted;
        faint.setAlpha(100);
        p.setPen(faint);
        p.drawText(QRect(x, 0, sm.horizontalAdvance(QStringLiteral("/")), height()), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("/"));
        x += sm.horizontalAdvance(QStringLiteral("/")) + 8;

        QFont placeFont = font();
        placeFont.setWeight(QFont::DemiBold);
        const QFontMetrics fm(placeFont);
        const int right = chips_->isVisible() ? chips_->x() - 12 : tabs_->isVisible() ? tabs_->x() - 12 : secondary_->isVisible() ? secondary_->x() - 12
                    : action_->isVisible() ? action_->x() - 12 : this->width() - kPad;
        const int width = std::max(0, right - x);

        p.setFont(placeFont);
        p.setPen(palette().text().color());
        p.drawText(QRect(x, 0, width, height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(trail_, Qt::ElideRight, width));
        return;
    }

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    QColor muted = palette().text().color();
    muted.setAlpha(150);

    int x = kPad;
    const QRect glyph(x, (height() - kGlyph) / 2, kGlyph, kGlyph);
    if (shows_ == Shows::Channel) {
        p.drawPixmap(glyph, ChannelItemDelegate::typeGlyph(type_, kGlyph, muted, devicePixelRatioF()));
    } else {
        // A conversation is with someone: '@' and their name.
        QFont at = font();
        at.setPixelSize(kGlyph);
        at.setWeight(QFont::DemiBold);
        p.setFont(at);
        p.setPen(muted);
        p.drawText(glyph, Qt::AlignCenter, QStringLiteral("@"));
    }
    x = glyph.right() + 9;

    QFont nameFont = font();
    nameFont.setWeight(QFont::DemiBold);
    const QFontMetrics fm(nameFont);
    p.setFont(nameFont);
    p.setPen(palette().text().color());

    // Clear of the buttons at the right end.
    const int right = chips_->isVisible() ? chips_->x() - 12 : tabs_->isVisible() ? tabs_->x() - 12 : secondary_->isVisible() ? secondary_->x() - 12
                    : action_->isVisible() ? action_->x() - 12 : this->width() - kPad;
    const int width = std::max(0, right - x);
    const bool navigated = navigator_->isVisible();
    const bool noted = !note_.isEmpty() && !navigated && path_.isEmpty() && shows_ == Shows::Channel;
    const QString name = fm.elidedText(name_, Qt::ElideRight, path_.isEmpty() && !navigated && !noted ? width : std::min(width, kNavigatedName));
    p.drawText(QRect(x, 0, width, height()), Qt::AlignLeft | Qt::AlignVCenter, name);

    // A line between the name and the navigator or the note.
    if (navigated || noted) {
        const int line = x + fm.horizontalAdvance(name) + kSeparatorGap;
        QColor faint = muted;
        faint.setAlpha(70);
        p.fillRect(QRect(line, (height() - 20) / 2, 1, 20), faint);

        // The note in what is left, muted.
        if (noted) {
            const int from = line + 1 + kSeparatorGap;
            const int room = std::max(0, right - from);
            p.setFont(font());
            p.setPen(muted);
            p.drawText(QRect(from, 0, room, height()), Qt::AlignLeft | Qt::AlignVCenter,
                       QFontMetrics(font()).elidedText(note_, Qt::ElideRight, room));
        }
    }

    if (path_.isEmpty() || shows_ != Shows::Channel) return;

    // Where in the channel: each place smaller, the ones before the last leading back to them.
    x += fm.horizontalAdvance(name) + 10;
    QFont small = font();
    small.setPointSizeF(std::max(7.0, font().pointSizeF() - 1.0));
    const QFontMetrics sm(small);
    p.setFont(small);
    QColor faint = muted;
    faint.setAlpha(100);

    pathBoxes_.clear();

    for (int i = 0; i < path_.size() && x < right; ++i) {
        const bool last = i == path_.size() - 1;
        p.setPen(faint);
        p.drawText(QRect(x, 0, sm.horizontalAdvance(QStringLiteral("/")), height()), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("/"));
        x += sm.horizontalAdvance(QStringLiteral("/")) + 10;

        // The last takes what is left; the others a fair share.
        const int room = std::max(0, right - x);
        const QString place = sm.elidedText(path_[i], Qt::ElideRight, last ? room : std::min(room, 180));
        p.setPen(last ? palette().text().color() : muted);
        p.drawText(QRect(x, 0, room, height()), Qt::AlignLeft | Qt::AlignVCenter, place);

        if (!last) pathBoxes_.append(QRect(x - 4, 0, sm.horizontalAdvance(place) + 8, height()));
        x += sm.horizontalAdvance(place) + 10;
    }
}
