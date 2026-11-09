#include "QuickSwitcher.h"
#include "src/theme/Typography.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/components/views/UnreadBadge.h"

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
    /** @brief Where a row's target is kept, as its index in targets_. */
    constexpr int TargetRole = Qt::UserRole + 1;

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

        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
            return QSize(option.rect.width(), QFontMetrics(option.font).height() + 14);
        }

        void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            const int i = index.data(TargetRole).toInt();
            if (i < 0 || i >= targets_->size()) return;

            const QuickSwitcher::Target& t = targets_->at(i);
            const auto& colors = synapsys::theme::ThemeColors::instance();

            painter->save();
            if (option.state & QStyle::State_Selected) {
                painter->setRenderHint(QPainter::Antialiasing, true);
                painter->setPen(Qt::NoPen);
                painter->setBrush(colors.color(QStringLiteral("hover-surface")));
                painter->drawRoundedRect(option.rect.adjusted(2, 1, -2, -1), 5, 5);
            }

            const QRect r = option.rect.adjusted(12, 0, -8, 0);
            QFont glyphFont = option.font;
            glyphFont.setBold(true);
            const QString glyph = t.kind == QuickSwitcher::Target::Kind::Channel ? QStringLiteral("#") : QStringLiteral("@");
            const int glyphW = QFontMetrics(glyphFont).horizontalAdvance(QStringLiteral("#@")) / 2 + 8;
            painter->setFont(glyphFont);
            painter->setPen(colors.color(QStringLiteral("text-faint")));
            painter->drawText(QRect(r.left(), r.top(), glyphW, r.height()), Qt::AlignVCenter | Qt::AlignLeft, glyph);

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

    list_->clear();
    for (int k = 0; k < hits.size() && k < kMaxRows; ++k) {
        auto* item = new QListWidgetItem(targets_.at(hits[k].index).name, list_);
        item->setData(TargetRole, hits[k].index);
    }

    if (list_->count() > 0) list_->setCurrentRow(0);
    list_->setVisible(list_->count() > 0);
    empty_->setVisible(list_->count() == 0);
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
            const int row = std::clamp(list_->currentRow() + step, 0, list_->count() - 1);
            list_->setCurrentRow(row);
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
