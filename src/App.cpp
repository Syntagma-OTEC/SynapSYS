#include "App.h"
#include "src/ui/DialogFitter.h"
#include "src/ui/RoundedPopups.h"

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

    setWindowIcon(QIcon(":/style/assets/icon.png"));
    initializeUiFont(":/style/assets/fonts/IBMPlexSansCondensed-Regular.ttf");

    translationManager_.initialize();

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
