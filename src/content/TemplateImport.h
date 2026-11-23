/**
 * @file TemplateImport.h
 * @brief Reading a server template made in another app, and turning it into an import plan.
 * @author SashexSRB
 *
 * Two steps, with the owner in between:
 *
 *  1. read() takes the template JSON, untrusted, and makes a Draft: the
 *     roles, categories and channels it holds, in the order they are shown,
 *     each already given the SynapSYS kind it becomes. Kinds with no
 *     counterpart are left out and counted.
 *  2. The owner unticks what they do not want and changes channel kinds;
 *     plan() then turns what is left into a model::tmpl::Plan.
 *
 * The other app's permissions are a bitmask of its own. Those with a
 * counterpart here become it; content permissions follow from them per kind
 * of channel: in each channel, whoever may send messages there may also
 * create its items (posts, pages, list items, media), and whoever may manage
 * messages or threads there may manage them. Calendars follow the template's
 * own event permissions. @everyone never receives content permissions on the
 * role itself: its share becomes an overwrite on each channel, so channels
 * made later still start closed.
 *
 * Overwrites come out exactly equivalent. In both apps one set applies in a
 * channel: its category's while it follows it, else a full set of its own.
 * A category keeps its translated overwrites. A channel whose translated
 * overwrites say what its category's do, in everything its kind means,
 * follows the category; any other holds exactly its own. Overwrites for
 * single members are never carried over.
 *
 * SynapSYS writes templates of its own too: exportTemplate() saves a
 * server's roles, categories, channels, overwrites and forum settings as a
 * plan, marked as SynapSYS's, and read() takes that back as it is, with no
 * translating to do. A version 1 file laid a channel's overwrites on top of
 * its category's; read() folds the two into the channel's own set.
 */

#pragma once

#include "src/model/ChannelType.h"
#include "src/model/Role.h"
#include "src/model/Template.h"

#include <QJsonArray>
#include <QJsonObject>
#include <functional>
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

namespace synapsys::templates {

    /** @brief Largest template read, in bytes. */
    inline constexpr qint64 kMaxFileBytes = 2 * 1024 * 1024;

    /** @brief Most roles a template may hold, @everyone included. */
    inline constexpr int kMaxSourceRoles = 251;

    /** @brief Most categories and channels a template may hold, together. */
    inline constexpr int kMaxSourceChannels = 500;

    /** @brief Most overwrites one category or channel may carry. */
    inline constexpr int kMaxSourceOverwrites = 300;

    /** @brief Why a template was not read. */
    enum class ReadError {
        None,
        TooLarge,      ///< Over kMaxFileBytes.
        NotJson,       ///< Not JSON at all.
        NotATemplate,  ///< JSON, but not a template's shape.
        TooMany,       ///< More roles, channels or overwrites than a template can have.
    };

    /** @brief What a category or channel was in the template. */
    enum class SourceKind {
        Category,
        Text,
        Announcement,
        Forum,
        Media,
        Voice,
        Stage,
    };

    /** @brief One overwrite as the template has it: its role's id there, and its own bits. */
    struct SourceOverwrite {
        quint64 role = 0;
        quint64 allow = 0;
        quint64 deny = 0;
    };

    /** @brief A role of the template. */
    struct DraftRole {
        quint64 sourceId = 0;
        QString name;           ///< As it will be made: cleaned, shortened, and renamed if taken.
        QString sourceName;     ///< As the template has it.
        quint32 color = 0;
        bool hoist = false;
        bool mentionable = false;
        quint64 sourceBits = 0; ///< Its permissions in the template.
        quint64 nativeBits = 0; ///< In a SynapSYS template: its permissions, as they are here.
        QString nativeRef;      ///< In a SynapSYS template: the reference its overwrites and its reflexes name it by.
        bool renamed = false;   ///< Its name was taken here, so it got a number.
        bool include = true;
        bool divider = false;   ///< In a SynapSYS template: a divider.
        bool dividerLike = false; ///< From another app: a role drawn as a divider; see model::looksLikeDivider().
        QString dividerName;    ///< The name it takes if it becomes a divider: free here, like name.
        bool selfAssignable = false; ///< In a SynapSYS template: members may pick it on its Roles pages.
    };

    /** @brief A category or channel of the template. */
    struct DraftItem {
        quint64 sourceId = 0;
        SourceKind kind = SourceKind::Text;
        QString name;                     ///< As it will be made; a category's renamed if taken.
        QString sourceName;               ///< As the template has it.
        bool renamed = false;             ///< A category whose name was taken, so it got a number.
        model::ChannelType type = model::ChannelType::Text; ///< What a channel becomes; the owner may change it.
        model::ChannelType firstType = model::ChannelType::Text; ///< What it became before the owner had a say.
        int category = -1;                ///< A channel's category, as an index into Draft::items.
        bool include = true;
        bool synthetic = false;           ///< The category gathering channels that had none.
        QVector<SourceOverwrite> overwrites;
        QVector<model::tmpl::PlanOverwrite> nativeOverwrites; ///< In a SynapSYS template: its overwrites, by reference.
        bool nativeSynced = true;         ///< In a SynapSYS template: a channel that follows its category, listing none.
        QString guidelines;               ///< A forum's topic.
        QStringList tags;                 ///< A forum's tags, as named here.
        QString nativeRef;                ///< In a SynapSYS template: a channel's reference, as its reflexes name it.
        QJsonObject rolesPage;            ///< A Roles channel's page: {title?, description, groups}, its roles named by reference.

        /** @return Whether this is a category. */
        bool isCategory() const { return kind == SourceKind::Category; }
    };

    /** @brief A template as read, for the owner to look over. */
    struct Draft {
        QString name;                     ///< The template's name.
        quint64 everyoneId = 0;           ///< @everyone's id in the template, which its overwrites name it by.
        quint64 everyoneBits = 0;         ///< @everyone's permissions in the template.
        QVector<DraftRole> roles;         ///< Lowest first; @everyone is not among them.
        QVector<DraftItem> items;         ///< Each category followed by its channels, top to bottom.
        int skippedChannels = 0;          ///< Of kinds with no counterpart here.
        int memberOverwrites = 0;         ///< Overwrites for single members, which a template does not carry over.
        int shortenedNames = 0;           ///< Names cut to the length allowed here.
        bool pinKnown = false;            ///< Whether the template has pinning apart from managing messages.
        bool native = false;              ///< A SynapSYS template, whose permissions need no translating.
        std::optional<quint64> nativeEveryone; ///< In a SynapSYS template: @everyone's permissions, if it says.
        QVector<QJsonObject> reflexes;    ///< In a SynapSYS template: its reflexes, naming roles and channels by reference.
        QJsonArray values;                ///< And the saved values they use.

        /** @return How many channels (not categories) are included. */
        int includedChannels() const;

        /** @return How many categories are included. */
        int includedCategories() const;

        /** @return How many roles are included. */
        int includedRoles() const;

        /** @return How many roles are drawn as dividers; see DraftRole::dividerLike. */
        int dividerLikeRoles() const;
    };

    /** @brief What read() made of a template. */
    struct ReadResult {
        std::optional<Draft> draft;
        ReadError error = ReadError::None;
    };

    /**
     * @brief Reads a template.
     * @param json The file or pasted text.
     * @param takenRoleNames Role names this server has; a template role of the same name gets a number.
     * @param fallbackCategory Name of the category for channels that are in none.
     * @param takenCategoryNames Category names that stay on this server; a template category of the
     *        same name gets a number, as categories' names are unique.
     * @return The draft, or why there is none.
     */
    ReadResult read(const QByteArray& json, const QStringList& takenRoleNames, const QString& fallbackCategory,
                    const QStringList& takenCategoryNames = {});

    /** @brief What the plan is made for. */
    struct Options {
        model::tmpl::Mode mode = model::tmpl::Mode::Add;
        bool useEveryone = false;     ///< Whether @everyone takes the template's permissions.
        quint64 currentEveryone = 0;  ///< @everyone's permissions here now.
        bool dividers = true;         ///< Whether roles drawn as dividers become dividers.
    };

    /**
     * @brief The plan for what the draft still includes.
     *
     * Roles are "r<n>", categories "k<n>" and channels "c<n>", n being the
     * index into Draft::roles or Draft::items, so an answer's ids lead back.
     */
    model::tmpl::Plan plan(const Draft& draft, const Options& options);

    /** @return The reference plan() gives the role at @p index. */
    QString roleRef(int index);

    /**
     * @brief A Roles page of the template with the new roles' ids in place of its references.
     * @param page DraftItem::rolesPage.
     * @param roleId Given a reference, the role's id as the server made it; empty for one that was not made.
     * @return The page to save, roles that were not made left out, and groups left empty with them; empty
     *         when nothing is left.
     */
    QJsonObject rolesPageFor(const QJsonObject& page, const std::function<QString(const QString&)>& roleId);

    /** @return The reference plan() gives the category or channel at @p index. */
    QString itemRef(const Draft& draft, int index);

    /**
     * @brief The other app's server-wide permissions, as they are called here.
     * @param source The template's bits.
     * @param pinKnown Whether the template has pinning apart from managing messages.
     */
    quint64 serverPermissions(quint64 source, bool pinKnown);

    /** @brief The other app's channel permissions, as they are called here. */
    quint64 channelPermissions(quint64 source, bool pinKnown);

    /** @return What a role of the draft would hold here, server-wide, before content permissions. */
    quint64 rolePermissions(const Draft& draft, const DraftRole& role);

    /**
     * @brief What marks a SynapSYS template, and its version.
     *
     * Version 1 laid a channel's overwrites on its category's; version 2 has
     * each channel either follow its category ("synced") or hold its own set.
     */
    inline constexpr const char* kNativeFormat = "synapsys-template";
    inline constexpr int kNativeVersion = 2;

    /** @brief A server as its owner's client knows it, to be saved as a template. */
    struct ServerShape {
        struct Channel {
            quint64 id = 0;
            QString name;
            model::ChannelType type = model::ChannelType::Text;
            bool synced = true;      ///< Follows its category's overwrites.
            QVector<model::Overwrite> overwrites; ///< Its own set; empty while synced.
            QString guidelines;      ///< A forum's, unsealed.
            QStringList tags;        ///< A forum's tag names, unsealed.
            QJsonObject rolesPage;   ///< A Roles channel's page as the server sends it, roles by id; empty if none came.
        };
        struct Category {
            quint64 id = 0;
            QString name;
            QVector<model::Overwrite> overwrites;
            QVector<Channel> channels;
        };

        QString name;                         ///< The server's name, as the template's.
        QVector<model::RoleDef> roles;        ///< Every role, the built-in two among them.
        QVector<Category> categories;         ///< Top to bottom.
        QVector<QJsonObject> reflexes;        ///< Reflexes' definitions, with the server's ids.
        QJsonArray values;                    ///< Saved values' definitions: {key, kind, scope, min?, max?, start?}.
    };

    /**
     * @brief A reflex's definition with every role and channel it names put through @p role and @p channel.
     *
     * Ids become a template's references on export, and references the new ids on import. One a function
     * gives nothing for is left out of a list, or left empty where it stands alone, for the editor to ask.
     * Pictures and videos are left out: they open on their own server only.
     * @return nullopt when a list that named something would name nothing: empty means everyone or everywhere;
     *         also when a post would be left with nothing to say.
     */
    std::optional<QJsonObject> remapReflex(const QJsonObject& definition, const std::function<QString(const QString&)>& role,
                                           const std::function<QString(const QString&)>& channel);

    /** @brief Reflexes a template can carry at most, and saved values. */
    inline constexpr int kMaxTemplateReflexes = 50;
    inline constexpr int kMaxTemplateValues = 20;

    /**
     * @brief Saves a server as a SynapSYS template.
     *
     * Roles lowest first, the owner's left out and @everyone's permissions
     * kept apart; overwrites name roles by reference, and a channel lists
     * them only when it does not follow its category. Members' overwrites
     * stay behind: a template names nobody. Nothing anyone wrote goes into it
     * but forums' guidelines and tag names, and Roles channels' pages.
     *
     * @return The template, as JSON.
     */
    QByteArray exportTemplate(const ServerShape& shape);

    /** @brief What the preview warns about. */
    struct Facts {
        QStringList administrators;     ///< Included roles that carry Administrator.
        bool everyoneInvites = false;   ///< The template let @everyone make invites.
        quint64 everyoneWithheld = 0;   ///< What the template gave @everyone that it may never hold here.
        QStringList hiddenHistory;      ///< Included channels that hid older messages from someone.
        QStringList noCounterpart;      ///< Keys of notable permissions with nothing to become: manageServer, timeout,
                                        ///< nicknames, webhooks, voice.
    };

    /** @return What the preview warns about, for what is included. */
    Facts facts(const Draft& draft);

    /**
     * @return Whether someone with no role but @everyone may create items in
     *         the plan's channel @p ref, as the plan leaves things.
     */
    bool everyoneCreates(const model::tmpl::Plan& plan, const QString& ref, quint64 currentEveryone);
}
