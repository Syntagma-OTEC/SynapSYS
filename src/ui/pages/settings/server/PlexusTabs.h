/**
 * @file PlexusTabs.h
 * @brief Server Settings › Plexus with its two tabs (17g-5, board HubSettings): "Links · n" (the links page as it
 *        was) and "Hubs · n", with New hub at the row's right end while Hubs is chosen.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/panels/SettingsSection.h"

#include <QSizePolicy>

class QPushButton;
class QStackedWidget;
class PlexusSection;
class HubSection;

/**
 * @class PlexusTabs
 * @brief The links and the hubs, one at a time.
 */
class PlexusTabs : public synapsys::ui::SettingsSection {
    Q_OBJECT
public:
    /** @param links The links page. @param hubs The hubs page. Both are taken over. */
    PlexusTabs(PlexusSection* links, HubSection* hubs, QWidget* parent = nullptr);

    /** @brief Shows the hubs (true) or the links. */
    void showHubs(bool hubs);

    /** @return Whether the hubs are shown. */
    bool hubsShown() const;

    /** @brief The tabs' counts again. */
    void refreshCounts();

    void retranslate() override;
    void onConnectionEnded() override;
    QString intro() const override;

    QPushButton* linksTab() const { return links_; }
    QPushButton* hubsTab() const { return hubs_; }
    QPushButton* newHubButton() const { return newHub_; }

protected:
    void changeEvent(QEvent* event) override;

    /** @brief Shown: the Hubs tab's count is asked for at once (17h-fix), whichever tab is open. */
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    PlexusSection* linksPage_;
    HubSection* hubsPage_;
    QStackedWidget* pages_ = nullptr;
    QPushButton* links_ = nullptr;
    QPushButton* hubs_ = nullptr;
    QPushButton* newHub_ = nullptr;
    QSizePolicy linksPolicy_;    ///< The pages' own policies, given back while shown.
    QSizePolicy hubsPolicy_;
};
