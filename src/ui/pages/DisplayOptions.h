/**
 * @file DisplayOptions.h
 * @brief The Display settings for size, density and motion, with a preview of the messages.
 * @author SashexSRB
 *
 * The app scale and the text size, cozy or compact messages, and reduce
 * motion, under the theme and language in User Settings › Display. Each is
 * kept on this device as it is changed; the app scale waits for a restart,
 * which a button here does.
 */

#pragma once

#include <QWidget>

class QGroupBox;
class QLabel;
class QPushButton;
class QSlider;
class ToggleSwitch;

namespace synapsys::ui {

    class DisplayPreview;

    /**
     * @class DisplayOptions
     * @brief The scale, message and motion groups of the Display settings.
     */
    class DisplayOptions : public QWidget {
        Q_OBJECT
    public:
        /** @param parent The Display section. */
        explicit DisplayOptions(QWidget* parent = nullptr);

    protected:
        /** @brief Says everything again in a new language. */
        void changeEvent(QEvent* event) override;

    private:
        /** @brief Every word, in the language set. */
        void retranslate();

        /** @brief The values beside the sliders, the restart note and the picked density, as they are. */
        void refresh();

        /** @brief Sets the text size the slider shows, in steps of 5 %. */
        void applyTextScale();

        QGroupBox* scaleGroup_ = nullptr;
        QLabel* appLabel_ = nullptr;
        QSlider* appSlider_ = nullptr;
        QLabel* appValue_ = nullptr;
        QLabel* appRange_ = nullptr;
        QLabel* textLabel_ = nullptr;
        QSlider* textSlider_ = nullptr;
        QLabel* textValue_ = nullptr;
        QLabel* textRange_ = nullptr;
        QLabel* scaleNote_ = nullptr;
        QWidget* restartRow_ = nullptr;
        QLabel* restartNote_ = nullptr;
        QPushButton* restart_ = nullptr;

        QGroupBox* messagesGroup_ = nullptr;
        QPushButton* cozy_ = nullptr;
        QPushButton* compact_ = nullptr;
        QLabel* cozyTitle_ = nullptr;
        QLabel* cozyText_ = nullptr;
        QLabel* compactTitle_ = nullptr;
        QLabel* compactText_ = nullptr;
        QLabel* previewHeading_ = nullptr;
        DisplayPreview* preview_ = nullptr;

        QGroupBox* motionGroup_ = nullptr;
        QLabel* motionTitle_ = nullptr;
        QLabel* motionText_ = nullptr;
        ToggleSwitch* motion_ = nullptr;
    };

}
