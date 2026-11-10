#include "DisplayPrefs.h"

#include <QSettings>
#include <QString>

#include <algorithm>
#include <cmath>

using synapsys::theme::DisplayPrefs;

namespace {
    const QString kAppScaleKey = QStringLiteral("display/appScale");
    const QString kTextScaleKey = QStringLiteral("display/textScale");
    const QString kDensityKey = QStringLiteral("display/density");
    const QString kReduceMotionKey = QStringLiteral("display/reduceMotion");
    const QString kServerSwitcherKey = QStringLiteral("display/serverSwitcher");

    /** @brief The app scale this run started with, as main() set it. */
    int startedAppScale = 100;

    /** @brief How many Play scopes are open. */
    int playing = 0;

    /** @brief Whether QT_SCALE_FACTOR was set here, not by the user. */
    bool scaleSetHere = false;

    int clampAppScale(int percent) {
        return std::clamp(percent, DisplayPrefs::kMinAppScale, DisplayPrefs::kMaxAppScale);
    }
}

DisplayPrefs& DisplayPrefs::instance() {
    static DisplayPrefs prefs;
    return prefs;
}

void DisplayPrefs::applyAppScaleBeforeStart() {
    // Before the application exists, so the names are given here.
    QSettings settings(QStringLiteral("Syntagma"), QStringLiteral("SynapSYS"));
    const int percent = clampAppScale(settings.value(kAppScaleKey, 100).toInt());

    // A scale the user set for Qt themselves stands.
    if (qEnvironmentVariableIsSet("QT_SCALE_FACTOR")) return;

    startedAppScale = percent;
    if (percent == 100) return;
    qputenv("QT_SCALE_FACTOR", QByteArray::number(percent / 100.0, 'f', 2));
    scaleSetHere = true;
}

void DisplayPrefs::forgetAppScaleEnvironment() {
    if (!scaleSetHere) return;
    qunsetenv("QT_SCALE_FACTOR");
    scaleSetHere = false;
}

DisplayPrefs::DisplayPrefs() {
    QSettings settings;
    appScale_ = clampAppScale(settings.value(kAppScaleKey, 100).toInt());
    runningAppScale_ = startedAppScale;
    textScale_ = std::clamp(settings.value(kTextScaleKey, 100).toInt(), kMinTextScale, kMaxTextScale);
    density_ = settings.value(kDensityKey).toString() == QLatin1String("compact") ? Density::Compact : Density::Cozy;
    reduceMotion_ = settings.value(kReduceMotionKey, false).toBool();
    serverSwitcher_ = settings.value(kServerSwitcherKey).toString() == QLatin1String("column") ? ServerSwitcher::Column : ServerSwitcher::Header;
}

void DisplayPrefs::setAppScale(int percent) {
    percent = clampAppScale(percent);
    if (percent == appScale_) return;

    appScale_ = percent;
    QSettings().setValue(kAppScaleKey, percent);
    emit appScaleChanged(percent);
}

void DisplayPrefs::setTextScale(int percent) {
    percent = std::clamp(percent, kMinTextScale, kMaxTextScale);
    if (percent == textScale_) return;

    textScale_ = percent;
    QSettings().setValue(kTextScaleKey, percent);
    emit textScaleChanged(percent);
}

int DisplayPrefs::textPx(int px) {
    return std::max(1, static_cast<int>(std::lround(px * instance().textScale_ / 100.0)));
}

void DisplayPrefs::setDensity(Density density) {
    if (density == density_) return;

    density_ = density;
    QSettings().setValue(kDensityKey, density == Density::Compact ? QStringLiteral("compact") : QStringLiteral("cozy"));
    emit densityChanged(density);
}

void DisplayPrefs::setServerSwitcher(ServerSwitcher where) {
    if (where == serverSwitcher_) return;

    serverSwitcher_ = where;
    QSettings().setValue(kServerSwitcherKey, where == ServerSwitcher::Column ? QStringLiteral("column") : QStringLiteral("header"));
    emit serverSwitcherChanged(where);
}

void DisplayPrefs::setReduceMotion(bool on) {
    if (on == reduceMotion_) return;

    reduceMotion_ = on;
    QSettings().setValue(kReduceMotionKey, on);
    emit reduceMotionChanged(on);
}

bool DisplayPrefs::frozen() {
    return instance().reduceMotion_ && playing == 0;
}

DisplayPrefs::Play::Play(bool on) : on_(on) {
    if (on_) ++playing;
}

DisplayPrefs::Play::~Play() {
    if (on_) --playing;
}
