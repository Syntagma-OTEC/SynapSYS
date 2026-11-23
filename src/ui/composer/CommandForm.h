/**
 * @file CommandForm.h
 * @brief A command being filled in, where the composer is: its name, then a field for each option.
 * @author SashexSRB
 *
 * Each option is a chip of its own: its name, then what is filled in. A
 * member, a role or a channel is picked from a list, a choice from its
 * choices, a number refuses letters, yes or no is a switch. Sending is
 * refused until the required ones are filled; Escape gives the composer back.
 * The server checks every option again by its rules.
 */
#pragma once

#include <QFrame>
#include <QJsonArray>
#include <QJsonObject>
#include <QVector>

#include <functional>

class QLabel;
class QPushButton;
class QWidget;

class CommandForm : public QFrame {
    Q_OBJECT
public:
    /** @brief Something to pick: what it is shown as, and its id. */
    using Choices = QVector<QPair<QString, QString>>;

    explicit CommandForm(QWidget* parent = nullptr);

    /** @brief Where members, roles and channels to pick come from, asked when a command opens. */
    void setSources(std::function<Choices()> members, std::function<Choices()> roles, std::function<Choices()> channels);

    /** @brief Opens a command, as the server listed it: {name, description, options}. */
    void open(const QJsonObject& command);

    /** @return The command open; empty for none. */
    QString command() const { return name_; }

    /** @brief Says why the server did not take it, under the fields. */
    void showError(const QString& text);

    /** @return Whether it was sent and the answer is still to come; it is not sent again meanwhile. */
    bool sending() const { return sending_; }

    /** @brief The answer came: it may be sent again. */
    void answered();

signals:
    /** @brief Filled in and sent. */
    void submitted(const QString& name, const QJsonObject& options);

    /** @brief Escape or the close button: the composer again. */
    void cancelled();

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    /** @brief One option's chip and how to read it. */
    struct Field {
        QString name;
        QString type;
        bool required = false;
        QWidget* chip = nullptr;
        std::function<QJsonValue()> value;   ///< Undefined while empty.
    };

    void addField(const QJsonObject& option);
    void refresh();
    void submit();

    std::function<Choices()> members_, roles_, channels_;
    QString name_;
    QVector<Field> fields_;
    QWidget* flow_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* send_ = nullptr;
    bool sending_ = false;
};
