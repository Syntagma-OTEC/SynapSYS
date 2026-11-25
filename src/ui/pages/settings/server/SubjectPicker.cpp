#include "SubjectPicker.h"

#include "src/ui/base/PlainText.h"

#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>

using namespace synapsys::model;

namespace {
    constexpr int kWidth = 290;
}

SubjectPicker::SubjectPicker(QWidget* parent)
    : TickPickerPopup(QStringLiteral("subjectPicker"), kWidth, tr("placeholder.findSubject"), QStringLiteral("subjectPickerAdd"), parent) {
    updateAddButton();
}

void SubjectPicker::popUp(const QVector<Candidate>& roles, const QVector<Candidate>& members, const QRect& anchor) {
    rows_.clear();

    // A group's heading, then what is in it; filter() drops a heading with nothing kept under it.
    const auto group = [this](const QString& heading, const QVector<Candidate>& candidates) {
        if (candidates.isEmpty()) return;

        Row title;
        title.heading = true;
        title.candidate.name = heading;
        rows_.append(title);

        for (const Candidate& c : candidates) rows_.append(Row{ c, false });
    };
    group(tr("label.pickerRoles"), roles);
    group(tr("label.pickerMembers"), members);

    // Each opening starts with nothing ticked.
    ticked_.clear();
    updateAddButton();

    openUnder(anchor);
}

bool SubjectPicker::keeps(int index, const QString& words) const {
    const Candidate& c = rows_.at(index).candidate;
    return c.name.contains(words, Qt::CaseInsensitive) || c.note.contains(words, Qt::CaseInsensitive);
}

QString SubjectPicker::tipAt(int index) const {
    return synapsys::ui::plainToolTip(rows_.at(index).candidate.name);
}

synapsys::ui::TickPickerPopup::Look SubjectPicker::lookAt(int index) const {
    const Candidate& c = rows_.at(index).candidate;
    return { c.name, c.note, c.colour, c.who.member, ticked_.contains(index) };
}

QString SubjectPicker::noneText(bool anyAtAll) const {
    return anyAtAll ? tr("label.subjectPickerNoMatch") : tr("label.subjectPickerNothing");
}

void SubjectPicker::pickRow(int listRow) {
    QListWidgetItem* item = list_->item(listRow);
    if (!item || item->flags() == Qt::NoItemFlags) return;

    const int rowIndex = item->data(SubjectPicker::kRowRole).toInt();
    if (rowIndex < 0 || rowIndex >= rows_.size() || rows_.at(rowIndex).heading) return;

    if (!ticked_.remove(rowIndex)) ticked_.insert(rowIndex);
    updateAddButton();
    list_->viewport()->update();
}

void SubjectPicker::updateAddButton() {
    const int count = int(ticked_.size());
    add_->setText(count > 0 ? tr("button.addSubjectsCount").arg(count) : tr("button.addSubjects"));
    add_->setEnabled(count > 0);
}

void SubjectPicker::accept() {
    // In the list's order, the ones the search hides as well.
    QVector<Overwrite> picked;
    for (int i = 0; i < rows_.size(); ++i)
        if (!rows_.at(i).heading && ticked_.contains(i)) picked.append(rows_.at(i).candidate.who);
    if (picked.isEmpty()) return;

    // Handed over before closing, so whoever listens to closed() sees what was added.
    emit this->picked(picked);
    hide();
}

void SubjectPicker::hideEvent(QHideEvent* event) {
    TickPickerPopup::hideEvent(event);
    emit closed();
}

