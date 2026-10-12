/**
 * @file NewReflexDialog.h
 * @brief A new reflex: from scratch, by what sets it off, or from a template.
 * @author SashexSRB
 *
 * A template is an ordinary reflex filled in for a purpose: it opens in the
 * editor, switched off, for the channel and role to be chosen.
 */
#pragma once

#include <QDialog>
#include <QJsonArray>
#include <QJsonObject>

class QButtonGroup;
class QLabel;

class NewReflexDialog : public QDialog {
    Q_OBJECT
public:
    explicit NewReflexDialog(QWidget* parent = nullptr);

    /** @return The reflex chosen, to open in the editor. */
    QJsonObject chosen() const;

    /** @return The saved values the chosen template uses, to make where they are not there yet: {key, kind, scope, min?, max?}. */
    QJsonArray neededValues() const;

    /** @return Most of the window's width, so twenty templates read four across without wrapping. */
    QSize sizeHint() const override;

private:
    /** @brief Says what the choice does, under the cards. */
    void describe();

    QButtonGroup* choices_ = nullptr;
    QLabel* about_ = nullptr;
};
