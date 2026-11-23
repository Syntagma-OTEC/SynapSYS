#include "ServerColumn.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/Avatars.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/people/MemberItemDelegate.h"
#include "src/media/AvatarCache.h"

#include <QAbstractButton>
#include <QApplication>
#include <QContextMenuEvent>
#include <QEvent>
#include <QFrame>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>
#include <QVBoxLayout>

namespace {
    // As the board has it: 56 wide, 40 badges 8 apart, the current one marked by a bar 4 by 32 at the edge.
    constexpr int kWidth = 56;
    constexpr int kBadge = 40;
    constexpr int kGap = 8;

    /** @brief A saved server's badge: its picture or initial, a little faded unless it is the current one or hovered. */
    class Badge : public QAbstractButton {
    public:
        Badge(const ServerColumn::Entry& entry, QWidget* parent) : QAbstractButton(parent), entry_(entry) {
            setObjectName(QStringLiteral("serverColumnBadge"));
            setFixedSize(kBadge, kBadge);
            setCursor(Qt::PointingHandCursor);
            setAttribute(Qt::WA_Hover, true);
            setAccessibleName(entry.name);
        }

        const ServerColumn::Entry& entry() const { return entry_; }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setOpacity(entry_.current || underMouse() || hasFocus() ? 1.0 : 0.9);
            p.drawPixmap(rect(), synapsys::ui::avatar::of(entry_.name, entry_.iconBase64, kBadge, false,
                                                          MemberItemDelegate::serverKey(entry_.iconBase64)));
            if (hasFocus()) {
                p.setOpacity(1.0);
                p.setPen(QPen(synapsys::theme::ThemeColors::instance().color(QStringLiteral("accent")), 2));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(QRectF(rect()).adjusted(1, 1, -1, -1));
            }
        }

    private:
        ServerColumn::Entry entry_;
    };

    /** @brief Personal at the column's foot: the notebook, on a disc that is red while Personal is open. */
    class PersonalButton : public QAbstractButton {
    public:
        explicit PersonalButton(QWidget* parent) : QAbstractButton(parent) {
            setObjectName(QStringLiteral("serverColumnPersonal"));
            setFixedSize(kBadge, kBadge);
            setCheckable(true);
            setCursor(Qt::PointingHandCursor);
            setAttribute(Qt::WA_Hover, true);
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            const auto& theme = synapsys::theme::ThemeColors::instance();
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(Qt::NoPen);
            p.setBrush(theme.color(isChecked() ? QStringLiteral("accent-pressed") : underMouse() ? QStringLiteral("border-hover")
                                                                                                  : QStringLiteral("hover-surface")));
            p.drawEllipse(rect());
            const QColor glyph = theme.color(isChecked() ? QStringLiteral("selected-text") : QStringLiteral("text-primary"));
            p.drawPixmap((width() - 18) / 2, (height() - 18) / 2, synapsys::ui::iconPixmap(u"notebook", 18, glyph, devicePixelRatioF()));
        }
    };
}

ServerColumn::ServerColumn(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("serverColumn"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    setFixedWidth(kWidth);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, kGap, 0, kGap);
    column->setSpacing(kGap);

    list_ = new QVBoxLayout;
    list_->setContentsMargins(0, 0, 0, 0);
    list_->setSpacing(kGap);
    column->addLayout(list_);

    auto* line = new QFrame(this);
    line->setObjectName(QStringLiteral("serverColumnLine"));
    line->setFixedSize(28, 1);
    column->addWidget(line, 0, Qt::AlignHCenter);

    add_ = new QToolButton(this);
    add_->setObjectName(QStringLiteral("serverColumnAdd"));
    add_->setFixedSize(kBadge, kBadge);
    add_->setIconSize(QSize(16, 16));
    add_->setCursor(Qt::PointingHandCursor);
    add_->setIcon(synapsys::ui::themedIcon(u"plus"));
    connect(add_, &QToolButton::clicked, this, &ServerColumn::addRequested);
    column->addWidget(add_, 0, Qt::AlignHCenter);

    column->addStretch(1);

    personal_ = new PersonalButton(this);
    connect(personal_, &QAbstractButton::clicked, this, [this] {
        // Ticked by the list being open, not by the click: it stays as the left column says.
        personal_->setChecked(!personal_->isChecked());
        emit personalRequested();
    });
    column->addWidget(personal_, 0, Qt::AlignHCenter);

    // A badge's picture lands after the first paint.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this](const QString&) {
        for (QAbstractButton* b : std::as_const(badges_)) b->update();
    });
    connect(&AvatarCache::instance(), &AvatarCache::framesAdvanced, this, [this] {
        if (!isVisible()) return;
        for (QAbstractButton* b : std::as_const(badges_)) b->update();
    });
    retranslate();
}

QSize ServerColumn::sizeHint() const {
    return QSize(kWidth, QWidget::sizeHint().height());
}

void ServerColumn::setServers(const QVector<Entry>& servers) {
    for (QAbstractButton* b : std::as_const(badges_)) {
        list_->removeWidget(b);
        b->hide();
        b->deleteLater();
    }
    badges_.clear();
    entries_ = servers;

    for (const Entry& entry : servers) {
        auto* badge = new Badge(entry, this);
        // The servers' own words, never markup.
        // With its address: a name is the server's own choice, and two may share one.
        const QString state = entry.current ? QString() : entry.asksPassword ? tr("tooltip.columnAsksPassword") : tr("tooltip.columnSignsIn");
        QString tip = entry.name + QLatin1Char('\n') + entry.address;
        if (!state.isEmpty()) tip += QStringLiteral(" · ") + state;
        badge->setToolTip(synapsys::ui::plainToolTip(tip));
        badge->installEventFilter(this);
        const QString id = entry.id;
        connect(badge, &QAbstractButton::clicked, this, [this, id] { emit serverPicked(id); });
        list_->addWidget(badge, 0, Qt::AlignHCenter);
        badges_.append(badge);
    }
    update();
}

void ServerColumn::setPersonalChosen(bool chosen) {
    personal_->setChecked(chosen);
}

bool ServerColumn::eventFilter(QObject* watched, QEvent* event) {
    auto* badge = qobject_cast<QAbstractButton*>(watched);
    if (!badge || !badges_.contains(badge)) return QWidget::eventFilter(watched, event);

    switch (event->type()) {
        case QEvent::MouseButtonPress: {
            const auto* e = static_cast<QMouseEvent*>(event);
            if (e->button() == Qt::LeftButton) {
                pressed_ = badge;
                pressAt_ = e->globalPosition().toPoint();
            }
            break;
        }
        case QEvent::MouseMove: {
            // Far enough with the button held: a drag, which the click does not follow.
            const auto* e = static_cast<QMouseEvent*>(event);
            if (pressed_ != badge || !(e->buttons() & Qt::LeftButton)) break;
            if (!dragging_ && (e->globalPosition().toPoint() - pressAt_).manhattanLength() < QApplication::startDragDistance()) break;
            dragging_ = true;
            badge->setDown(false);
            dropIndex_ = dropIndexAt(mapFromGlobal(e->globalPosition().toPoint()).y());
            update();
            return true;
        }
        case QEvent::MouseButtonRelease: {
            if (!dragging_) break;
            const int from = int(badges_.indexOf(pressed_));
            int to = dropIndex_;
            dragging_ = false;
            dropIndex_ = -1;
            pressed_ = nullptr;
            update();
            if (from >= 0 && to >= 0) {
                if (to > from) --to;
                if (to != from) {
                    QStringList ids;
                    for (const Entry& e : std::as_const(entries_)) ids << e.id;
                    ids.move(from, to);
                    emit orderChanged(ids);
                }
            }
            return true;
        }
        case QEvent::ContextMenu: {
            const auto* e = static_cast<QContextMenuEvent*>(event);
            const int at = int(badges_.indexOf(badge));
            if (at >= 0) emit menuRequested(entries_.at(at).id, e->globalPos());
            return true;
        }
        default:
            break;
    }
    return QWidget::eventFilter(watched, event);
}

int ServerColumn::dropIndexAt(int y) const {
    for (int i = 0; i < badges_.size(); ++i)
        if (y < badges_.at(i)->geometry().center().y()) return i;
    return int(badges_.size());
}

void ServerColumn::paintEvent(QPaintEvent* event) {
    QWidget::paintEvent(event);
    const auto& theme = synapsys::theme::ThemeColors::instance();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);

    // The current server's bar, at the edge beside its badge.
    for (int i = 0; i < badges_.size(); ++i) {
        if (!entries_.at(i).current) continue;
        const QRect b = badges_.at(i)->geometry();
        p.setBrush(theme.color(QStringLiteral("text-bright")));
        QPainterPath bar;
        bar.addRoundedRect(QRectF(-3, b.center().y() - 16 + 0.5, 7, 32), 3, 3);
        p.drawPath(bar);
    }

    // Where a dragged badge would go: a line between the two it would sit between.
    if (dragging_ && dropIndex_ >= 0) {
        int y = kGap / 2;
        if (!badges_.isEmpty())
            y = dropIndex_ < badges_.size() ? badges_.at(dropIndex_)->geometry().top() - kGap / 2
                                            : badges_.last()->geometry().bottom() + kGap / 2 + 1;
        p.setBrush(theme.color(QStringLiteral("accent")));
        p.drawRoundedRect(QRectF((width() - 32) / 2.0, y - 1, 32, 3), 1.5, 1.5);
    }
}

void ServerColumn::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) {
        retranslate();
        setServers(entries_);
    }
}

void ServerColumn::retranslate() {
    add_->setToolTip(tr("tooltip.addServer"));
    add_->setAccessibleName(add_->toolTip());
    personal_->setToolTip(tr("tooltip.personal"));
    personal_->setAccessibleName(personal_->toolTip());
}
