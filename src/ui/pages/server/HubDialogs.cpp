/**
 * @file HubDialogs.cpp
 * @brief Implementation of HubDialogs.h.
 * @author SashexSRB
 */

#include "HubDialogs.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/utils/TextSanitize.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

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

    // A new one: its name, text or announcement, Add.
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
        glyph->setPixmap(synapsys::ui::iconPixmap(c.announcement ? u"channel-types/announcements" : u"channel-types/text", 16, muted,
                                                  devicePixelRatioF()));
        glyph->setToolTip(c.announcement ? tr("label.hubChannelAnnouncement") : tr("label.hubChannelText"));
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
            emit channelRequested(QJsonObject{ { "hub", hub_ }, { "op", "remove" }, { "channel", c.id } });
        });
        h->addWidget(glyph, 0, Qt::AlignVCenter);
        h->addWidget(name, 1);
        h->addWidget(up);
        h->addWidget(down);
        h->addWidget(remove);
        rows_->addWidget(row);
    }
    add_->setEnabled(channels_.size() < hubwire::kChannelsMax);
}
