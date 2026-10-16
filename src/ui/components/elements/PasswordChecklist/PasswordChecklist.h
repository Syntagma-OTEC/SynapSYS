/**
 * @file PasswordChecklist.h
 * @brief The rules a new password is held to, ticked off as it is typed.
 * @author SashexSRB
 *
 * One list for every place a password is chosen, so the rules read the same
 * wherever they are met: registration, the settings, a new owner's first
 * password and recovery. The rules themselves are PasswordPolicy's.
 */

#pragma once

#include <QPointer>
#include <QVector>
#include <QWidget>

class QGridLayout;
class QLabel;
class QLineEdit;

/**
 * @class PasswordChecklist
 * @brief Follows a password field, and a field to type it again in, and says which rules are met.
 */
class PasswordChecklist : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Builds the list over two fields.
     * @param password Where the new password is typed.
     * @param confirm Where it is typed again; null for no such row.
     * @param parent Parent widget.
     */
    PasswordChecklist(QLineEdit* password, QLineEdit* confirm, QWidget* parent = nullptr);

    /**
     * @brief Says whose password it is, so it can be checked for the name.
     * @param username The username; empty hides that rule.
     */
    void setUsername(const QString& username);

    /**
     * @brief Lays the rules out in columns, down each in turn, as beside a wide form.
     * @param columns How many; 1 for one under the other, as it starts.
     */
    void setColumns(int columns);

    /**
     * @brief Takes the username from a field as it is typed, as registration does.
     * @param field The username field.
     */
    void followUsername(QLineEdit* field);

    /**
     * @brief Lets the rules wrap onto a second line, for a narrow card.
     *
     * Off by default: a wrapping label in a form row is measured before the
     * row's width is known, and the rows stand far apart.
     *
     * @param wrap true to wrap.
     */
    void setWrapping(bool wrap);

    /** @return Whether every rule is met, and both fields agree. */
    bool satisfied() const { return satisfied_; }

signals:
    /**
     * @brief The password, either field or the username changed.
     * @param satisfied See satisfied().
     */
    void changed(bool satisfied);

protected:
    /** @brief Re-reads the rules' words after a language switch, and lines the marks up with a new font. */
    void changeEvent(QEvent* event) override;

    /** @brief Lines the marks up with their rules once the theme's font is known. */
    void showEvent(QShowEvent* event) override;

private:
    /** @brief One rule: its mark and its words. */
    struct Row {
        QWidget* row = nullptr;
        QWidget* mark = nullptr;
        QLabel* text = nullptr;
    };

    QPointer<QLineEdit> password_;
    QPointer<QLineEdit> confirm_;
    QPointer<QLineEdit> usernameField_;
    QString username_;
    bool satisfied_ = false;

    /** @brief The rules in the order they are shown; the last is the fields agreeing. */
    QVector<Row> rows_;

    /** @brief The rules' grid: one column unless setColumns() says more. */
    QGridLayout* grid_ = nullptr;

    /** @brief Checks again and repaints every mark. */
    void refresh();

    /** @brief Sets every rule's words. */
    void retranslate();

    /** @brief Makes each mark as tall as a line of its rule, so the circle sits level with the words. */
    void alignMarks();
};
