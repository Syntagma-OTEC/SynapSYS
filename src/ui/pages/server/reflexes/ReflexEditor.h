/**
 * @file ReflexEditor.h
 * @brief One reflex, made or changed: what sets it off, and its steps in order.
 * @author SashexSRB
 *
 * Built from blocks picked in menus, as sentences: "Post a message in
 * #welcome", "Give Newcomer to the member for 1 day". A message is written
 * with values as chips, picked from the panel beside the steps. What it
 * saves is checked again by the server, against what the one saving it may do.
 */
#pragma once

#include "ReflexUi.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QVector>
#include <QWidget>

class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;
class ReflexValueEdit;
class ToggleSwitch;

namespace synapsys::session { class ClientSession; }

class ReflexEditor : public QWidget {
    Q_OBJECT
public:
    explicit ReflexEditor(synapsys::session::ClientSession* session, QWidget* parent = nullptr);

    /** @brief The text channels it may post in, by name and id. */
    void setChannels(const QVector<QPair<QString, quint64>>& channels);

    /** @brief How channels, roles and members are named. */
    void setNames(const synapsys::ui::reflexes::Names& names) { names_ = names; }

    /**
     * @brief Opens a reflex there is.
     * @param id Its id.
     * @param definition All of it, as the server sent it.
     * @param summary Its state: on, persona, picture, saver.
     */
    void openReflex(const QString& id, const QJsonObject& definition, const QJsonObject& summary);

    /** @brief Opens a new one, switched off, from a template or from scratch. */
    void openNew(const QJsonObject& definition);

    /** @return The reflex open; empty for a new one. */
    QString reflexId() const { return id_; }

    /** @return Whether something was changed and not saved. */
    bool dirty() const;

    /** @brief It was saved under @p id: what is shown is now what is kept. */
    void saved(const QString& id);

    /** @brief The save was refused; says why. */
    void saveFailed(const QString& reason);

signals:
    void backRequested();

    /** @param picture A PNG as base64, "" for the standard one; a null QString keeps it. */
    void saveRequested(const QString& id, const QJsonObject& definition, bool enabled, const QString& picture);

    void deleteRequested(const QString& id);

private:
    /** @brief One step's widgets, by its kind. */
    struct StepUi {
        QString kind;
        QFrame* card = nullptr;
        QLabel* number = nullptr;
        QComboBox* channel = nullptr;
        ReflexValueEdit* text = nullptr;
        QComboBox* pings = nullptr;
        QLabel* counter = nullptr;
        QComboBox* role = nullptr;
        QComboBox* duration = nullptr;
    };

    void buildHeader(QVBoxLayout* page);
    QWidget* buildWhen();
    QWidget* buildValues();
    void buildFooter(QVBoxLayout* page);

    /** @brief Shows a definition, with its state. */
    void load(const QJsonObject& definition, bool enabled, const QString& personaPicture);

    /** @return What is shown, as a definition. */
    QJsonObject definition() const;

    /** @brief Builds the steps anew from a list of them. */
    void showSteps(const QJsonArray& steps);

    /** @brief One step's card. */
    void addStepCard(const QJsonObject& step);

    /** @return The steps as shown. */
    QJsonArray steps() const;

    void moveStep(int index, int by);
    void duplicateStep(int index);
    void removeStep(int index);
    void addStep(const QString& kind);

    /** @brief Fills a combo with the roles a reflex can hand on, the current one chosen. */
    void fillRoles(QComboBox* combo, quint64 chosen) const;

    /** @brief Fills a combo with the channels it can post in. */
    void fillChannels(QComboBox* combo, quint64 chosen) const;

    /** @brief Shows the role picker only for the triggers that name a role, and the cooldown length only with a cooldown. */
    void refreshWhen();

    /** @brief The footer's line and the step count. */
    void refreshFooter();

    /** @brief The name and picture it posts under, in the header. */
    void refreshPersona();

    /** @brief Puts a value in the message box written in last. */
    void insertValue(const QString& key);

    /** @return The state that would be saved, for telling whether anything changed. */
    QByteArray snapshot() const;

    QPointer<synapsys::session::ClientSession> session_;
    synapsys::ui::reflexes::Names names_;
    QVector<QPair<QString, quint64>> channels_;

    QString id_;
    QString saver_;
    QString persona_;
    QString pictureShown_;         ///< base64 shown in the header; empty for the standard one.
    QString pictureToSave_;        ///< null while unchanged.
    QByteArray loaded_;
    QJsonObject loadedDefinition_;
    bool loadedEnabled_ = false;

    QLineEdit* name_ = nullptr;
    ToggleSwitch* enabled_ = nullptr;
    QLabel* personaPicture_ = nullptr;
    QLabel* personaName_ = nullptr;
    QComboBox* trigger_ = nullptr;
    QComboBox* triggerRole_ = nullptr;
    QComboBox* cooldown_ = nullptr;
    QComboBox* cooldownLength_ = nullptr;
    QWidget* triggerRoleRow_ = nullptr;
    QVBoxLayout* stepsLayout_ = nullptr;
    QVector<StepUi> steps_;
    QPushButton* addStep_ = nullptr;
    QWidget* valuesHolder_ = nullptr;
    QPointer<ReflexValueEdit> lastText_;
    QLabel* footerLine_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* delete_ = nullptr;
    QPushButton* discard_ = nullptr;
    QPushButton* save_ = nullptr;
    bool busy_ = false;
};
