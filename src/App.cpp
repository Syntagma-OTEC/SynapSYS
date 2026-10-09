#include "App.h"
#include "src/ui/DialogFitter.h"
#include "src/ui/RoundedPopups.h"

#include "src/utils/AppPaths.h"

#include <QIcon>
#include <QLockFile>
#include <QMessageBox>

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

    // Every dialog, including message boxes built on the spot, is grown to
    // fit its content when it opens.
    synapsys::ui::DialogFitter::install(this);
    // Menus, tooltips and pickers show only their rounded shape, not the
    // square window around it.
    synapsys::ui::RoundedPopups::install(this);
}

int App::run() {
    themeManager_.initialize();

    // Every size the desktop may ask for, so the taskbar, the tray and a
    // notification each take one near their own instead of scaling the
    // full-size artwork down.
    QIcon icon;
    for (const char* size : { "32", "48", "64", "128", "256" })
        icon.addFile(QStringLiteral(":/appicon/%1.png").arg(QLatin1String(size)));
    icon.addFile(QStringLiteral(":/style/assets/icon.png"));
    setWindowIcon(icon);

    initializeUiFont(":/style/assets/fonts/IBMPlexSansCondensed-Regular.ttf");

    translationManager_.initialize();

    // One client at a time per user: two would write the same vault, session
    // and history files, and each would undo what the other wrote. Held until
    // this returns; a lock left by a client that crashed is taken over.
    QLockFile instance(synapsys::utils::appDataDir() + QStringLiteral("/client.lock"));
    instance.setStaleLockTime(0);
    if (!instance.tryLock(200)) {
        QMessageBox::warning(nullptr,
                             QCoreApplication::translate("App", "messageBox.alreadyRunning.title"),
                             QCoreApplication::translate("App", "messageBox.alreadyRunning.body"));
        return 1;
    }

    MainWindow w(&translationManager_, &themeManager_);
    mainWindow_ = &w;
    w.show();

    return exec();
}

void App::initializeUiFont(const QString& fontPath) {
    int fontId = QFontDatabase::addApplicationFont(fontPath);
    if (fontId == -1) {
        qWarning() << "Failed to load custom font";
    } else {
        QStringList families = QFontDatabase::applicationFontFamilies(fontId);
        if (!families.isEmpty()) {
            QFont appFont(families.at(0));
            appFont.setPointSize(12);
            setFont(appFont);
        }
    }
}
