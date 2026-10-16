#include "TranslationManager.h"

#include <QApplication>
#include <QSettings>
#include <QLocale>
#include <QLibraryInfo>
#include <QDebug>
#include <QDir>

using synapsys::i18n::TranslationManager;

TranslationManager::TranslationManager(QObject* parent)
    : QObject(parent)
{
    languages_ = {
        {"en_US", "English (US)"},
        {"en_GB", "English (UK)"},
        {"de_DE", "Deutsch"},
    };
}

QStringList TranslationManager::translationSearchDirs() const {
    // Beside the executable first (a Windows install, a build tree), then
    // where the install rules put them relative to it, which holds for a
    // package under /usr as much as for an archive unpacked anywhere, and
    // last the absolute path of the configure that built this binary.
    const QString bin = QCoreApplication::applicationDirPath();
    QStringList dirs;
    dirs << bin << bin + QStringLiteral("/translations");
#ifdef APP_TRANSLATIONS_RELDIR
    dirs << QDir::cleanPath(bin + QLatin1Char('/') + QStringLiteral(APP_TRANSLATIONS_RELDIR));
#endif
#ifdef APP_TRANSLATIONS_DIR
    dirs << QStringLiteral(APP_TRANSLATIONS_DIR);
#endif
    dirs.removeDuplicates();
    return dirs;
}

QString TranslationManager::detectInitialLanguage() const {
    QSettings settings;
    // Only a code this client ships: the saved one goes into a file path, and
    // the settings file is not something to build paths from unchecked.
    const QString saved = settings.value(settingsKey()).toString();
    if (isKnown(saved)) return saved;

    const QStringList uiLangs = QLocale::system().uiLanguages();
    for (const QString& locale : uiLangs) {
        const QString name = QLocale(locale).name();
        for (const auto& lang : languages_) {
            if (lang.code == name) return name;
        }
    }

    for (const QString& locale : uiLangs) {
        const QString langPart = QLocale(locale).name().section('_', 0, 0);
        for (const auto& lang : languages_) {
            if (lang.code.section('_', 0, 0) == langPart) return lang.code;
        }
    }

    return "en_US";
}

void TranslationManager::initialize() {
    const QString initial = detectInitialLanguage();
    if (!setLanguage(initial) && initial != "en_US") {
        qWarning() << "Falling back to English after failed load for" << initial;
        setLanguage("en_US");
    }
}

bool TranslationManager::isKnown(const QString& languageCode) const {
    for (const auto& lang : languages_)
        if (lang.code == languageCode) return true;
    return false;
}

bool TranslationManager::setLanguage(const QString& languageCode) {
    if (!isKnown(languageCode)) {
        qWarning() << "Not a language this client has:" << languageCode;
        return false;
    }

    auto* newTranslator = new QTranslator(this);
    bool loaded = false;

    for (const QString& dir : translationSearchDirs()) {
        const QString qmFile = dir + "/client_" + languageCode + ".qm";
        if (newTranslator->load(qmFile)) {
            loaded = true;
            break;
        }
    }

    if (!loaded) {
        qWarning() << "Failed to load translation for" << languageCode
                    << "searched in" << translationSearchDirs();
        delete newTranslator;
        return false;
    }

    // Only remove/replace the old translator once the new one is confirmed
    // loaded, so a failed switch never leaves the app with no translator at all.
    if (translator_) {
        QApplication::removeTranslator(translator_);
        translator_->deleteLater();
    }
    translator_ = newTranslator;
    QApplication::installTranslator(translator_);

    // Day and month names in dates follow the interface language, not the system's.
    QLocale::setDefault(QLocale(languageCode));

    // Qt's own built-in strings (QDialogButtonBox "OK"/"Cancel", etc.)
    if (qtTranslator_) {
        QApplication::removeTranslator(qtTranslator_);
        qtTranslator_->deleteLater();
        qtTranslator_ = nullptr;
    }

    auto* newQtTranslator = new QTranslator(this);
    const QString qtLang = languageCode.section('_', 0, 0);
    const QString qtPath = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
    if (newQtTranslator->load(QStringLiteral("qtbase_%1").arg(qtLang), qtPath)) {
        qtTranslator_ = newQtTranslator;
        QApplication::installTranslator(qtTranslator_);
    } else {
        delete newQtTranslator;
    }

    currentCode_ = languageCode;

    QSettings settings;
    settings.setValue(settingsKey(), languageCode);

    emit languageChanged(languageCode);
    return true;
}