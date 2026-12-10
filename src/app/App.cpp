#include "src/theme/Wallpaper.h"
#include "App.h"
#include "src/ui/shell/AppStyle.h"
#include "src/ui/shell/DialogFitter.h"
#include "src/ui/shell/RoundedPopups.h"

#include "src/theme/DisplayPrefs.h"
#include "src/theme/Typography.h"
#include "src/platform/AppPaths.h"
#include "src/platform/SingleInstance.h"

#include <QIcon>
#include <QScreen>
#include <QProcess>
#include <QThreadPool>
#include <QLockFile>
#include <QTimer>
#include <QMessageBox>

#include <algorithm>
#include <cmath>

App::App(int &argc, char **argv)
    : QApplication(argc, argv),
    translationManager_(this),
    themeManager_(this)
{
    setOrganizationName(QStringLiteral("Syntagma"));
    setApplicationName(QStringLiteral("SynapSYS"));
    setApplicationVersion(QStringLiteral(SYNAPSYS_VERSION));
    // Matches the installed synapsys.desktop, so a Wayland compositor finds
    // the entry, its name and its icon for the window. X11 matches the
    // application name against the entry's StartupWMClass instead.
    setDesktopFileName(QStringLiteral("synapsys"));

    // The app's own icons where Qt would draw the platform's: message boxes, dialog buttons, clear buttons.
    setStyle(new synapsys::ui::AppStyle);

    // Every dialog, including message boxes built on the spot, is grown to
    // fit its content when it opens.
    synapsys::ui::DialogFitter::install(this);
    // Menus, tooltips and pickers show only their rounded shape, not the
    // square window around it.
    synapsys::ui::RoundedPopups::install(this);
}

int App::run() {
    themeManager_.initialize();

    // Hover colours tint what is under them while a wallpaper shows through the panels.
    auto& wallpaper = synapsys::theme::Wallpaper::instance();
    themeManager_.setSeeThrough(wallpaper.enabled());
    connect(&wallpaper, &synapsys::theme::Wallpaper::changed, this, [this] {
        themeManager_.setSeeThrough(synapsys::theme::Wallpaper::instance().enabled());
    });

    // Every size the desktop may ask for, so the taskbar, the tray and a
    // notification each take one near their own instead of scaling the
    // full-size artwork down.
    QIcon icon;
    for (const char* size : { "32", "48", "64", "128", "256" })
        icon.addFile(QStringLiteral(":/appicon/%1.png").arg(QLatin1String(size)));
    icon.addFile(QStringLiteral(":/style/assets/icon.png"));
    setWindowIcon(icon);

    initializeUiFont(":/style/assets/fonts/IBMPlexSansCondensed-Regular.ttf");
    const auto addCuts = [](const QString& face, std::initializer_list<const char*> cuts) {
        for (const char* cut : cuts)
            QFontDatabase::addApplicationFont(QStringLiteral(":/style/assets/fonts/%1-%2.ttf").arg(face, QLatin1String(cut)));
    };
    // Its heavier cuts, so the text styles' 600 and 700 are drawn as such, and the face theme::monospaceFont asks for.
    addCuts(QStringLiteral("IBMPlexSansCondensed"), { "SemiBold", "Bold" });
    addCuts(QStringLiteral("IBMPlexMono"), { "Regular", "Medium", "SemiBold" });

    // Plex's own fonts for the scripts the condensed one has not, next after it: they keep its size and
    // weight, where whatever the system has would not. CJK is left to the system's fonts.
    QStringList families{ QApplication::font().family() };
    for (const char* script : { "Arabic", "Hebrew", "Devanagari", "Thai" }) {
        addCuts(QStringLiteral("IBMPlexSans%1").arg(QLatin1String(script)), { "Regular", "SemiBold", "Bold" });
        families << QStringLiteral("IBM Plex Sans %1").arg(QLatin1String(script));
    }
    QFont ui = QApplication::font();
    ui.setFamilies(families);
    setFont(ui);

    translationManager_.initialize();

    // One client at a time per user: two would write the same vault, session
    // and history files, and each would undo what the other wrote. Held until
    // this returns; a lock left by a client that crashed is taken over.
    QLockFile instance(synapsys::utils::appDataDir() + QStringLiteral("/client.lock"));
    instance.setStaleLockTime(0);
    // A contact link the system started this second copy with goes to the copy already running.
    const QStringList links = synapsys::utils::SingleInstance::linksFrom(arguments().mid(1));
    if (!instance.tryLock(200)) {
        if (!links.isEmpty() && synapsys::utils::SingleInstance::handOver(links)) return 0;
        QMessageBox::warning(nullptr,
                             QCoreApplication::translate("App", "messageBox.alreadyRunning.title"),
                             QCoreApplication::translate("App", "messageBox.alreadyRunning.body"));
        return 1;
    }

    using synapsys::theme::DisplayPrefs;

    // A new app scale asks for a restart; the app closes and starts again.
    connect(&DisplayPrefs::instance(), &DisplayPrefs::restartRequested, this, &App::restart);

    // Pictures stop or start moving everywhere at once.
    connect(&DisplayPrefs::instance(), &DisplayPrefs::reduceMotionChanged, this, [] {
        for (QWidget* top : topLevelWidgets()) top->update();
    });

    int result = 0;
    {
        MainWindow w(&translationManager_, &themeManager_);
        mainWindow_ = &w;

        // Links handed over by a later start, and the ones this start was given, once the window is up.
        synapsys::utils::SingleInstance channel;
        channel.listen();
        connect(&channel, &synapsys::utils::SingleInstance::linkReceived, &w, &MainWindow::openContactLink);
        for (const QString& link : links)
            QTimer::singleShot(0, &w, [&w, link] { w.openContactLink(link); });

        w.show();
        result = exec();
        mainWindow_ = nullptr;
    }

    if (!restartWanted_) return result;

    // The window and its stores are gone; what they still write in the background finishes first,
    // then the lock goes, so the new process can take it.
    QThreadPool::globalInstance()->waitForDone();
    instance.unlock();
    QProcess::startDetached(applicationFilePath(), arguments().mid(1));
    return result;
}

void App::restart() {
    auto* app = qobject_cast<App*>(QCoreApplication::instance());
    if (!app) return;

    app->restartWanted_ = true;
    closeAllWindows();
    quit();
}

void App::initializeUiFont(const QString& fontPath) {
    int fontId = QFontDatabase::addApplicationFont(fontPath);
    if (fontId == -1) {
        qWarning() << "Failed to load custom font";
    } else {
        QStringList families = QFontDatabase::applicationFontFamilies(fontId);
        if (!families.isEmpty()) {
            // The Body role's pixels in points, through the screen's DPI: the same size as the pixel roles at any DPI.
            const qreal bodyPx = synapsys::theme::textStyle(synapsys::theme::Text::Body).px * synapsys::theme::DisplayPrefs::instance().textScale() / 100.0;
            QFont appFont(families.at(0));
            appFont.setPointSizeF(bodyPx * 72.0 / primaryScreen()->logicalDotsPerInchY());
            setFont(appFont);
        }
    }
}
