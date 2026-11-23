#include "PlexusDialogs.h"

#include "src/controllers/plexus/PlexusUi.h"
#include "src/theme/Typography.h"
#include "src/ui/base/PlainText.h"
#include "src/network/wire/PlexusFormat.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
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

PlexusUserBlockDialog::PlexusUserBlockDialog(const QStringList& aliases, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("plexusUserBlockDialog"));
    setWindowTitle(tr("label.plexusUserBlockTitle"));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);
    v->addWidget(words(windowTitle(), "devicePopupTitle", this));
    v->addWidget(words(tr("label.plexusUserBlockText"), "devicePopupText", this));

    // The server, from the links; the person by a name their server sent here, or by #id.
    auto* fields = new QGridLayout;
    fields->setHorizontalSpacing(8);
    fields->setVerticalSpacing(4);
    auto* serverLabel = words(tr("label.plexusUserBlockServer"), "plexusKeyField", this);
    auto* personLabel = words(tr("label.plexusUserBlockPerson"), "plexusKeyField", this);
    server_ = new QComboBox(this);
    server_->setObjectName(QStringLiteral("plexusUserBlockServer"));
    for (const QString& alias : aliases) server_->addItem(alias, alias);
    person_ = new QLineEdit(this);
    person_->setObjectName(QStringLiteral("plexusUserBlockPerson"));
    person_->setMaxLength(64);
    person_->setPlaceholderText(tr("placeholder.plexusUserBlockPerson"));
    serverLabel->setBuddy(server_);
    personLabel->setBuddy(person_);
    for (QWidget* w : std::initializer_list<QWidget*>{ server_, person_ }) w->setFixedHeight(32);
    fields->addWidget(serverLabel, 0, 0);
    fields->addWidget(personLabel, 0, 1);
    fields->addWidget(server_, 1, 0);
    fields->addWidget(person_, 1, 1);
    fields->setColumnStretch(0, 2);
    fields->setColumnStretch(1, 3);
    v->addLayout(fields);

    error_ = words(QString(), "plexusUserBlockError", this);
    error_->hide();
    v->addWidget(error_);

    // Cancel and Block; Block waits for the answer.
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    row->addStretch(1);
    auto* cancel = new QPushButton(QCoreApplication::translate("PlexusSection", "button.plexusCancel"), this);
    cancel->setProperty("class", "secondary");
    cancel->setCursor(Qt::PointingHandCursor);
    cancel->setAutoDefault(false);
    block_ = new QPushButton(tr("button.plexusUserBlock"), this);
    block_->setObjectName(QStringLiteral("devicePopupConfirm"));
    block_->setCursor(Qt::PointingHandCursor);
    block_->setDefault(true);
    row->addWidget(cancel);
    row->addWidget(block_);
    v->addLayout(row);

    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(block_, &QPushButton::clicked, this, &PlexusUserBlockDialog::submit);
    connect(person_, &QLineEdit::returnPressed, this, &PlexusUserBlockDialog::submit);
    connect(person_, &QLineEdit::textChanged, this, [this] {
        error_->hide();
        block_->setEnabled(server_->count() > 0 && !person_->text().trimmed().isEmpty());
    });
    block_->setEnabled(false);
    person_->setFocus();
}

QString PlexusUserBlockDialog::alias() const {
    return server_->currentData().toString();
}

void PlexusUserBlockDialog::showError(const QString& text) {
    error_->setText(text);
    error_->show();
    block_->setEnabled(true);
    person_->setFocus();
    adjustSize();
}

void PlexusUserBlockDialog::submit() {
    if (!block_->isEnabled()) return;

    // Read here first: a name by the username rules, or "#" and an id; anything else never leaves.
    const std::optional<QJsonObject> body = synapsys::controller::plexusui::userBlockBody(alias(), person_->text(), true);
    if (!body) {
        showError(tr("error.plexusUserBlockFormat"));
        return;
    }
    error_->hide();
    block_->setEnabled(false);
    emit submitted(*body);
}

// --- Yes or no (17h-fix) ----------------------------------------------------------------------------------------

PlexusConfirmDialog::PlexusConfirmDialog(const QString& objectName, const QString& title, const QString& text, const QString& confirmText,
                                         QWidget* parent)
    : QDialog(parent) {
    setObjectName(objectName);
    setWindowTitle(title);
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);
    v->addWidget(words(windowTitle(), "devicePopupTitle", this));
    v->addWidget(words(text, "devicePopupText", this));
    QHBoxLayout* row = buttonRow(this, confirmText);
    v->addLayout(row);

    // The way on is red: what it does is not undone by a click.
    for (QPushButton* b : findChildren<QPushButton*>())
        if (b->objectName() == QLatin1String("devicePopupConfirm")) b->setProperty("class", "destructive");
}

// --- Block a server (17h-fix) -----------------------------------------------------------------------------------

PlexusServerBlockDialog::PlexusServerBlockDialog(const QString& alias, const QString& fingerprint, const QStringList& refused,
                                                 QWidget* parent)
    : QDialog(parent), refused_(refused) {
    setObjectName(QStringLiteral("plexusServerBlockDialog"));
    // One call each: a name like "%2" stays a name.
    setWindowTitle(alias.isEmpty() ? tr("label.plexusServerBlockTitle") : tr("label.plexusServerBlockLinkTitle").arg(alias));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);
    v->addWidget(words(windowTitle(), "devicePopupTitle", this));
    v->addWidget(words(alias.isEmpty() ? tr("label.plexusServerBlockText") : tr("label.plexusServerBlockLinkText").arg(alias),
                       "devicePopupText", this));

    // A linked server's key is known; any other is typed in, whole.
    if (alias.isEmpty()) {
        auto* field = new QVBoxLayout;
        field->setSpacing(4);
        auto* name = words(QCoreApplication::translate("PlexusSection", "label.plexusFieldFingerprint"), "plexusKeyField", this);
        field_ = new QLineEdit(this);
        field_->setObjectName(QStringLiteral("plexusServerBlockFingerprint"));
        field_->setFont(monospace());
        field_->setMaxLength(synapsys::ui::plexus::kFingerprintHexLength + 2 * 16);
        field_->setFixedHeight(32);
        name->setBuddy(field_);
        field->addWidget(name);
        field->addWidget(field_);
        v->addLayout(field);
    } else {
        fixed_ = synapsys::ui::plexus::fingerprintWire(fingerprint);
        auto* shown = words(synapsys::ui::plexus::fingerprintShown(fingerprint), "plexusKeyHint", this);
        shown->setFont(monospace());
        shown->setTextInteractionFlags(Qt::TextSelectableByMouse);
        v->addWidget(shown);
    }

    error_ = words(QString(), "plexusUserBlockError", this);
    error_->hide();
    v->addWidget(error_);

    // Cancel and a red Block; Cancel takes Enter, as every pop-up that cuts something off.
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    row->addStretch(1);
    auto* cancel = new QPushButton(QCoreApplication::translate("PlexusSection", "button.plexusCancel"), this);
    cancel->setProperty("class", "secondary");
    cancel->setCursor(Qt::PointingHandCursor);
    block_ = new QPushButton(tr("button.plexusServerBlock"), this);
    block_->setObjectName(QStringLiteral("devicePopupConfirm"));
    block_->setProperty("class", "destructive");
    block_->setCursor(Qt::PointingHandCursor);
    cancel->setDefault(true);
    row->addWidget(cancel);
    row->addWidget(block_);
    v->addLayout(row);

    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(block_, &QPushButton::clicked, this, [this] {
        check();
        if (!this->fingerprint().isEmpty() && error_->isHidden()) accept();
    });
    if (field_) {
        connect(field_, &QLineEdit::textChanged, this, [this] {
            error_->hide();
            block_->setEnabled(!field_->text().trimmed().isEmpty());
        });
        block_->setEnabled(false);
        field_->setFocus();
    } else {
        cancel->setFocus();
    }
}

QString PlexusServerBlockDialog::fingerprint() const {
    return field_ ? synapsys::ui::plexus::fingerprintWire(field_->text()) : fixed_;
}

void PlexusServerBlockDialog::check() {
    // Read here first: 64 hex digits, not this server's, not blocked already; the server checks it all again.
    QString why;
    const QString wire = fingerprint();
    if (wire.isEmpty()) why = QCoreApplication::translate("PlexusSection", "error.plexusFingerprintInvalid");
    else if (refused_.contains(wire)) why = tr("error.plexusServerBlockRefused");
    error_->setText(why);
    error_->setVisible(!why.isEmpty());
    if (!why.isEmpty()) adjustSize();
}
