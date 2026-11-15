/**
 * @file HubDialogs.h
 * @brief The pop-ups of Settings › Plexus › Hubs (17g-5): New hub, Close hub, and a hosted hub's Channels.
 *
 * In-app pop-ups over the main window, as every dialog of the app; what they ask for is sent by HubSection.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/hub/HubWire.h"

#include <QDialog>
#include <QString>
#include <QVector>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QVBoxLayout;

/**
 * @class HubNewDialog
 * @brief A name and a description; accepted: the hub is made here.
 */
class HubNewDialog : public QDialog {
    Q_OBJECT
public:
    explicit HubNewDialog(QWidget* parent = nullptr);

    QString name() const;
    QString description() const;

    /** @brief Says why the server refused it, under the fields, and keeps the pop-up open. */
    void showError(const QString& text);

    /** @brief The pop-up waits for the server's answer: its buttons held. */
    void setBusy(bool busy);

signals:
    /** @brief Create hub was pressed with a name. */
    void createRequested(const QString& name, const QString& description);

private:
    void refresh();

    QLineEdit* name_ = nullptr;
    QPlainTextEdit* description_ = nullptr;
    QLabel* count_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* create_ = nullptr;
    bool busy_ = false;
};

/**
 * @class HubCloseDialog
 * @brief "Close <hub>?": everything in it is deleted on every server; accepted: close it.
 */
class HubCloseDialog : public QDialog {
    Q_OBJECT
public:
    HubCloseDialog(const QString& hub, int servers, int members, QWidget* parent = nullptr);
};

/**
 * @class HubChannelsDialog
 * @brief A hosted hub's channels: add, rename, remove and move them, text or announcement.
 */
class HubChannelsDialog : public QDialog {
    Q_OBJECT
public:
    HubChannelsDialog(const QString& hubId, const QString& hubName, QWidget* parent = nullptr);

    /** @return The hub it edits. */
    QString hubId() const { return hub_; }

    /** @brief Shows the channels as the server has them now. */
    void setChannels(const QVector<synapsys::controller::hubwire::Channel>& channels);

    /** @brief Says why the server refused the last change. */
    void showError(const QString& text);

signals:
    /** @brief A HUB_CHANNEL body to send: {hub, op, channel?, name?, type?, position?}. */
    void channelRequested(const QJsonObject& body);

private:
    void rebuild();

    QString hub_;
    QVector<synapsys::controller::hubwire::Channel> channels_;
    QVBoxLayout* rows_ = nullptr;
    QLineEdit* newName_ = nullptr;
    QComboBox* newType_ = nullptr;
    QPushButton* add_ = nullptr;
    QLabel* error_ = nullptr;
};
