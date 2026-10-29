#pragma once

#include <QFrame>

class QToolButton;

/**
 * @class VoiceConnectedPanel
 * @brief Above one's own panel while in a call: where, how well, and Leave (board Sidebar, connected="voice").
 */
class VoiceConnectedPanel : public QFrame {
    Q_OBJECT

public:
    /** @brief How the call stands, for the title's words and colour. */
    enum class Status { Connecting, Connected, Reconnecting };

    explicit VoiceConnectedPanel(QWidget* parent = nullptr);

    /**
     * @param status How it stands.
     * @param where The channel's name, as the sidebar shows it.
     * @param roundTripMs The last round trip; -1 before the first.
     */
    void setCall(Status status, const QString& where, int roundTripMs);

    /** @brief The words in place of the call's state, as a DM call has them ("In a call", "Calling"); empty for the state's. */
    void setTitle(const QString& title);

    QSize sizeHint() const override;

signals:
    void leaveRequested();

    /** @brief The panel was clicked: open the call's channel. */
    void openRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void retranslate();

    QToolButton* leave_ = nullptr;
    Status status_ = Status::Connecting;
    QString where_;
    QString title_;
    int roundTripMs_ = -1;
};
