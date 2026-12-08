/** @file ReflexSteps.h @brief A reflex's steps: each as a card with its sentence and branches, and the lists holding them. */

#pragma once

#include "ReflexParts.h"

namespace synapsys::ui::reflexes {

    /** @brief One step: its sentence, its words or its branches, and its menu. */
    class StepCard : public QFrame {
        Q_OBJECT
    public:
        StepCard(EditorContext* ctx, const QJsonObject& step, int depth, StepList* list);

        QJsonObject step() const;

        /** @return Its steps and those inside it. */
        int count() const;

        /** @brief Shows its number; a nested one shows its glyph instead. */
        void setNumber(int n);

        void refreshContext();

        /** @return Whether it gives or takes a role, inside it too. */
        bool handsOutRoles() const;

        /** @brief The first message box in it, for the values panel. */
        ReflexValueEdit* firstBox() const;

    private:
        void buildBranches(const QJsonObject& step, QVBoxLayout* middle);

        /** @brief The steps added with buttons and forms: moderation, the other kinds of channel, a form, a mark. */
        void buildMore(const QJsonObject& step, QVBoxLayout* middle);

        /** @brief Sets the header's glyph and title. */
        void setHead(Glyph g, const QString& title);

        QLabel* glyph_ = nullptr;
        QLabel* title_ = nullptr;
        class FieldGrid* grid_ = nullptr;           ///< The card's fields.

        class LookEditor* look_ = nullptr;          ///< A post's or a reply's card and buttons.
        std::function<QJsonObject()> reader_;       ///< The steps buildMore() makes read themselves back.
        QJsonObject form_;                          ///< Ask with a form: the questions, as edited in the app's form builder.

        EditorContext* ctx_;
        StepKind kind_;
        int depth_ = 0;
        QLabel* number_ = nullptr;
        QComboBox* channel_ = nullptr;
        const model::NamedIds* channelsOf_ = nullptr;   ///< The context's list channel_ offers, to fill it again.
        QComboBox* to_ = nullptr;
        QComboBox* role_ = nullptr;
        QComboBox* target_ = nullptr;
        QComboBox* duration_ = nullptr;
        WordsBox* words_ = nullptr;

        // Wait, change a value, add a line.
        QComboBox* waitFrom_ = nullptr;     ///< "for" a while, or as long as a number option says.
        QLineEdit* amount_ = nullptr;
        QComboBox* unit_ = nullptr;
        QComboBox* op_ = nullptr;
        QComboBox* value_ = nullptr;
        ReflexValueEdit* lineText_ = nullptr;

        /** @brief A value step's words in the order its op reads: "Add 1 to points of …", "Set points of … to 0". */
        void arrangeValueStep();
        ConditionRow* condition_ = nullptr;
        StepList* then_ = nullptr;
        StepList* otherwise_ = nullptr;
        QWidget* otherwiseBar_ = nullptr;
        QPushButton* addOtherwise_ = nullptr;
    };

    /** @brief Steps in order, at the top or in a branch of an If. */
    class StepList : public QWidget {
        Q_OBJECT
    public:
        StepList(EditorContext* ctx, int depth, QWidget* parent = nullptr);

        void setSteps(const QJsonArray& steps);
        QJsonArray steps() const;

        /** @return Its steps and those inside them. */
        int count() const;

        bool isEmpty() const { return cards_.isEmpty(); }

        /** @brief Adds a step of a kind at the end. */
        void addStep(const QString& kind);

        /** @brief A menu of the kinds of step there are, for what sets the reflex off; each adds one here. */
        void fillAddMenu(class QMenu* menu);

        void refreshContext();

        bool handsOutRoles() const;

        ReflexValueEdit* firstBox() const;

        /** @brief Moved, copied or taken out from a card's menu. */
        void moveCard(StepCard* card, int by);
        void duplicateCard(StepCard* card);
        void removeCard(StepCard* card);

    private:
        void addCard(const QJsonObject& step);
        void renumber();

        EditorContext* ctx_;
        int depth_ = 0;
        QVBoxLayout* layout_ = nullptr;
        QVector<StepCard*> cards_;
    };
}
