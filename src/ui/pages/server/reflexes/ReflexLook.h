/**
 * @file ReflexLook.h
 * @brief How a reflex's post looks beyond its words: its pictures and videos, plain or as a card, and the buttons under it.
 * @author SashexSRB
 *
 * A card has a title, labelled fields and a footer, all with values, a
 * colour down its side, and a bar for a number out of another. Each button
 * says who may press it and holds steps of its own, which run as whoever
 * pressed it. Everything here is checked again by the server on save.
 */
#pragma once

#include "ReflexParts.h"

#include <QJsonObject>
#include <QPointer>
#include <QVector>
#include <QWidget>

class QAbstractButton;
class QCheckBox;
class QComboBox;
class QFrame;
class QLineEdit;
class QPushButton;
class QVBoxLayout;
class ReflexValueEdit;

namespace synapsys::ui::reflexes {

    class MediaBox;

    /**
     * @class LookEditor
     * @brief Under a post's or a reply's words: its style, a card's parts, and its buttons.
     */
    class LookEditor : public QWidget {
        Q_OBJECT
    public:
        LookEditor(EditorContext* ctx, const QJsonObject& step, int depth, QWidget* parent = nullptr);

        /** @brief Writes its parts into the step. */
        void write(QJsonObject& step) const;

        /** @brief Whether it may have buttons: not inside a button, not in an answer only one person sees. */
        void setButtonsAllowed(bool allowed);

        /** @return The steps its buttons hold. */
        int count() const;

        /** @return Whether a button anyone may press gives or takes a role, or moderates. */
        bool handsOutRoles() const;

        ReflexValueEdit* firstBox() const;
        void refreshContext();

        /** @return Its pictures and videos. */
        MediaBox* media() const { return media_; }

    signals:
        void changed();

    private:
        struct Field {
            QWidget* row = nullptr;
            QLineEdit* name = nullptr;
            ReflexValueEdit* value = nullptr;
        };
        struct Button {
            QFrame* box = nullptr;
            QLineEdit* label = nullptr;
            QComboBox* style = nullptr;
            RoleSelect* roles = nullptr;
            QAbstractButton* again = nullptr;   ///< A switch: may be pressed again.
            StepList* steps = nullptr;
            EditorContext* ctx = nullptr;   ///< What its steps see; lives as long as its box.
        };

        void addField(const QString& name, const QString& value);
        void addButton(const QJsonObject& button);
        void addMenu(const QJsonObject& menu);
        ReflexValueEdit* valueBox(const QString& tmpl, const QString& accessible, QWidget* parent);
        void refresh();

        EditorContext* ctx_;
        EditorContext buttonCtx_;    ///< What a button's steps see: whoever pressed it as the user.
        int depth_ = 0;
        bool buttonsAllowed_ = true;

        MediaBox* media_ = nullptr;
        QWidget* adds_ = nullptr;      ///< The links that add pictures, a dropdown and buttons.
        QPushButton* plain_ = nullptr;
        QPushButton* card_ = nullptr;
        QWidget* cardBox_ = nullptr;
        ReflexValueEdit* title_ = nullptr;
        QVBoxLayout* fieldRows_ = nullptr;
        QVector<Field> fields_;
        QPushButton* addField_ = nullptr;
        QComboBox* color_ = nullptr;
        ReflexValueEdit* footer_ = nullptr;
        QComboBox* progress_ = nullptr;
        QLineEdit* progressMax_ = nullptr;

        QWidget* buttonsBox_ = nullptr;
        QVBoxLayout* buttonRows_ = nullptr;
        QVector<Button> buttons_;
        QPushButton* addButton_ = nullptr;

        // The dropdown of roles: one at most, above the buttons.
        QVBoxLayout* menuRow_ = nullptr;
        QPointer<QFrame> menuBox_;
        QLineEdit* menuPlaceholder_ = nullptr;
        QPushButton* menuSeveral_ = nullptr;
        RoleSelect* menuRoles_ = nullptr;
        RoleSelect* menuWho_ = nullptr;
        QPushButton* addMenu_ = nullptr;
    };
}
