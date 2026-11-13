#include "QuickSwitcher.h"
#include "src/theme/Typography.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/components/delegates/MemberItemDelegate.h"
#include "src/utils/AvatarCache.h"
#include "src/ui/components/views/UnreadBadge.h"
#include "src/network/ContactLink.h"
#include "src/network/PeerRef.h"
#include "src/ui/Icons.h"

#include <QApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    /** @brief Where a row's target is kept, as its index in targets_; -1 on a group's heading. */
    constexpr int TargetRole = Qt::UserRole + 1;

    /** @brief A group's heading: SERVERS, or the channels and conversations of this server. */
    constexpr int HeadingRole = Qt::UserRole + 2;

    /** @brief A server's badge, as the board has it in this list. */
    constexpr int kServerBadge = 24;

    /** @brief How many rows the list shows at most. */
    constexpr int kMaxRows = 50;

    /**
     * @class SwitcherRowDelegate
     * @brief A # or @, the name (bold with something new), its category in grey, and a count.
     */
    class SwitcherRowDelegate : public QStyledItemDelegate {
    public:
        SwitcherRowDelegate(const QVector<QuickSwitcher::Target>* targets, QObject* parent)
            : QStyledItemDelegate(parent), targets_(targets) {}

        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            if (index.data(HeadingRole).toBool())
                return QSize(option.rect.width(), QFontMetrics(synapsys::theme::textFont(synapsys::theme::Text::Label, option.font)).height() + 10);
            return QSize(option.rect.width(), QFontMetrics(option.font).height() + 14);
        }

        void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            const auto& colors = synapsys::theme::ThemeColors::instance();

            // A group's heading, in the small capitals the sidebar's have.
            if (index.data(HeadingRole).toBool()) {
                painter->save();
                painter->setFont(synapsys::theme::textFont(synapsys::theme::Text::Label, option.font));
                painter->setPen(colors.color(QStringLiteral("text-muted")));
                painter->drawText(option.rect.adjusted(8, 4, -8, 0), Qt::AlignLeft | Qt::AlignBottom, index.data(Qt::DisplayRole).toString());
                painter->restore();
                return;
            }

            const int i = index.data(TargetRole).toInt();
            if (i < 0 || i >= targets_->size()) return;

            const QuickSwitcher::Target& t = targets_->at(i);

            painter->save();
            if (option.state & QStyle::State_Selected) {
                painter->setRenderHint(QPainter::Antialiasing, true);
                painter->setPen(Qt::NoPen);
                painter->setBrush(colors.color(QStringLiteral("hover-surface")));
                painter->drawRoundedRect(option.rect.adjusted(2, 1, -2, -1), 5, 5);
            }

            const QRect r = option.rect.adjusted(12, 0, -8, 0);

            // A server: its badge, its name, and its keys at the end.
            if (t.kind == QuickSwitcher::Target::Kind::Server) {
                const QRect badge(r.left() - 4, r.top() + (r.height() - kServerBadge) / 2, kServerBadge, kServerBadge);
                painter->drawPixmap(badge, MemberItemDelegate::avatarFor(t.name, t.iconBase64, kServerBadge, QColor(), QColor(),
                                                                          MemberItemDelegate::serverKey(t.iconBase64)));
                QFont keysFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, option.font);
                const int keysW = t.detail.isEmpty() ? 0 : QFontMetrics(keysFont).horizontalAdvance(t.detail) + 4;
                const QRect nameRect(badge.right() + 11, r.top(), r.right() - badge.right() - 11 - keysW - 8, r.height());
                painter->setFont(option.font);
                painter->setPen(colors.color(QStringLiteral("text-bright")));
                painter->drawText(nameRect, Qt::AlignVCenter | Qt::AlignLeft,
                                  painter->fontMetrics().elidedText(t.name, Qt::ElideRight, nameRect.width()));
                if (keysW > 0) {
                    painter->setFont(keysFont);
                    painter->setPen(colors.color(QStringLiteral("text-faint")));
                    painter->drawText(QRect(r.right() - keysW, r.top(), keysW, r.height()), Qt::AlignVCenter | Qt::AlignRight, t.detail);
                }
                painter->restore();
                return;
            }

            QFont glyphFont = option.font;
            glyphFont.setBold(true);
            const QString glyph = t.kind == QuickSwitcher::Target::Kind::Channel ? QStringLiteral("#") : QStringLiteral("@");
            const int glyphW = QFontMetrics(glyphFont).horizontalAdvance(QStringLiteral("#@")) / 2 + 8;
            if (t.kind == QuickSwitcher::Target::Kind::ContactLink || t.kind == QuickSwitcher::Target::Kind::RemoteAddress) {
                // A contact link pasted in (17b), or someone on a linked server (17g-2): its own mark, not a place's.
                const int side = 16;
                const QStringView icon = t.kind == QuickSwitcher::Target::Kind::ContactLink ? QStringView(u"link") : QStringView(u"plexus");
                painter->drawPixmap(QPoint(r.left(), r.top() + (r.height() - side) / 2),
                                    synapsys::ui::iconPixmap(icon, side, colors.color(QStringLiteral("text-faint")),
                                                             option.widget ? option.widget->devicePixelRatioF() : qApp->devicePixelRatio()));
            } else {
                painter->setFont(glyphFont);
                painter->setPen(colors.color(QStringLiteral("text-faint")));
                painter->drawText(QRect(r.left(), r.top(), glyphW, r.height()), Qt::AlignVCenter | Qt::AlignLeft, glyph);
            }

            const int count = t.mentions;
            const int pillRoom = count > 0 ? 40 : 0;

            // Measured with the painter's own metrics, which are the ones the text is drawn with.
            QFont detailFont = option.font;
            detailFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, detailFont);
            painter->setFont(detailFont);
            const QFontMetrics dfm = painter->fontMetrics();
            const int detailW = t.detail.isEmpty() ? 0 : std::min(dfm.horizontalAdvance(t.detail) + 2, r.width() / 3);

            QFont nameFont = option.font;
            nameFont.setBold(t.unread || count > 0);
            const QRect nameRect(r.left() + glyphW, r.top(), r.width() - glyphW - detailW - pillRoom - 12, r.height());
            painter->setFont(nameFont);
            painter->setPen(colors.color(t.unread || count > 0 ? QStringLiteral("text-bright") : QStringLiteral("text-primary")));
            painter->drawText(nameRect, Qt::AlignVCenter | Qt::AlignLeft,
                              painter->fontMetrics().elidedText(t.name, Qt::ElideRight, nameRect.width()));

            if (detailW > 0) {
                const QRect detailRect(r.right() - pillRoom - detailW, r.top(), detailW, r.height());
                painter->setFont(detailFont);
                painter->setPen(colors.color(QStringLiteral("text-muted")));
                painter->drawText(detailRect, Qt::AlignVCenter | Qt::AlignRight,
                                  dfm.elidedText(t.detail, Qt::ElideRight, detailW));
            }

            painter->restore();
            UnreadBadge::paint(painter, option.rect, count, option.font);
        }

    private:
        const QVector<QuickSwitcher::Target>* targets_;
    };

    /** @return Whether position @p i of @p s starts a word: the first character, or one after anything but a letter or digit. */
    bool startsWord(const QString& s, int i) {
        return i == 0 || !s.at(i - 1).isLetterOrNumber();
    }
}

QuickSwitcher::QuickSwitcher(const QVector<Target>& targets, QWidget* parent)
    : QWidget(parent), targets_(targets)
{
    setObjectName(QStringLiteral("quickSwitcher"));
    setMinimumWidth(520);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(8);

    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("quickSwitcherSearch"));
    search_->setPlaceholderText(QCoreApplication::translate("QuickSwitcher", "placeholder.quickSwitcher"));
    search_->setClearButtonEnabled(true);
    search_->installEventFilter(this);
    column->addWidget(search_);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("quickSwitcherList"));
    list_->setItemDelegate(new SwitcherRowDelegate(&targets_, list_));
    list_->setUniformItemSizes(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setMinimumHeight(320);
    list_->setFrameShape(QFrame::NoFrame);

    // A server's picture decodes after the first paint: the rows are drawn again once it lands.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, list_->viewport(), [this](const QString&) { list_->viewport()->update(); });
    column->addWidget(list_, 1);

    empty_ = new QLabel(QCoreApplication::translate("QuickSwitcher", "label.quickSwitcherNoMatch"), this);
    empty_->setAlignment(Qt::AlignCenter);
    empty_->hide();
    column->addWidget(empty_);

    auto* hint = new QLabel(QCoreApplication::translate("QuickSwitcher", "label.quickSwitcherHint"), this);
    hint->setObjectName(QStringLiteral("quickSwitcherHint"));
    hint->setWordWrap(true);
    QFont small = hint->font();
    small = synapsys::theme::textFont(synapsys::theme::Text::Meta, small);
    hint->setFont(small);
    column->addWidget(hint);

    connect(search_, &QLineEdit::textChanged, this, &QuickSwitcher::refilter);
    connect(search_, &QLineEdit::returnPressed, this, &QuickSwitcher::choose);
    connect(list_, &QListWidget::itemClicked, this, &QuickSwitcher::choose);
    refilter();
}

int QuickSwitcher::score(const QString& name, const QString& typed) {
    if (typed.isEmpty()) return 1;

    const QString n = name.toLower();
    if (n.startsWith(typed)) return 4;
    for (int at = n.indexOf(typed); at >= 0; at = n.indexOf(typed, at + 1))
        if (startsWord(n, at)) return 3;
    if (n.contains(typed)) return 2;

    // Its letters in order, anywhere: "gnrl" finds "general".
    int i = 0;
    for (const QChar c : n)
        if (i < typed.size() && c == typed.at(i)) ++i;
    return i == typed.size() ? 1 : 0;
}

void QuickSwitcher::refilter() {
    // A contact link pasted in (17b): the one row is opening it.
    const std::optional<synapsys::network::ContactLink> link = synapsys::network::ContactLink::parse(search_->text());
    if (linkIndex_ >= 0) {
        targets_.removeAt(linkIndex_);
        linkIndex_ = -1;
    }
    if (remoteIndex_ >= 0) {
        targets_.removeAt(remoteIndex_);
        remoteIndex_ = -1;
    }

    // "name@alias" (17g-2): someone on a linked server, written to by looking them up there. The one row.
    const std::optional<synapsys::network::peer::Address> remote = link ? std::nullopt
                                                                        : synapsys::network::peer::parseAddress(search_->text());
    if (remote) {
        Target t;
        t.kind = Target::Kind::RemoteAddress;
        t.id = remote->name + QLatin1Char('@') + remote->alias;
        t.name = QCoreApplication::translate("QuickSwitcher", "label.quickSwitcherWriteTo").arg(t.id);
        t.detail = QCoreApplication::translate("QuickSwitcher", "label.quickSwitcherOtherServer");
        remoteIndex_ = targets_.size();
        targets_.append(t);

        list_->clear();
        auto* item = new QListWidgetItem(t.name, list_);
        item->setData(TargetRole, remoteIndex_);
        list_->setCurrentRow(0);
        list_->setVisible(true);
        empty_->setVisible(false);
        return;
    }

    if (link) {
        Target t;
        t.kind = Target::Kind::ContactLink;
        t.id = link->text();
        t.name = QCoreApplication::translate("QuickSwitcher", "label.quickSwitcherOpenLink").arg(link->username);
        t.detail = link->authority();
        linkIndex_ = targets_.size();
        targets_.append(t);

        list_->clear();
        auto* item = new QListWidgetItem(t.name, list_);
        item->setData(TargetRole, linkIndex_);
        list_->setCurrentRow(0);
        list_->setVisible(true);
        empty_->setVisible(false);
        return;
    }

    QString typed = search_->text().trimmed().toLower();

    // "#gen" and "@ana" say what kind of place; the name is what follows.
    bool onlyChannels = false, onlyConversations = false;
    if (typed.startsWith(u'#')) { onlyChannels = true; typed.remove(0, 1); }
    else if (typed.startsWith(u'@')) { onlyConversations = true; typed.remove(0, 1); }
    typed = typed.trimmed();

    struct Hit { int index; int score; };
    QVector<Hit> hits;
    for (int i = 0; i < targets_.size(); ++i) {
        const Target& t = targets_.at(i);
        if (onlyChannels && t.kind != Target::Kind::Channel) continue;
        if (onlyConversations && t.kind != Target::Kind::Conversation) continue;
        if ((onlyChannels || onlyConversations) && t.kind == Target::Kind::Server) continue;

        const int s = score(t.name, typed);
        if (s > 0) hits.append({ i, s });
    }

    // The better match first; between equals, what has something new, mentions
    // before the rest; the one open now last, since it is where you already are.
    std::stable_sort(hits.begin(), hits.end(), [this](const Hit& a, const Hit& b) {
        const Target& x = targets_.at(a.index);
        const Target& y = targets_.at(b.index);
        if (a.score != b.score) return a.score > b.score;
        if (x.current != y.current) return !x.current;
        if ((x.mentions > 0) != (y.mentions > 0)) return x.mentions > 0;
        return x.unread && !y.unread;
    });

    // The servers first, under their own heading; this server's places under theirs, once there are servers above.
    std::stable_partition(hits.begin(), hits.end(), [this](const Hit& h) { return targets_.at(h.index).kind == Target::Kind::Server; });
    const auto firstPlace = std::find_if(hits.begin(), hits.end(), [this](const Hit& h) { return targets_.at(h.index).kind != Target::Kind::Server; });
    const bool servers = firstPlace != hits.begin();
    const bool places = firstPlace != hits.end();

    list_->clear();
    auto heading = [this](const char* key) {
        auto* item = new QListWidgetItem(QCoreApplication::translate("QuickSwitcher", key), list_);
        item->setData(TargetRole, -1);
        item->setData(HeadingRole, true);
        item->setFlags(Qt::NoItemFlags);
    };
    int shown = 0;
    for (int k = 0; k < hits.size() && shown < kMaxRows; ++k) {
        const bool server = targets_.at(hits[k].index).kind == Target::Kind::Server;
        if (server && k == 0) heading("label.quickSwitcherServers");
        if (!server && servers && places && hits.begin() + k == firstPlace) heading("label.quickSwitcherThisServer");
        auto* item = new QListWidgetItem(targets_.at(hits[k].index).name, list_);
        item->setData(TargetRole, hits[k].index);
        ++shown;
    }

    // The first that can be gone to: never a heading.
    for (int row = 0; row < list_->count(); ++row)
        if (list_->item(row)->data(TargetRole).toInt() >= 0) {
            list_->setCurrentRow(row);
            break;
        }
    list_->setVisible(shown > 0);
    empty_->setVisible(shown == 0);
}

void QuickSwitcher::choose() {
    QListWidgetItem* item = list_->currentItem();
    if (!item) return;

    const int i = item->data(TargetRole).toInt();
    if (i < 0 || i >= targets_.size()) return;
    const Target target = targets_.at(i);

    // Closed first, so the focus goes back before the place changes.
    hide();
    emit chosen(target);
}

bool QuickSwitcher::eventFilter(QObject* watched, QEvent* event) {
    if (watched == search_ && event->type() == QEvent::KeyPress && list_->count() > 0) {
        const auto* key = static_cast<QKeyEvent*>(event);
        int step = 0;
        switch (key->key()) {
            case Qt::Key_Down:     step = 1; break;
            case Qt::Key_Up:       step = -1; break;
            case Qt::Key_PageDown: step = 8; break;
            case Qt::Key_PageUp:   step = -8; break;
            default: break;
        }

        if (step != 0) {
            // Over the headings, to the next row that can be gone to that way; at the ends, the last one there is.
            int row = std::clamp(list_->currentRow() + step, 0, list_->count() - 1);
            const int towards = step > 0 ? 1 : -1;
            while (row >= 0 && row < list_->count() && list_->item(row)->data(TargetRole).toInt() < 0) row += towards;
            if (row < 0 || row >= list_->count()) {
                row = std::clamp(list_->currentRow() + step, 0, list_->count() - 1);
                while (row >= 0 && row < list_->count() && list_->item(row)->data(TargetRole).toInt() < 0) row -= towards;
            }
            if (row >= 0 && row < list_->count()) list_->setCurrentRow(row);
            list_->scrollToItem(list_->currentItem());
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void QuickSwitcher::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    search_->setFocus();
}
