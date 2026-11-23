#include "PlexusDialogs.h"

#include "src/controllers/plexus/PlexusUi.h"
#include "src/theme/Typography.h"
#include "src/ui/base/PlainText.h"
#include "src/network/wire/PlexusFormat.h"
#include "src/ui/base/Style.h"
#include "src/ui/base/dialogs/PopupDialog.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
    /** @brief Groups of a fingerprint on one line of the comparison: two lines of eight. */
    constexpr int kGroupsPerLine = 8;

    /** @return A fingerprint whole, as two lines of eight groups, for comparing group by group. */
    QStringList twoLines(const QString& fingerprint) {
        const QStringList groups = synapsys::ui::plexus::fingerprintGroups(fingerprint);
        if (groups.isEmpty()) return { synapsys::ui::plexus::fingerprintShown(fingerprint) };
        return { groups.mid(0, kGroupsPerLine).join(QLatin1Char(' ')), groups.mid(kGroupsPerLine).join(QLatin1Char(' ')) };
    }

    /** @return A label of the pop-up's own words, wrapped. */
    QLabel* words(const QString& text, const char* objectName, QWidget* parent) {
        auto* label = synapsys::ui::plainLabel(new QLabel(text, parent));
        label->setObjectName(QLatin1String(objectName));
        label->setWordWrap(true);
        return label;
    }
}

PlexusKeyDialog::PlexusKeyDialog(const QString& alias, const QString& pinned, const QString& presented, QWidget* parent)
    : PopupDialog(QStringLiteral("plexusKeyDialog"), tr("label.plexusKeyTitle").arg(alias), false, parent), alias_(alias), presented_(presented) {
    QVBoxLayout* v = body();

    // One call each: a name like "%2" stays a name.
    addText(tr("label.plexusKeyText").arg(alias));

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
            value->setFont(synapsys::theme::monospaceFont(synapsys::theme::Text::Meta));
            value->setTextInteractionFlags(Qt::TextSelectableByMouse);
            grid->addWidget(value, at++, 0);
        }
        if (row == 0) grid->setRowMinimumHeight(at++, 6);
    }
    v->addWidget(box);

    v->addWidget(words(tr("label.plexusKeyCompare"), "plexusKeyHint", this));

    // Keeping the pinned key sits beside Cancel: the new one is dropped, the link carries on as it was.
    connect(addButtons(tr("button.plexusApprove"), QString(), false, false), &QPushButton::clicked, this, &QDialog::accept);
    auto* keep = new QPushButton(tr("button.plexusKeepKey"), this);
    keep->setProperty("class", "secondary");
    connect(keep, &QPushButton::clicked, this, [this] { done(KeepPinned); });
    buttonRow()->insertWidget(buttonRow()->count() - 1, keep);
}

void PlexusKeyDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);

    // The card the overlay put this in takes the red border, as other key mismatches do.
    for (QWidget* up = parentWidget(); up; up = up->parentWidget()) {
        if (up->objectName() != QLatin1String("overlayCard")) continue;
        if (!up->property("danger").toBool()) {
            synapsys::ui::setStyleProperty(up, "danger", true);
        }
        break;
    }
}

PlexusRemoveDialog::PlexusRemoveDialog(const QString& alias, qint64 queued, QWidget* parent)
    : PopupDialog(QStringLiteral("plexusRemoveDialog"), tr("label.plexusRemoveTitle").arg(alias), false, parent), alias_(alias) {
    QVBoxLayout* v = body();

    addText(tr("label.plexusRemoveText").arg(alias));
    if (queued > 0) v->addWidget(words(tr("label.plexusRemoveQueued").arg(queued), "plexusKeyHint", this));
    connect(addButtons(tr("button.plexusRemoveConfirm"), QString(), false, false), &QPushButton::clicked, this, &QDialog::accept);
}

PlexusUserBlockDialog::PlexusUserBlockDialog(const QStringList& aliases, QWidget* parent) : PopupDialog(QStringLiteral("plexusUserBlockDialog"), tr("label.plexusUserBlockTitle"), false, parent) {
    QVBoxLayout* v = body();
    addText(tr("label.plexusUserBlockText"));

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
    block_ = addButtons(tr("button.plexusUserBlock"), QCoreApplication::translate("PlexusSection", "button.plexusCancel"));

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

// --- Block a server (17h-fix) -----------------------------------------------------------------------------------

PlexusServerBlockDialog::PlexusServerBlockDialog(const QString& alias, const QString& fingerprint, const QStringList& refused,
                                                 QWidget* parent)
    : PopupDialog(QStringLiteral("plexusServerBlockDialog"), alias.isEmpty() ? tr("label.plexusServerBlockTitle") : tr("label.plexusServerBlockLinkTitle").arg(alias), false, parent), refused_(refused) {
    // One call each: a name like "%2" stays a name.
    QVBoxLayout* v = body();
    v->addWidget(words(alias.isEmpty() ? tr("label.plexusServerBlockText") : tr("label.plexusServerBlockLinkText").arg(alias),
                       "popupText", this));

    // A linked server's key is known; any other is typed in, whole.
    if (alias.isEmpty()) {
        auto* field = new QVBoxLayout;
        field->setSpacing(4);
        auto* name = words(QCoreApplication::translate("PlexusSection", "label.plexusFieldFingerprint"), "plexusKeyField", this);
        field_ = new QLineEdit(this);
        field_->setObjectName(QStringLiteral("plexusServerBlockFingerprint"));
        field_->setFont(synapsys::theme::monospaceFont(synapsys::theme::Text::Meta));
        field_->setMaxLength(synapsys::ui::plexus::kFingerprintHexLength + 2 * 16);
        field_->setFixedHeight(32);
        name->setBuddy(field_);
        field->addWidget(name);
        field->addWidget(field_);
        v->addLayout(field);
    } else {
        fixed_ = synapsys::ui::plexus::fingerprintWire(fingerprint);
        auto* shown = words(synapsys::ui::plexus::fingerprintShown(fingerprint), "plexusKeyHint", this);
        shown->setFont(synapsys::theme::monospaceFont(synapsys::theme::Text::Meta));
        shown->setTextInteractionFlags(Qt::TextSelectableByMouse);
        v->addWidget(shown);
    }

    error_ = words(QString(), "plexusUserBlockError", this);
    error_->hide();
    v->addWidget(error_);

    // Cancel and a red Block; Cancel takes Enter, as every pop-up that cuts something off.
    block_ = addButtons(tr("button.plexusServerBlock"), QCoreApplication::translate("PlexusSection", "button.plexusCancel"), true, false);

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
        cancelButton()->setFocus();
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
