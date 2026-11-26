#include "RolesView.h"
#include "src/ui/base/widgets/Chip.h"
#include "src/theme/Typography.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/widgets/ElidedLabel.h"

#include <QAbstractButton>
#include <QCoreApplication>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>

namespace rm = synapsys::model::rolemenu;

namespace {
    QString phrase(const char* key) { return QCoreApplication::translate("RolesView", key); }

    QLabel* plain(const QString& words, const char* objectName, QWidget* parent, bool wrap = true) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(wrap);
        return l;
    }

    /** @brief The narrowest a tile is before the tiles go to fewer columns; and the most columns. */
    constexpr int kTileMin = 196;
    constexpr int kMaxColumns = 3;
    constexpr int kTileGap = 8;
    constexpr int kTileHeight = 72;
}

/**
 * @class RoleTile
 * @brief One role: its colour, name, a line about it and how many hold it; ticked when the reader does.
 */
class RoleTile : public QAbstractButton {
public:
    RoleTile(const RolesView::Role& role, QWidget* parent) : QAbstractButton(parent), role_(role) {
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(kTileHeight);
        setMinimumWidth(0);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setAccessibleName(role.name);
        setAccessibleDescription(role.about);
        setToolTip(synapsys::ui::plainToolTip(role.about.isEmpty() ? role.name : role.name + QLatin1Char('\n') + role.about));
    }

    quint64 roleId() const { return role_.id; }
    bool locked() const { return role_.locked; }

    void setCount(int count) {
        count_ = count;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        const auto& theme = synapsys::theme::ThemeColors::instance();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        // Picked: the accent's edge, twice as thick, over a wash of it. Hovered: the hover edge.
        const bool on = isChecked();
        QColor fill = theme.color(QStringLiteral("bg-elevated"));
        if (on) {
            const QColor accent = theme.color(QStringLiteral("accent"));
            fill = QColor((fill.red() * 78 + accent.red() * 22) / 100, (fill.green() * 78 + accent.green() * 22) / 100,
                          (fill.blue() * 78 + accent.blue() * 22) / 100);
        }
        const QColor edge = on ? theme.color(QStringLiteral("accent"))
                          : underMouse() && isEnabled() ? theme.color(QStringLiteral("border-hover"))
                                                        : theme.color(QStringLiteral("border"));
        const qreal pen = on ? 2.0 : 1.0;
        const QRectF box = QRectF(rect()).adjusted(pen / 2, pen / 2, -pen / 2, -pen / 2);
        p.setPen(QPen(edge, pen));
        p.setBrush(fill);
        p.drawRoundedRect(box, 10, 10);

        if (!isEnabled()) p.setOpacity(0.55);

        // The role's colour.
        constexpr int left = 12;
        const QColor dot = role_.color ? QColor::fromRgb(role_.color) : theme.color(QStringLiteral("text-muted"));
        p.setPen(Qt::NoPen);
        p.setBrush(dot);
        p.drawEllipse(QRectF(left, (height() - 14) / 2.0, 14, 14));

        // The tick, or the ring it goes in.
        const QRectF check(width() - 12 - 20, (height() - 20) / 2.0, 20, 20);
        if (on) {
            p.setBrush(theme.color(QStringLiteral("accent")));
            p.drawEllipse(check);
            QPen tick(theme.color(QStringLiteral("selected-text")), 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            p.setPen(tick);
            p.setBrush(Qt::NoBrush);
            QPainterPath path;
            path.moveTo(check.left() + 5.5, check.center().y() + 0.5);
            path.lineTo(check.left() + 8.5, check.center().y() + 3.5);
            path.lineTo(check.right() - 5, check.center().y() - 3.5);
            p.drawPath(path);
        } else {
            p.setPen(QPen(theme.color(QStringLiteral("border-hover")), 1));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(check.adjusted(0.5, 0.5, -0.5, -0.5));
        }

        // Name, a line about it, how many: the words between the dot and the tick, cut where they run out.
        const int x = left + 14 + 12;
        const int room = std::max(0, static_cast<int>(check.left()) - 12 - x);
        QFont nameFont = font();
        nameFont = synapsys::theme::textFont(synapsys::theme::Text::Body, nameFont);
        nameFont.setWeight(QFont::DemiBold);
        QFont aboutFont = font();
        aboutFont = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, aboutFont);
        QFont countFont = font();
        countFont = synapsys::theme::textFont(synapsys::theme::Text::Badge, countFont);

        const QFontMetrics nm(nameFont), am(aboutFont), cm(countFont);
        const bool hasAbout = !role_.about.isEmpty();
        const int total = nm.height() + 2 + (hasAbout ? am.height() + 2 : 0) + cm.height();
        int y = (height() - total) / 2;

        p.setFont(nameFont);
        p.setPen(theme.color(QStringLiteral("text-bright")));
        p.drawText(QRect(x, y, room, nm.height()), Qt::AlignLeft | Qt::AlignVCenter, nm.elidedText(role_.name, Qt::ElideRight, room));
        y += nm.height() + 2;

        if (hasAbout) {
            p.setFont(aboutFont);
            p.setPen(theme.color(QStringLiteral("text-muted")));
            p.drawText(QRect(x, y, room, am.height()), Qt::AlignLeft | Qt::AlignVCenter, am.elidedText(role_.about, Qt::ElideRight, room));
            y += am.height() + 2;
        }

        p.setFont(countFont);
        p.setPen(theme.color(QStringLiteral("text-faint")));
        const QString count = role_.locked ? phrase("label.rolesTileLocked")
                            : count_ == 1 ? phrase("label.rolesTileOneMember") : phrase("label.rolesTileMembers").arg(count_);
        p.drawText(QRect(x, y, room, cm.height()), Qt::AlignLeft | Qt::AlignVCenter, cm.elidedText(count, Qt::ElideRight, room));
    }

    void enterEvent(QEnterEvent* event) override {
        QAbstractButton::enterEvent(event);
        update();
    }

    void leaveEvent(QEvent* event) override {
        QAbstractButton::leaveEvent(event);
        update();
    }

private:
    RolesView::Role role_;
    int count_ = 0;
};

RolesView::RolesView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("rolesView"));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("rolesScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    // Nothing of its own over the rounded panel behind it.
    scroll->viewport()->setAutoFillBackground(false);

    auto* page = new QWidget(scroll);
    page->setObjectName(QStringLiteral("rolesPage"));
    auto* body = new QVBoxLayout(page);
    body->setContentsMargins(22, 18, 22, 18);
    body->setSpacing(16);

    auto* heading = new QVBoxLayout;
    heading->setSpacing(4);
    title_ = plain(QString(), "rolesTitle", page);
    intro_ = plain(QString(), "rolesIntro", page);
    heading->addWidget(title_);
    heading->addWidget(intro_);
    body->addLayout(heading);

    // Why the reader may look but not pick, when they may not.
    note_ = plain(QString(), "rolesNote", page);
    note_->hide();
    body->addWidget(note_);

    empty_ = plain(QString(), "rolesEmpty", page);
    empty_->hide();
    body->addWidget(empty_);

    groupsBox_ = new QVBoxLayout;
    groupsBox_->setSpacing(16);
    body->addLayout(groupsBox_);
    body->addStretch(1);

    scroll->setWidget(page);
    column->addWidget(scroll, 1);

    retranslate();
}

void RolesView::retranslate() {
    title_->setText(pageTitle_.isEmpty() ? phrase("label.rolesTitle") : pageTitle_);
    note_->setText(heldBack_ == Held::Rules ? phrase("label.rolesAgreeFirst")
                   : heldBack_ == Held::TimedOut ? phrase("label.rolesTimedOut") : QString());
    empty_->setText(loading_ ? phrase("label.rolesLoading") : mayEdit_ ? phrase("label.rolesEmptyEditor") : phrase("label.rolesEmpty"));
    intro_->setText(description_);
    intro_->setVisible(!description_.isEmpty());
}

void RolesView::setLoading() {
    loading_ = true;
    pageTitle_.clear();
    description_.clear();
    groups_.clear();
    rebuild();
}

void RolesView::setPage(const QString& title, const QString& description, const QList<Group>& groups,
                        const QHash<quint64, int>& counts, const QSet<quint64>& held, bool mayEdit, Held heldBack) {
    loading_ = false;
    pageTitle_ = title;
    description_ = description;
    groups_ = groups;
    counts_ = counts;
    held_ = held;
    mayEdit_ = mayEdit;
    heldBack_ = heldBack;
    waiting_ = false;
    rebuild();
}

void RolesView::setCounts(const QHash<quint64, int>& counts) {
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) counts_.insert(it.key(), it.value());
    refreshState();
}

void RolesView::setHeld(const QSet<quint64>& held) {
    held_ = held;
    refreshState();
}

void RolesView::setWaiting(bool waiting) {
    waiting_ = waiting;
    refreshState();
}

void RolesView::rebuild() {
    // Whatever was there goes; the groups are few and come again whole.
    for (Shown& s : shown_)
        for (RoleTile* tile : s.tiles) tile->deleteLater();
    while (QLayoutItem* item = groupsBox_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    shown_.clear();
    columns_ = 0;

    QWidget* page = groupsBox_->parentWidget();
    for (const Group& g : groups_) {
        auto* box = new QWidget(page);
        box->setObjectName(QStringLiteral("rolesGroup"));
        auto* v = new QVBoxLayout(box);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(8);

        // Its name, its rule as a chip, and how many are held.
        auto* head = new QHBoxLayout;
        head->setSpacing(10);
        // Its name gives way first, an ellipsis where it is cut; the chip and the count keep their words.
        auto* name = new ElidedLabel(box);
        name->setObjectName(QStringLiteral("rolesGroupName"));
        // Measured in the font its style gives it, not the one it had before.
        name->ensurePolished();
        name->setFullText(g.name.toUpper());
        name->setToolTip(synapsys::ui::plainToolTip(g.name));
        auto* chip = synapsys::ui::Chip::status(g.mode == rm::Mode::One ? phrase("label.rolesModeOne")
                                                : g.mode == rm::Mode::UpTo ? phrase("label.rolesModeUpTo").arg(g.max) : phrase("label.rolesModeMany"),
                                                synapsys::ui::Tone::Quiet, box);
        Shown shown;
        shown.status = plain(QString(), "rolesGroupStatus", box, false);
        head->addWidget(name, 0);
        head->addWidget(chip, 0);
        head->addWidget(shown.status, 0);
        head->addStretch(1);
        v->addLayout(head);

        shown.grid = new QGridLayout;
        shown.grid->setSpacing(kTileGap);
        v->addLayout(shown.grid);

        for (const Role& r : g.roles) {
            auto* tile = new RoleTile(r, box);
            connect(tile, &QAbstractButton::clicked, this, [this, tile] {
                // As it was before the click: the answer sets it.
                const bool on = !held_.contains(tile->roleId());
                tile->setChecked(!on);
                emit pickRequested(tile->roleId(), on);
            });
            shown.tiles.append(tile);
        }
        shown_.append(shown);
        groupsBox_->addWidget(box);
    }

    empty_->setVisible(groups_.isEmpty());
    note_->setVisible(heldBack_ != Held::No && !groups_.isEmpty());
    retranslate();
    placeTiles();
    refreshState();
}

void RolesView::placeTiles() {
    const QMargins margins = groupsBox_->parentWidget()->layout()->contentsMargins();
    const int room = groupsBox_->parentWidget()->width() - margins.left() - margins.right() + kTileGap;
    const int columns = std::clamp(room / (kTileMin + kTileGap), 1, kMaxColumns);
    if (columns == columns_) return;
    columns_ = columns;

    for (Shown& s : shown_) {
        for (RoleTile* tile : s.tiles) s.grid->removeWidget(tile);
        for (int i = 0; i < s.tiles.size(); ++i) s.grid->addWidget(s.tiles.at(i), i / columns, i % columns);
        for (int c = 0; c < kMaxColumns; ++c) s.grid->setColumnStretch(c, c < columns ? 1 : 0);
    }
}

void RolesView::refreshState() {
    for (int g = 0; g < shown_.size() && g < groups_.size(); ++g) {
        const Group& group = groups_.at(g);
        int held = 0;
        for (const Role& r : group.roles) held += held_.contains(r.id) ? 1 : 0;

        // "1 chosen", "3 of 5 chosen"; nothing said before the first.
        Shown& s = shown_[g];
        s.status->setText(group.mode == rm::Mode::UpTo ? phrase("label.rolesChosenOf").arg(held).arg(group.max)
                          : held > 0 ? phrase("label.rolesChosen").arg(held) : QString());

        for (RoleTile* tile : s.tiles) {
            const bool on = held_.contains(tile->roleId());
            tile->setChecked(on);
            tile->setCount(counts_.value(tile->roleId()));

            // A held role can always be dropped; one not held is picked only while the reader may and the group has room.
            const bool full = group.mode == rm::Mode::UpTo && held >= group.max;
            tile->setEnabled(!waiting_ && heldBack_ == Held::No && (on || (!tile->locked() && !full)));
        }
    }
}

void RolesView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    placeTiles();
}

void RolesView::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) rebuild();
    QWidget::changeEvent(event);
}
