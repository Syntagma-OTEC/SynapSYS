#include "RolePicker.h"


#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

using namespace synapsys::model;

namespace {
    constexpr int kWidth = 248;
}

RolePicker::RolePicker(QWidget* parent)
    : TickPickerPopup(QStringLiteral("rolePicker"), kWidth, tr("placeholder.findRole"), QStringLiteral("rolePickerAdd"), parent) {
    note_ = new QLabel(tr("label.rolePickerNote"), this);
    note_->setObjectName(QStringLiteral("rolePickerNote"));
    note_->setTextFormat(Qt::PlainText);
    note_->setWordWrap(true);
    column_->addWidget(note_);

    updateAddButton();
}

void RolePicker::popUp(const QVector<RoleDef>& everyRole, const QVector<quint64>& offered, const QRect& anchor) {
    QVector<RoleDef> sorted = everyRole;
    std::sort(sorted.begin(), sorted.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });

    // Each divider heads the roles under it, down to the next one; filter()
    // drops a heading with nothing kept under it.
    rows_.clear();
    for (const RoleDef& r : sorted) {
        if (r.divider) rows_.append({ r.name, 0, 0 });
        else if (offered.contains(r.id)) rows_.append({ r.name, r.color, r.id });
    }

    // Each opening starts with nothing ticked.
    ticked_.clear();
    updateAddButton();

    openUnder(anchor);
}

QString RolePicker::tipAt(int index) const {
    return QStringLiteral("<p>%1</p>").arg(rows_.at(index).name.toHtmlEscaped());
}

synapsys::ui::TickPickerPopup::Look RolePicker::lookAt(int index) const {
    const Row& row = rows_.at(index);
    return { row.name, QString(), row.color ? QColor::fromRgb(row.color) : QColor(), false, ticked_.contains(row.roleId) };
}

QString RolePicker::noneText(bool anyAtAll) const {
    return anyAtAll ? tr("label.rolePickerNoMatch") : tr("label.rolePickerNothing");
}

void RolePicker::filtered(bool anyAtAll) {
    note_->setVisible(anyAtAll);
}

void RolePicker::pickRow(int row) {
    QListWidgetItem* item = list_->item(row);
    if (!item || item->flags() == Qt::NoItemFlags) return;

    const quint64 roleId = rows_.value(item->data(RolePicker::kRowRole).toInt()).roleId;
    if (roleId == 0) return;

    if (!ticked_.remove(roleId)) ticked_.insert(roleId);
    updateAddButton();
    list_->viewport()->update();
}

void RolePicker::updateAddButton() {
    const int count = int(ticked_.size());
    add_->setText(count > 0 ? tr("button.addRolesCount").arg(count) : tr("button.addRoles"));
    add_->setEnabled(count > 0);
}

void RolePicker::accept() {
    // Highest first, as the list shows them, the ones the search hides as well.
    QVector<quint64> roleIds;
    for (const Row& row : std::as_const(rows_))
        if (row.roleId != 0 && ticked_.contains(row.roleId)) roleIds.append(row.roleId);
    if (roleIds.isEmpty()) return;

    hide();
    emit picked(roleIds);
}

