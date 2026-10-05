/**
 * @file LimitsSection.h
 * @brief The server settings section for the limits an administrator can change, such as pins per channel.
 * @author SashexSRB
 *
 * Each limit is a number in a range the server gives, beside the default
 * its .env sets. A change is saved by the server at once, for this run and
 * the next ones, and everyone is told the new value.
 */

#pragma once

#include <QHash>
#include <QJsonObject>
#include <QWidget>

class QLabel;
class QSpinBox;
class QVBoxLayout;

/**
 * @class LimitsSection
 * @brief One row per server setting: what it is, a number, and a button that saves it.
 */
class LimitsSection : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Builds the section, waiting for the server's settings.
     * @param parent Parent widget.
     */
    explicit LimitsSection(QWidget* parent = nullptr);

    /**
     * @brief Shows the settings the server sent.
     * @param settings Name to {value, min, max, default}.
     */
    void onSettings(const QJsonObject& settings);

    /**
     * @brief Shows why a change was refused.
     * @param error The translated reason.
     */
    void onRefused(const QString& error);

signals:
    /** @brief The section is shown and wants the settings. */
    void requestSettings();

    /**
     * @brief The user saved a setting.
     * @param name The setting.
     * @param value Its new value.
     */
    void requestSettingUpdate(const QString& name, int value);

protected:
    /** @brief Asks for the settings each time the section comes into view. */
    void showEvent(QShowEvent* event) override;

private:
    QVBoxLayout* rows_ = nullptr;
    QLabel* status_ = nullptr;
    QHash<QString, QSpinBox*> boxes_;
};
