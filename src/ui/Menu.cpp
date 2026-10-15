/**
 * @file Menu.cpp
 * @brief Implementation of Menu.h.
 * @author SashexSRB
 */

#include "Menu.h"

#include "src/theme/ThemeColors.h"

#include <QAction>
#include <QIconEngine>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPixmapCache>
#include <QStyleOptionMenuItem>
#include <QSvgRenderer>
#include <QWidgetAction>

#include <algorithm>
#include <array>
#include <string_view>

namespace synapsys::ui {

namespace {

    struct Stroke {
        const char* name;
        const char* path;   ///< 24 × 24, drawn with a 2 px round stroke and no fill.
    };

    // Sorted by name, for the binary search in pathOf().
    constexpr std::array kStrokes{
        Stroke{ "bell",     "M6 16V11a6 6 0 0 1 12 0v5l2 2H4Z M10 21h4" },
        Stroke{ "block",    "M12 3a9 9 0 1 0 0 18a9 9 0 1 0 0-18Z M5.6 5.6l12.8 12.8" },
        Stroke{ "bolt",     "M13 3 5 14h6l-1 7 8-11h-6Z" },
        Stroke{ "check",    "M12 3a9 9 0 1 0 0 18a9 9 0 1 0 0-18Z M8 12l3 3 5-6" },
        Stroke{ "close",    "M6 6l12 12M18 6 6 18" },
        Stroke{ "copy",     "M8 8h12v12H8Z M4 16V4h12" },
        Stroke{ "del",      "M4 7h16 M9 7V4h6v3 M6 7l1 13h10l1-13" },
        Stroke{ "dice",     "M5 5h14v14H5Z M9 9h.01M15 15h.01M15 9h.01M9 15h.01" },
        Stroke{ "dm",       "M4 5h16v11H9l-5 4Z" },
        Stroke{ "download", "M12 4v11 M7 10l5 5 5-5 M5 20h14" },
        Stroke{ "edit",     "M4 20h4L19 9l-4-4L4 16Z" },
        Stroke{ "export",   "M12 15V4 M7 9l5-5 5 5 M5 14v6h14v-6" },
        Stroke{ "flag",     "M5 21V4h11l-2 4 2 4H5" },
        Stroke{ "fwd",      "M14 8l5 4-5 4 M19 12h-9a5 5 0 0 0-5 5v1" },
        Stroke{ "gear",     "M12 9a3 3 0 1 0 0 6a3 3 0 1 0 0-6Z M12 3v3M12 18v3M3 12h3M18 12h3M5.6 5.6l2.1 2.1M16.3 16.3l2.1 2.1M5.6 18.4l2.1-2.1M16.3 7.7l2.1-2.1" },
        Stroke{ "gift",     "M4 10h16v10H4Z M3 7h18v3H3Z M12 7v13 M12 7c-2-3-5-3-5-1s3 1 5 1c2 0 5 1 5-1s-3-2-5 1" },
        Stroke{ "heart",    "M12 20s-7-4.4-7-10a4 4 0 0 1 7-2.6A4 4 0 0 1 19 10c0 5.6-7 10-7 10Z" },
        Stroke{ "history",  "M3 12a9 9 0 1 0 3-6.7 M3 4v5h5 M12 7v5l3 2" },
        Stroke{ "id",       "M4 6h16v12H4Z M8 10h4 M8 14h8" },
        Stroke{ "image",    "M4 5h16v14H4Z M4 16l5-5 4 4 3-3 4 4 M15 9h.01" },
        Stroke{ "key",      "M8 15a4 4 0 1 0 0-8a4 4 0 1 0 0 8Z M11 12h9 M17 12v3 M20 12v3" },
        Stroke{ "keyboard", "M3 6h18v12H3Z M7 10h.01M11 10h.01M15 10h.01M7 14h10" },
        Stroke{ "link",     "M10 14a4 4 0 0 0 5.7 0l3-3a4 4 0 0 0-5.7-5.7l-1 1 M14 10a4 4 0 0 0-5.7 0l-3 3a4 4 0 0 0 5.7 5.7l1-1" },
        Stroke{ "list",     "M9 6h11M9 12h11M9 18h11 M4 6h.01M4 12h.01M4 18h.01" },
        Stroke{ "logout",   "M10 4H5v16h5 M14 8l4 4-4 4 M18 12H9" },
        Stroke{ "move",     "M4 12h12 M12 8l4 4-4 4 M20 4v16" },
        Stroke{ "mute",     "M6 16V11a6 6 0 0 1 9-5.2 M18 11v5l2 2H8 M10 21h4 M3 3l18 18" },
        Stroke{ "note",     "M5 4h14v16H5Z M8 9h8M8 13h8M8 17h5" },
        Stroke{ "open",     "M14 4h6v6 M20 4l-9 9 M18 14v6H4V6h6" },
        Stroke{ "pin",      "M9 4h6l-1 6 4 4H6l4-4Z M12 14v7" },
        Stroke{ "plus",     "M12 5v14M5 12h14" },
        Stroke{ "quote",    "M7 7h4v4c0 3-2 5-4 6 M15 7h4v4c0 3-2 5-4 6" },
        Stroke{ "react",    "M12 3a9 9 0 1 0 0 18a9 9 0 1 0 0-18Z M8.5 14a4 4 0 0 0 7 0 M9 9.5h.01M15 9.5h.01" },
        Stroke{ "read",     "M4 12l5 5L20 6" },
        Stroke{ "reply",    "M10 8 5 12l5 4 M5 12h9a5 5 0 0 1 5 5v1" },
        Stroke{ "roles",    "M4 12l8-8h8v8l-8 8Z M15 8.5h.01" },
        Stroke{ "save",     "M6 3h12v18l-6-4-6 4Z" },
        Stroke{ "select",   "M4 4h16v16H4Z M8 12l3 3 5-6" },
        Stroke{ "shield",   "M12 3l8 3v6c0 4.5-3.4 8-8 9-4.6-1-8-4.5-8-9V6Z" },
        Stroke{ "star",     "M12 3l2.8 5.7 6.2.9-4.5 4.4 1 6.2-5.5-2.9-5.5 2.9 1-6.2L3 9.6l6.2-.9Z" },
        Stroke{ "thread",   "M4 5h16v11H9l-5 4Z M8 9h8 M8 12h5" },
        Stroke{ "ticket",   "M4 7h16v3a2 2 0 0 0 0 4v3H4v-3a2 2 0 0 0 0-4Z M14 7v10" },
        Stroke{ "timeout",  "M12 3a9 9 0 1 0 0 18a9 9 0 1 0 0-18Z M12 7v5l3 2" },
        Stroke{ "trophy",   "M8 4h8v5a4 4 0 0 1-8 0Z M8 6H5a3 3 0 0 0 3 4 M16 6h3a3 3 0 0 1-3 4 M12 13v4 M8 20h8" },
        Stroke{ "unread",   "M4 6h16M4 12h10M4 18h7 M18 14v6M15 17h6" },
        Stroke{ "user",     "M12 11a4 4 0 1 0 0-8a4 4 0 1 0 0 8Z M4 21a8 8 0 0 1 16 0" },
    };

    constexpr bool sortedByName() {
        for (std::size_t i = 1; i < kStrokes.size(); ++i) {
            const std::string_view a = kStrokes[i - 1].name, b = kStrokes[i].name;
            if (!(a < b)) return false;
        }
        return true;
    }
    static_assert(sortedByName(), "kStrokes must stay sorted by name");

    const char* pathOf(QStringView name) {
        const QByteArray key = name.toLatin1();
        const auto it = std::lower_bound(kStrokes.begin(), kStrokes.end(), std::string_view(key.constData(), key.size()),
                                         [](const Stroke& s, std::string_view n) { return std::string_view(s.name) < n; });
        return it != kStrokes.end() && std::string_view(it->name) == std::string_view(key.constData(), key.size()) ? it->path : nullptr;
    }

    /**
     * @brief Draws one stroke icon in the theme's colour for its mode, at any size and scale.
     *
     * The colour is looked up when painted, so a theme change reaches a menu
     * that is already built.
     */
    class StrokeIconEngine : public QIconEngine {
    public:
        StrokeIconEngine(const char* path, IconTone tone) : path_(path), tone_(tone) {}

        QIconEngine* clone() const override { return new StrokeIconEngine(path_, tone_); }

        void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State) override {
            QSvgRenderer renderer(svgFor(colourFor(mode)));
            renderer.render(painter, QRectF(rect));
        }

        QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
            return scaledPixmap(size, mode, state, 1.0);
        }

        QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State, qreal scale) override {
            const QColor colour = colourFor(mode);
            const QSize device = size * scale;
            const QString key = QStringLiteral("menuIcon|%1|%2|%3x%4")
                .arg(QLatin1String(path_), colour.name(QColor::HexArgb)).arg(device.width()).arg(device.height());

            QPixmap pm;
            if (!QPixmapCache::find(key, &pm)) {
                pm = QPixmap(device);
                pm.fill(Qt::transparent);
                QPainter p(&pm);
                p.setRenderHint(QPainter::Antialiasing);
                QSvgRenderer renderer(svgFor(colour));
                renderer.render(&p, QRectF(QPointF(0, 0), QSizeF(device)));
                p.end();
                QPixmapCache::insert(key, pm);
            }
            pm.setDevicePixelRatio(scale);
            return pm;
        }

        QString key() const override { return QStringLiteral("synapsys.menuIcon"); }

    private:
        QColor colourFor(QIcon::Mode mode) const {
            const auto& colors = theme::ThemeColors::instance();
            switch (mode) {
                case QIcon::Disabled: return colors.color(QStringLiteral("text-disabled"));
                case QIcon::Active:
                case QIcon::Selected: return colors.color(QStringLiteral("selected-text"));
                case QIcon::Normal:   break;
            }
            return colors.color(tone_ == IconTone::Danger ? QStringLiteral("danger") : QStringLiteral("text-muted"));
        }

        QByteArray svgFor(const QColor& colour) const {
            return QByteArrayLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\"><path d=\"")
                 + path_ + QByteArrayLiteral("\" fill=\"none\" stroke=\"") + colour.name().toLatin1()
                 + QByteArrayLiteral("\" stroke-width=\"2\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/></svg>");
        }

        const char* path_;
        IconTone tone_;
    };

    const char* const kDangerProperty = "synapsysDanger";
}

QIcon menuIcon(QStringView name, IconTone tone) {
    const char* path = pathOf(name);
    return path ? QIcon(new StrokeIconEngine(path, tone)) : QIcon();
}

bool hasMenuIcon(QStringView name) {
    return pathOf(name) != nullptr;
}

const QStringList& reflexIcons() {
    static const QStringList names{
        QStringLiteral("bolt"), QStringLiteral("flag"), QStringLiteral("quote"), QStringLiteral("star"),
        QStringLiteral("heart"), QStringLiteral("trophy"), QStringLiteral("gift"), QStringLiteral("check"),
        QStringLiteral("ticket"), QStringLiteral("dice"), QStringLiteral("shield"), QStringLiteral("bell"),
        QStringLiteral("note"), QStringLiteral("pin"), QStringLiteral("link"), QStringLiteral("user"),
        QStringLiteral("roles"), QStringLiteral("timeout"), QStringLiteral("save"), QStringLiteral("thread"),
        QStringLiteral("react"), QStringLiteral("copy"), QStringLiteral("read"), QStringLiteral("gear")
    };
    return names;
}

QString reflexIcon(const QString& name) {
    return reflexIcons().contains(name) ? name : QStringLiteral("bolt");
}

QString withHint(const QString& text, const QString& hint) {
    return hint.isEmpty() ? text : text + QLatin1Char('\t') + hint;
}

Menu::Menu(QWidget* parent)
    : QMenu(parent)
{
    setMaximumWidth(kMaxWidth);
}

QAction* Menu::markDanger(QAction* action, QStringView icon) {
    action->setProperty(kDangerProperty, true);
    action->setIcon(menuIcon(icon, IconTone::Danger));
    return action;
}

QString Menu::fitted(const QMenu& menu, const QString& text) {
    // The icon, its gap, the row's padding and the hint column take the rest.
    return menu.fontMetrics().elidedText(text, Qt::ElideRight, kMaxWidth - 120);
}

void Menu::addHeading(QMenu& menu, const QString& text) {
    menu.addSeparator();

    // Words, not an entry: never picked, passed over by the arrow keys.
    auto* label = new QLabel(text, &menu);
    label->setObjectName(QStringLiteral("menuHeading"));
    label->setTextFormat(Qt::PlainText);
    auto* heading = new QWidgetAction(&menu);
    heading->setDefaultWidget(label);
    heading->setEnabled(false);
    menu.addAction(heading);
}

void Menu::initStyleOption(QStyleOptionMenuItem* option, const QAction* action) const {
    QMenu::initStyleOption(option, action);
    if (!action || !action->property(kDangerProperty).toBool()) return;

    option->checkType = QStyleOptionMenuItem::Exclusive;
    option->checked = false;
}

}
