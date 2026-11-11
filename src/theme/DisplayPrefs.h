/**
 * @file DisplayPrefs.h
 * @brief How large the app and its text are, how dense messages are, and whether things move.
 * @author SashexSRB
 *
 * Kept on this device. The app scale is Qt's own and is read once, before the
 * application starts, so a change waits for a restart; the text size, the
 * density and reduce motion change at once.
 *
 * With reduce motion on, every animated picture shows its first frame. A
 * part of the UI that knows where the pointer is opens a Play scope while it
 * draws what is under it, and only that plays.
 */

#pragma once

#include <QObject>

class QString;

namespace synapsys::theme {

    /**
     * @class DisplayPrefs
     * @brief The display settings, and the one switch every animated picture asks.
     */
    class DisplayPrefs : public QObject {
        Q_OBJECT
    public:
        /** @brief The app scale offered, in percent, and its step for the keyboard. */
        static constexpr int kMinAppScale = 80;
        static constexpr int kMaxAppScale = 150;
        static constexpr int kAppScaleStep = 10;

        /** @brief The text size offered, in percent. */
        static constexpr int kMinTextScale = 80;
        static constexpr int kMaxTextScale = 150;

        /** @brief How messages are laid out. */
        enum class Density { Cozy, Compact };

        /** @brief Where the saved servers are switched between: a menu on the server header, or a column of their own. */
        enum class ServerSwitcher { Header, Column };

        /** @return The one instance. */
        static DisplayPrefs& instance();

        /**
         * @brief Sets QT_SCALE_FACTOR from the saved app scale, unless the environment already has one.
         *
         * Called in main() before the application exists, which is the only
         * time Qt reads it.
         */
        static void applyAppScaleBeforeStart();

        /**
         * @brief Takes back the QT_SCALE_FACTOR set before the start, once Qt has read it.
         *
         * Called in main() right after the application exists. Left in place,
         * it would pass to every process started from here: a restart would
         * keep the old scale, and a file manager opened from here would scale too.
         */
        static void forgetAppScaleEnvironment();

        /** @return The app scale saved for the next start, in percent. */
        int appScale() const { return appScale_; }

        /** @return The app scale this run started with, in percent. */
        int runningAppScale() const { return runningAppScale_; }

        /** @brief Saves an app scale for the next start, held to the range offered. */
        void setAppScale(int percent);

        /** @return The text size, in percent. */
        int textScale() const { return textScale_; }

        /** @brief Sets the text size, held to the range offered; every font follows at once. */
        void setTextScale(int percent);

        /** @return A size meant for text at 100 %, at the text size set. */
        static int textPx(int px);

        /** @return How messages are laid out. */
        Density density() const { return density_; }
        void setDensity(Density density);

        /** @return Whether animated pictures hold still and fades are off. */
        bool reduceMotion() const { return reduceMotion_; }

        ServerSwitcher serverSwitcher() const { return serverSwitcher_; }
        void setServerSwitcher(ServerSwitcher where);
        void setReduceMotion(bool on);

        /** @brief Asks for the app to close and start again, for a new app scale. */
        void requestRestart() { emit restartRequested(); }

        /** @return Whether an animated picture drawn now shows only its first frame. */
        static bool frozen();

        /**
         * @class Play
         * @brief While it lives, animated pictures drawn play even with reduce motion on.
         *
         * Opened around the drawing of what the pointer is over. GUI thread only.
         */
        class Play {
        public:
            /** @param on Whether this scope lets pictures play; false leaves things as they are. */
            explicit Play(bool on = true);
            ~Play();
            Play(const Play&) = delete;
            Play& operator=(const Play&) = delete;

        private:
            bool on_;
        };

    signals:
        /** @brief The text size changed: fonts and the stylesheet are already resized. */
        void textScaleChanged(int percent);

        /** @brief Messages are laid out another way. */
        void densityChanged(Density density);

        /** @brief Reduce motion was turned on or off. */
        void reduceMotionChanged(bool on);
        void serverSwitcherChanged(ServerSwitcher where);

        /** @brief The app scale for the next start changed. */
        void appScaleChanged(int percent);

        /** @brief Someone asked for a restart: the app closes and starts again. */
        void restartRequested();

    private:
        DisplayPrefs();

        int appScale_ = 100;
        int runningAppScale_ = 100;
        int textScale_ = 100;
        Density density_ = Density::Cozy;
        bool reduceMotion_ = false;
        ServerSwitcher serverSwitcher_ = ServerSwitcher::Header;   ///< No width taken unless asked for.
    };

}
