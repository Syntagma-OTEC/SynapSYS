#include "DevicesCard.h"

#include "src/controllers/DevicesController.h"
#include "src/controllers/LinkController.h"
#include "src/controllers/SyncLogController.h"
#include "src/network/DeviceIdentity.h"
#include "src/network/SocketManager.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/DeviceLabels.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/dialogs/LinkDeviceDialog.h"
#include "src/ui/components/dialogs/RemoveDeviceDialog.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/utils/DateTimeFormat.h"

#include <cmath>

#include <QCoreApplication>
#include <QDateTime>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

using synapsys::controller::DevicesController;
using synapsys::controller::LinkController;
using synapsys::controller::SyncLogController;

namespace {
    /** @brief Room inside the card, left and right, as the other cards have. */
    constexpr int kSide = 16;

    /** @brief The device's picture: its tile and the glyph in it. */
    constexpr int kTile = 34;
    constexpr int kGlyph = 18;

    /** @brief How tall a row is at least. */
    constexpr int kRowHeight = 56;

    /** @brief The card's words; not tr(), which inside the class would name its namespace as the context. */
    QString cardText(const char* key) { return QCoreApplication::translate("DevicesCard", key); }

    /** @return "214 MB", "1 GB", "1.5 GB": whole numbers below a gigabyte, one decimal above it when there is one. */
    QString historySize(qint64 bytes) {
        constexpr qint64 kGiB = 1024ll * 1024 * 1024;
        const QLocale locale;
        if (bytes < kGiB) return locale.formattedDataSize(bytes, 0, QLocale::DataSizeTraditionalFormat);

        const double gib = std::round(static_cast<double>(bytes) / kGiB * 10.0) / 10.0;
        const bool whole = std::fmod(gib, 1.0) == 0.0;
        return locale.formattedDataSize(static_cast<qint64>(gib * kGiB), whole ? 0 : 1, QLocale::DataSizeTraditionalFormat);
    }

    /** @return "Linux · last active today, 09:14" and the like. */
    QString subLine(const DevicesController::Device& device) {
        const QString platform = synapsys::ui::platformLabel(device.platform);
        if (device.thisDevice) return cardText("label.deviceSubNow").arg(platform);
        if (device.lastActiveMs <= 0) return cardText("label.deviceSubUnknown").arg(platform);

        const auto& format = DateTimeFormat::instance();
        const QDateTime when = QDateTime::fromMSecsSinceEpoch(device.lastActiveMs).toLocalTime();
        const qint64 days = when.date().daysTo(QDate::currentDate());
        if (days <= 0) return cardText("label.deviceSubToday").arg(platform, format.formatTime(when.time()));
        if (days == 1) return cardText("label.deviceSubYesterday").arg(platform, format.formatTime(when.time()));
        if (days < 7) return cardText("label.deviceSubDays").arg(platform, QString::number(days));
        return cardText("label.deviceSubDate").arg(platform, format.formatDate(when.date()));
    }
}

namespace synapsys::ui {

DevicesCard::DevicesCard(QWidget* parent)
    : SettingsCard(parent) {
    setObjectName("settingsCard");

    // The rows, one block under the heading's line, each under a line of its own.
    list_ = new QWidget(this);
    list_->setObjectName("devicesList");
    rows_ = new QVBoxLayout(list_);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(0);
    addBlock(list_);

    // How linking works, and the button that does it.
    auto* footer = new QHBoxLayout;
    footer->setSpacing(10);
    hint_ = new QLabel(this);
    hint_->setObjectName("devicesHint");
    hint_->setWordWrap(true);
    linkButton_ = settingsButton("primary", this);
    linkButton_->setObjectName("devicesLink");
    linkButton_->setIcon(tintedIcon(u"plus", QStringLiteral("selected-text")));
    linkButton_->setIconSize(QSize(14, 14));
    footer->addWidget(hint_, 1);
    footer->addWidget(linkButton_, 0, Qt::AlignVCenter);
    QWidget* block = addBlock(footer);
    block->layout()->setContentsMargins(kSide, 10, kSide, 4);
    connect(linkButton_, &QPushButton::clicked, this, &DevicesCard::openLink);

    // The sealed history: 8 px under the footer, a line of its own, then its switch (17d-2).
    historyBlock_ = new QWidget(this);
    auto* historyOuter = new QVBoxLayout(historyBlock_);
    historyOuter->setContentsMargins(0, 8, 0, 0);
    historyOuter->setSpacing(0);
    auto* historyRow = new QWidget(historyBlock_);
    historyRow->setObjectName("devicesHistoryRow");
    historyRow->setAttribute(Qt::WA_StyledBackground, true);
    auto* history = new QHBoxLayout(historyRow);
    history->setContentsMargins(kSide, 10, kSide, 12);
    history->setSpacing(12);
    auto* historyWords = new QVBoxLayout;
    historyWords->setSpacing(2);
    historyTitle_ = new QLabel(historyRow);
    historyTitle_->setObjectName("devicesHistoryTitle");
    historyTitle_->setWordWrap(true);
    historyText_ = new QLabel(historyRow);
    historyText_->setObjectName("devicesHistoryText");
    historyText_->setWordWrap(true);
    gapLine_ = new QLabel(historyRow);
    gapLine_->setObjectName("devicesGapLine");
    gapLine_->setWordWrap(true);
    gapLine_->hide();
    historyWords->addWidget(historyTitle_);
    historyWords->addWidget(historyText_);
    historyWords->addWidget(gapLine_);
    history->addLayout(historyWords, 1);
    historySwitch_ = new ToggleSwitch(historyRow);
    historySwitch_->setObjectName("devicesHistorySwitch");
    historySwitch_->setFixedSize(36, 20);
    historySwitch_->setKnobInset(2);
    historySwitch_->setChecked(true);
    history->addWidget(historySwitch_, 0, Qt::AlignVCenter);
    historyOuter->addWidget(historyRow);
    addBlock(historyBlock_, false);
    historyBlock_->hide();

    // On at once; off only once the pop-up says so, and the switch shows the server's answer in the end.
    connect(historySwitch_, &QAbstractButton::clicked, this, [this](bool on) {
        if (!sync_) return;
        if (on) sync_->setHistoryEnabled(true);
        else askHistoryOff();
        refreshHistory();
    });

    retranslate();
}

void DevicesCard::attach(DevicesController* devices, LinkController* link, network::SocketManager* socketManager,
                         const QString& ownName) {
    devices_ = devices;
    link_ = link;
    socketManager_ = socketManager;
    ownName_ = ownName;
    if (!devices_) return;

    connect(devices_, &DevicesController::devicesChanged, this, &DevicesCard::scheduleRebuild);
    connect(devices_, &DevicesController::stateChanged, this, &DevicesCard::scheduleRebuild);

    // A rename that could not be kept: said once, the row as it was.
    connect(devices_, &DevicesController::failed, this, [this](const QString& action, const QString&) {
        if (action != QLatin1String("rename")) return;
        showNotice(this, QMessageBox::Warning, cardText("label.renameFailedTitle"), cardText("label.renameFailedBody"));
    });

    rebuild();
    devices_->refresh();
}

void DevicesCard::attachSync(SyncLogController* sync) {
    sync_ = sync;
    if (!sync_) return;
    connect(sync_, &SyncLogController::stateChanged, this, &DevicesCard::refreshHistory);
    connect(sync_, &SyncLogController::gapsChanged, this, &DevicesCard::refreshHistory);
    refreshHistory();
}

void DevicesCard::refreshHistory() {
    historyBlock_->setVisible(sync_ != nullptr);
    if (!sync_) return;

    historyTitle_->setText(cardText("label.historyTitle"));
    historySwitch_->setAccessibleName(cardText("label.historyTitle"));

    // What it does, then how much of the cap it takes, once the server has said.
    QString text = cardText("label.historyText");
    if (sync_->known() && sync_->capBytes() > 0)
        text += QLatin1Char(' ') + cardText("label.historyUsed").arg(historySize(sync_->usedBytes()), historySize(sync_->capBytes()));
    historyText_->setText(text);

    gapLine_->setText(cardText("label.historyGap"));
    gapLine_->setVisible(sync_->gapsVisible());

    const QSignalBlocker hold(historySwitch_);
    historySwitch_->setChecked(sync_->historyEnabled());
    historySwitch_->setEnabled(!sync_->switching());
}

void DevicesCard::askHistoryOff() {
    // A pop-up of its own words: Delete, or Cancel and the switch stays on.
    auto* box = new QMessageBox(QMessageBox::Question, cardText("label.historyOffTitle"), cardText("label.historyOffBody"),
                                QMessageBox::NoButton);
    QPushButton* remove = box->addButton(cardText("button.deleteHistory"), QMessageBox::DestructiveRole);
    QPushButton* cancel = box->addButton(cardText("button.cancel"), QMessageBox::RejectRole);
    remove->setProperty("class", QStringLiteral("destructive"));
    box->setDefaultButton(cancel);
    box->setEscapeButton(cancel);
    connect(box, &QDialog::finished, this, [this, box, remove](int) {
        if (box->clickedButton() == remove && sync_) sync_->setHistoryEnabled(false);
        refreshHistory();
    });
    Overlay::open(box, this);
}

void DevicesCard::retranslate() {
    const int most = devices_ ? devices_->maxDevices() : 5;
    setTitle(cardText("label.devicesTitle"), cardText("label.devicesHint").arg(most));
    linkButton_->setText(cardText("button.linkDevice"));
    rebuild();
    refreshHistory();
}

void DevicesCard::scheduleRebuild() {
    // Never from inside a row's own click: the row would go while its button is still being pressed.
    if (rebuildQueued_) return;
    rebuildQueued_ = true;
    QMetaObject::invokeMethod(this, [this] {
        rebuildQueued_ = false;
        rebuild();
    }, Qt::QueuedConnection);
}

void DevicesCard::rebuild() {
    if (editor_) editText_ = editor_->text();

    // The old rows go at once from the layout, and are deleted once nothing of theirs runs.
    while (QLayoutItem* item = rows_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    editor_.clear();

    const QList<DevicesController::Device> devices = devices_ ? devices_->devices() : QList<DevicesController::Device>();
    const bool removing = devices_ && devices_->state() == DevicesController::State::Removing;

    bool first = true;
    bool editingFound = false;
    for (const DevicesController::Device& device : devices) {
        const QString label = deviceLabel(device.name, device.platform);

        auto* row = new QWidget(list_);
        row->setObjectName("deviceRow");
        row->setAttribute(Qt::WA_StyledBackground, true);
        row->setProperty("leading", first);
        row->setMinimumHeight(kRowHeight);
        first = false;

        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(kSide, 8, kSide, 8);
        line->setSpacing(12);

        // The device's picture.
        auto* tile = new QLabel(row);
        tile->setObjectName("deviceTile");
        tile->setFixedSize(kTile, kTile);
        tile->setAlignment(Qt::AlignCenter);
        tile->setPixmap(iconPixmap(u"device", kGlyph, theme::ThemeColors::instance().color(QStringLiteral("text-primary")),
                                   devicePixelRatioF()));
        line->addWidget(tile, 0, Qt::AlignVCenter);

        // Its name with the pill, or the field that renames it; under them, what it runs on and when it was seen.
        auto* words = new QVBoxLayout;
        words->setSpacing(1);
        auto* top = new QHBoxLayout;
        top->setSpacing(8);
        const bool editing = device.deviceId == editing_;
        if (editing) {
            editingFound = true;
            auto* field = new QLineEdit(row);
            field->setObjectName("deviceNameEdit");
            field->setMaxLength(network::DeviceIdentity::kMaxNameLength);
            field->setText(editText_);
            field->setAccessibleName(cardText("label.renameField"));
            top->addWidget(field, 1);
            field->installEventFilter(this);
            editor_ = field;
            connect(field, &QLineEdit::returnPressed, this, [this] { finishRename(true); });
        } else {
            auto* name = plainLabel(new QLabel(label, row));
            name->setObjectName("deviceName");
            name->setWordWrap(true);
            // Beside the pill only as wide as its words; alone, as wide as the row lets it be.
            top->addWidget(name, device.thisDevice ? 0 : 1);
        }
        if (device.thisDevice && !editing) {
            auto* pill = new QLabel(cardText("label.thisDevice"), row);
            pill->setObjectName("deviceThisPill");
            pill->setFixedHeight(18);
            top->addWidget(pill, 0, Qt::AlignVCenter);
        }
        if (!editing && device.thisDevice) top->addStretch(1);
        words->addLayout(top);
        auto* sub = new QLabel(subLine(device), row);
        sub->setObjectName("deviceSub");
        sub->setWordWrap(true);
        words->addWidget(sub);
        line->addLayout(words, 1);

        // Rename, or Save and Cancel while renaming; Remove on every device but this one.
        if (editing) {
            auto* save = settingsButton("primary", row);
            save->setText(cardText("button.save"));
            auto* cancel = settingsButton("secondary", row);
            cancel->setText(cardText("button.cancel"));
            line->addWidget(save, 0, Qt::AlignVCenter);
            line->addWidget(cancel, 0, Qt::AlignVCenter);
            connect(save, &QPushButton::clicked, this, [this] { finishRename(true); });
            connect(cancel, &QPushButton::clicked, this, [this] { finishRename(false); });
        } else {
            auto* rename = settingsButton("secondary", row);
            rename->setText(cardText("button.rename"));
            rename->setAccessibleName(cardText("label.renameDevice").arg(label));
            line->addWidget(rename, 0, Qt::AlignVCenter);
            const QString id = device.deviceId;
            connect(rename, &QPushButton::clicked, this, [this, id] { startRename(id); });

            if (!device.thisDevice) {
                auto* remove = settingsButton("destructive", row);
                remove->setText(cardText("button.remove"));
                remove->setAccessibleName(cardText("label.removeDevice").arg(label));
                remove->setEnabled(!removing);
                line->addWidget(remove, 0, Qt::AlignVCenter);
                connect(remove, &QPushButton::clicked, this, [this, id, label] { openRemove(id, label); });
            }
        }

        rows_->addWidget(row);
    }

    // A device renamed elsewhere, or removed, meanwhile: the field goes with it.
    if (!editingFound) {
        editing_.clear();
        editText_.clear();
    }
    // The whole name selected when the field opens; the cursor where it was after a rebuild meanwhile.
    if (editor_) {
        editor_->setFocus();
        if (selectName_) editor_->selectAll();
        else editor_->setCursorPosition(editor_->text().size());
        selectName_ = false;
    }

    // At the most devices, the line says so and Link a device waits.
    const int most = devices_ ? devices_->maxDevices() : 5;
    const bool full = devices_ && !devices.isEmpty() && !devices_->canLinkMore();
    hint_->setText(full ? cardText("label.devicesFull").arg(QString::number(devices.size()), QString::number(most))
                        : cardText("label.devicesFooter"));
    linkButton_->setEnabled(devices_ && link_ && !devices.isEmpty() && !full);
    setTitle(cardText("label.devicesTitle"), cardText("label.devicesHint").arg(most));
    list_->setVisible(!devices.isEmpty());
}

bool DevicesCard::eventFilter(QObject* watched, QEvent* event) {
    // Esc in the name field puts the name back, and goes no further: it would close the settings.
    if (watched == editor_ && event->type() == QEvent::KeyPress
        && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        finishRename(false);
        return true;
    }
    return SettingsCard::eventFilter(watched, event);
}

void DevicesCard::startRename(const QString& deviceId) {
    if (!devices_) return;
    for (const DevicesController::Device& device : devices_->devices()) {
        if (device.deviceId != deviceId) continue;
        editing_ = deviceId;
        editText_ = device.name.isEmpty() ? deviceLabel(device.name, device.platform) : device.name;
        selectName_ = true;
        scheduleRebuild();
        return;
    }
}

void DevicesCard::finishRename(bool keep) {
    const QString id = editing_;
    const QString name = editor_ ? editor_->text() : editText_;
    editing_.clear();
    editText_.clear();

    // An empty name is a name too: the device is then shown by what it runs on.
    if (keep && devices_ && !id.isEmpty()) devices_->rename(id, name);
    scheduleRebuild();
}

void DevicesCard::openLink() {
    if (!link_ || !devices_ || !devices_->canLinkMore()) return;
    // Its own title, with the cross beside it.
    OverlayOptions options;
    options.heading = false;
    Overlay::open(new LinkDeviceDialog(link_, ownName_), this, options);
}

void DevicesCard::openRemove(const QString& deviceId, const QString& label) {
    if (!devices_ || !socketManager_) return;
    OverlayOptions options;
    options.heading = false;
    Overlay::open(new RemoveDeviceDialog(devices_, socketManager_, deviceId, label, ownName_), this, options);
}

}
