/**
 * @file ServerHeader.h
 * @brief The server's name at the top of the left column, with the way into its settings.
 * @author SashexSRB
 *
 * Says which server the channels below belong to: its icon, or its initial
 * when it has none, and its name. At its right end, leaving the server; and
 * for an account that may administer anything on it, beside that, a gear
 * that opens the server's settings.
 */

#pragma once

#include <QWidget>

class QToolButton;

/**
 * @class ServerHeader
 * @brief Shows the connected server, and offers its settings to those who may change them.
 */
class ServerHeader : public QWidget {
    Q_OBJECT
public:
    /**
     * @brief Builds an empty header, its gear hidden.
     * @param parent Parent widget.
     */
    explicit ServerHeader(QWidget* parent = nullptr);

    /**
     * @brief Shows a server.
     * @param name Its name.
     * @param iconBase64 Its icon as base64; empty for its initial instead.
     */
    void setServer(const QString& name, const QString& iconBase64);

    /** @return The server's name. */
    QString name() const { return name_; }

    /**
     * @brief Shows the server's message under its name: the message of the day, or what was just broadcast.
     * @param message As the server wrote it; empty for none, which leaves the name alone on its line.
     */
    void setMessage(const QString& message);

    /** @return The server's icon as base64; empty when it has none. */
    QString iconBase64() const { return icon_; }

    /** @brief The welcome message shown under the name; empty for none. */
    QString message() const { return message_; }

    /** @brief The saved servers' button in Disconnect's place (the switcher on the header), or Disconnect itself. */
    void setSwitcherShown(bool shown);

    /**
     * @brief Shows or hides the gear.
     * @param visible true while the account may administer something.
     */
    void setSettingsVisible(bool visible);

    /** @brief Shown as a preview: no buttons, the name and message across the whole width. */
    void setPreview();

    /** @return The height of the name, and of the message under it when there is one, with the panel's padding. */
    QSize sizeHint() const override;

    /** @return Its height with the name alone: what the bars across the top from it keep to. */
    static int lineHeight();

signals:
    /** @brief The message came or went, and with it the header's height. */
    void heightChanged();

    /** @brief The gear was clicked. */
    void settingsRequested();

    /** @brief The disconnect button was clicked. */
    void disconnectRequested();

    /** @brief The saved servers' button was clicked; their menu opens at @p at. */
    void serversRequested(const QPoint& at);

protected:
    /** @brief Paints the icon and the name. */
    void paintEvent(QPaintEvent* event) override;

    /** @brief Keeps the buttons at the right end. */
    void resizeEvent(QResizeEvent* event) override;

    /** @brief Re-reads the buttons' tooltips after a language switch. */
    void changeEvent(QEvent* event) override;

private:
    /** @brief Re-reads the buttons' tooltips. */
    void retranslate();

    QString name_;
    QString icon_;
    bool animated_ = false;
    QString message_;

    /** @brief Opens the server's settings. */
    QToolButton* settings_ = nullptr;

    /** @brief Disconnects from the server. */
    QToolButton* disconnect_ = nullptr;

    /** @brief Opens the saved servers' menu, which ends with Disconnect. */
    QToolButton* servers_ = nullptr;

    bool preview_ = false;

    /** @brief Places the buttons, the gear only while it is shown. */
    void placeButtons();
};
