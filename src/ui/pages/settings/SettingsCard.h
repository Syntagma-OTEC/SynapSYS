/**
 * @file SettingsCard.h
 * @brief The parts every settings page is built from: cards of rows, and the bar that saves typed changes.
 * @author SashexSRB
 */
#pragma once

#include <QFrame>
#include <QVector>

class QAbstractButton;
class QBoxLayout;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;

namespace synapsys::ui {
    /** @brief One setting: its name and hint on the left, its control on the right. */
    class SettingsRow : public QWidget {
        Q_OBJECT
    public:
        /** @brief Builds the row around a control. */
        explicit SettingsRow(QWidget* control, QWidget* parent = nullptr);

        /** @brief Sets what the row says. @p hint: One line on what it does; empty for none. */
        void setText(const QString& name, const QString& hint = {});

        /** @brief Indents the row under the one above it, whose setting it depends on. */
        void setIndented(bool indented);

        /** @return The control on the right; nullptr for none. */
        QWidget* control() const { return control_; }

        /** @return The name on the left, for a label's buddy or a test. */
        QLabel* nameLabel() const { return name_; }

    private:
        QLabel* name_ = nullptr;
        QLabel* hint_ = nullptr;
        QWidget* control_ = nullptr;
    };

    /** @brief A group of settings: a heading with a hint, then rows and blocks, each under a thin line. */
    class SettingsCard : public QFrame {
        Q_OBJECT
    public:
        /** @brief Builds an empty card. */
        explicit SettingsCard(QWidget* parent = nullptr);

        /** @brief Sets the heading and its note. @p hint: A short muted note after it; empty for none. */
        void setTitle(const QString& title, const QString& hint = {});

        /** @brief Marks the card as the Danger zone: red edges for what cannot be taken back. */
        void setDanger(bool danger);

        /** @brief Puts a widget at the right end of the heading, as an Upload button. */
        void addHeaderWidget(QWidget* widget);

        /** @brief Adds a setting as a row. @p control: Its control; the card takes it. nullptr for words only. */
        SettingsRow* addRow(QWidget* control, const QString& name = {}, const QString& hint = {});

        /** @brief Adds a typed field: its name in a column on the left, the field across the rest, a hint under it. */
        QWidget* addField(QLabel* name, QWidget* field, QLabel* hint = nullptr, int nameWidth = 160);

        /** @brief Adds a widget across the card's width, under a thin line. */
        void addBlock(QWidget* widget, bool ruled = true);

        /** @brief Adds a layout across the card's width, under a thin line. @return The widget holding it. */
        QWidget* addBlock(QLayout* layout, bool ruled = true);

        /** @brief A muted note under everything else in the card. @return The label, owned by the card. */
        QLabel* addNote(const QString& text);

        /** @brief Lets a row of the card go one under the other when the section is narrow, as two buttons do. */
        void addWrappingRow(QBoxLayout* row);

    protected:
        /** @brief Finds the section's scroll area the first time the card shows, to follow its width. */
        void showEvent(QShowEvent* event) override;

        /** @brief Fits the field rows to the section's width as it changes. */
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        /** @brief Names over their fields, and wrapping rows one under the other, in a narrow section; beside them otherwise. */
        void fitToWidth(int room);
        /** @brief Adds a row or block under the heading; the first one gets the stronger line. */
        void append(QWidget* widget);

        QLabel* title_ = nullptr;
        QLabel* hint_ = nullptr;
        bool hasBody_ = false;

        /** @brief The field rows with their names and the names' width, and the rows that wrap. */
        struct FieldRow {
            QBoxLayout* row;
            QLabel* name;
            int nameWidth;
        };
        QVector<FieldRow> fieldRows_;
        QVector<QBoxLayout*> wrappingRows_;

        /** @brief The section's viewport, whose width decides; and whether the rows are stacked now. */
        QWidget* viewport_ = nullptr;
        bool narrow_ = false;
        QWidget* head_ = nullptr;
        QHBoxLayout* header_ = nullptr;
        QVBoxLayout* body_ = nullptr;
    };

    /** @brief "You have unsaved changes · Discard · Save changes", shown only while something is changed. */
    class SaveBar : public QFrame {
        Q_OBJECT
    public:
        /** @brief Builds the bar, hidden. */
        explicit SaveBar(QWidget* parent = nullptr);

        /** @brief Shows the bar while something is changed, and hides it once nothing is. */
        void setDirty(bool dirty);

        /** @return Whether the bar says something is changed. */
        bool isDirty() const { return dirty_; }

        /** @brief Lets saving start or not, as while a field is still wrong or a save is on its way. */
        void setSaveEnabled(bool enabled);

        /** @brief Says it again in the current language. */
        void retranslate();

        /** @return The Save changes button, for tests. */
        QPushButton* saveButton() const { return save_; }

    signals:
        /** @brief Save changes was clicked. */
        void saveRequested();

        /** @brief Discard was clicked. */
        void discardRequested();

    private:
        QLabel* text_ = nullptr;
        QPushButton* discard_ = nullptr;
        QPushButton* save_ = nullptr;
        bool dirty_ = false;
    };

    /** @brief The body of a settings form: its cards one under another, 12 px apart, kept at the top. */
    class SettingsColumn : public QWidget {
        Q_OBJECT
    public:
        /** @brief Builds an empty column. */
        explicit SettingsColumn(QWidget* parent = nullptr);

        /** @brief Adds a card, or a bar such as the SaveBar, under the ones before it. */
        void addCard(QWidget* card);

        /** @return The height its cards need at @p width; none while it is hidden. */
        int heightForWidth(int width) const override;

        /** @return The least room its cards need; none while it is hidden, as heightForWidth(). */
        QSize minimumSizeHint() const override;

    private:
        QVBoxLayout* layout_ = nullptr;
    };

    /** @brief Keeps a card's button as wide as its words, so a narrow window never cuts them. */
    void fitButton(QPushButton* button);

    /** @brief A button for a card: its kind's look, a pointing hand, and its own width. @return The button. */
    QPushButton* settingsButton(const char* kind, QWidget* parent = nullptr);

    /** @brief The line under a page's title that says what the page is for. @return The label. */
    QLabel* settingsIntro(const QString& text, QWidget* parent = nullptr);

    /** @brief A small heading in capitals over a column beside the cards. @return The heading's label, for its words. */
    QLabel* settingsSideHeading(QWidget* parent = nullptr);
}
