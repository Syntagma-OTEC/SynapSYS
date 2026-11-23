/**
 * @file LicenseTexts.h
 * @brief What the client ships with and under which license, and the pop-up that shows the full texts.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>
#include <QStringList>
#include <QVector>

class QComboBox;
class QPlainTextEdit;

namespace synapsys::ui::licenses {

    /** @brief One part of the client, its license in a few words, and the bundled texts of it. */
    struct Component {
        QString name;
        QString license;
        QStringList files;   ///< Under :/licenses/, in the order shown.
    };

    /** @return The client itself, first in the pop-up. */
    Component app();

    /** @return The sounds by Cytoxic. */
    Component sounds();

    /** @return The third-party components, in the order About lists them. Matches docs/THIRD_PARTY_LICENSES.md. */
    QVector<Component> thirdParty();
}

namespace synapsys::ui {

    /**
     * @class LicenseTextsDialog
     * @brief The full license texts, one component at a time, read from the copies built into the app.
     */
    class LicenseTextsDialog : public QDialog {
        Q_OBJECT

    public:
        explicit LicenseTextsDialog(QWidget* parent = nullptr);

    private:
        void showComponent(int index);

        QVector<licenses::Component> components_;
        QComboBox* pick_ = nullptr;
        QPlainTextEdit* text_ = nullptr;
    };
}
