/**
 * @file TranslationManager.h
 * @brief Discovers the shipped translations and switches between them at runtime.
 * @author SashexSRB
 */

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTranslator>
#include <QVector>

namespace synapsys::i18n {

   /** @brief One language the client can be shown in. */
   struct LanguageInfo {
      QString code;        ///< Locale code, matching client_<code>.qm.
      QString displayName; ///< The language's own name, for the menu.
   };

   /** @brief Loads translation files and applies the user's language choice. */
   class TranslationManager : public QObject {
      Q_OBJECT

  public:
      /** @brief Builds the manager without loading anything yet. */
      explicit TranslationManager(QObject* parent = nullptr);

      /** @brief Finds the available languages and installs the chosen one. */
      void initialize();

      /** @brief Switches language at runtime and persists the choice. */
      bool setLanguage(const QString& languageCode);

      /** @brief Whether a code is one of the languages this client ships. @return true for a known code. */
      bool isKnown(const QString& languageCode) const;

      /** @brief The language currently installed. @return Its locale code. */
      QString currentLanguage() const { return currentCode_; }

      /** @brief Every language a translation was found for. @return The list, in the order it was discovered. */
      QVector<LanguageInfo> availableLanguages() const { return languages_; }

      signals:
          /** @brief The interface language changed. */
          void languageChanged(const QString& languageCode);

   private:
      /** @brief Where to look for .qm files. @return The directories, most specific first. */
      QStringList translationSearchDirs() const;

      /** @brief The language to start in. @return The saved choice, or the system locale if there is none. */
      QString detectInitialLanguage() const;

      /** @brief Where the language choice is persisted. @return The QSettings key. */
      QString settingsKey() const { return QStringLiteral("ui/language"); }

      /** @brief The client's own translations. */
      QTranslator* translator_   = nullptr;

      /** @brief Qt's built-in translations for the same language. */
      QTranslator* qtTranslator_ = nullptr;

      /** @brief Locale code currently installed. */
      QString      currentCode_;

      /** @brief Every language discovered at startup. */
      QVector<LanguageInfo> languages_;
   };

} // namespace synapsys::i18n
