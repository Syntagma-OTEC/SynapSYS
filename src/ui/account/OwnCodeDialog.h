/**
 * @file OwnCodeDialog.h
 * @brief Choosing one's own Apoptosis Code: the password, the code twice, and the rules it is held to.
 * @author SashexSRB
 *
 * Opened from the code step, from User Settings › Privacy and, for the
 * owner, from their codes. The rules are checked here, as the code is typed:
 * only this app ever sees both the code and the password, and the server
 * refuses only a code that is the password.
 */

#pragma once

#include <QDialog>

class QLabel;
class QLineEdit;
class QPushButton;

/**
 * @class OwnCodeDialog
 * @brief The fields, the rules met so far, Cancel and Save code.
 */
class OwnCodeDialog : public QDialog {
    Q_OBJECT

public:
    /**
     * @param username The account's name, which a code may not contain.
     * @param parent Parent widget.
     * @param otherCode The owner's other code, which this one may not be; empty for none.
     */
    explicit OwnCodeDialog(const QString& username, QWidget* parent = nullptr, const QString& otherCode = QString());

    /** @brief Empties the fields, so nothing typed outlives the dialog. */
    ~OwnCodeDialog() override;

    /** @return The password, as typed. */
    QString password() const;

    /** @return The code, as typed. */
    QString code() const;

private:
    /** @brief Marks each rule met or not, and lets Save through once all are. */
    void refresh();

    QString username_;
    QString otherCode_;

    QLineEdit* password_ = nullptr;
    QLineEdit* code_ = nullptr;
    QLineEdit* confirm_ = nullptr;
    QPushButton* save_ = nullptr;

    /** @brief One line per rule: its mark and its words. */
    struct Rule {
        QLabel* mark = nullptr;
        QLabel* text = nullptr;
    };
    QList<Rule> rules_;
};
