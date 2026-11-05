#include "ChannelPermissionsPane.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"

#include "PermissionNames.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/PlainText.h"

#include <QAbstractButton>
#include <QFrame>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSvgRenderer>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

using namespace synapsys::model;

namespace {
    // The wireframe's glyphs, drawn in one colour.
    constexpr const char* kLockPath = "M6 11h12v9H6Z M8.5 11V8a3.5 3.5 0 0 1 7 0v3";
    constexpr const char* kSyncPath = "M20 12a8 8 0 0 1-14 5.3 M4 12a8 8 0 0 1 14-5.3 M18 3v4h-4 M6 21v-4h4";
    constexpr const char* kWarnPath = "M12 8v5 M12 16.5v.5 M10.3 3.9 2.6 17.5A2 2 0 0 0 4.3 20.5h15.4a2 2 0 0 0 1.7-3L13.7 3.9a2 2 0 0 0-3.4 0Z";
    constexpr const char* kCrossPath = "M6 6l12 12M18 6 6 18";
    constexpr const char* kPlusPath = "M12 5v14M5 12h14";
    constexpr const char* kTickPath = "M5 12.5l4.5 4.5L19 7";

    const auto& colours() { return synapsys::theme::ThemeColors::instance(); }

    /**
     * @brief Marks a widget that paints all of itself.
     *
     * The theme fills plain widgets with the window's colour; one marked like
     * this is drawn straight on whatever it sits on, with no box behind it.
     */
    void paintsItself(QWidget* w) { w->setProperty("paintsItself", true); }
    QColor colour(const char* role) { return colours().color(QLatin1String(role)); }

    /**
     * @brief A 24-unit stroked glyph, painted into a rectangle.
     *
     * Rendered once per glyph, colour and size into a pixmap, then drawn from
     * the cache: a page of switches repaints dozens of them on every hover.
     */
    void paintGlyph(QPainter* p, const QRectF& where, const char* path, const QColor& stroke, qreal width = 2.0) {
        const qreal dpr = p->device() ? p->device()->devicePixelRatioF() : 1.0;
        const QSize pixels = (where.size() * dpr).toSize();
        if (pixels.isEmpty()) return;

        const QString key = QStringLiteral("permissionGlyph|%1|%2|%3|%4x%5")
            .arg(QString::number(reinterpret_cast<quintptr>(path)), QString::number(stroke.rgba()), QString::number(width),
                 QString::number(pixels.width()), QString::number(pixels.height()));
        QPixmap pixmap;
        if (!QPixmapCache::find(key, &pixmap)) {
            const QByteArray svg = QByteArrayLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"")
                + stroke.name().toLatin1() + QByteArrayLiteral("\" stroke-width=\"") + QByteArray::number(width)
                + QByteArrayLiteral("\" stroke-linecap=\"round\" stroke-linejoin=\"round\"><path d=\"") + QByteArray(path)
                + QByteArrayLiteral("\"/></svg>");
            QSvgRenderer renderer(svg);
            if (!renderer.isValid()) return;

            pixmap = QPixmap(pixels);
            pixmap.fill(Qt::transparent);
            QPainter g(&pixmap);
            g.setRenderHint(QPainter::Antialiasing, true);
            renderer.render(&g, QRectF(QPointF(0, 0), QSizeF(pixels)));
            g.end();
            QPixmapCache::insert(key, pixmap);
        }
        p->drawPixmap(where, pixmap, QRectF(pixmap.rect()));
    }

    /** @brief The dot before a name: round for a role, square for a member; painted, not styled. */
    class Dot : public QWidget {
    public:
        Dot(const QColor& colour, bool square, QWidget* parent) : QWidget(parent), colour_(colour), square_(square) {
            setFixedSize(10, 10);
            paintsItself(this);
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(Qt::NoPen);
            p.setBrush(colour_);
            const qreal radius = square_ ? 2 : width() / 2.0;
            p.drawRoundedRect(QRectF(rect()), radius, radius);
        }

    private:
        QColor colour_;
        bool square_;
    };

    /** @brief A glyph on its own, the size of an icon. */
    class Glyph : public QWidget {
    public:
        Glyph(const char* path, const char* role, int size, QWidget* parent)
            : QWidget(parent), path_(path), role_(role) {
            setFixedSize(size, size);
            paintsItself(this);
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            paintGlyph(&p, rect(), path_, colour(role_));
        }

    private:
        const char* path_;
        const char* role_;
    };

    /** @brief A small round button with a cross or a plus. */
    class RoundButton : public QAbstractButton {
    public:
        RoundButton(const char* path, int size, bool outlined, QWidget* parent)
            : QAbstractButton(parent), path_(path), outlined_(outlined) {
            setFixedSize(size, size);
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::TabFocus);
            paintsItself(this);
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            if (!isEnabled()) p.setOpacity(0.4);

            const QRectF disc = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
            const bool lit = underMouse() || hasFocus();
            p.setPen(outlined_ ? QPen(colour(lit ? "accent" : "border-hover"), 1) : Qt::NoPen);
            p.setBrush(outlined_ ? (lit ? colour("hover-surface") : QColor(Qt::transparent))
                                 : colour(lit ? "border-hover" : "border"));
            p.drawEllipse(disc);

            const qreal inset = width() * 0.27;
            paintGlyph(&p, disc.adjusted(inset, inset, -inset, -inset), path_, colour("text-primary"), 3.0);
        }

    private:
        const char* path_;
        bool outlined_;
    };

    /** @brief An on/off switch: a track with a knob, the accent colour when on. */
    class ToggleSwitch : public QAbstractButton {
    public:
        explicit ToggleSwitch(QWidget* parent) : QAbstractButton(parent) {
            setCheckable(true);
            setFixedSize(40, 22);
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::StrongFocus);
            paintsItself(this);
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            if (!isEnabled()) p.setOpacity(0.45);

            const QRectF track = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
            p.setPen(hasFocus() ? QPen(colour("accent-hover"), 1.5) : Qt::NoPen);
            p.setBrush(colour(isChecked() ? "accent" : "border-hover"));
            p.drawRoundedRect(track, track.height() / 2, track.height() / 2);

            const qreal knob = height() - 6;
            const qreal x = isChecked() ? width() - 3 - knob : 3;
            p.setPen(Qt::NoPen);
            p.setBrush(colour(isChecked() ? "selected-text" : "text-primary"));
            p.drawEllipse(QRectF(x, 3, knob, knob));
        }
    };

    /**
     * @brief Deny, inherit and allow, side by side; one of them lit.
     *
     * A click picks a part; Left and Right step through them with the keyboard.
     */
    class TriSwitch : public QWidget {
    public:
        enum State { Deny = 0, Inherit = 1, Allow = 2 };

        TriSwitch(State state, std::function<void(State)> onPick, QWidget* parent)
            : QWidget(parent), state_(state), onPick_(std::move(onPick)) {
            setFixedSize(3 * kPart + 2, 28);
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::StrongFocus);
            setMouseTracking(true);
            paintsItself(this);
        }

        State state() const { return state_; }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);
            if (!isEnabled()) p.setOpacity(0.4);

            const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
            QPainterPath outline;
            outline.addRoundedRect(frame, 7, 7);
            p.setClipPath(outline);

            for (int part = Deny; part <= Allow; ++part) {
                const QRectF cell(1 + part * kPart, 0, kPart, height());
                const bool on = part == state_;

                // Lit in the colour of what it means; pointed at, a shade.
                QColor fill = Qt::transparent;
                if (on) fill = part == Deny ? colour("accent") : part == Allow ? allowColour() : colour("border");
                else if (isEnabled() && part == hovered_) fill = colour("hover-surface");
                p.fillRect(cell, fill);

                const QColor ink = on ? (part == Inherit ? colour("text-bright") : colour("selected-text")) : colour("text-muted");
                const QRectF mark = QRectF(cell.center().x() - 6.5, cell.center().y() - 6.5, 13, 13);
                if (part == Deny) paintGlyph(&p, mark.adjusted(0.5, 0.5, -0.5, -0.5), kCrossPath, ink, 3.0);
                else if (part == Allow) paintGlyph(&p, mark, kTickPath, ink, 3.0);
                else {
                    QFont f = font();
                    f = synapsys::theme::textFont(synapsys::theme::Text::Body, f);
                    p.setFont(f);
                    p.setPen(ink);
                    p.drawText(cell, Qt::AlignCenter, QStringLiteral("⁄"));
                }
            }

            p.setClipping(false);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(colour(hasFocus() ? "accent-hover" : "border-hover"), 1));
            p.drawPath(outline);
            p.setPen(QPen(colour("border-hover"), 1));
            for (int part = 1; part <= 2; ++part) {
                const qreal x = 1 + part * kPart - 0.5;
                p.drawLine(QPointF(x, 1), QPointF(x, height() - 1));
            }
        }

        void mouseMoveEvent(QMouseEvent* event) override {
            const int part = partAt(event->position().x());
            if (part != hovered_) {
                hovered_ = part;
                update();
            }
        }

        void leaveEvent(QEvent*) override {
            hovered_ = -1;
            update();
        }

        void mouseReleaseEvent(QMouseEvent* event) override {
            if (event->button() != Qt::LeftButton || !rect().contains(event->position().toPoint())) return;
            pick(static_cast<State>(partAt(event->position().x())));
        }

        void keyPressEvent(QKeyEvent* event) override {
            if (event->key() == Qt::Key_Left && state_ > Deny) pick(static_cast<State>(state_ - 1));
            else if (event->key() == Qt::Key_Right && state_ < Allow) pick(static_cast<State>(state_ + 1));
            else QWidget::keyPressEvent(event);
        }

        bool event(QEvent* event) override {
            // Each part says what it does.
            if (event->type() == QEvent::ToolTip) {
                auto* help = static_cast<QHelpEvent*>(event);
                const int part = partAt(help->pos().x());
                const QString tip = part == Deny ? ChannelPermissionsPane::tr("tooltip.deny")
                                  : part == Allow ? ChannelPermissionsPane::tr("tooltip.allow")
                                                  : ChannelPermissionsPane::tr("tooltip.inherit");
                QToolTip::showText(help->globalPos(), tip, this);
                return true;
            }
            return QWidget::event(event);
        }

    private:
        static constexpr int kPart = 34;

        State state_;
        std::function<void(State)> onPick_;
        int hovered_ = -1;

        static QColor allowColour() {
            // The online green, deep enough for white on it.
            return colour("status-online").darker(170);
        }

        static int partAt(qreal x) { return std::clamp(int((x - 1) / kPart), 0, 2); }

        void pick(State state) {
            if (state == state_ || !isEnabled()) return;
            state_ = state;
            update();

            // Last: what it reports may well replace this switch.
            if (onPick_) onPick_(state);
        }
    };

    /** @brief One role or member on the left: a dot, the name, and what it is. */
    class SubjectRow : public QAbstractButton {
    public:
        SubjectRow(const ChannelPermissionsPane::Subject& subject, const QString& kind, QWidget* parent)
            : QAbstractButton(parent), subject_(subject), kind_(kind) {
            setCheckable(true);
            setFixedHeight(synapsys::theme::DisplayPrefs::textPx(32));
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::TabFocus);
            setToolTip(synapsys::ui::plainToolTip(subject.name));
            setAccessibleName(subject.name);
            paintsItself(this);
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);

            if (isChecked() || underMouse() || hasFocus()) {
                p.setPen(Qt::NoPen);
                p.setBrush(colour(isChecked() ? "border" : "hover-surface"));
                p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
            }

            const QRectF dot(8, height() / 2.0 - 5, 10, 10);
            p.setPen(Qt::NoPen);
            p.setBrush(subject_.colour.isValid() ? subject_.colour : colour("text-disabled"));
            if (subject_.who.member) p.drawRoundedRect(dot, 2, 2);
            else p.drawEllipse(dot);

            int right = width() - 8;
            if (!kind_.isEmpty()) {
                QFont small = font();
                small = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, small);
                const QFontMetrics fm(small);
                const int w = fm.horizontalAdvance(kind_);
                p.setFont(small);
                p.setPen(colour("text-faint"));
                p.drawText(QRect(right - w, 0, w, height()), Qt::AlignRight | Qt::AlignVCenter, kind_);
                right -= w + 8;
            }

            p.setFont(font());
            p.setPen(colour("text-primary"));
            const QRect text(26, 0, std::max(0, right - 26), height());
            p.drawText(text, Qt::AlignLeft | Qt::AlignVCenter, fontMetrics().elidedText(subject_.name, Qt::ElideRight, text.width()));
        }

    private:
        ChannelPermissionsPane::Subject subject_;
        QString kind_;
    };

    /** @brief The list of roles and members beside the switches, and the least the switches keep beside it. */
    constexpr int kSubjectsWidth = 210;
    constexpr int kSwitchesWidth = 300;

    /** @brief A framed box, as the boxes of the tab are drawn. */
    QFrame* box(QWidget* parent, bool warning = false) {
        auto* frame = new QFrame(parent);
        frame->setObjectName(QStringLiteral("permissionBox"));
        frame->setProperty("warning", warning);
        frame->setAttribute(Qt::WA_StyledBackground, true);
        return frame;
    }

    /** @brief A label of the app's own words, with an object name for its style. */
    QLabel* label(const QString& text, const char* name, QWidget* parent, bool wrap = false) {
        auto* l = synapsys::ui::plainLabel(new QLabel(text, parent));
        l->setObjectName(QLatin1String(name));
        l->setWordWrap(wrap);
        return l;
    }

    QRect globalRect(const QWidget* w) { return QRect(w->mapToGlobal(QPoint(0, 0)), w->size()); }

    /** @return Whether two subjects are the same role or member. */
    bool same(const Overwrite& a, const Overwrite& b) { return a.sameSubject(b); }
}

ChannelPermissionsPane::ChannelPermissionsPane(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("channelPermissionsPane"));

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);

    // Scrolled when the window is short, so the switches keep their size.
    scroll_ = new QScrollArea(this);
    scroll_->setObjectName(QStringLiteral("sidePanelScroll"));
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);

    // Across only when even the stacked page does not fit: nothing is ever cut off.
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    column->addWidget(scroll_);

    // The theme fills every plain widget; these lie on the pane instead.
    scroll_->viewport()->setObjectName(QStringLiteral("permissionPart"));

    selected_.id = kEveryoneRoleId;
}

void ChannelPermissionsPane::setView(const View& view) {
    view_ = view;

    // The one picked stays picked while it is listed; otherwise @everyone, at the top.
    const bool listed = std::any_of(view_.subjects.cbegin(), view_.subjects.cend(),
                                    [this](const Subject& s) { return same(s.who, selected_); });
    if (!listed && !view_.subjects.isEmpty()) selected_ = view_.subjects.first().who;

    rebuild();
}

void ChannelPermissionsPane::selectSubject(const Overwrite& who) {
    selected_ = Overwrite();
    selected_.id = who.id;
    selected_.member = who.member;
    rebuild();
}

ChannelPermissionsPane::Subject ChannelPermissionsPane::pickedSubject() const {
    for (const Subject& s : view_.subjects)
        if (same(s.who, selected_)) return s;
    return view_.subjects.value(0);
}

void ChannelPermissionsPane::rebuild() {
    // The page is built again for every change. The old one goes later, not
    // now: the switch that reported the change may still be in its click.
    const int scrolled = scroll_->verticalScrollBar()->value();
    if (QWidget* old = scroll_->takeWidget()) {
        old->hide();
        old->setParent(this);
        old->deleteLater();
    }

    auto* page = new QWidget;
    page->setObjectName(QStringLiteral("sidePanelInner"));
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 8, 0);
    v->setSpacing(16);

    // A channel a reflex made: whose permissions these are, and the way to make them the administrators'.
    if (view_.madeByReflex) {
        auto* frame = box(page);
        auto* made = new QVBoxLayout(frame);
        made->setContentsMargins(14, 12, 14, 12);
        made->setSpacing(8);
        made->addWidget(label(tr("label.reflexChannelTitle"), "permissionBoxTitle", frame));
        made->addWidget(label(tr("label.reflexChannelAbout"), "permissionHint", frame, true));
        auto* take = new QPushButton(tr("button.reflexChannelTakeOver"), frame);
        take->setObjectName(QStringLiteral("reflexTakeOver"));
        take->setEnabled(view_.canTakeOver);
        take->setToolTip(tr("tooltip.reflexChannelTakeOver"));
        connect(take, &QPushButton::clicked, this, &ChannelPermissionsPane::takeOverRequested);
        made->addWidget(take, 0, Qt::AlignLeft);
        v->addWidget(frame);
    }

    // Whether it follows its category is no question while the reflex decides.
    if (!view_.madeByReflex) v->addWidget(buildSyncBox(page));
    v->addWidget(buildPrivateBox(page));
    v->addWidget(label(tr("label.advancedPermissions"), "permissionSectionTitle", page));
    v->addWidget(buildAdvanced(page));
    v->addStretch(1);

    scroll_->setWidget(page);

    // Where the user was, once the new page has its height.
    scroll_->verticalScrollBar()->setValue(scrolled);
    QTimer::singleShot(0, scroll_, [scroll = scroll_, scrolled] { scroll->verticalScrollBar()->setValue(scrolled); });
}

QWidget* ChannelPermissionsPane::buildSyncBox(QWidget* parent) {
    if (view_.category) {
        // Which channels a change here reaches, and which it does not.
        auto* frame = box(parent);
        auto* v = new QVBoxLayout(frame);
        v->setContentsMargins(14, 12, 14, 12);
        v->setSpacing(4);

        const auto names = [](const QStringList& list) {
            // A category holds few channels; past a dozen the rest are left out.
            constexpr int kMostNames = 12;
            QStringList shown = list.mid(0, kMostNames);
            if (list.size() > kMostNames) shown << QStringLiteral("…");
            return shown.join(QStringLiteral(", "));
        };

        const int follow = int(view_.following.size());
        const QString followText = follow == 0 ? tr("label.categoryFollowersNone")
                                 : follow == 1 ? tr("label.categoryFollowersOne").arg(names(view_.following))
                                               : tr("label.categoryFollowersMany").arg(QString::number(follow), names(view_.following));
        v->addWidget(label(followText, "permissionBoxText", frame, true));

        const int own = int(view_.ownSettings.size());
        if (own > 0) {
            const QString ownText = own == 1 ? tr("label.categoryOwnOne").arg(names(view_.ownSettings))
                                             : tr("label.categoryOwnMany").arg(QString::number(own), names(view_.ownSettings));
            v->addWidget(label(ownText, "permissionHint", frame, true));
        }
        return frame;
    }

    // A channel: following its category, or holding settings of its own.
    auto* frame = box(parent, !view_.synced);
    auto* h = new QHBoxLayout(frame);
    h->setContentsMargins(14, 10, 10, 10);
    h->setSpacing(10);
    h->addWidget(new Glyph(view_.synced ? kSyncPath : kWarnPath, "status-idle", 18, frame));

    if (view_.synced) {
        auto* text = label(tr("label.syncedWithCategory").arg(view_.categoryName), "permissionBoxText", frame, true);
        h->addWidget(text, 1);
        auto* hint = label(tr("label.syncedHint"), "permissionHint", frame, true);
        hint->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        h->addWidget(hint, 1);
        return frame;
    }

    h->addWidget(label(tr("label.notSyncedWithCategory").arg(view_.categoryName), "permissionBoxText", frame, true), 1);
    auto* sync = new QPushButton(tr("button.syncWithCategory"), frame);
    sync->setObjectName(QStringLiteral("btnSyncPermissions"));
    sync->setCursor(Qt::PointingHandCursor);
    sync->setEnabled(view_.canEdit);
    connect(sync, &QPushButton::clicked, this, &ChannelPermissionsPane::syncRequested);
    h->addWidget(sync, 0, Qt::AlignVCenter);
    return frame;
}

QWidget* ChannelPermissionsPane::buildPrivateBox(QWidget* parent) {
    auto* frame = box(parent);
    auto* v = new QVBoxLayout(frame);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    // The switch, with what it means.
    auto* head = new QWidget(frame);
    head->setObjectName(QStringLiteral("permissionPart"));
    auto* h = new QHBoxLayout(head);
    h->setContentsMargins(14, 14, 14, 14);
    h->setSpacing(12);
    h->addWidget(new Glyph(kLockPath, "text-primary", 18, head), 0, Qt::AlignVCenter);

    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    const QString title = view_.category ? tr("label.privateCategory") : tr("label.privateChannel");
    words->addWidget(label(title, "permissionBoxTitle", head));
    const QString about = view_.category ? tr("label.privateCategoryAbout")
                        : view_.isPrivate ? tr("label.privateChannelOn") : tr("label.privateChannelOff");
    words->addWidget(label(about, "permissionHint", head, true));
    h->addLayout(words, 1);

    auto* toggle = new ToggleSwitch(head);
    toggle->setObjectName(QStringLiteral("privateSwitch"));
    toggle->setAccessibleName(title);
    toggle->setChecked(view_.isPrivate);
    toggle->setEnabled(view_.canEdit && (view_.grantable & ViewChannel));
    connect(toggle, &QAbstractButton::clicked, this, [this, toggle](bool on) { emit privateToggled(on, globalRect(toggle)); });
    h->addWidget(toggle, 0, Qt::AlignVCenter);
    v->addWidget(head);

    if (!view_.isPrivate) return frame;

    // Who may still see it, and the button to add more.
    auto* access = new QWidget(frame);
    access->setObjectName(QStringLiteral("permissionPart"));
    auto* a = new QVBoxLayout(access);
    a->setContentsMargins(14, 10, 14, 12);
    a->setSpacing(6);

    // The question wraps beside the button rather than pushing it out of sight.
    auto* top = new QHBoxLayout;
    top->setSpacing(10);
    top->addWidget(label(view_.category ? tr("label.whoCanAccessCategory") : tr("label.whoCanAccessChannel"),
                         "permissionBoxTitle", access, true), 1);
    auto* add = new QPushButton(tr("button.addMembersOrRoles"), access);
    add->setObjectName(QStringLiteral("btnAddAccess"));
    add->setCursor(Qt::PointingHandCursor);
    add->setEnabled(view_.canEdit && (view_.grantable & ViewChannel));
    connect(add, &QPushButton::clicked, this, [this, add] { emit addRequested(true, globalRect(add)); });
    top->addWidget(add, 0, Qt::AlignVCenter);
    a->addLayout(top);

    if (view_.access.isEmpty())
        a->addWidget(label(tr("label.onlyAdministrators"), "permissionHint", access, true));

    for (const Subject& s : view_.access) {
        auto* row = new QFrame(access);
        row->setObjectName(QStringLiteral("permissionRow"));
        row->setFixedHeight(synapsys::theme::DisplayPrefs::textPx(32));
        auto* r = new QHBoxLayout(row);
        r->setContentsMargins(0, 0, 0, 0);
        r->setSpacing(10);

        // The dot as on the left: round for a role, square for a member.
        r->addWidget(new Dot(s.colour.isValid() ? s.colour : colour("text-disabled"), s.who.member, row));

        auto* name = synapsys::ui::plainLabel(new QLabel(s.name, row));
        name->setObjectName(QStringLiteral("permissionName"));
        name->setToolTip(synapsys::ui::plainToolTip(s.name));
        r->addWidget(name, 1);
        r->addWidget(label(s.who.member ? tr("label.kindMember") : tr("label.kindRole"), "permissionHint", row));

        auto* remove = new RoundButton(kCrossPath, 20, false, row);
        remove->setToolTip(tr("tooltip.removeAccess"));
        remove->setAccessibleName(tr("tooltip.removeAccess"));
        remove->setEnabled(view_.canEdit && s.editable && (view_.grantable & ViewChannel));
        const Overwrite who = s.who;
        connect(remove, &QAbstractButton::clicked, this, [this, who] { emit accessRemoved(who); });
        r->addWidget(remove);
        a->addWidget(row);
    }

    v->addWidget(access);
    return frame;
}

QWidget* ChannelPermissionsPane::buildAdvanced(QWidget* parent) {
    auto* area = new QWidget(parent);
    area->setObjectName(QStringLiteral("permissionPart"));
    auto* h = new QBoxLayout(QBoxLayout::LeftToRight, area);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(16);
    advancedRow_ = h;

    // The roles and members the set names, @everyone first; the "+" adds more.
    auto* left = new QWidget(area);
    left->setObjectName(QStringLiteral("permissionPart"));
    subjects_ = left;
    auto* l = new QVBoxLayout(left);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(2);

    auto* heading = new QHBoxLayout;
    heading->setContentsMargins(6, 0, 6, 6);
    heading->addWidget(label(tr("label.rolesMembers"), "permissionSubjectHeading", left));
    heading->addStretch(1);
    auto* plus = new RoundButton(kPlusPath, 22, true, left);
    plus->setObjectName(QStringLiteral("btnAddSubject"));
    plus->setToolTip(tr("tooltip.addSubject"));
    plus->setAccessibleName(tr("tooltip.addSubject"));
    plus->setEnabled(view_.canEdit);
    connect(plus, &QAbstractButton::clicked, this, [this, plus] { emit addRequested(false, globalRect(plus)); });
    heading->addWidget(plus);
    l->addLayout(heading);

    const Subject picked = pickedSubject();
    for (const Subject& s : view_.subjects) {
        const QString kind = s.who.isEveryone() ? QString() : s.who.member ? tr("label.kindMember") : tr("label.kindRole");
        auto* row = new SubjectRow(s, kind, left);
        row->setObjectName(QStringLiteral("permissionSubject"));
        row->setChecked(same(s.who, picked.who));
        const Overwrite who = s.who;
        connect(row, &QAbstractButton::clicked, this, [this, who] { selectSubject(who); });
        l->addWidget(row);
    }
    l->addStretch(1);
    h->addWidget(left, 0, Qt::AlignTop);

    // The picked one's switches, under who and where.
    auto* right = new QWidget(area);
    right->setObjectName(QStringLiteral("permissionPart"));
    auto* r = new QVBoxLayout(right);
    r->setContentsMargins(0, 0, 0, 0);
    r->setSpacing(0);

    auto* top = new QHBoxLayout;
    top->setContentsMargins(0, 0, 0, 8);
    const QString where = view_.category
        ? (picked.who.member ? tr("label.memberInCategory") : tr("label.subjectInCategory")).arg(picked.name, view_.targetName)
        : (picked.who.member ? tr("label.memberInChannel") : tr("label.subjectInChannel")).arg(picked.name, view_.targetName);
    auto* whereLabel = label(where, "permissionWhere", right);
    whereLabel->setToolTip(synapsys::ui::plainToolTip(where));
    top->addWidget(whereLabel, 1);

    const Overwrite entry = entryFor(view_.set, picked.who);
    if (!picked.who.isEveryone()) {
        // Taking the entry away flips every bit it sets, each one the user must be able to change.
        auto* remove = new QPushButton(tr("button.removeFromList"), right);
        remove->setObjectName(QStringLiteral("btnRemoveSubject"));
        remove->setProperty("class", "secondary");
        remove->setCursor(Qt::PointingHandCursor);
        const quint64 flips = entry.allow | entry.deny;
        remove->setEnabled(view_.canEdit && (flips == 0 || (picked.editable && (flips & ~view_.grantable) == 0)));
        const Overwrite who = picked.who;
        connect(remove, &QPushButton::clicked, this, [this, who] { emit removeRequested(who); });
        top->addWidget(remove);
    }
    r->addLayout(top);

    // Why nothing can be changed, when nothing can.
    QString readOnly;
    if (!view_.canEdit) readOnly = view_.madeByReflex ? tr("label.reflexChannelReadOnly") : tr("label.needManagePermissions");
    else if (!picked.editable) readOnly = picked.who.member ? tr("label.memberAboveYou") : tr("label.roleAboveYou");
    if (!readOnly.isEmpty()) {
        auto* note = label(readOnly, "memberNote", right, true);
        note->setContentsMargins(0, 0, 0, 6);
        r->addWidget(note);
    }

    // What a channel's kind offers; for a category, every one. Content and
    // calls each come under a heading of their own.
    const bool sections = (view_.shown & (kContentPermissions | kCallPermissions)) != 0;
    bool contentHeading = false;
    bool callHeading = false;
    if (sections) r->addWidget(label(tr("label.generalPermissions"), "permissionSubjectHeading", right));
    const auto addHeading = [&](const QString& text) {
        auto* title = label(text, "permissionSubjectHeading", right);
        title->setContentsMargins(0, 12, 0, 0);
        r->addWidget(title);
    };

    for (Permission p : allPermissions()) {
        if (!(kChannelPermissions & p) || !(view_.shown & p)) continue;

        if ((kContentPermissions & p) && !contentHeading) {
            addHeading(tr("label.contentPermissions"));
            contentHeading = true;
        }
        if ((kCallPermissions & p) && !callHeading) {
            addHeading(tr("label.callPermissions"));
            callHeading = true;
        }

        auto* row = new QFrame(right);
        row->setObjectName(QStringLiteral("permissionRow"));
        auto* rh = new QHBoxLayout(row);
        rh->setContentsMargins(0, 10, 0, 10);
        rh->setSpacing(16);

        auto* text = new QVBoxLayout;
        text->setSpacing(2);
        text->addWidget(label(synapsys::ui::permissionLabel(p), "permissionName", row, true));
        text->addWidget(label(synapsys::ui::permissionHint(p), "permissionHint", row, true));
        rh->addLayout(text, 1);

        const TriSwitch::State state = (entry.allow & p) ? TriSwitch::Allow : (entry.deny & p) ? TriSwitch::Deny : TriSwitch::Inherit;
        const Overwrite who = picked.who;
        auto* tri = new TriSwitch(state, [this, who, entry, p](TriSwitch::State to) {
            Overwrite changed = entry;
            changed.id = who.id;
            changed.member = who.member;
            changed.allow &= ~quint64(p);
            changed.deny &= ~quint64(p);
            if (to == TriSwitch::Allow) changed.allow |= p;
            if (to == TriSwitch::Deny) changed.deny |= p;
            emit entryChanged(changed);
        }, row);
        tri->setObjectName(QStringLiteral("permissionSwitch_%1").arg(quint64(p)));
        tri->setAccessibleName(synapsys::ui::permissionLabel(p));
        tri->setEnabled(view_.canEdit && picked.editable && (view_.grantable & p));
        rh->addWidget(tri, 0, Qt::AlignVCenter);
        r->addWidget(row);
    }

    r->addStretch(1);
    h->addWidget(right, 1);
    fitAdvanced();
    return area;
}

void ChannelPermissionsPane::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (!advancedRow_) return;

    // One over the other only when the switches would get less than their room beside the list.
    const QWidget* area = advancedRow_->parentWidget();
    const bool narrow = area && area->width() < kSubjectsWidth + advancedRow_->spacing() + kSwitchesWidth;
    if (narrow == narrow_) return;
    narrow_ = narrow;
    fitAdvanced();
}

void ChannelPermissionsPane::fitAdvanced() {
    if (!advancedRow_ || !subjects_) return;

    advancedRow_->setDirection(narrow_ ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    if (narrow_) {
        subjects_->setMinimumWidth(0);
        subjects_->setMaximumWidth(QWIDGETSIZE_MAX);
    } else {
        subjects_->setFixedWidth(kSubjectsWidth);
    }
}
