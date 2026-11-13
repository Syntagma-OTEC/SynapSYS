#include "PlexusDialogs.h"

#include "src/theme/Typography.h"
#include "src/ui/PlainText.h"
#include "src/ui/pages/server/PlexusFormat.h"

#include <QCoreApplication>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

namespace {
    /** @brief The pop-ups' width, as Remove a device's: the overlay's padding and border come off. */
    constexpr int kWidth = 480 - 2 * 8 - 2;

    /** @brief Groups of a fingerprint on one line of the comparison: two lines of eight. */
    constexpr int kGroupsPerLine = 8;

    /** @return A fingerprint whole, as two lines of eight groups, for comparing group by group. */
    QStringList twoLines(const QString& fingerprint) {
        const QStringList groups = synapsys::ui::plexus::fingerprintGroups(fingerprint);
        if (groups.isEmpty()) return { synapsys::ui::plexus::fingerprintShown(fingerprint) };
        return { groups.mid(0, kGroupsPerLine).join(QLatin1Char(' ')), groups.mid(kGroupsPerLine).join(QLatin1Char(' ')) };
    }

    /** @return The monospace face fingerprints are compared in, in the hint's size. */
    QFont monospace() {
        QFont mono(QStringLiteral("monospace"));
        mono.setStyleHint(QFont::Monospace);
        mono.setPixelSize(synapsys::theme::textSize(synapsys::theme::Text::Meta));
        return mono;
    }

    /** @return A label of the pop-up's own words, wrapped. */
    QLabel* words(const QString& text, const char* objectName, QWidget* parent) {
        auto* label = synapsys::ui::plainLabel(new QLabel(text, parent));
        label->setObjectName(QLatin1String(objectName));
        label->setWordWrap(true);
        return label;
    }

    /** @return Cancel and the way on, at the right end of a row. */
    QHBoxLayout* buttonRow(QDialog* dialog, const QString& confirmText) {
        auto* row = new QHBoxLayout;
        row->setSpacing(8);
        row->addStretch(1);

        auto* cancel = new QPushButton(QCoreApplication::translate("PlexusSection", "button.plexusCancel"), dialog);
        cancel->setProperty("class", "secondary");
        cancel->setCursor(Qt::PointingHandCursor);
        auto* confirm = new QPushButton(confirmText, dialog);
        confirm->setObjectName(QStringLiteral("devicePopupConfirm"));
        confirm->setCursor(Qt::PointingHandCursor);
        row->addWidget(cancel);
        row->addWidget(confirm);

        QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
        QObject::connect(confirm, &QPushButton::clicked, dialog, &QDialog::accept);

        // Cancel is what Enter does: neither pinning a key nor removing a link happens by a stray key.
        cancel->setDefault(true);
        cancel->setFocus();
        return row;
    }
}

PlexusKeyDialog::PlexusKeyDialog(const QString& alias, const QString& pinned, const QString& presented, QWidget* parent)
    : QDialog(parent), alias_(alias), presented_(presented) {
    setObjectName(QStringLiteral("plexusKeyDialog"));
    setWindowTitle(tr("label.plexusKeyTitle").arg(alias));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);

    // One call each: a name like "%2" stays a name.
    v->addWidget(words(windowTitle(), "devicePopupTitle", this));
    v->addWidget(words(tr("label.plexusKeyText").arg(alias), "devicePopupText", this));

    // The pinned key and the one presented, whole and grouped, for comparing group by group.
    auto* box = new QFrame(this);
    box->setObjectName(QStringLiteral("plexusKeyBox"));
    auto* grid = new QGridLayout(box);
    grid->setContentsMargins(12, 10, 12, 10);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(4);
    const QList<QPair<QString, QString>> rows{
        { tr("label.plexusKeyPinned"), pinned },
        { tr("label.plexusKeyPresented"), presented },
    };
    int at = 0;
    for (int row = 0; row < rows.size(); ++row) {
        grid->addWidget(words(rows.at(row).first, "plexusKeyField", box), at++, 0);

        // A line of eight groups each, one label each: selectable, never wrapped elsewhere.
        for (const QString& line : twoLines(rows.at(row).second)) {
            auto* value = synapsys::ui::plainLabel(new QLabel(line, box));
            value->setObjectName(QStringLiteral("plexusKeyValue"));
            value->setProperty("presented", row == 1);
            value->setFont(monospace());
            value->setTextInteractionFlags(Qt::TextSelectableByMouse);
            grid->addWidget(value, at++, 0);
        }
        if (row == 0) grid->setRowMinimumHeight(at++, 6);
    }
    v->addWidget(box);

    v->addWidget(words(tr("label.plexusKeyCompare"), "plexusKeyHint", this));

    // Keeping the pinned key sits beside Cancel: the new one is dropped, the link carries on as it was.
    QHBoxLayout* row = buttonRow(this, tr("button.plexusApprove"));
    auto* keep = new QPushButton(tr("button.plexusKeepKey"), this);
    keep->setProperty("class", "secondary");
    keep->setCursor(Qt::PointingHandCursor);
    connect(keep, &QPushButton::clicked, this, [this] { done(KeepPinned); });
    row->insertWidget(row->count() - 1, keep);
    v->addLayout(row);
}

void PlexusKeyDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);

    // The card the overlay put this in takes the red border, as other key mismatches do.
    for (QWidget* up = parentWidget(); up; up = up->parentWidget()) {
        if (up->objectName() != QLatin1String("overlayCard")) continue;
        if (!up->property("danger").toBool()) {
            up->setProperty("danger", true);
            up->style()->unpolish(up);
            up->style()->polish(up);
        }
        break;
    }
}

PlexusRemoveDialog::PlexusRemoveDialog(const QString& alias, qint64 queued, QWidget* parent)
    : QDialog(parent), alias_(alias) {
    setObjectName(QStringLiteral("plexusRemoveDialog"));
    setWindowTitle(tr("label.plexusRemoveTitle").arg(alias));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);

    v->addWidget(words(windowTitle(), "devicePopupTitle", this));
    v->addWidget(words(tr("label.plexusRemoveText").arg(alias), "devicePopupText", this));
    if (queued > 0) v->addWidget(words(tr("label.plexusRemoveQueued").arg(queued), "plexusKeyHint", this));
    v->addLayout(buttonRow(this, tr("button.plexusRemoveConfirm")));
}
