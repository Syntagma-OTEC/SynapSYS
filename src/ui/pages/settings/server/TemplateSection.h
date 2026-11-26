/**
 * @file TemplateSection.h
 * @brief Server Settings › Template: import a server template made in another app.
 * @author SashexSRB
 *
 * Three steps on one section. First the template: a link or its code, looked
 * up from this computer (see network::TemplateFetcher), or its JSON, opened
 * from a file or pasted; and whether to add to the server or replace its channels. Then a
 * preview of everything it would bring: channels to untick or give another
 * kind, roles to untick, and what is worth knowing before importing. Last,
 * what was made, and where to go next. The owner's alone.
 *
 * The first step also saves this server as a SynapSYS template, which the
 * same steps read back here or on another server.
 */

#pragma once

#include "src/ui/base/panels/SettingsSection.h"

#include "src/model/ChannelType.h"
#include "src/model/Template.h"
#include "src/content/TemplateImport.h"

#include <QVector>

namespace synapsys::network { class TemplateFetcher; }
namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class Chip; class SettingsCard; class SettingsRow; }

class QCheckBox;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;
class QStackedWidget;
class QStandardItemModel;
class QVBoxLayout;
class ToggleSwitch;

/**
 * @class TemplateSection
 * @brief Reads a template, previews it and asks for the import.
 */
class TemplateSection : public synapsys::ui::SettingsSection
{
    Q_OBJECT

public:
    QString intro() const override { return tr("label.templateIntro"); }

    /** @brief Where the last step's links lead. */
    enum class Next { Members, Channels, Invites };

    /**
     * @brief Builds the section.
     * @param session The login: its roles' names are taken, and its permissions shape the preview.
     * @param channels The channel tree, whose categories' names are taken when adding.
     * @param parent Parent widget.
     */
    TemplateSection(synapsys::session::ClientSession* session, QStandardItemModel* channels, QWidget* parent = nullptr);

    /** @brief The server's name, which a saved template is named after. */
    void setServerName(const QString& name) { serverName_ = name; }

public slots:
    /** @brief Whether Replace is on offer, as the server says. */
    void onState(bool replaceAllowed);

    /** @brief The import was refused or failed. */
    void onImportFailed(const QString& message);

    /** @brief The import went through. */
    void onImported(int roles, int categories, int channels);

    /** @brief The imported forums' guidelines and tags are done with. */
    void onForumsSettled(const QStringList& saved, const QStringList& failed);

    /** @brief The Roles channels' pages are in, or could not be set up. */
    void onRolesPagesSettled(const QStringList& saved, const QStringList& failed);

    /** @brief The template's reflexes were saved, switched off, or refused. */
    void onReflexesImported(int saved, int failed);

    /** @brief The server was saved as a template at @p path. */
    void onExported(const QString& path);

    /** @brief It could not be. */
    void onExportFailed(const QString& message);

signals:
    /** @brief Asks whether Replace is on offer. */
    void requestState();

    /** @brief Asks for the import. */
    void requestImport(const synapsys::templates::Draft& draft, const synapsys::model::tmpl::Plan& plan);

    /** @brief One of the last step's links. */
    void nextRequested(TemplateSection::Next where);

    /** @brief Asks for the server to be saved as a template at @p path. */
    void requestExport(const synapsys::templates::ServerShape& shape, const QString& path);

protected:
    void showEvent(QShowEvent* event) override;
    void changeEvent(QEvent* event) override;

    /** @brief Moves the preview's chips under their names in a narrow section, and back beside them. */
    void resizeEvent(QResizeEvent* event) override;

private:
    /** @brief One channel or category row of the preview, kept to be updated in place. */
    struct ItemRow {
        int index = -1;
        QWidget* row = nullptr;
        QCheckBox* box = nullptr;
        QComboBox* kind = nullptr;
        synapsys::ui::Chip* info = nullptr;
        synapsys::ui::Chip* warn = nullptr;
    };

    /**
     * @brief A preview row's chips, which go beside its name or, in a narrow section, on a line under it.
     */
    struct ChipFlow {
        QHBoxLayout* line = nullptr;   ///< The row's first line, with the name.
        QHBoxLayout* below = nullptr;  ///< The line under it.
        QLabel* name = nullptr;        ///< The chips go right after it on the first line.
        QWidget* chips = nullptr;      ///< The chips, in one widget.
    };

    /** @brief Puts a row's chips where the section's width wants them. */
    void placeChips(const ChipFlow& flow);

    QWidget* buildSource();
    QWidget* buildPreview();
    QWidget* buildDone();

    /** @brief Opens a file into the text box. */
    void openFile();

    /** @brief Asks where, then for the server to be saved there as a template. */
    void saveTemplate();

    /** @return The server as this client knows it: roles, categories, channels and overwrites. */
    synapsys::templates::ServerShape currentShape() const;

    /** @brief Looks up the link or code in the text box, or reads the JSON in it, and shows its preview. */
    void readTemplate();

    /** @brief Reads a template's JSON and shows its preview. */
    void readBytes(const QByteArray& json);

    /** @brief The Read button back as it was, once a lookup is over. */
    void lookupOver();

    /** @brief Fills the preview's lists from the draft. */
    void fillPreview();

    /** @brief Brings counts, chips, notes and the Import button up to date with the owner's picks. */
    void refresh();

    /** @brief Asks for the import, after a confirmation when replacing. */
    void startImport();

    /** @brief Back to the first step, emptied. */
    void reset();

    void retranslate() override;

    /** @return The options the plan is made with. */
    synapsys::templates::Options options() const;

    synapsys::session::ClientSession* session_;
    QStandardItemModel* channels_;
    synapsys::network::TemplateFetcher* fetcher_ = nullptr;
    QString lookedUp_;  ///< The code being looked up, or last looked up.

    QStackedWidget* steps_ = nullptr;

    // Choosing.
    synapsys::ui::SettingsCard* jsonCard_ = nullptr;
    QPushButton* open_ = nullptr;
    QLabel* orPaste_ = nullptr;
    QPlainTextEdit* paste_ = nullptr;
    synapsys::ui::SettingsCard* howCard_ = nullptr;
    QRadioButton* add_ = nullptr;
    QLabel* addHint_ = nullptr;
    QRadioButton* replace_ = nullptr;
    QLabel* replaceHint_ = nullptr;
    QLabel* readError_ = nullptr;
    QPushButton* read_ = nullptr;
    synapsys::ui::SettingsCard* exportCard_ = nullptr;
    QPushButton* export_ = nullptr;
    QLabel* exportStatus_ = nullptr;

    // Previewing.
    QLabel* previewTitle_ = nullptr;
    QLabel* previewSummary_ = nullptr;
    QPushButton* another_ = nullptr;
    synapsys::ui::SettingsCard* channelsCard_ = nullptr;
    QVBoxLayout* channelRows_ = nullptr;
    synapsys::ui::SettingsCard* rolesCard_ = nullptr;
    QVBoxLayout* roleRows_ = nullptr;

    /** @brief Whether @everyone takes the template's permissions; its row's hint shows both sets. */
    ToggleSwitch* everyone_ = nullptr;
    synapsys::ui::SettingsRow* everyoneRow_ = nullptr;

    /** @brief Whether roles drawn as dividers become dividers; its row is shown only when there are some. */
    ToggleSwitch* dividers_ = nullptr;
    synapsys::ui::SettingsRow* dividersRow_ = nullptr;
    synapsys::ui::SettingsCard* notesCard_ = nullptr;
    QVBoxLayout* notes_ = nullptr;
    QLabel* footer_ = nullptr;
    QLabel* importError_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QPushButton* import_ = nullptr;

    // Done.
    QLabel* doneTitle_ = nullptr;
    QLabel* doneText_ = nullptr;
    synapsys::ui::SettingsCard* forumsCard_ = nullptr;
    QLabel* forumsText_ = nullptr;
    synapsys::ui::SettingsCard* nextCard_ = nullptr;
    synapsys::ui::SettingsRow* nextRows_[3] = {};
    QPushButton* nextButtons_[3] = {};
    QPushButton* importAnother_ = nullptr;

    synapsys::templates::Draft draft_;
    QVector<ItemRow> itemRows_;

    /** @brief The preview's rows with chips, roles' and channels' alike; and whether the chips are under the names now. */
    QVector<ChipFlow> chipFlows_;
    bool narrow_ = false;
    QString fileName_;
    QString serverName_;
    bool replaceAllowed_ = false;
    bool importing_ = false;
    bool filling_ = false;

    // What the last import made, for the last step's words.
    int doneRoles_ = 0;
    int doneCategories_ = 0;
    int doneChannels_ = 0;
    bool forumsPending_ = false;
    int reflexesSaved_ = 0;
    int reflexesFailed_ = 0;
    QStringList forumsSaved_;
    QStringList forumsFailed_;
    QStringList pagesSaved_;    ///< Roles channels whose pages were set up after an import.
    QStringList pagesFailed_;
};
