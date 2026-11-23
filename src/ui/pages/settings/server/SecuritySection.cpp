#include "SecuritySection.h"
#include "src/ui/pages/settings/SettingsCard.h"

#include <QLabel>
#include <QStyle>
#include <QVBoxLayout>

using synapsys::ui::SettingsCard;

SecuritySection::SecuritySection(QWidget* parent) : QWidget(parent) {
    setObjectName("securitySection");
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    auto* column = new synapsys::ui::SettingsColumn(this);
    v->addWidget(column);

    // The codes: whether they are armed, who is told, and what they cannot reach.
    auto* codes = new SettingsCard(column);
    codes->setTitle(tr("label.codesHeading"), tr("label.codesNote"));
    statusChip_ = new QLabel(codes);
    statusChip_->setObjectName(QStringLiteral("codesChip"));
    statusRow_ = codes->addRow(statusChip_);
    codes->addRow(nullptr, tr("label.told"), tr("label.toldHint"));
    codes->addRow(nullptr, tr("label.unreached"), tr("label.unreachedHint"));
    column->addCard(codes);

    // Data at rest: always encrypted, the key opened at the console.
    auto* rest = new SettingsCard(column);
    rest->setTitle(tr("label.restHeading"));
    auto* on = new QLabel(tr("chip.on"), rest);
    on->setObjectName(QStringLiteral("codesChip"));
    on->setProperty("kind", QStringLiteral("on"));
    rest->addRow(on, tr("label.encrypted"), tr("label.encryptedHint"));
    rest->addRow(nullptr, tr("label.passphrase"), tr("label.passphraseHint"));
    column->addCard(rest);

    refreshStatus();
}

void SecuritySection::setCodesArmed(bool armed) {
    if (armed == armed_) return;

    armed_ = armed;
    refreshStatus();
}

void SecuritySection::refreshStatus() {
    statusRow_->setText(tr("label.status"), armed_ ? tr("label.statusArmed") : tr("label.statusOff"));
    statusChip_->setText(armed_ ? tr("chip.armed") : tr("chip.off"));

    // A dynamic property: the chip's colors follow only once its style is applied again.
    statusChip_->setProperty("kind", armed_ ? QStringLiteral("on") : QStringLiteral("off"));
    statusChip_->style()->unpolish(statusChip_);
    statusChip_->style()->polish(statusChip_);
}
