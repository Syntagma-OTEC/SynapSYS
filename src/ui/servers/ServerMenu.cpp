#include "ServerMenu.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/Menu.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/people/MemberItemDelegate.h"
#include "src/media/AvatarCache.h"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QPainter>
#include <QWidgetAction>

namespace synapsys::ui {

namespace {
    // As the board has it: rows 44 high, a 28 badge 8 in, 10 to the words, the keys in 44 at the end.
    constexpr int kRowHeight = 44;
    constexpr int kBadge = 28;
    constexpr int kKeysWidth = 44;

    /** @brief A server's row: chosen by a click, Enter or Space, lit while hovered or reached by the arrows. */
    class Row : public QWidget {
    public:
        Row(const ServerMenuEntry& entry, QWidgetAction* action, QWidget* parent)
            : QWidget(parent), entry_(entry), action_(action) {
            setObjectName(QStringLiteral("serverMenuRow"));
            setFixedHeight(kRowHeight);
            setMinimumWidth(308);
            setMouseTracking(true);
            setAttribute(Qt::WA_Hover, true);
            setFocusPolicy(Qt::StrongFocus);
            setAccessibleName(entry.name);
            setAccessibleDescription(entry.note.isEmpty() ? entry.address : entry.note);
            if (entry.asksPassword)
                setToolTip(QCoreApplication::translate("ServerSwitchController", "tooltip.asksPassword"));

            // The picture decodes after the menu's first paint: shown once it lands, and moving if it is a GIF.
            connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this](const QString&) { update(); });
            connect(&AvatarCache::instance(), &AvatarCache::framesAdvanced, this, [this] { if (isVisible()) update(); });
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            const auto& theme = synapsys::theme::ThemeColors::instance();
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);

            const bool lit = entry_.current || underMouse() || hasFocus();
            if (lit) {
                p.setPen(Qt::NoPen);
                p.setBrush(theme.color(QStringLiteral("hover-surface")));
                p.drawRoundedRect(rect(), 6, 6);
            }

            const qreal ratio = devicePixelRatioF();
            // Round, as the header draws the server: its picture, or its initial on a colour.
            p.drawPixmap(QRect(8, (height() - kBadge) / 2, kBadge, kBadge),
                         MemberItemDelegate::avatarFor(entry_.name, entry_.iconBase64, kBadge, QColor(), QColor(),
                                                       MemberItemDelegate::serverKey(entry_.iconBase64)));

            // From the right: the keys, then the tick or the lock.
            int right = width() - 8;
            const QFont small = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
            if (!entry_.keys.isEmpty()) {
                p.setFont(small);
                p.setPen(theme.color(QStringLiteral("text-faint")));
                p.drawText(QRect(right - kKeysWidth, 0, kKeysWidth, height()), Qt::AlignRight | Qt::AlignVCenter, entry_.keys);
            }
            right -= kKeysWidth + 8;
            if (entry_.current) {
                p.drawPixmap(right - 16, (height() - 16) / 2, iconPixmap(u"check", 16, theme.color(QStringLiteral("status-online")), ratio));
                right -= 16 + 8;
            }
            if (entry_.asksPassword) {
                p.drawPixmap(right - 14, (height() - 14) / 2, iconPixmap(u"lock", 14, theme.color(QStringLiteral("text-muted")), ratio));
                right -= 14 + 8;
            }

            // The name over the address: the servers' own words, cut short where they do not fit.
            const int left = 8 + kBadge + 10;
            const int room = std::max(0, right - left);
            const QFontMetrics nameMetrics(font());
            const QFontMetrics smallMetrics(small);
            const int top = (height() - nameMetrics.height() - smallMetrics.height()) / 2;
            p.setFont(font());
            p.setPen(theme.color(QStringLiteral("text-bright")));
            p.drawText(QRect(left, top, room, nameMetrics.height()), Qt::AlignLeft | Qt::AlignVCenter,
                       nameMetrics.elidedText(entry_.name, Qt::ElideRight, room));
            p.setFont(small);
            p.setPen(theme.color(QStringLiteral("text-muted")));
            const QString second = entry_.note.isEmpty() ? entry_.address : entry_.note;
            p.drawText(QRect(left, top + nameMetrics.height(), room, smallMetrics.height()), Qt::AlignLeft | Qt::AlignVCenter,
                       smallMetrics.elidedText(second, Qt::ElideRight, room));
        }

        void enterEvent(QEnterEvent* event) override {
            QWidget::enterEvent(event);
            update();
        }

        void leaveEvent(QEvent* event) override {
            QWidget::leaveEvent(event);
            update();
        }

        void focusInEvent(QFocusEvent* event) override {
            QWidget::focusInEvent(event);
            update();
        }

        void focusOutEvent(QFocusEvent* event) override {
            QWidget::focusOutEvent(event);
            update();
        }

        void mouseReleaseEvent(QMouseEvent* event) override {
            if (rect().contains(event->position().toPoint())) choose();
        }

        void keyPressEvent(QKeyEvent* event) override {
            if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter || event->key() == Qt::Key_Space) {
                choose();
                return;
            }
            QWidget::keyPressEvent(event);
        }

    private:
        void choose() {
            if (entry_.current) return;
            action_->trigger();
            for (QWidget* w = parentWidget(); w; w = w->parentWidget())
                if (auto* menu = qobject_cast<QMenu*>(w)) {
                    menu->close();
                    break;
                }
        }

        ServerMenuEntry entry_;
        QWidgetAction* action_;
    };
}

void addServerRows(QMenu& menu, const QVector<ServerMenuEntry>& servers, const std::function<void(const QString&)>& pick) {
    Menu::addHeading(menu, QCoreApplication::translate("ServerSwitchController", "label.savedServers"));
    for (const ServerMenuEntry& entry : servers) {
        auto* action = new QWidgetAction(&menu);
        action->setDefaultWidget(new Row(entry, action, &menu));
        const QString id = entry.id;
        QObject::connect(action, &QAction::triggered, &menu, [pick, id] { if (pick) pick(id); });
        menu.addAction(action);
    }
}

}
