/**
 * @file SwitchingPanel.h
 * @brief What the chat shows while the app goes over to another saved server: the middle's words, the channel list's stand-ins.
 *
 * @author SashexSRB
 */

#pragma once

#include <QWidget>

class QLabel;
class QPushButton;

/**
 * @class SwitchingPanel
 * @brief "Switching to Night Owls", what is happening, a bar that moves, and the way back.
 */
class SwitchingPanel : public QWidget {
    Q_OBJECT

public:
    explicit SwitchingPanel(QWidget* parent = nullptr);

    /**
     * @brief Says what is going on.
     * @param title "Switching to Night Owls".
     * @param line "Signing in with your saved sign-in…".
     * @param back "Back to Syntagma"; empty for no way back, as on the way back itself.
     */
    void setStep(const QString& title, const QString& line, const QString& back);

signals:
    /** @brief The way back was taken. */
    void backRequested();

private:
    QLabel* title_ = nullptr;
    QLabel* line_ = nullptr;
    QPushButton* back_ = nullptr;
};

/**
 * @class SwitchingRows
 * @brief Three bars where the channel list will be, until the other server has sent it.
 */
class SwitchingRows : public QWidget {
    Q_OBJECT

public:
    explicit SwitchingRows(QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent* event) override;
};
