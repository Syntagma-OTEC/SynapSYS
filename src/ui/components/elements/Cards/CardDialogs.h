/**
 * @file CardDialogs.h
 * @brief The dialogs of polls and forms: making each, filling a form in, reading its answers.
 * @author SashexSRB
 *
 * Each keeps to the limits in model/Card.h as it is filled in, so what it
 * gives is what the server takes. None of them sends anything: CardController
 * seals the words and asks the server.
 */

#pragma once

#include "src/model/Card.h"

#include <QDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <QVector>

#include <functional>
#include <optional>
#include <tuple>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDateEdit;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QVBoxLayout;

/** @brief The closing times a card can be given, as a combo box offers them, a day selected. */
QComboBox* makeClosingCombo(QWidget* parent);

/**
 * @class PollDialog
 * @brief A question, two to ten options, and how it is answered and for how long.
 */
class PollDialog : public QDialog {
    Q_OBJECT
public:
    explicit PollDialog(QWidget* parent = nullptr);

    /** @return The question and the options given, trimmed, empty options left out. */
    synapsys::model::cards::PollText words() const;

    /** @return Its shape, from the options given and the boxes ticked. */
    synapsys::model::cards::PollSpec spec() const;

    /** @return When it closes, in seconds from now; 0 for never. */
    qint64 closesIn() const;

private:
    /** @brief Adds an option's field, with a cross to take it away. */
    void addOption(const QString& text = QString());

    /** @brief Offers posting once there is a question and two options, and adding while there is room. */
    void refresh();

    QLineEdit*         question_ = nullptr;
    QVBoxLayout*       optionRows_ = nullptr;
    QVector<QLineEdit*> options_;
    QPushButton*       add_ = nullptr;
    QCheckBox*         multiple_ = nullptr;
    QCheckBox*         showVoters_ = nullptr;
    QComboBox*         closes_ = nullptr;
    QPushButton*       post_ = nullptr;
};

/**
 * @class FormBuilderDialog
 * @brief A title, a description, and up to twenty questions of seven kinds.
 */
class FormBuilderDialog : public QDialog {
    Q_OBJECT
public:
    explicit FormBuilderDialog(QWidget* parent = nullptr);

    /**
     * @brief Questions alone, as an event asks whoever comes: no title, description or closing; these to start from.
     * @param words Their labels and choices; none to start from one empty question.
     * @param spec Their kinds and whether each must be answered.
     */
    FormBuilderDialog(const synapsys::model::cards::FormText& words, const synapsys::model::cards::FormSpec& spec,
                      QWidget* parent = nullptr);
    ~FormBuilderDialog() override;

    /** @return Its words: title, description, each question's label and choices. */
    synapsys::model::cards::FormText words() const;

    /** @return Its shape: each question's kind, whether it must be answered, how many choices. */
    synapsys::model::cards::FormSpec spec() const;

    /** @return When it closes, in seconds from now; 0 for never. */
    qint64 closesIn() const;

private:
    /** @brief One question being written: its label, kind, whether it must be answered, its choices. */
    struct QuestionEditor {
        QWidget*     box = nullptr;
        QComboBox*   type = nullptr;
        QLineEdit*   label = nullptr;
        QCheckBox*   required = nullptr;
        QWidget*     choicesBox = nullptr;
        QVBoxLayout* choiceRows = nullptr;
        QVector<QLineEdit*> choices;
        QPushButton* addChoice = nullptr;

        synapsys::model::cards::QuestionType currentType() const;
        QStringList filledChoices() const;
    };

    /** @brief Builds the dialog; with @p questionsOnly, the questions alone. */
    void build(bool questionsOnly);

    /** @brief A question as it starts: its words, kind, whether it must be answered, and its choices. */
    struct Preset {
        QString label;
        synapsys::model::cards::QuestionType type = synapsys::model::cards::QuestionType::Short;
        bool required = false;
        QStringList choices;
    };

    /** @brief Adds a question, a short answer to start with, or as @p preset has it. */
    void addQuestion(const Preset* preset = nullptr);

    /** @brief The questions alone are written: nothing needs a title. */
    bool questionsOnly_ = false;

    /** @brief Offers posting once everything is filled in, and says when it is too long to send. */
    void refresh();

    QLineEdit*      title_ = nullptr;
    QPlainTextEdit* description_ = nullptr;
    QVBoxLayout*    questionRows_ = nullptr;
    QVector<QuestionEditor*> questions_;
    QPushButton*    add_ = nullptr;
    QComboBox*      closes_ = nullptr;
    QLabel*         tooLong_ = nullptr;
    QPushButton*    post_ = nullptr;
};

/**
 * @class FormFillDialog
 * @brief A form to answer: one field per question, the required ones marked.
 */
class FormFillDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @param words What the form says.
     * @param spec What it asks for.
     * @param given Answers given before, written ones already opened, to change; empty for none.
     */
    FormFillDialog(const synapsys::model::cards::FormText& words, const synapsys::model::cards::FormSpec& spec,
                   const QJsonArray& given, QWidget* parent = nullptr);
    ~FormFillDialog() override;

    /** @return The answers, written ones as typed (CardController seals them), questions left blank left out. */
    QJsonArray answers() const;

private:
    /** @brief Says which required questions are still blank, or accepts. */
    void trySend();

    /** @brief One question's field, of the kind it asks for. */
    struct Field {
        synapsys::model::cards::QuestionType type = synapsys::model::cards::QuestionType::Short;
        QLineEdit*      line = nullptr;      ///< Short answer, number.
        QPlainTextEdit* para = nullptr;      ///< Paragraph.
        QButtonGroup*   group = nullptr;     ///< One, several, scale.
        QDateEdit*      date = nullptr;
        QLabel*         label = nullptr;

        /** @return The answer as it would be sent, or nothing when it is left blank. */
        std::optional<QJsonObject> answer(int q) const;
    };

    synapsys::model::cards::FormSpec spec_;
    QVector<Field*> fields_;
    QLabel*         missing_ = nullptr;
};

/**
 * @class FormAnswersDialog
 * @brief Everyone's answers to a form, one card per member, as they come; saved as a table on request.
 */
class FormAnswersDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief One member's response, written answers already opened. */
    struct Response {
        QString    name;     ///< Who answered, as shown.
        QString    username; ///< Whose picture, or whose made one, stands for them.
        QString    avatar;   ///< Their picture as base64; empty for none.
        QString    at;       ///< When, as shown.
        QJsonArray answers;
    };

    /**
     * @param words What the form says: each question's label, and what each choice reads.
     * @param spec What it asks for.
     */
    FormAnswersDialog(const synapsys::model::cards::FormText& words, const synapsys::model::cards::FormSpec& spec,
                      QWidget* parent = nullptr);

    /**
     * @brief Adds responses under the ones shown.
     * @param total How many there are in all.
     */
    void addResponses(const QVector<Response>& responses, int total);

signals:
    /** @brief Scrolled near the end: more, if there are. */
    void moreWanted();

private:
    /** @return One answer as words: what was written, the choices' names, the number, the date, the point on the scale. */
    QString answerText(int question, const QJsonObject& answer) const;

    /** @return A member's card: their picture and name, when, then each question and what they answered. */
    QWidget* cardFor(const Response& response);

    /** @brief Asks where, and writes every response there as comma-separated values. */
    void exportCsv();

    synapsys::model::cards::FormText words_;
    synapsys::model::cards::FormSpec spec_;
    QVector<Response> responses_;
    QVBoxLayout* cards_ = nullptr;
    QWidget*     empty_ = nullptr;
    QLabel*      count_ = nullptr;
};
