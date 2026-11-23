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
#include <QVector>

class QButtonGroup;
class QGridLayout;
class QLabel;
class QPushButton;
class QScrollArea;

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

protected:
    /** @brief As many templates to a row as fit, up to four. */
    void resizeEvent(QResizeEvent* event) override;

private:
    /** @brief Says what the choice does, under the cards. */
    void describe();

    /** @brief Lays the templates out, @p columns to a row. */
    void placeTemplates(int columns);

    QVector<QPushButton*> templateCards_;
    QGridLayout* templates_ = nullptr;
    QScrollArea* templatesScroll_ = nullptr;
    int templateColumns_ = 0;
    int cardLeast_ = 0;   ///< The widest template's least width, found when they are first laid out.

    QButtonGroup* choices_ = nullptr;
    QLabel* about_ = nullptr;
};
