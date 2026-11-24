/**
 * @file OwnCodeDialog.h
 * @brief Choosing one's own Apoptosis Code: the password, the code twice, and the rules it is held to.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/dialogs/PopupDialog.h"

class QLabel;
class QPushButton;

namespace synapsys::ui { class SecretField; }

/** @brief The fields, the rules met so far (checked here: only this app sees code and password), Cancel and Save code. */
class OwnCodeDialog : public synapsys::ui::PopupDialog {
    Q_OBJECT

public:
    /** @brief For @p username, which a code may not contain, and @p otherCode, the owner's other code it may not be. */
    explicit OwnCodeDialog(const QString& username, QWidget* parent = nullptr, const QString& otherCode = QString());

    /** @brief Empties the fields, so nothing typed outlives the dialog. */
    ~OwnCodeDialog() override;

signals:
    /** @brief Save code was clicked: @p code and @p password as typed, handed out before the fields empty. */
    void chosen(const QString& code, const QString& password);

private:
    /** @brief Marks each rule met or not, and lets Save through once all are. */
    void refresh();

    QString username_;
    QString otherCode_;

    synapsys::ui::SecretField* password_ = nullptr;
    synapsys::ui::SecretField* code_ = nullptr;
    synapsys::ui::SecretField* confirm_ = nullptr;
    QPushButton* save_ = nullptr;

    /** @brief One line per rule: its mark and its words. */
    struct Rule {
        QLabel* mark = nullptr;
        QLabel* text = nullptr;
    };
    QList<Rule> rules_;
};
