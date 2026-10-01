#include "OverlayMessages.h"
#include "Overlay.h"

#include <QInputDialog>
#include <QWidget>

void synapsys::ui::showNotice(QWidget* over, QMessageBox::Icon icon, const QString& title, const QString& body) {
    auto* box = new QMessageBox(icon, title, body, QMessageBox::Ok);
    Overlay::open(box, over);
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
    dialog->setTextValue(initial);
    QObject::connect(dialog, &QInputDialog::textValueSelected, over, [onOk = std::move(onOk)](const QString& text) {
        onOk(text);
    });
    Overlay::open(dialog, over);
}
