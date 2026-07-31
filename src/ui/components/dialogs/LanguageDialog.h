#pragma once

#include <QDialog>
#include <QString>

class QListWidget;
class QDialogButtonBox;
class QLabel;

namespace synapsys::i18n { class TranslationManager; }

namespace ui {

    class LanguageDialog : public QDialog {
        Q_OBJECT

    public:
        explicit LanguageDialog(synapsys::i18n::TranslationManager* translationManager,
                                 QWidget* parent = nullptr);

        QString selectedLanguageCode() const { return selectedCode_; }

    protected:
        void changeEvent(QEvent* event) override;

    private slots:
        void onItemSelectionChanged();
        void onAccepted();

    private:
        void populateLanguages();
        void retranslate();

        synapsys::i18n::TranslationManager* translationManager_ = nullptr;

        QListWidget*      listWidget_  = nullptr;
        QDialogButtonBox* buttonBox_   = nullptr;
        QLabel*           promptLabel_ = nullptr;

        QString selectedCode_;
    };

} // namespace ui