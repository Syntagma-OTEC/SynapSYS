#include "OverlayMessages.h"

#include "Overlay.h"

#include <QComboBox>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QWidget>

namespace {
    /** @brief A question's label, as text: it can name a channel or a person. */
    void plainLabels(QInputDialog* dialog) {
        for (QLabel* label : dialog->findChildren<QLabel*>()) label->setTextFormat(Qt::PlainText);
    }
}

void synapsys::ui::showNotice(QWidget* over, Notice kind, const QString& title, const QString& body,
                              const OverlayOptions& options) {
    const QMessageBox::Icon icon = kind == Notice::Info    ? QMessageBox::Information
                                 : kind == Notice::Warning ? QMessageBox::Warning
                                                           : QMessageBox::Critical;
    auto* box = new QMessageBox(icon, title, body, QMessageBox::Ok);
    Overlay::open(box, over, options);
}

void synapsys::ui::askToConfirm(QWidget* over, const QString& title, const QString& body, std::function<void()> onYes) {
    auto* box = new QMessageBox(QMessageBox::Question, title, body, QMessageBox::Yes | QMessageBox::No);
    box->setDefaultButton(QMessageBox::No);
    box->setEscapeButton(QMessageBox::No);

    // A message box finishes with the button it was answered with.
    QObject::connect(box, &QDialog::finished, over, [onYes = std::move(onYes)](int answer) {
        if (answer == QMessageBox::Yes) onYes();
    });
    Overlay::open(box, over);
}

void synapsys::ui::askForText(QWidget* over, const QString& title, const QString& label, const QString& initial,
                              std::function<void(const QString&)> onOk) {
    auto* dialog = new QInputDialog;
    dialog->setWindowTitle(title);
    dialog->setLabelText(label);
    plainLabels(dialog);
    dialog->setTextValue(initial);

    QObject::connect(dialog, &QInputDialog::textValueSelected, over, [onOk = std::move(onOk)](const QString& text) {
        onOk(text);
    });
    Overlay::open(dialog, over);
}

void synapsys::ui::askForItem(QWidget* over, const QString& title, const QString& label, const QStringList& items,
                              std::function<void(int)> onChosen) {
    auto* dialog = new QInputDialog;
    dialog->setWindowTitle(title);
    dialog->setLabelText(label);
    plainLabels(dialog);
    dialog->setComboBoxItems(items);
    dialog->setComboBoxEditable(false);

    // By the place chosen, not by its text: two choices can read the same,
    // and the text would always find the first of them.
    QObject::connect(dialog, &QDialog::accepted, over, [dialog, count = items.size(), onChosen = std::move(onChosen)] {
        const auto* box = dialog->findChild<QComboBox*>();
        const int index = box ? box->currentIndex() : -1;
        if (index >= 0 && index < count) onChosen(index);
    });
    Overlay::open(dialog, over);
}
