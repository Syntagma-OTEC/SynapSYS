/**
 * @file RulesEditorDialog.h
 * @brief Writing the rules: a title, an introduction, rules to add, reorder and remove, and whether to ask everyone again.
 * @author SashexSRB
 */

#pragma once

#include "src/model/Rules.h"

#include <QDialog>
#include <QVector>

class QCheckBox;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QVBoxLayout;

/**
 * @class RulesEditorDialog
 * @brief The rules as they will be saved, keeping to the limits in model/Rules.h.
 */
class RulesEditorDialog : public QDialog {
    Q_OBJECT
public:
    /** @param current The rules as they are; empty for none yet. */
    explicit RulesEditorDialog(const synapsys::model::rules::RulesText& current, QWidget* parent = nullptr);
    ~RulesEditorDialog() override;

    /** @return The rules as written, trimmed, untitled rules left out. */
    synapsys::model::rules::RulesText words() const;

    /** @return Whether everyone is to agree again. */
    bool askAgain() const;

private:
    /** @brief One rule being written, with the buttons that move and remove it. */
    struct RuleEditor {
        QWidget*        box = nullptr;
        QLineEdit*      title = nullptr;
        QPlainTextEdit* text = nullptr;
    };

    /** @brief Adds a rule's editor at the end. */
    void addRule(const QString& title = QString(), const QString& text = QString());

    /** @brief Moves a rule one place up or down. */
    void move(RuleEditor* rule, int by);

    /** @brief Renumbers the rules, and offers saving once there is a title and a rule. */
    void refresh();

    QLineEdit*      title_ = nullptr;
    QPlainTextEdit* intro_ = nullptr;
    QVBoxLayout*    ruleRows_ = nullptr;
    QVector<RuleEditor*> rules_;
    QPushButton*    add_ = nullptr;
    QCheckBox*      askAgain_ = nullptr;
    QPushButton*    save_ = nullptr;
};
