/**
 * @file HubDialogs.cpp
 * @brief Implementation of HubDialogs.h.
 * @author SashexSRB
 */

#include "HubDialogs.h"

#include "src/network/SecureProtocol.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/Icons.h"
#include "src/ui/Menu.h"
#include "src/ui/PlainText.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/server/PlexusDialogs.h"
#include "src/utils/TextSanitize.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

using namespace synapsys::controller;

namespace {
    /** @brief The pop-ups' width, as the other Plexus pop-ups': the overlay's padding and border come off. */
    constexpr int kWidth = 480 - 2 * 8 - 2;

    QLabel* words(const QString& text, const char* name, QWidget* parent) {
        auto* l = synapsys::ui::plainLabel(new QLabel(text, parent));
        l->setObjectName(QLatin1String(name));
        l->setWordWrap(true);
        return l;
    }

    /** @return Cancel and the way on, at the right end; Cancel takes Enter unless @p confirmDefault. */
    QHBoxLayout* buttons(QDialog* dialog, const QString& confirmText, QPushButton** confirmOut, bool destructive, bool confirmDefault) {
        auto* row = new QHBoxLayout;
        row->setSpacing(8);
        row->addStretch(1);
        auto* cancel = new QPushButton(QCoreApplication::translate("HubSection", "button.hubCancel"), dialog);
        cancel->setProperty("class", "secondary");
        cancel->setCursor(Qt::PointingHandCursor);
        auto* confirm = new QPushButton(confirmText, dialog);
        confirm->setObjectName(QStringLiteral("devicePopupConfirm"));
        if (destructive) confirm->setProperty("class", "destructive");
        confirm->setCursor(Qt::PointingHandCursor);
        row->addWidget(cancel);
        row->addWidget(confirm);
        QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
        (confirmDefault ? confirm : cancel)->setDefault(true);
        if (confirmOut) *confirmOut = confirm;
        return row;
    }
}

// --- New hub -------------------------------------------------------------------------------------------------

HubNewDialog::HubNewDialog(QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("hubNewDialog"));
    setWindowTitle(tr("label.hubNewTitle"));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);
    v->addWidget(words(windowTitle(), "devicePopupTitle", this));
    v->addWidget(words(tr("label.hubNewText"), "devicePopupText", this));

    auto* nameField = new QVBoxLayout;
    nameField->setSpacing(6);
    auto* nameLabel = new QLabel(tr("label.hubNewName"), this);
    nameLabel->setObjectName(QStringLiteral("devicePopupFieldName"));
    name_ = new QLineEdit(this);
    name_->setObjectName(QStringLiteral("hubNewName"));
    name_->setMaxLength(hubwire::kNameMax);
    nameLabel->setBuddy(name_);
    nameField->addWidget(nameLabel);
    nameField->addWidget(name_);
    v->addLayout(nameField);

    auto* aboutField = new QVBoxLayout;
    aboutField->setSpacing(6);
    auto* aboutLabel = new QLabel(tr("label.hubNewDescription"), this);
    aboutLabel->setObjectName(QStringLiteral("devicePopupFieldName"));
    description_ = new QPlainTextEdit(this);
    description_->setObjectName(QStringLiteral("hubNewDescription"));
    description_->setTabChangesFocus(true);
    description_->setFixedHeight(88);
    aboutLabel->setBuddy(description_);
    count_ = words(QString(), "hubNewCount", this);
    count_->setAlignment(Qt::AlignRight);
    aboutField->addWidget(aboutLabel);
    aboutField->addWidget(description_);
    aboutField->addWidget(count_);
    v->addLayout(aboutField);

    error_ = words(QString(), "hubDialogError", this);
    error_->hide();
    v->addWidget(error_);
    v->addLayout(buttons(this, tr("button.hubCreate"), &create_, false, true));
    connect(create_, &QPushButton::clicked, this, [this] {
        if (busy_ || name().isEmpty()) return;
        emit createRequested(name(), description());
    });
    connect(name_, &QLineEdit::textChanged, this, &HubNewDialog::refresh);
    connect(description_, &QPlainTextEdit::textChanged, this, &HubNewDialog::refresh);
    refresh();
    name_->setFocus();
}

QString HubNewDialog::name() const {
    return synapsys::text::displayName(name_->text(), hubwire::kNameMax);
}

QString HubNewDialog::description() const {
    return synapsys::text::withoutControlsKeepingLines(description_->toPlainText().trimmed(), hubwire::kDescriptionMax);
}

void HubNewDialog::refresh() {
    const int length = int(description_->toPlainText().toUcs4().size());
    // One call: numbers as the language writes them.
    count_->setText(tr("label.hubNewCount").arg(QLocale().toString(length), QLocale().toString(hubwire::kDescriptionMax)));
    count_->setProperty("over", length > hubwire::kDescriptionMax);
    create_->setEnabled(!busy_ && !name().isEmpty() && length <= hubwire::kDescriptionMax);
}

void HubNewDialog::showError(const QString& text) {
    error_->setText(text);
    error_->setVisible(!text.isEmpty());
}

void HubNewDialog::setBusy(bool busy) {
    busy_ = busy;
    name_->setEnabled(!busy);
    description_->setEnabled(!busy);
    refresh();
}

// --- Close hub -----------------------------------------------------------------------------------------------

HubCloseDialog::HubCloseDialog(const QString& hub, int servers, int members, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("hubCloseDialog"));
    // One call each: a name holding "%2" stays a name.
    setWindowTitle(tr("label.hubCloseTitle").arg(hub));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);
    v->addWidget(words(windowTitle(), "devicePopupTitle", this));
    v->addWidget(words(tr("label.hubCloseText").arg(QLocale().toString(members), QLocale().toString(servers)), "devicePopupText", this));
    QPushButton* confirm = nullptr;
    v->addLayout(buttons(this, tr("button.hubCloseConfirm"), &confirm, true, false));
    connect(confirm, &QPushButton::clicked, this, &QDialog::accept);
}

// --- Move hub (17g-6d) --------------------------------------------------------------------------------------

HubMoveDialog::HubMoveDialog(const QString& hub, const QVector<Target>& targets, QWidget* parent) : QDialog(parent), hub_(hub) {
    setObjectName(QStringLiteral("hubMoveDialog"));
    // One call each: a name holding "%2" stays a name.
    setWindowTitle(tr("label.hubMoveTitle").arg(hub));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);
    v->addWidget(words(windowTitle(), "devicePopupTitle", this));
    v->addWidget(words(tr("label.hubMoveText"), "devicePopupText", this));

    // The server it goes to: one of the hub's (the owner), or a linked one (the host's operator).
    auto* toField = new QVBoxLayout;
    toField->setSpacing(6);
    auto* toLabel = new QLabel(tr("label.hubMoveTo"), this);
    toLabel->setObjectName(QStringLiteral("devicePopupFieldName"));
    pick_ = new QComboBox(this);
    pick_->setObjectName(QStringLiteral("hubMoveTarget"));
    toLabel->setBuddy(pick_);
    none_ = words(tr("label.hubMoveNoTargets"), "devicePopupText", this);
    none_->hide();
    toField->addWidget(toLabel);
    toField->addWidget(pick_);
    toField->addWidget(none_);
    v->addLayout(toField);
    v->addWidget(words(tr("label.hubMoveUnlinked"), "devicePopupText", this));

    // The hub's name typed: a move is not undone once it switched.
    auto* nameField = new QVBoxLayout;
    nameField->setSpacing(6);
    auto* nameLabel = words(tr("label.hubMoveConfirm").arg(hub), "devicePopupFieldName", this);
    confirmName_ = new QLineEdit(this);
    confirmName_->setObjectName(QStringLiteral("hubMoveConfirmName"));
    confirmName_->setMaxLength(hubwire::kNameMax * 2);
    confirmName_->setPlaceholderText(hub);
    nameLabel->setBuddy(confirmName_);
    nameField->addWidget(nameLabel);
    nameField->addWidget(confirmName_);
    v->addLayout(nameField);

    error_ = words(QString(), "hubDialogError", this);
    error_->hide();
    v->addWidget(error_);
    v->addLayout(buttons(this, tr("button.hubMoveConfirm"), &move_, false, true));
    connect(move_, &QPushButton::clicked, this, [this] {
        if (busy_ || !move_->isEnabled()) return;
        emit moveRequested(target());
    });
    connect(confirmName_, &QLineEdit::textChanged, this, &HubMoveDialog::refresh);
    connect(pick_, &QComboBox::currentIndexChanged, this, &HubMoveDialog::refresh);
    setTargets(targets);
    confirmName_->setFocus();
}

void HubMoveDialog::setTargets(const QVector<Target>& targets) {
    // The one picked stays picked when the list comes again.
    const QString picked = target();
    targets_ = targets;
    const QSignalBlocker hold(pick_);
    pick_->clear();
    for (const Target& t : targets_) pick_->addItem(t.name, t.fp);
    const int again = pick_->findData(picked);
    if (again >= 0) pick_->setCurrentIndex(again);
    pick_->setVisible(!targets_.isEmpty());
    none_->setVisible(targets_.isEmpty());
    refresh();
}

QString HubMoveDialog::target() const {
    return pick_ ? pick_->currentData().toString() : QString();
}

void HubMoveDialog::refresh() {
    move_->setEnabled(!busy_ && !target().isEmpty() && confirmName_->text().trimmed() == hub_);
}

void HubMoveDialog::showError(const QString& text) {
    error_->setText(text);
    error_->setVisible(!text.isEmpty());
}

void HubMoveDialog::setBusy(bool busy) {
    busy_ = busy;
    pick_->setEnabled(!busy);
    confirmName_->setEnabled(!busy);
    refresh();
}

void HubMoveDialog::fillForTest(const QString& typed, int index) {
    if (index >= 0 && index < pick_->count()) pick_->setCurrentIndex(index);
    confirmName_->setText(typed);
}

// --- Channels ------------------------------------------------------------------------------------------------

HubChannelsDialog::HubChannelsDialog(const QString& hubId, const QString& hubName, QWidget* parent) : QDialog(parent), hub_(hubId) {
    setObjectName(QStringLiteral("hubChannelsDialog"));
    // One call: a name holding "%2" stays a name.
    setWindowTitle(tr("label.hubChannelsTitle").arg(hubName));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);

    auto* head = new QHBoxLayout;
    head->setSpacing(12);
    head->addWidget(words(windowTitle(), "devicePopupTitle", this), 1);
    auto* cross = new QPushButton(this);
    cross->setObjectName(QStringLiteral("devicePopupClose"));
    cross->setFixedSize(32, 32);
    cross->setIcon(synapsys::ui::themedIcon(u"close"));
    cross->setIconSize(QSize(16, 16));
    cross->setToolTip(tr("button.close"));
    cross->setAccessibleName(cross->toolTip());
    cross->setAutoDefault(false);
    connect(cross, &QPushButton::clicked, this, &QDialog::reject);
    head->addWidget(cross, 0, Qt::AlignTop);
    v->addLayout(head);
    v->addWidget(words(tr("label.hubChannelsText"), "devicePopupText", this));

    auto* list = new QWidget(this);
    list->setObjectName(QStringLiteral("hubChannelsList"));
    rows_ = new QVBoxLayout(list);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(6);
    v->addWidget(list);

    // A new one: its name, its kind (text, announcement, voice, streaming), Add.
    auto* adding = new QHBoxLayout;
    adding->setSpacing(8);
    newName_ = new QLineEdit(this);
    newName_->setObjectName(QStringLiteral("hubChannelNew"));
    newName_->setMaxLength(hubwire::kChannelNameMax);
    newName_->setPlaceholderText(tr("placeholder.hubChannelName"));
    newName_->setAccessibleName(newName_->placeholderText());
    newType_ = new QComboBox(this);
    newType_->setObjectName(QStringLiteral("hubChannelType"));
    newType_->addItem(tr("label.hubChannelText"), QStringLiteral("text"));
    newType_->addItem(tr("label.hubChannelAnnouncement"), QStringLiteral("announcement"));
    newType_->addItem(tr("label.hubChannelVoice"), QStringLiteral("voice"));
    newType_->addItem(tr("label.hubChannelStreaming"), QStringLiteral("streaming"));
    add_ = new QPushButton(tr("button.hubChannelAdd"), this);
    add_->setProperty("class", "secondary");
    add_->setAutoDefault(false);
    adding->addWidget(newName_, 1);
    adding->addWidget(newType_);
    adding->addWidget(add_);
    v->addLayout(adding);
    error_ = words(QString(), "hubDialogError", this);
    error_->hide();
    v->addWidget(error_);

    const auto add = [this] {
        const QString name = synapsys::text::displayName(newName_->text(), hubwire::kChannelNameMax);
        if (name.isEmpty() || channels_.size() >= hubwire::kChannelsMax) return;
        emit channelRequested(QJsonObject{ { "hub", hub_ }, { "op", "add" }, { "name", name }, { "type", newType_->currentData().toString() } });
        newName_->clear();
    };
    connect(add_, &QPushButton::clicked, this, add);
    connect(newName_, &QLineEdit::returnPressed, this, add);
}

void HubChannelsDialog::setChannels(const QVector<hubwire::Channel>& channels) {
    channels_ = channels;
    rebuild();
}

void HubChannelsDialog::setOperator(bool on) {
    if (on == operator_) return;
    operator_ = on;
    rebuild();
}

void HubChannelsDialog::showError(const QString& text) {
    error_->setText(text);
    error_->setVisible(!text.isEmpty());
}

void HubChannelsDialog::rebuild() {
    while (QLayoutItem* item = rows_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    const QColor muted = synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted"));
    for (int i = 0; i < channels_.size(); ++i) {
        const hubwire::Channel c = channels_[i];
        auto* row = new QWidget(this);
        row->setObjectName(QStringLiteral("hubChannelRow"));
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(6);
        auto* glyph = new QLabel(row);
        glyph->setFixedSize(16, 16);
        using Kind = hubwire::ChannelKind;
        const QStringView icon = c.kind == Kind::Voice ? QStringView(u"channel-types/voice")
                               : c.kind == Kind::Streaming ? QStringView(u"channel-types/streaming")
                               : c.announcement ? QStringView(u"channel-types/announcements") : QStringView(u"channel-types/text");
        glyph->setPixmap(synapsys::ui::iconPixmap(icon, 16, muted, devicePixelRatioF()));
        glyph->setToolTip(c.kind == Kind::Voice ? tr("label.hubChannelVoice") : c.kind == Kind::Streaming ? tr("label.hubChannelStreaming")
                          : c.announcement ? tr("label.hubChannelAnnouncement") : tr("label.hubChannelText"));
        auto* name = new QLineEdit(c.name, row);
        name->setObjectName(QStringLiteral("hubChannelName"));
        name->setMaxLength(hubwire::kChannelNameMax);
        name->setAccessibleName(tr("placeholder.hubChannelName"));
        connect(name, &QLineEdit::editingFinished, this, [this, name, c] {
            const QString typed = synapsys::text::displayName(name->text(), hubwire::kChannelNameMax);
            if (typed.isEmpty() || typed == c.name) return;
            emit channelRequested(QJsonObject{ { "hub", hub_ }, { "op", "rename" }, { "channel", c.id }, { "name", typed } });
        });
        const auto iconButton = [&](QStringView icon, const QString& tip) {
            auto* b = new QPushButton(row);
            b->setObjectName(QStringLiteral("hubChannelButton"));
            b->setFixedSize(32, 32);
            b->setIcon(synapsys::ui::themedIcon(icon));
            b->setIconSize(QSize(16, 16));
            b->setToolTip(tip);
            b->setAccessibleName(tip);
            b->setAutoDefault(false);
            b->setCursor(Qt::PointingHandCursor);
            return b;
        };
        auto* up = iconButton(u"chevron-left", tr("tooltip.hubChannelUp"));
        up->setIcon(QIcon(synapsys::ui::iconPixmap(u"chevron-down", 16, muted, devicePixelRatioF()).transformed(QTransform().rotate(180))));
        auto* down = iconButton(u"chevron-down", tr("tooltip.hubChannelDown"));
        auto* remove = iconButton(u"del", tr("tooltip.hubChannelRemove"));
        up->setEnabled(i > 0);
        down->setEnabled(i + 1 < channels_.size());
        remove->setEnabled(channels_.size() > 1);
        connect(up, &QPushButton::clicked, this, [this, c, i] {
            emit channelRequested(QJsonObject{ { "hub", hub_ }, { "op", "move" }, { "channel", c.id }, { "position", i - 1 } });
        });
        connect(down, &QPushButton::clicked, this, [this, c, i] {
            emit channelRequested(QJsonObject{ { "hub", hub_ }, { "op", "move" }, { "channel", c.id }, { "position", i + 1 } });
        });
        connect(remove, &QPushButton::clicked, this, [this, c] {
            // Its posts and files go on every server (17h-fix): asked first, as the console's remove is a typed act.
            // One call: a name holding "%2" stays a name.
            auto* confirm = new PlexusConfirmDialog(QStringLiteral("hubChannelRemoveDialog"), tr("label.hubChannelRemoveTitle").arg(c.name),
                                                    tr("label.hubChannelRemoveText"), tr("button.hubChannelRemoveConfirm"));
            const QString id = c.id;
            connect(confirm, &QDialog::accepted, this, [this, id] {
                emit channelRequested(QJsonObject{ { "hub", hub_ }, { "op", "remove" }, { "channel", id } });
            });
            synapsys::ui::OverlayOptions options;
            options.heading = false;
            synapsys::ui::Overlay::open(confirm, this, options);
        });
        h->addWidget(glyph, 0, Qt::AlignVCenter);
        h->addWidget(name, 1);

        // The host's operator: a streaming channel's most streams at once, 1-16 (not part of the signed channel act).
        if (operator_ && c.kind == Kind::Streaming) {
            auto* streams = new QSpinBox(row);
            streams->setObjectName(QStringLiteral("hubChannelStreams"));
            streams->setRange(1, hubwire::kStreamsMax);
            streams->setValue(std::clamp(c.maxStreams, 1, hubwire::kStreamsMax));
            streams->setToolTip(tr("tooltip.hubChannelMaxStreams"));
            streams->setAccessibleName(streams->toolTip());
            streams->setFixedHeight(32);
            connect(streams, &QSpinBox::editingFinished, this, [this, streams, c] {
                if (streams->value() == c.maxStreams) return;
                emit channelRequested(QJsonObject{ { "hub", hub_ }, { "op", "settings" }, { "channel", c.id }, { "maxStreams", streams->value() } });
            });
            h->addWidget(streams);
        }
        h->addWidget(up);
        h->addWidget(down);
        h->addWidget(remove);
        rows_->addWidget(row);
    }
    add_->setEnabled(channels_.size() < hubwire::kChannelsMax);
}

// --- Ban (17g-6a) --------------------------------------------------------------------------------------------

HubBanDialog::HubBanDialog(const QString& address, const QString& hub, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("hubBanDialog"));
    // One call: names holding "%2" stay names.
    setWindowTitle(tr("label.hubBanTitle").arg(address, hub));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);
    v->addWidget(words(windowTitle(), "devicePopupTitle", this));
    v->addWidget(words(tr("label.hubBanText").arg(hub), "devicePopupText", this));
    removePosts_ = new QCheckBox(tr("label.hubBanRemovePosts"), this);
    removePosts_->setObjectName(QStringLiteral("hubBanRemovePosts"));
    v->addWidget(removePosts_);
    QPushButton* confirm = nullptr;
    v->addLayout(buttons(this, tr("button.hubBanConfirm"), &confirm, true, false));
    connect(confirm, &QPushButton::clicked, this, &QDialog::accept);
}

bool HubBanDialog::removePosts() const {
    return removePosts_->isChecked();
}

// --- Block on this server (17g-6a E2E) -----------------------------------------------------------------------

HubBlockDialog::HubBlockDialog(const QString& address, const QString& server, const QString& hub, bool hostedHere, QWidget* parent)
    : QDialog(parent) {
    setObjectName(QStringLiteral("hubBlockDialog"));
    // One call each: names holding "%2" stay names.
    setWindowTitle(tr("label.hubBlockTitle").arg(address, server));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);
    v->addWidget(words(windowTitle(), "devicePopupTitle", this));
    v->addWidget(words(tr("label.hubBlockText").arg(server), "devicePopupText", this));
    if (hostedHere) v->addWidget(words(tr("label.hubBlockHosted").arg(server, hub), "devicePopupText", this));
    v->addWidget(words(tr("label.hubBlockUndo"), "devicePopupText", this));
    QPushButton* confirm = nullptr;
    v->addLayout(buttons(this, tr("button.hubBlockConfirm"), &confirm, true, false));
    connect(confirm, &QPushButton::clicked, this, &QDialog::accept);
}

// --- Hub roles (17g-6a) --------------------------------------------------------------------------------------

namespace {
    QString rolesError(const QString& word) {
        if (word == QLatin1String("NOT_ALLOWED")) return QCoreApplication::translate("HubSection", "error.hubRolesNotAllowed");
        if (word == QLatin1String("NOT_MEMBER") || word == QLatin1String("NOT_FOUND"))
            return QCoreApplication::translate("HubSection", "error.hubRolesNotMember");
        if (word == QLatin1String("RATE_LIMITED")) return QCoreApplication::translate("HubSection", "error.hubSlowDown");
        // One call: a word holding "%2" stays a word.
        return QCoreApplication::translate("HubSection", "error.hubSettingsOther").arg(word.isEmpty() ? QStringLiteral("SERVER_ERROR") : word);
    }
}

HubRolesDialog::HubRolesDialog(const QString& hubId, const QString& hubName, QWidget* parent) : QDialog(parent), hub_(hubId), hubName_(hubName) {
    setObjectName(QStringLiteral("hubRolesDialog"));
    // One call: a name holding "%2" stays a name.
    setWindowTitle(tr("label.hubRolesTitle").arg(hubName));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);

    auto* head = new QHBoxLayout;
    head->setSpacing(12);
    head->addWidget(words(windowTitle(), "devicePopupTitle", this), 1);
    auto* cross = new QPushButton(this);
    cross->setObjectName(QStringLiteral("devicePopupClose"));
    cross->setFixedSize(32, 32);
    cross->setIcon(synapsys::ui::themedIcon(u"close"));
    cross->setIconSize(QSize(16, 16));
    cross->setToolTip(tr("button.close"));
    cross->setAccessibleName(cross->toolTip());
    cross->setAutoDefault(false);
    connect(cross, &QPushButton::clicked, this, &QDialog::reject);
    head->addWidget(cross, 0, Qt::AlignTop);
    v->addLayout(head);
    v->addWidget(words(tr("label.hubRolesText"), "devicePopupText", this));

    // Owner, admins, moderators and bans, rebuilt from each answer.
    auto* list = new QWidget(this);
    list->setObjectName(QStringLiteral("hubRolesList"));
    rows_ = new QVBoxLayout(list);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(6);
    v->addWidget(list);

    // A role for a member picked by name: the search, who it found, which role, Add.
    v->addWidget(words(tr("label.hubRolesMember").toUpper(), "devicePopupSmallLabel", this));
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("devicePopupField"));
    search_->setPlaceholderText(tr("placeholder.hubRolesSearch"));
    search_->setAccessibleName(search_->placeholderText());
    search_->setMaxLength(64);
    search_->setClearButtonEnabled(true);
    // As tall as the buttons beside it, as the other settings fields.
    search_->setFixedHeight(32);
    v->addWidget(search_);
    auto* adding = new QHBoxLayout;
    adding->setSpacing(8);
    pick_ = new QComboBox(this);
    pick_->setObjectName(QStringLiteral("hubRolesPick"));
    pick_->setAccessibleName(tr("label.hubRolesAdd"));
    pick_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    pick_->setMinimumContentsLength(10);
    role_ = new QComboBox(this);
    role_->setObjectName(QStringLiteral("hubRolesRole"));
    role_->addItem(tr("label.hubRankModerator"), QStringLiteral("moderator"));
    role_->addItem(tr("label.hubRankAdmin"), QStringLiteral("admin"));
    role_->setAccessibleName(tr("label.hubRolesRole"));
    add_ = new QPushButton(tr("button.hubRolesGive"), this);
    add_->setProperty("class", "secondary");
    add_->setAutoDefault(false);
    add_->setCursor(Qt::PointingHandCursor);
    adding->addWidget(pick_, 1);
    adding->addWidget(role_);
    adding->addWidget(add_);
    v->addLayout(adding);

    // The picked member out of the hub, or banned from it (17h-fix): the console's kick and ban, each asked first.
    auto* acting = new QHBoxLayout;
    acting->setSpacing(8);
    acting->addStretch(1);
    kick_ = new QPushButton(tr("button.hubRolesKick"), this);
    ban_ = new QPushButton(tr("button.hubRolesBan"), this);
    for (QPushButton* b : { kick_, ban_ }) {
        b->setProperty("class", "secondary");
        b->setAutoDefault(false);
        b->setCursor(Qt::PointingHandCursor);
        acting->addWidget(b);
    }
    v->addLayout(acting);
    connect(kick_, &QPushButton::clicked, this, &HubRolesDialog::confirmKick);
    connect(ban_, &QPushButton::clicked, this, &HubRolesDialog::confirmBan);
    error_ = words(QString(), "hubDialogError", this);
    error_->hide();
    v->addWidget(error_);

    searchPause_ = new QTimer(this);
    searchPause_->setSingleShot(true);
    searchPause_->setInterval(250);
    connect(search_, &QLineEdit::textEdited, searchPause_, qOverload<>(&QTimer::start));
    connect(searchPause_, &QTimer::timeout, this, &HubRolesDialog::refreshPicks);
    connect(add_, &QPushButton::clicked, this, [this] {
        const QString key = pick_->currentData().toString();
        const int slash = key.indexOf(QLatin1Char('/'));
        if (slash <= 0) return;
        send(key.left(slash), key.mid(slash + 1), QStringLiteral("role"), role_->currentData().toString());
    });
    rebuild();
    refreshPicks();
}

void HubRolesDialog::onConnectionEnded() {
    rolesAsked_.clear();
    membersAsked_ = -1;
    stale_ = true;
}

void HubRolesDialog::askRoles(int bansOffset) {
    QJsonObject body{ { "hostFp", QString() }, { "hub", hub_ } };
    if (bansOffset > 0) body["bansOffset"] = bansOffset;
    rolesAsked_.append(bansOffset);
    emit request(MAGIC_HUB_ROLES, body);
}

void HubRolesDialog::loadMoreBans() {
    // One page at a time, and only while more are there and the pop-up's cap is not reached.
    if (rolesAsked_.contains(bansNext_) || bansNext_ <= 0 || bansNext_ >= roles_.bansTotal || roles_.bans.size() >= hubwire::kBansShown) return;
    askRoles(bansNext_);
}

void HubRolesDialog::start() {
    stale_ = false;
    askRoles(0);
    membersAsked_ = 0;
    members_.clear();
    memberKeys_.clear();
    emit request(MAGIC_HUB_MEMBERS, QJsonObject{ { "hostFp", QString() }, { "hub", hub_ }, { "offset", 0 }, { "limit", hubwire::kMembersPage } });
}

void HubRolesDialog::send(const QString& fp, const QString& userId, const QString& op, const QString& role, bool removePosts) {
    QJsonObject body{ { "hub", hub_ }, { "fp", fp }, { "userId", userId }, { "op", op } };
    if (!role.isEmpty()) body["role"] = role;
    if (removePosts) body["removePosts"] = true;
    error_->hide();
    emit request(MAGIC_HUB_ADMIN_ROLE, body);
}

void HubRolesDialog::confirmKick() {
    const QString key = pick_->currentData().toString();
    const int slash = key.indexOf(QLatin1Char('/'));
    if (slash <= 0) return;
    const QString fp = key.left(slash), userId = key.mid(slash + 1);

    // One call: names holding "%2" stay names.
    auto* dialog = new PlexusConfirmDialog(QStringLiteral("hubKickDialog"), tr("label.hubKickTitle").arg(nameOf(fp, userId).second, hubName_),
                                           tr("label.hubKickText"), tr("button.hubKickConfirm"));
    connect(dialog, &QDialog::accepted, this, [this, fp, userId] { send(fp, userId, QStringLiteral("kick")); });
    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, this, options);
}

void HubRolesDialog::confirmBan() {
    const QString key = pick_->currentData().toString();
    const int slash = key.indexOf(QLatin1Char('/'));
    if (slash <= 0) return;
    const QString fp = key.left(slash), userId = key.mid(slash + 1);

    auto* dialog = new HubBanDialog(nameOf(fp, userId).second, hubName_);
    connect(dialog, &QDialog::accepted, this, [this, dialog, fp, userId] {
        send(fp, userId, QStringLiteral("ban"), QString(), dialog->removePosts());
    });
    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, this, options);
}

void HubRolesDialog::setSearch(const QString& text) {
    search_->setText(text);
    refreshPicks();
}

void HubRolesDialog::onFrame(quint32 magic, const QJsonObject& obj) {
    const bool success = obj.value(QLatin1String("status")).toString() == QLatin1String("success");
    const bool ours = obj.value(QLatin1String("hub")).toString() == hub_;
    switch (magic) {
        case MAGIC_HUB_ROLES_RESPONSE: {
            // Answers come in the order asked: each is the page its request named.
            if (!ours || !obj.value(QLatin1String("hostFp")).toString().isEmpty() || rolesAsked_.isEmpty()) return;
            const int bansOffset = rolesAsked_.takeFirst();
            if (!success) {
                error_->setText(rolesError(hubwire::errorWord(obj.value(QLatin1String("error")))));
                error_->show();
                if (bansOffset > 0) rebuild();   // its Show more again
                return;
            }
            hubwire::Roles page = hubwire::parseRoles(obj);
            for (const hubwire::Card& c : std::as_const(page.cards)) cards_.insert(c.key(), c);
            const int got = int(obj.value(QLatin1String("bans")).toArray().size());
            if (bansOffset == 0) {
                roles_ = page;
                bansNext_ = got;
            } else {
                // A later page (protocol 69): its bans under those shown, each once, up to the pop-up's cap; the roles
                // and the count as this answer says them.
                QSet<QString> shown;
                for (const hubwire::Ban& b : std::as_const(roles_.bans)) shown.insert(hubwire::memberKey(b.fp, b.userId));
                for (const hubwire::Ban& b : std::as_const(page.bans)) {
                    if (roles_.bans.size() >= hubwire::kBansShown) break;
                    if (shown.contains(hubwire::memberKey(b.fp, b.userId))) continue;
                    shown.insert(hubwire::memberKey(b.fp, b.userId));
                    roles_.bans.append(b);
                }
                roles_.roles = page.roles;
                roles_.bansTotal = std::max(page.bansTotal, int(roles_.bans.size()));
                bansNext_ = got > 0 ? bansOffset + got : roles_.bansTotal;
            }
            rebuild();
            refreshPicks();
            return;
        }
        case MAGIC_HUB_MEMBERS_RESPONSE: {
            if (!ours || !obj.value(QLatin1String("hostFp")).toString().isEmpty() || membersAsked_ < 0) return;
            const int offset = membersAsked_;
            // Only the page asked for (the answer echoes its offset): the members panel may ask pages of the same hub.
            if (obj.contains(QLatin1String("offset")) && obj.value(QLatin1String("offset")).toInt(-1) != offset) return;
            membersAsked_ = -1;
            if (!success) return;
            const hubwire::Members page = hubwire::parseMembers(obj);
            if (offset == 0) {
                aliases_.clear();
                ownAlias_.clear();
                for (const hubwire::ServerEntry& s : page.servers) {
                    if (s.fp.isEmpty()) ownAlias_ = s.alias;
                    else aliases_.insert(s.fp, s.alias);
                }
            }
            membersTotal_ = page.total;
            for (const hubwire::Card& c : page.members) {
                if (members_.size() >= hubwire::kMembersMax || memberKeys_.contains(c.key())) continue;
                memberKeys_.insert(c.key());
                members_.append(c);
                if (!cards_.contains(c.key())) cards_.insert(c.key(), c);
            }
            // Page on until the total (a page may come short), as the members panel does.
            const int got = int(obj.value(QLatin1String("members")).toArray().size());
            const int next = offset + got;
            if (got > 0 && next < std::min(membersTotal_, hubwire::kMembersMax)) {
                membersAsked_ = next;
                emit request(MAGIC_HUB_MEMBERS, QJsonObject{ { "hostFp", QString() }, { "hub", hub_ }, { "offset", next },
                                                             { "limit", hubwire::kMembersPage } });
            }
            // The rows only when the servers' aliases came (the first page); later pages feed the search alone.
            if (offset == 0) rebuild();
            refreshPicks();
            return;
        }
        case MAGIC_HUB_ADMIN_ROLE_RESPONSE: {
            if (!ours) return;
            if (!success) {
                error_->setText(rolesError(hubwire::errorWord(obj.value(QLatin1String("error")))));
                error_->show();
            }
            // Out of the hub (17h-fix): no longer one to pick.
            const QString op = obj.value(QLatin1String("op")).toString();
            if (success && (op == QLatin1String("kick") || op == QLatin1String("ban"))) {
                const QString gone = hubwire::memberKey(obj.value(QLatin1String("fp")).toString().toLower(), obj.value(QLatin1String("userId")).toString());
                memberKeys_.remove(gone);
                members_.erase(std::remove_if(members_.begin(), members_.end(), [&](const hubwire::Card& c) { return c.key() == gone; }),
                               members_.end());
                refreshPicks();
            }
            askRoles(0);
            return;
        }
        case MAGIC_HUB_ADMIN_CHANGED:
            // Asked again from the first page, unless that is on its way already.
            if (rolesAsked_.contains(0)) return;
            askRoles(0);
            return;
        default:
            return;
    }
}

QPair<QString, QString> HubRolesDialog::nameOf(const QString& fp, const QString& userId) const {
    const auto found = cards_.constFind(hubwire::memberKey(fp, userId));
    const hubwire::Card* card = found == cards_.constEnd() ? nullptr : &*found;
    // The server's alias as the members list says it; every member's server is listed, so one not matched by its
    // fingerprint is this one, written as "this server".
    QString alias = aliases_.value(fp);
    if (alias.isEmpty()) alias = !ownAlias_.isEmpty() ? ownAlias_ : fp.left(8);
    const QString username = card ? card->username : QLatin1Char('#') + userId;
    const QString name = card && !card->displayName.isEmpty() ? card->displayName : username;
    return { name, username + QLatin1Char('@') + alias };
}

void HubRolesDialog::rebuild() {
    while (QLayoutItem* item = rows_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    using hubwire::Rank;
    QWidget* host = rows_->parentWidget();
    const QLocale locale;
    const auto heading = [&](const QString& text) {
        auto* l = words(text.toUpper(), "devicePopupSmallLabel", host);
        l->setContentsMargins(0, rows_->count() ? 6 : 0, 0, 0);
        rows_->addWidget(l);
    };
    const auto row = [&](const QString& fp, const QString& userId) {
        auto* r = new QWidget(host);
        r->setObjectName(QStringLiteral("hubRolesRow"));
        auto* h = new QHBoxLayout(r);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(8);
        const auto [name, address] = nameOf(fp, userId);
        auto* lines = new QVBoxLayout;
        lines->setSpacing(0);
        auto* nameLabel = words(name, "devicePopupFieldName", r);
        nameLabel->setWordWrap(false);
        nameLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        auto* sub = words(address, "devicePopupFine", r);
        sub->setWordWrap(false);
        sub->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        lines->addWidget(nameLabel);
        lines->addWidget(sub);
        h->addLayout(lines, 1);
        rows_->addWidget(r);
        return h;
    };
    const auto button = [&](QHBoxLayout* h, const QString& text) {
        auto* b = new QPushButton(text, h->parentWidget());
        b->setProperty("class", "secondary");
        b->setAutoDefault(false);
        b->setCursor(Qt::PointingHandCursor);
        h->addWidget(b, 0, Qt::AlignVCenter);
        return b;
    };

    // In order: owner, admins, moderators.
    QVector<QPair<QString, Rank>> holders;
    for (auto it = roles_.roles.constBegin(); it != roles_.roles.constEnd(); ++it) holders.append({ it.key(), it.value() });
    std::sort(holders.begin(), holders.end(), [](const auto& a, const auto& b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
    const auto count = [&](Rank r) { return int(std::count_if(holders.begin(), holders.end(), [&](const auto& x) { return x.second == r; })); };

    heading(tr("label.hubRolesOwner"));
    if (count(Rank::Owner) == 0) rows_->addWidget(words(tr("label.hubRolesNoOwner"), "devicePopupFine", host));
    for (const Rank group : { Rank::Owner, Rank::Admin, Rank::Moderator }) {
        if (group == Rank::Admin) heading(tr("label.hubRolesAdmins").arg(locale.toString(count(Rank::Admin))));
        if (group == Rank::Moderator) heading(tr("label.hubRolesModerators").arg(locale.toString(count(Rank::Moderator))));
        for (const auto& [key, rank] : std::as_const(holders)) {
            if (rank != group) continue;
            const int slash = key.indexOf(QLatin1Char('/'));
            const QString fp = key.left(slash), userId = key.mid(slash + 1);
            QHBoxLayout* h = row(fp, userId);
            if (rank == Rank::Owner) continue;
            // Its role menu: the other rank; then Remove role.
            auto* change = button(h, tr("button.hubRolesRole"));
            connect(change, &QPushButton::clicked, this, [this, change, fp, userId, rank] {
                auto* menu = new synapsys::ui::Menu(change);
                menu->setAttribute(Qt::WA_DeleteOnClose);
                QAction* admin = menu->addAction(synapsys::ui::menuIcon(u"shield-check"), tr("action.hubMakeAdmin"));
                QAction* moderator = menu->addAction(synapsys::ui::menuIcon(u"shield"), tr("action.hubMakeModerator"));
                admin->setEnabled(rank != Rank::Admin);
                moderator->setEnabled(rank != Rank::Moderator);
                connect(admin, &QAction::triggered, this, [this, fp, userId] { send(fp, userId, QStringLiteral("role"), QStringLiteral("admin")); });
                connect(moderator, &QAction::triggered, this, [this, fp, userId] {
                    send(fp, userId, QStringLiteral("role"), QStringLiteral("moderator"));
                });
                menu->popup(change->mapToGlobal(QPoint(0, change->height())));
            });
            auto* remove = button(h, tr("button.hubRolesRemove"));
            connect(remove, &QPushButton::clicked, this, [this, fp, userId] { send(fp, userId, QStringLiteral("role"), QStringLiteral("member")); });
        }
    }

    // Banned · n, each with Unban.
    heading(tr("label.hubRolesBanned").arg(locale.toString(std::max(roles_.bansTotal, int(roles_.bans.size())))));
    if (roles_.bans.isEmpty()) rows_->addWidget(words(tr("label.hubRolesNoBans"), "devicePopupFine", host));
    for (const hubwire::Ban& b : std::as_const(roles_.bans)) {
        QHBoxLayout* h = row(b.fp, b.userId);
        auto* unban = button(h, tr("button.hubUnban"));
        const QString fp = b.fp, userId = b.userId;
        connect(unban, &QPushButton::clicked, this, [this, fp, userId] { send(fp, userId, QStringLiteral("unban")); });
    }

    // More bans than one page (protocol 69): the next page under these, up to the pop-up's cap.
    if (bansNext_ > 0 && bansNext_ < roles_.bansTotal && roles_.bans.size() < hubwire::kBansShown) {
        auto* more = new QPushButton(tr("button.hubRolesMoreBans"), host);
        more->setObjectName(QStringLiteral("hubRolesMoreBans"));
        more->setProperty("class", "secondary");
        more->setAutoDefault(false);
        more->setCursor(Qt::PointingHandCursor);
        more->setEnabled(!rolesAsked_.contains(bansNext_));
        connect(more, &QPushButton::clicked, this, [this, more] {
            more->setEnabled(false);
            loadMoreBans();
        });
        rows_->addWidget(more, 0, Qt::AlignLeft);
    }
}

void HubRolesDialog::refreshPicks() {
    // Who the typed words find among the members fetched: not the owner, at most 50.
    const QString typed = search_->text().trimmed();
    pick_->clear();
    for (const hubwire::Card& c : std::as_const(members_)) {
        if (pick_->count() >= hubwire::kRoleHoldersMax) break;
        if (roles_.roles.value(c.key(), hubwire::Rank::Member) == hubwire::Rank::Owner) continue;
        const auto [name, address] = nameOf(c.fp, c.userId);
        if (!typed.isEmpty() && !name.contains(typed, Qt::CaseInsensitive) && !address.contains(typed, Qt::CaseInsensitive)) continue;
        pick_->addItem(QStringLiteral("%1 · %2").arg(name, address), c.key());
    }
    pick_->setEnabled(pick_->count() > 0);
    add_->setEnabled(pick_->count() > 0);
    kick_->setEnabled(pick_->count() > 0);
    ban_->setEnabled(pick_->count() > 0);
}

QStringList HubRolesDialog::texts() const {
    QStringList out;
    for (QLabel* l : findChildren<QLabel*>())
        if (!l->text().isEmpty()) out << l->text();
    return out;
}

