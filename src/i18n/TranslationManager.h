#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTranslator>
#include <QVector>

namespace synapsys::i18n {

   struct LanguageInfo {
      QString code;        // e.g. "en_US", "de_DE", "sr_RS" — matches client_<code>.qm
      QString displayName; // e.g. "English", "Deutsch", "Srpski"
   };

   class TranslationManager : public QObject {
      Q_OBJECT

  public:
      explicit TranslationManager(QObject* parent = nullptr);

      // Call once at startup, before MainWindow is constructed.
      void initialize();

      // Switches language at runtime. Persists the choice and emits languageChanged.
      // Returns false if the .qm file failed to load (previous language stays active).
      bool setLanguage(const QString& languageCode);

      QString currentLanguage() const { return currentCode_; }
      QVector<LanguageInfo> availableLanguages() const { return languages_; }

      signals:
          void languageChanged(const QString& languageCode);

   private:
      QStringList translationSearchDirs() const;
      QString detectInitialLanguage() const;
      QString settingsKey() const { return QStringLiteral("ui/language"); }

      QTranslator* translator_   = nullptr;
      QTranslator* qtTranslator_ = nullptr;
      QString      currentCode_;
      QVector<LanguageInfo> languages_;
   };

} // namespace synapsys::i18n