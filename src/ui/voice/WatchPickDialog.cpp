#include "WatchPickDialog.h"

#include "src/ui/base/PlainText.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/widgets/ElidedLabel.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

namespace {
    QString text(const char* key) { return QCoreApplication::translate("WatchPickDialog", key); }
}

WatchPickDialog::WatchPickDialog(QWidget* parent)
    : PickDialog(QStringLiteral("watchPickDialog"), text("dialog.watchPick.title"), text("label.watchPickNote"),
                 text("placeholder.watchSearch"), parent) {
    setEmptyText(text("label.watchPickLoading"));
    addButtons(QString());
    connect(search(), &QLineEdit::textChanged, this, &WatchPickDialog::filter);
}

void WatchPickDialog::addChannel(const QString& name, const QVector<Choice>& choices) {
    if (choices.isEmpty()) return;
    QWidget* inner = rowParent();
    setEmptyText(QString());

    auto* heading = new QLabel(QStringLiteral("#") + name.toUpper(), inner);
    heading->setObjectName(QStringLiteral("mediaSectionHead"));
    heading->setTextFormat(Qt::PlainText);
    addRow(heading);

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
        addRow(row);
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
    setEmptyText(text("label.watchPickNone"));
}

void WatchPickDialog::filter() {
    // By title; a channel's heading only while one of its videos shows.
    const QString wanted = search()->text().simplified().toLower();
    QHash<QLabel*, bool> headings;
    for (const Row& r : std::as_const(shown_)) {
        const bool shows = wanted.isEmpty() || r.words.contains(wanted);
        r.widget->setVisible(shows);
        headings[r.heading] = headings.value(r.heading) || shows;
    }
    for (auto it = headings.constBegin(); it != headings.constEnd(); ++it) it.key()->setVisible(it.value());
}
