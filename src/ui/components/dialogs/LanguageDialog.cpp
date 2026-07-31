#include "src/ui/components/dialogs/LanguageDialog.h"
#include "src/i18n/TranslationManager.h"

#include <QVBoxLayout>
#include <QListWidget>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QCoreApplication>
#include <QEvent>

using ui::LanguageDialog;
using synapsys::i18n::TranslationManager;

LanguageDialog::LanguageDialog(TranslationManager* translationManager, QWidget* parent)
    : QDialog(parent), translationManager_(translationManager)
{
    setMinimumWidth(320);
    setMinimumHeight(400);

    auto* layout = new QVBoxLayout(this);

    promptLabel_ = new QLabel(this);
    layout->addWidget(promptLabel_);

    listWidget_ = new QListWidget(this);
    layout->addWidget(listWidget_);

    buttonBox_ = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this
    );
    layout->addWidget(buttonBox_);

    populateLanguages();
    retranslate();

    connect(listWidget_, &QListWidget::itemSelectionChanged,
            this, &LanguageDialog::onItemSelectionChanged);
    connect(buttonBox_, &QDialogButtonBox::accepted, this, &LanguageDialog::onAccepted);
    connect(buttonBox_, &QDialogButtonBox::rejected, this, &QDialog::reject);

    buttonBox_->button(QDialogButtonBox::Ok)->setEnabled(
        translationManager_ && !translationManager_->currentLanguage().isEmpty()
    );
}

void LanguageDialog::populateLanguages() {
    if (!translationManager_) return;

    const QString current = translationManager_->currentLanguage();

    for (const auto& lang : translationManager_->availableLanguages()) {
        auto* item = new QListWidgetItem(lang.displayName, listWidget_);
        item->setData(Qt::UserRole, lang.code);

        if (lang.code == current) {
            listWidget_->setCurrentItem(item);
        }
    }
}

void LanguageDialog::retranslate() {
    setWindowTitle(QCoreApplication::translate("LanguageDialog", "dialog.language.title"));
    promptLabel_->setText(QCoreApplication::translate("LanguageDialog", "dialog.language.prompt"));
}

void LanguageDialog::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        retranslate();
    }
    QDialog::changeEvent(event);
}

void LanguageDialog::onItemSelectionChanged() {
    auto* item = listWidget_->currentItem();
    if (!item) return;
    buttonBox_->button(QDialogButtonBox::Ok)->setEnabled(true);
}

void LanguageDialog::onAccepted() {
    auto* item = listWidget_->currentItem();
    if (item) {
        selectedCode_ = item->data(Qt::UserRole).toString();
    }
    accept();
}