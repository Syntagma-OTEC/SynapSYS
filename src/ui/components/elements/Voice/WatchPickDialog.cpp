#include "WatchPickDialog.h"

#include "src/ui/PlainText.h"
#include "src/ui/Icons.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace {
    QString text(const char* key) { return QCoreApplication::translate("WatchPickDialog", key); }
}

WatchPickDialog::WatchPickDialog(QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("watchPickDialog"));
    setWindowTitle(text("dialog.watchPick.title"));
    setMinimumWidth(420);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);
    auto* note = new QLabel(text("label.watchPickNote"), this);
    note->setObjectName(QStringLiteral("createChannelWhere"));
    note->setWordWrap(true);
    root->addWidget(note);

    search_ = new QLineEdit(this);
    search_->setPlaceholderText(text("placeholder.watchSearch"));
    search_->setClearButtonEnabled(true);
    root->addWidget(search_);

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("formBuilderQuestions"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("formBuilderInner"));
    rows_ = new QVBoxLayout(inner);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(2);
    empty_ = new QLabel(text("label.watchPickLoading"), inner);
    empty_->setObjectName(QStringLiteral("createChannelWhere"));
    empty_->setWordWrap(true);
    rows_->addWidget(empty_);
    rows_->addStretch(1);
    scroll->setWidget(inner);
    scroll->setMinimumHeight(260);
    root->addWidget(scroll, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    root->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(search_, &QLineEdit::textChanged, this, &WatchPickDialog::filter);
    search_->setFocus();
}

void WatchPickDialog::addChannel(const QString& name, const QVector<Choice>& choices) {
    if (choices.isEmpty()) return;
    QWidget* inner = rows_->parentWidget();
    empty_->hide();

    auto* heading = new QLabel(QStringLiteral("#") + name.toUpper(), inner);
    heading->setObjectName(QStringLiteral("mediaSectionHead"));
    heading->setTextFormat(Qt::PlainText);
    rows_->insertWidget(rows_->count() - 1, heading);

    for (const Choice& c : choices) {
        // A row each, the whole of it a button: picking one is watching it.
        auto* row = new QPushButton(inner);
        row->setObjectName(QStringLiteral("watchPickRow"));
        row->setCursor(Qt::PointingHandCursor);
        row->setToolTip(synapsys::ui::plainToolTip(c.title));
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(8, 0, 8, 0);
        line->setSpacing(10);
        auto* glyph = new QLabel(row);
        glyph->setPixmap(synapsys::ui::themedIcon(u"play").pixmap(16, 16));
        auto* words = new ElidedLabel(row);
        words->setFullText(c.title);
        words->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        auto* meta = new QLabel(c.meta, row);
        meta->setObjectName(QStringLiteral("mediaMeta"));
        meta->setTextFormat(Qt::PlainText);
        for (QWidget* w : std::initializer_list<QWidget*>{ glyph, words, meta }) w->setAttribute(Qt::WA_TransparentForMouseEvents);
        line->addWidget(glyph);
        line->addWidget(words, 1);
        line->addWidget(meta);
        rows_->insertWidget(rows_->count() - 1, row);
        shown_.append({ row, heading, c.title.toLower() });

        connect(row, &QPushButton::clicked, this, [this, c] {
            picked_ = c;
            accept();
        });
    }
    filter();
}

void WatchPickDialog::finish() {
    if (!shown_.isEmpty()) return;
    empty_->setText(text("label.watchPickNone"));
    empty_->show();
}

void WatchPickDialog::filter() {
    // By title; a channel's heading only while one of its videos shows.
    const QString wanted = search_->text().simplified().toLower();
    QHash<QLabel*, bool> headings;
    for (const Row& r : std::as_const(shown_)) {
        const bool shows = wanted.isEmpty() || r.words.contains(wanted);
        r.widget->setVisible(shows);
        headings[r.heading] = headings.value(r.heading) || shows;
    }
    for (auto it = headings.constBegin(); it != headings.constEnd(); ++it) it.key()->setVisible(it.value());
}
