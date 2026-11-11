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

    /**
     * @brief Share screen beside Leave, for a voice room (board VSShare); hidden elsewhere.
     * @param sharing One's screen is shared: the button stops it.
     * @param enabled Whether it can be pressed; @param tip says why not when it cannot.
     */
    void setShare(bool shown, bool sharing, bool enabled, const QString& tip);

    QSize sizeHint() const override;

signals:
    void leaveRequested();
    void shareRequested();

    /** @brief The panel was clicked: open the call's channel. */
    void openRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void retranslate();
    void layoutButtons();

    QToolButton* leave_ = nullptr;
    QToolButton* share_ = nullptr;
    bool sharing_ = false;
    QString shareTip_;
    Status status_ = Status::Connecting;
    QString where_;
    QString title_;
    int roundTripMs_ = -1;
};
