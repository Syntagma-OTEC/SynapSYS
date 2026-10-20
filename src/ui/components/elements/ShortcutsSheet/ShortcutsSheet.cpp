/**
 * @file ShortcutsSheet.cpp
 * @brief Implementation of ShortcutsSheet.h.
 * @author SashexSRB
 */

#include "ShortcutsSheet.h"

#include <QCoreApplication>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QVBoxLayout>

namespace {
    QString text(const char* key) {
        return QCoreApplication::translate("ShortcutsSheet", key);
    }

    /** @return A modifier or key as written on the key, the way this platform names it. */
    QString key(const char* name) {
#ifdef Q_OS_MACOS
        if (qstrcmp(name, "key.ctrl") == 0) return QStringLiteral("⌘");
        if (qstrcmp(name, "key.alt") == 0) return QStringLiteral("⌥");
#endif
        return text(name);
    }

    struct Entry {
        const char* what;
        QStringList keys;
    };
}

ShortcutsSheet::ShortcutsSheet(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("shortcutsSheet"));
    setWindowTitle(text("title.shortcuts"));
    setMinimumWidth(600);

    const QString ctrl = key("key.ctrl"), alt = key("key.alt"), shift = key("key.shift"), esc = key("key.esc");
    const QString upDown = QStringLiteral("↑ ↓");

    // Only what the chat binds today; a row for something not built yet would promise it.
    const struct {
        const char* name;
        QVector<Entry> entries;
    } groups[] = {
        { "group.moving", {
            { "row.quickSwitcher", { ctrl, QStringLiteral("K") } },
            { "row.channelAboveBelow", { alt, upDown } },
            { "row.nextUnread", { alt, shift, upDown } },
            { "row.search", { ctrl, QStringLiteral("F") } },
            { "row.closePanel", { esc } } } },
        { "group.reading", {
            { "row.markChannelRead", { esc } },
            { "row.markServerRead", { shift, esc } },
            { "row.markUnread", { alt, key("key.click") } },
            { "row.saveMessage", { ctrl, QStringLiteral("S") } } } },
        { "group.writing", {
            { "row.editLast", { QStringLiteral("↑") } },
            { "row.newLine", { shift, key("key.enter") } },
            { "row.cancelReply", { esc } } } },
        { "group.view", {
            { "row.bigger", { ctrl, QStringLiteral("=") } },
            { "row.smaller", { ctrl, QStringLiteral("−") } },
            { "row.actualSize", { ctrl, QStringLiteral("0") } },
            { "row.thisList", { ctrl, QStringLiteral("/") } } } },
    };

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(4, 0, 4, 4);
    column->setSpacing(14);

    filter_ = new QLineEdit(this);
    filter_->setObjectName(QStringLiteral("shortcutsFilter"));
    filter_->setPlaceholderText(text("placeholder.filter"));
    filter_->setAccessibleName(text("placeholder.filter"));
    filter_->setClearButtonEnabled(true);
    column->addWidget(filter_);

    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(32);
    grid->setVerticalSpacing(18);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    column->addLayout(grid);

    int place = 0;
    for (const auto& g : groups) {
        Group group;
        group.box = new QWidget(this);
        group.box->setObjectName(QStringLiteral("shortcutsGroupBox"));
        auto* rows = new QVBoxLayout(group.box);
        rows->setContentsMargins(0, 0, 0, 0);
        rows->setSpacing(0);

        auto* heading = new QLabel(text(g.name), group.box);
        heading->setObjectName(QStringLiteral("shortcutsGroup"));
        heading->setTextFormat(Qt::PlainText);
        rows->addWidget(heading);

        for (const Entry& e : g.entries) {
            auto* row = new QWidget(group.box);
            row->setObjectName(QStringLiteral("shortcutsRow"));
            row->setAttribute(Qt::WA_StyledBackground);
            auto* line = new QHBoxLayout(row);
            line->setContentsMargins(0, 6, 0, 6);
            line->setSpacing(4);

            auto* what = new QLabel(text(e.what), row);
            what->setTextFormat(Qt::PlainText);
            what->setWordWrap(true);
            line->addWidget(what, 1);

            for (const QString& k : e.keys) {
                auto* cap = new QLabel(k, row);
                cap->setObjectName(QStringLiteral("keyCap"));
                cap->setTextFormat(Qt::PlainText);
                cap->setAlignment(Qt::AlignCenter);
                // As tall as one line of keys, beside words that may take two.
                line->addWidget(cap, 0, Qt::AlignVCenter);
            }

            // Found by what it does or by its keys, as typed.
            row->setAccessibleName(what->text() + QLatin1String(": ") + e.keys.join(QLatin1Char(' ')));
            rows->addWidget(row);
            group.rows.append({ row, what->text() + QLatin1Char(' ') + e.keys.join(QLatin1Char(' ')) });
        }

        rows->addStretch(1);
        grid->addWidget(group.box, place / 2, place % 2);
        groups_.append(group);
        ++place;
    }

    none_ = new QLabel(text("label.noShortcut"), this);
    none_->setObjectName(QStringLiteral("shortcutsHint"));
    none_->setTextFormat(Qt::PlainText);
    none_->hide();
    column->addWidget(none_);

    auto* footer = new QLabel(text("label.shortcutsFooter"), this);
    footer->setObjectName(QStringLiteral("shortcutsHint"));
    footer->setTextFormat(Qt::PlainText);
    footer->setWordWrap(true);
    column->addWidget(footer);

    connect(filter_, &QLineEdit::textChanged, this, &ShortcutsSheet::filter);
    setFocusProxy(filter_);
}

void ShortcutsSheet::filter(const QString& typed) {
    const QString wanted = typed.simplified();
    for (Group& group : groups_) {
        bool any = false;
        for (Row& row : group.rows) {
            const bool shown = wanted.isEmpty() || row.words.contains(wanted, Qt::CaseInsensitive);
            row.widget->setVisible(shown);
            any = any || shown;
        }
        group.box->setVisible(any);
    }

    none_->setVisible(visibleRows() == 0);
}

int ShortcutsSheet::visibleRows() const {
    int n = 0;
    for (const Group& group : groups_)
        for (const Row& row : group.rows) n += row.widget->isVisibleTo(this) ? 1 : 0;
    return n;
}
