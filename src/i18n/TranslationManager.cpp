#include "TranslationManager.h"

#include <QApplication>
#include <QSettings>
#include <QLocale>
#include <QLibraryInfo>
#include <QDebug>

using synapsys::i18n::TranslationManager;

TranslationManager::TranslationManager(QObject* parent)
    : QObject(parent)
{
    languages_ = {
        {"en_US", "English"},
        {"de_DE", "Deutsch"},
    };
}

QStringList TranslationManager::translationSearchDirs() const {
    QStringList dirs;
    dirs << QCoreApplication::applicationDirPath();
#ifdef APP_TRANSLATIONS_DIR
    dirs << QStringLiteral(APP_TRANSLATIONS_DIR);
#endif
    return dirs;
}

QString TranslationManager::detectInitialLanguage() const {
    QSettings settings;
    const QString saved = settings.value(settingsKey()).toString();
    if (!saved.isEmpty()) return saved;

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

bool TranslationManager::setLanguage(const QString& languageCode) {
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