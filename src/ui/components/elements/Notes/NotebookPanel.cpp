/**
 * @file NotebookPanel.cpp
 * @brief Implementation of NotebookPanel.h.
 * @author SashexSRB
 */

#include "NotebookPanel.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Icons.h"
#include "src/utils/DateTimeFormat.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QTextDocument>
#include <QVBoxLayout>

namespace {

    constexpr int kIdRole = Qt::UserRole + 1;
    constexpr int kWhenRole = Qt::UserRole + 2;

    /** @brief A card's padding and the room for two lines of its words and one of its date. */
    constexpr int kPad = 10;
    constexpr int kGap = 6;

    /**
     * @class NoteCardDelegate
     * @brief Paints a note as a card: two lines of its words, then when it was written.
     */
    class NoteCardDelegate : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;

        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
            const QFont meta = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, option.font);
            return QSize(option.rect.width(), 2 * kPad + 2 * option.fontMetrics.lineSpacing() + 4 + QFontMetrics(meta).height() + kGap);
        }

        void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
            const auto& theme = synapsys::theme::ThemeColors::instance();
            const QRect card = option.rect.adjusted(0, 0, 0, -kGap);
            const bool pointed = option.state & QStyle::State_MouseOver;

            p->save();
            p->setRenderHint(QPainter::Antialiasing, true);
            p->setPen(Qt::NoPen);
            p->setBrush(theme.color(pointed ? QStringLiteral("hover-surface") : QStringLiteral("bg-elevated")));
            p->drawRoundedRect(QRectF(card), 8, 8);

            // The words, two lines at most: broken at the last space that fits, the second cut short.
            const QRect words = card.adjusted(kPad, kPad, -kPad, 0);
            const QFontMetrics fm(option.font);
            const QString text = index.data(Qt::DisplayRole).toString().simplified();
            int fits = 0;
            while (fits < text.size() && fm.horizontalAdvance(text.left(fits + 1)) <= words.width()) ++fits;
            int breakAt = fits;
            if (fits < text.size()) {
                const int space = text.lastIndexOf(QLatin1Char(' '), fits);
                if (space > 0) breakAt = space;
            }
            const QString line1 = text.left(breakAt);
            const QString line2 = fm.elidedText(text.mid(breakAt).trimmed(), Qt::ElideRight, words.width());
            p->setFont(option.font);
            p->setPen(theme.color(QStringLiteral("text-primary")));
            p->drawText(QRect(words.left(), words.top(), words.width(), fm.lineSpacing()), Qt::AlignLeft | Qt::AlignVCenter, line1);
            if (!line2.isEmpty())
                p->drawText(QRect(words.left(), words.top() + fm.lineSpacing(), words.width(), fm.lineSpacing()),
                            Qt::AlignLeft | Qt::AlignVCenter, line2);

            const QFont meta = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, option.font);
            p->setFont(meta);
            p->setPen(theme.color(QStringLiteral("text-faint")));
            const QDateTime when = index.data(kWhenRole).toDateTime();
            p->drawText(QRect(words.left(), words.top() + 2 * fm.lineSpacing() + 4, words.width(), QFontMetrics(meta).height()),
                        Qt::AlignLeft | Qt::AlignVCenter,
                        DateTimeFormat::instance().formatDate(when.date()) + QStringLiteral(" · ") + DateTimeFormat::instance().formatTime(when.time()));
            p->restore();
        }
    };
}

NotebookPanel::NotebookPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("notebookPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(12, 12, 12, 12);
    v->setSpacing(10);

    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("notebookSearch"));
    search_->setClearButtonEnabled(true);
    search_->addAction(synapsys::ui::themedIcon(u"search"), QLineEdit::LeadingPosition);
    search_->setMaxLength(200);
    v->addWidget(search_);

    heading_ = new QLabel(this);
    heading_->setObjectName(QStringLiteral("personalHeading"));
    v->addWidget(heading_);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("notebookCards"));
    list_->setItemDelegate(new NoteCardDelegate(list_));
    list_->setMouseTracking(true);
    list_->setFrameShape(QFrame::NoFrame);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setSelectionMode(QAbstractItemView::NoSelection);
    list_->setCursor(Qt::PointingHandCursor);
    v->addWidget(list_, 1);

    empty_ = new QLabel(this);
    empty_->setObjectName(QStringLiteral("personalEmpty"));
    empty_->setWordWrap(true);
    v->addWidget(empty_);
    v->addStretch(0);

    // Where all of it is kept, and where it is not.
    auto* about = new QWidget(this);
    about->setObjectName(QStringLiteral("notebookAbout"));
    auto* aboutRow = new QHBoxLayout(about);
    aboutRow->setContentsMargins(10, 10, 10, 10);
    aboutRow->setSpacing(8);
    auto* lock = new QLabel(about);
    lock->setPixmap(synapsys::ui::iconPixmap(u"lock", 16, synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")),
                                            devicePixelRatioF()));
    note_ = new QLabel(about);
    note_->setObjectName(QStringLiteral("personalNote"));
    note_->setWordWrap(true);
    aboutRow->addWidget(lock, 0, Qt::AlignTop);
    aboutRow->addWidget(note_, 1);
    v->addWidget(about);

    connect(search_, &QLineEdit::textChanged, this, [this](const QString& text) {
        refreshHeading();
        emit searchChanged(text.trimmed());
    });
    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        emit noteActivated(item->data(kIdRole).toString());
    });

    retranslate();
}

void NotebookPanel::setNotebook(const QString& name, const QVector<Row>& pinned) {
    notebookName_ = name;
    pinned_ = pinned;
    search_->setPlaceholderText(tr("label.searchNotebook").arg(name));
    refreshHeading();
}

void NotebookPanel::setFound(const QVector<Row>& found) {
    found_ = found;
    refreshHeading();
}

QString NotebookPanel::query() const {
    return search_->text().trimmed();
}

void NotebookPanel::clearSearch() {
    const QSignalBlocker hold(search_);
    search_->clear();
    found_.clear();
    refreshHeading();
}

void NotebookPanel::retranslate() {
    note_->setText(tr("label.notebookOnDevice"));
    search_->setPlaceholderText(tr("label.searchNotebook").arg(notebookName_));
    refreshHeading();
}

void NotebookPanel::refreshHeading() {
    // What is typed decides: what it found, or the pinned notes.
    const bool searching = !query().isEmpty();
    const QVector<Row>& rows = searching ? found_ : pinned_;
    heading_->setText((searching ? tr("label.notesFound") : tr("label.notesPinned")).arg(rows.size()));
    empty_->setText(searching ? tr("label.notesFoundNone") : tr("label.notesPinnedNone"));
    showRows(rows);
}

void NotebookPanel::showRows(const QVector<Row>& rows) {
    list_->clear();
    QTextDocument plain;
    for (const Row& r : rows) {
        // What the note reads as, without its markdown.
        plain.setMarkdown(r.text);
        auto* item = new QListWidgetItem(plain.toPlainText(), list_);
        item->setData(kIdRole, r.id);
        item->setData(kWhenRole, r.when);
        item->setToolTip(QString());
    }
    list_->setVisible(!rows.isEmpty());
    empty_->setVisible(rows.isEmpty());
}
