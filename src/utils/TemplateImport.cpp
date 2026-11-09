#include "TemplateImport.h"

#include "src/model/Forum.h"
#include "src/model/RoleMenu.h"
#include "src/utils/TextSanitize.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QJsonObject>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace synapsys::templates {

using namespace synapsys::model;
namespace tmpl = synapsys::model::tmpl;

namespace {
    /** @brief The other app's permission bits that mean something here, or are worth a word. */
    namespace bit {
        constexpr quint64 CreateInvite      = 1ull << 0;
        constexpr quint64 Kick              = 1ull << 1;
        constexpr quint64 Ban               = 1ull << 2;
        constexpr quint64 Administrator     = 1ull << 3;
        constexpr quint64 ManageChannels    = 1ull << 4;
        constexpr quint64 ManageServer      = 1ull << 5;
        constexpr quint64 ViewAuditLog      = 1ull << 7;
        constexpr quint64 ViewChannel       = 1ull << 10;
        constexpr quint64 Send              = 1ull << 11;
        constexpr quint64 ManageMessages    = 1ull << 13;
        constexpr quint64 Attach            = 1ull << 15;
        constexpr quint64 ReadHistory       = 1ull << 16;
        constexpr quint64 MentionEveryone   = 1ull << 17;
        constexpr quint64 ManageNicknames   = 1ull << 27;
        constexpr quint64 ManageRoles       = 1ull << 28;
        constexpr quint64 ManageWebhooks    = 1ull << 29;
        constexpr quint64 ManageExpressions = 1ull << 30;
        constexpr quint64 ManageEvents      = 1ull << 33;
        constexpr quint64 ManageThreads     = 1ull << 34;
        constexpr quint64 Timeout           = 1ull << 40;
        constexpr quint64 CreateEvents      = 1ull << 44;
        constexpr quint64 Pin               = 1ull << 51;

        /** @brief Talking: priority, stream, connect, speak, mute, deafen, move, voice activity, asking to speak, sounds. */
        constexpr quint64 Voice = (1ull << 8) | (1ull << 9) | (1ull << 20) | (1ull << 21) | (1ull << 22) | (1ull << 23)
                                | (1ull << 24) | (1ull << 25) | (1ull << 32) | (1ull << 42) | (1ull << 45);
    }

    /** @brief The other app's kinds of channel. */
    namespace kind {
        constexpr int Text = 0;
        constexpr int Voice = 2;
        constexpr int Category = 4;
        constexpr int Announcement = 5;
        constexpr int Stage = 13;
        constexpr int Forum = 15;
        constexpr int Media = 16;
    }

    /** @return The template's bit that starts items in a channel of kind @p t; 0 for a kind without items. */
    quint64 createSource(ChannelType t) {
        switch (t) {
            case ChannelType::Announcements:
            case ChannelType::Forum:
            case ChannelType::Media:
            case ChannelType::List:
            case ChannelType::Docs:       return bit::Send;
            case ChannelType::Calendar:
            case ChannelType::Scheduling: return bit::CreateEvents;
            default:                      return 0;
        }
    }

    /** @return The template's bit that manages other people's items in a channel of kind @p t; 0 for none. */
    quint64 manageSource(ChannelType t) {
        switch (t) {
            case ChannelType::Announcements:
            case ChannelType::List:
            case ChannelType::Docs:       return bit::ManageMessages;
            case ChannelType::Forum:
            case ChannelType::Media:      return bit::ManageThreads;
            case ChannelType::Calendar:
            case ChannelType::Scheduling: return bit::ManageEvents;
            default:                      return 0;
        }
    }

    /** @return The content permissions @p source comes to in channels of the kinds in @p kinds (a mask of 1 << type). */
    quint64 contentFor(quint64 source, quint32 kinds) {
        quint64 out = 0;
        for (ChannelType t : allChannelTypes()) {
            if (!(kinds & (1u << static_cast<int>(t)))) continue;
            if (source & createSource(t)) out |= createPermission(t);
            if (source & manageSource(t)) out |= managePermission(t);
        }
        return out;
    }

    /** @return A whole number given as one or as decimal text, as ids and bitmasks come. */
    std::optional<quint64> numberOf(const QJsonValue& v) {
        if (v.isDouble()) {
            const double d = v.toDouble();
            if (d < 0 || d > 9007199254740991.0 || d != std::floor(d)) return std::nullopt;
            return static_cast<quint64>(d);
        }

        if (!v.isString()) return std::nullopt;
        const QString s = v.toString();
        if (s.isEmpty() || s.size() > 20) return std::nullopt;
        for (const QChar c : s)
            if (c < QLatin1Char('0') || c > QLatin1Char('9')) return std::nullopt;

        bool ok = false;
        const quint64 n = s.toULongLong(&ok);
        return ok ? std::optional<quint64>(n) : std::nullopt;
    }

    /**
     * @return @p text as the server will keep it: on one line, without controls or invisible format
     *         characters (bidirectional overrides, zero-width joiners), cut to @p max; counts a cut in @p shortened.
     */
    QString cleaned(const QString& text, int max, int& shortened) {
        QString out = synapsys::text::withoutControls(text).simplified();

        if (out.size() > max) {
            // Never half of a pair.
            int keep = max;
            if (out.at(keep - 1).isHighSurrogate()) --keep;
            out = out.left(keep).trimmed();
            ++shortened;
        }
        return out;
    }

    /** @return Whether the item at @p index is included, a channel only with its category. */
    bool included(const Draft& d, int index) {
        const DraftItem& item = d.items[index];
        if (!item.include) return false;
        return item.isCategory() || item.category < 0 || d.items[item.category].include;
    }

    /**
     * @return Whether two sets say the same about the same roles, in any order, looking only at the
     *         bits of @p meaningful: an entry that says nothing there is as good as none.
     */
    bool sameIn(const QVector<tmpl::PlanOverwrite>& a, const QVector<tmpl::PlanOverwrite>& b, quint64 meaningful) {
        const auto said = [meaningful](const QVector<tmpl::PlanOverwrite>& list) {
            QHash<QString, std::pair<quint64, quint64>> out;
            for (const tmpl::PlanOverwrite& w : list) {
                const quint64 allow = w.allow & meaningful;
                const quint64 deny = w.deny & meaningful;
                if (allow | deny) out.insert(w.role, { allow, deny });
            }
            return out;
        };
        return said(a) == said(b);
    }

    /**
     * @brief A version 1 channel's overwrites as a set of its own.
     *
     * Version 1 laid the channel's entries on its category's. Folded role by
     * role, bit by bit, the channel's winning: what it allows or denies
     * stands, and the category's says the rest.
     */
    QVector<tmpl::PlanOverwrite> folded(const QVector<tmpl::PlanOverwrite>& category, const QVector<tmpl::PlanOverwrite>& channel) {
        QHash<QString, tmpl::PlanOverwrite> own;
        for (const tmpl::PlanOverwrite& w : channel) own.insert(w.role, w);

        // The category's roles first, in its order, then those only the channel names.
        QVector<tmpl::PlanOverwrite> out;
        const auto add = [&](const QString& role, const tmpl::PlanOverwrite& c, const tmpl::PlanOverwrite& h) {
            const quint64 allow = (c.allow & ~h.deny) | h.allow;
            const quint64 deny = ((c.deny & ~h.allow) | h.deny) & ~allow;
            if (allow | deny) out.append({ role, allow, deny });
        };

        // A bit the channel's @everyone entry set was set for everyone, whatever the category's roles said.
        const tmpl::PlanOverwrite everyone = own.value(tmpl::everyoneRef());
        const quint64 shadowed = everyone.allow | everyone.deny;

        QSet<QString> seen;
        for (tmpl::PlanOverwrite c : category) {
            if (c.role != tmpl::everyoneRef()) {
                c.allow &= ~shadowed;
                c.deny &= ~shadowed;
            }
            add(c.role, c, own.value(c.role));
            seen.insert(c.role);
        }
        for (const tmpl::PlanOverwrite& h : channel)
            if (!seen.contains(h.role)) add(h.role, {}, h);
        return out;
    }

    /** @brief A channel as found, before it is sorted into place. */
    struct Found {
        DraftItem item;
        int sourceKind = 0;
        quint64 parent = 0;
        bool hasParent = false;
        int position = 0;
    };

    /** @brief The order a channel takes within its category: text-like before talking, then by position. */
    bool shownBefore(const Found& a, const Found& b) {
        const bool aTalks = a.sourceKind == kind::Voice || a.sourceKind == kind::Stage;
        const bool bTalks = b.sourceKind == kind::Voice || b.sourceKind == kind::Stage;
        if (aTalks != bTalks) return !aTalks;
        if (a.position != b.position) return a.position < b.position;
        return a.item.sourceId < b.item.sourceId;
    }

    /** @brief Gives each role a name it may have here: cleaned, shortened, and numbered where taken. */
    void freeRoleNames(QVector<DraftRole>& roles, const QStringList& takenRoleNames, int& shortened) {
        QSet<QString> taken;
        for (const QString& name : takenRoleNames) taken.insert(name.toCaseFolded());

        for (DraftRole& role : roles) {
            QString name = cleaned(role.sourceName, kRoleNameMaxLength, shortened);
            while (name.startsWith(QLatin1Char('@'))) name = name.mid(1).trimmed();
            if (name.isEmpty()) name = QStringLiteral("role");

            QString candidate = name;
            for (int n = 2; taken.contains(candidate.toCaseFolded()); ++n) {
                const QString suffix = QLatin1Char(' ') + QString::number(n);
                candidate = name.left(kRoleNameMaxLength - suffix.size()).trimmed() + suffix;
                role.renamed = true;
            }

            role.name = candidate;
            taken.insert(candidate.toCaseFolded());
        }
    }

    /**
     * @brief Finds the roles drawn as dividers and gives each the name it would have as one.
     *
     * Only roles that give nothing, here or in any channel: becoming a
     * divider then takes nothing from anyone. Each name is free among this
     * server's, the template's other roles' and each other's.
     */
    void findDividers(QVector<DraftRole>& roles, const QVector<DraftItem>& items, const QStringList& takenRoleNames, int& shortened) {
        QSet<quint64> named;
        for (const DraftItem& item : items)
            for (const SourceOverwrite& w : item.overwrites) named.insert(w.role);

        for (DraftRole& role : roles) {
            RoleDef shape;
            shape.name = role.sourceName;
            role.dividerLike = role.sourceBits == 0 && !named.contains(role.sourceId) && looksLikeDivider(shape);
        }

        QSet<QString> taken;
        for (const QString& name : takenRoleNames) taken.insert(name.toCaseFolded());
        for (const DraftRole& role : std::as_const(roles))
            if (!role.dividerLike) taken.insert(role.name.toCaseFolded());

        for (DraftRole& role : roles) {
            if (!role.dividerLike) continue;

            const QString name = cleaned(dividerNameFrom(role.sourceName), kRoleNameMaxLength, shortened);
            QString candidate = name;
            for (int n = 2; taken.contains(candidate.toCaseFolded()); ++n) {
                const QString suffix = QLatin1Char(' ') + QString::number(n);
                candidate = name.left(kRoleNameMaxLength - suffix.size()).trimmed() + suffix;
            }

            role.dividerName = candidate;
            taken.insert(candidate.toCaseFolded());
        }
    }

    /** @brief Gives each category a name of its own: of those that stay, and of each other. */
    void freeCategoryNames(QVector<DraftItem>& items, const QStringList& takenCategoryNames) {
        QSet<QString> taken(takenCategoryNames.cbegin(), takenCategoryNames.cend());
        for (DraftItem& item : items) {
            if (!item.isCategory()) continue;

            QString candidate = item.name;
            for (int n = 2; taken.contains(candidate); ++n) {
                const QString suffix = QLatin1Char(' ') + QString::number(n);
                candidate = item.name.left(tmpl::kMaxNameChars - suffix.size()).trimmed() + suffix;
                item.renamed = true;
            }

            item.name = candidate;
            taken.insert(candidate);
        }
    }

    /** @return A forum's tags as named here: its emoji first, where it has one of the plain ones. */
    QStringList tagsOf(const QJsonValue& value, int& shortened) {
        QStringList out;
        for (const QJsonValue& v : value.toArray()) {
            if (out.size() >= forum::kMaxTags) break;
            const QJsonObject t = v.toObject();

            QString name = t["name"].toString();
            const QString emoji = t["emoji_name"].toString();
            if (!emoji.isEmpty() && t["emoji_id"].isNull()) name = emoji + QLatin1Char(' ') + name;

            name = cleaned(name, forum::kMaxTagNameChars, shortened);
            if (!name.isEmpty()) out << name;
        }
        return out;
    }
}

// --- Reading ---------------------------------------------------------------------

namespace {
    /**
     * @brief Reads a SynapSYS template: a plan as the server takes one, checked as strictly, and its forums.
     * @param error Why there is no draft: TooMany for a version 1 file that folds into more overwrites
     *        than a plan may set, else NotATemplate.
     * @return The draft, or nothing for anything that is not one.
     */
    /**
     * @brief Puts a Roles page's role references through @p to; one it gives nothing for leaves the page, a group
     *        left with none goes, and an "up to" that no longer holds back becomes "any of them".
     * @param check Whether it must read as a page the server takes; roles named by reference never do.
     * @return The page, or empty when it is not one or nothing is left of it.
     */
    QJsonObject remapRolesPage(const QJsonObject& page, const std::function<QString(const QString&)>& to, bool check = true) {
        QJsonArray groups;
        for (const QJsonValue& gv : page.value("groups").toArray()) {
            QJsonObject group = gv.toObject();
            QJsonArray roles;
            for (const QJsonValue& rv : group.value("roles").toArray()) {
                QJsonObject role = rv.toObject();
                const QString id = to(role.value("id").toString());
                if (id.isEmpty()) continue;
                role["id"] = id;
                roles.append(role);
            }
            if (roles.isEmpty()) continue;
            group["roles"] = roles;
            if (group.value("mode").toString() == rolemenu::modeKey(rolemenu::Mode::UpTo) && group.value("max").toInt() >= roles.size()) {
                group["mode"] = rolemenu::modeKey(rolemenu::Mode::Many);
                group.remove("max");
            }
            groups.append(group);
        }
        if (groups.isEmpty()) return {};

        // Whole, as the server reads one, or not at all.
        QJsonObject out{ {"description", page.value("description")}, {"groups", groups} };
        if (page.contains("title")) out["title"] = page.value("title");
        if (!check) return out;
        QString error;
        RoleMenu::fromJson(out, error, [](QString t) { return synapsys::text::withoutControls(t).trimmed(); });
        return error.isEmpty() ? out : QJsonObject();
    }

    std::optional<Draft> readNative(const QJsonObject& top, const QStringList& takenRoleNames, const QStringList& takenCategoryNames,
                                    ReadError& error) {
        error = ReadError::NotATemplate;
        const QJsonValue versionValue = top["version"];
        const int version = versionValue.isDouble() ? versionValue.toInt() : 0;
        if ((version != 1 && version != kNativeVersion) || !top["plan"].isObject()) return std::nullopt;
        const auto plan = tmpl::Plan::fromJson(top["plan"].toObject());
        if (!plan) return std::nullopt;

        Draft d;
        d.native = true;
        d.pinKnown = true;
        d.name = cleaned(plan->name, tmpl::kMaxNameChars, d.shortenedNames);
        d.nativeEveryone = plan->everyone;

        // The roles its Roles pages let members pick: only everyday ones, as the server allows.
        QSet<QString> picks;
        for (const QJsonValue& v : top["picks"].toArray())
            if (v.isString() && picks.size() < rolemenu::kMaxRoles * rolemenu::kMaxGroups) picks.insert(v.toString());

        for (int i = 0; i < plan->roles.size(); ++i) {
            const tmpl::PlanRole& r = plan->roles[i];
            DraftRole role;
            role.sourceId = static_cast<quint64>(i);
            role.sourceName = r.name;
            role.color = r.color;
            role.hoist = r.hoist;
            role.mentionable = r.mentionable;
            role.nativeBits = r.permissions;
            role.nativeRef = r.ref;
            role.divider = r.divider;
            role.selfAssignable = picks.contains(r.ref) && !r.divider && everydayOnly(r.permissions);
            d.roles.append(role);
        }
        freeRoleNames(d.roles, takenRoleNames, d.shortenedNames);

        // Each category followed by its channels, in the plan's order.
        const QJsonObject forums = top["forums"].toObject();
        const QJsonObject rolesPages = top["rolesPages"].toObject();
        QSet<QString> roleRefs;
        for (const tmpl::PlanRole& r : plan->roles)
            if (!r.divider) roleRefs.insert(r.ref);
        int shortened = 0;
        int overwrites = 0;
        for (const tmpl::PlanCategory& c : plan->categories) {
            DraftItem category;
            category.kind = SourceKind::Category;
            category.sourceName = c.name;
            category.name = cleaned(c.name, tmpl::kMaxNameChars, d.shortenedNames);
            category.nativeOverwrites = c.overwrites;
            category.nativeRef = c.ref;
            overwrites += c.overwrites.size();
            d.items.append(category);
            const int categoryIndex = d.items.size() - 1;

            for (const tmpl::PlanChannel& ch : plan->channels) {
                if (ch.category != c.ref) continue;

                DraftItem channel;
                channel.kind = SourceKind::Text;
                channel.sourceName = ch.name;
                channel.name = cleaned(ch.name, tmpl::kMaxNameChars, d.shortenedNames);
                channel.type = ch.type;
                channel.firstType = ch.type;
                channel.category = categoryIndex;
                channel.nativeRef = ch.ref;

                // Version 1: a channel saying nothing followed its category; one saying
                // something had it laid on the category's, which now makes a set of its own.
                if (version == 1) {
                    channel.nativeSynced = ch.overwrites.isEmpty();
                    if (!channel.nativeSynced) channel.nativeOverwrites = folded(c.overwrites, ch.overwrites);
                } else {
                    channel.nativeSynced = ch.synced;
                    channel.nativeOverwrites = ch.overwrites;
                }

                // Folding can only add; no more than a plan may set.
                overwrites += channel.nativeOverwrites.size();
                if (overwrites > tmpl::kMaxPlanOverwrites) {
                    error = ReadError::TooMany;
                    return std::nullopt;
                }

                const QJsonObject forum = forums.value(ch.ref).toObject();
                if (ch.type == ChannelType::Forum && !forum.isEmpty()) {
                    channel.guidelines = forum["guidelines"].toString().trimmed().left(forum::kMaxGuidelinesChars);
                    for (const QJsonValue& tag : forum["tags"].toArray()) {
                        if (channel.tags.size() >= forum::kMaxTags) break;
                        const QString name = cleaned(tag.toString(), forum::kMaxTagNameChars, shortened);
                        if (!name.isEmpty()) channel.tags << name;
                    }
                }
                // A Roles page names roles by reference: kept as it is, once it reads as a page and names only the template's roles.
                if (ch.type == ChannelType::Roles && rolesPages.value(ch.ref).isObject()) {
                    const QJsonObject page = rolesPages.value(ch.ref).toObject();
                    int n = 0;
                    QHash<QString, QString> asNumbers;
                    const QJsonObject checked = remapRolesPage(page, [&](const QString& ref) {
                        if (!roleRefs.contains(ref)) return QString();
                        if (!asNumbers.contains(ref)) asNumbers.insert(ref, QString::number(++n));
                        return asNumbers.value(ref);
                    });
                    if (!checked.isEmpty())
                        channel.rolesPage = remapRolesPage(page, [&](const QString& ref) { return roleRefs.contains(ref) ? ref : QString(); }, false);
                }
                d.items.append(channel);
            }
        }

        freeCategoryNames(d.items, takenCategoryNames);

        // Its reflexes and the saved values they use, as they are: the server reads each one whole when it is saved.
        for (const QJsonValue& v : top["reflexes"].toArray()) {
            if (d.reflexes.size() >= kMaxTemplateReflexes) break;
            if (v.isObject()) d.reflexes.append(v.toObject());
        }
        for (const QJsonValue& v : top["values"].toArray()) {
            if (d.values.size() >= kMaxTemplateValues) break;
            if (v.isObject()) d.values.append(v);
        }

        error = ReadError::None;
        return d;
    }
}

int Draft::includedChannels() const {
    int n = 0;
    for (int i = 0; i < items.size(); ++i)
        if (!items[i].isCategory() && included(*this, i)) ++n;
    return n;
}

int Draft::includedCategories() const {
    int n = 0;
    for (int i = 0; i < items.size(); ++i)
        if (items[i].isCategory() && included(*this, i)) ++n;
    return n;
}

int Draft::dividerLikeRoles() const {
    return static_cast<int>(std::count_if(roles.cbegin(), roles.cend(), [](const DraftRole& r) { return r.dividerLike; }));
}

int Draft::includedRoles() const {
    return static_cast<int>(std::count_if(roles.cbegin(), roles.cend(), [](const DraftRole& r) { return r.include; }));
}

ReadResult read(const QByteArray& json, const QStringList& takenRoleNames, const QString& fallbackCategory,
                const QStringList& takenCategoryNames) {
    ReadResult result;
    const auto refuse = [&](ReadError error) {
        result.error = error;
        return result;
    };

    if (json.size() > kMaxFileBytes) return refuse(ReadError::TooLarge);

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError) return refuse(ReadError::NotJson);
    if (!doc.isObject()) return refuse(ReadError::NotATemplate);

    const QJsonObject top = doc.object();
    if (top["format"].toString() == QLatin1String(kNativeFormat)) {
        result.draft = readNative(top, takenRoleNames, takenCategoryNames, result.error);
        return result;
    }

    // A template wraps the server it was made from; a server alone is read the same.
    const QJsonObject server = top["serialized_source_guild"].isObject() ? top["serialized_source_guild"].toObject() : top;
    if (!server["roles"].isArray() || !server["channels"].isArray()) return refuse(ReadError::NotATemplate);

    const QJsonArray roleList = server["roles"].toArray();
    const QJsonArray channelList = server["channels"].toArray();
    if (roleList.size() > kMaxSourceRoles || channelList.size() > kMaxSourceChannels) return refuse(ReadError::TooMany);

    Draft d;
    int ignored = 0;
    d.name = cleaned(top["name"].isString() ? top["name"].toString() : server["name"].toString(), tmpl::kMaxNameChars, ignored);

    // --- Roles: @everyone apart, the rest lowest first ---
    QSet<quint64> roleIds;
    bool everyoneFound = false;
    bool positioned = true;
    QHash<quint64, int> positions;
    for (const QJsonValue& v : roleList) {
        if (!v.isObject()) return refuse(ReadError::NotATemplate);
        const QJsonObject o = v.toObject();

        const auto id = numberOf(o["id"]);
        const auto bits = numberOf(o["permissions"]);
        if (!id || !bits || roleIds.contains(*id) || !o["name"].isString()) return refuse(ReadError::NotATemplate);
        roleIds.insert(*id);

        const QString name = o["name"].toString();
        if (!everyoneFound && (*id == 0 || name == QLatin1String("@everyone"))) {
            everyoneFound = true;
            d.everyoneId = *id;
            d.everyoneBits = *bits;
            continue;
        }

        DraftRole role;
        role.sourceId = *id;
        role.sourceName = name;
        role.color = o["color"].isDouble() ? static_cast<quint32>(o["color"].toInteger()) & 0xFFFFFF : 0;
        role.hoist = o["hoist"].toBool();
        role.mentionable = o["mentionable"].toBool();
        role.sourceBits = *bits;
        d.roles.append(role);

        if (o["position"].isDouble()) positions.insert(*id, o["position"].toInt());
        else positioned = false;
    }
    if (!everyoneFound) return refuse(ReadError::NotATemplate);

    // A template lists its roles lowest first; a server says so with positions.
    if (positioned)
        std::stable_sort(d.roles.begin(), d.roles.end(), [&](const DraftRole& a, const DraftRole& b) {
            return positions.value(a.sourceId) < positions.value(b.sourceId);
        });

    // Names as they may be here, each one free: this server's and the template's own.
    freeRoleNames(d.roles, takenRoleNames, d.shortenedNames);

    // --- Categories and channels ---
    QSet<quint64> channelIds;
    QVector<Found> categories;
    QVector<Found> channels;
    for (const QJsonValue& v : channelList) {
        if (!v.isObject()) return refuse(ReadError::NotATemplate);
        const QJsonObject o = v.toObject();

        const auto id = numberOf(o["id"]);
        if (!id || channelIds.contains(*id) || !o["type"].isDouble() || !o["name"].isString()) return refuse(ReadError::NotATemplate);
        channelIds.insert(*id);

        Found f;
        f.item.sourceId = *id;
        f.sourceKind = o["type"].toInt(-1);
        f.position = o["position"].toInt();
        if (const auto parent = numberOf(o["parent_id"])) {
            f.parent = *parent;
            f.hasParent = true;
        }

        switch (f.sourceKind) {
            case kind::Category:     f.item.kind = SourceKind::Category;                                              break;
            case kind::Text:         f.item.kind = SourceKind::Text;         f.item.type = ChannelType::Text;          break;
            case kind::Announcement: f.item.kind = SourceKind::Announcement; f.item.type = ChannelType::Announcements; break;
            case kind::Forum:        f.item.kind = SourceKind::Forum;        f.item.type = ChannelType::Forum;         break;
            case kind::Media:        f.item.kind = SourceKind::Media;        f.item.type = ChannelType::Media;         break;
            case kind::Voice:        f.item.kind = SourceKind::Voice;        f.item.type = ChannelType::Voice;         break;
            case kind::Stage:        f.item.kind = SourceKind::Stage;        f.item.type = ChannelType::Voice;         break;
            default:
                ++d.skippedChannels;
                continue;
        }
        f.item.firstType = f.item.type;

        f.item.sourceName = o["name"].toString();
        f.item.name = cleaned(f.item.sourceName, tmpl::kMaxNameChars, d.shortenedNames);
        if (f.item.name.isEmpty()) f.item.name = QStringLiteral("channel");

        const QJsonValue overwrites = o["permission_overwrites"];
        if (!overwrites.isUndefined() && !overwrites.isNull() && !overwrites.isArray()) return refuse(ReadError::NotATemplate);
        if (overwrites.toArray().size() > kMaxSourceOverwrites) return refuse(ReadError::TooMany);

        for (const QJsonValue& wv : overwrites.toArray()) {
            const QJsonObject w = wv.toObject();
            const auto role = numberOf(w["id"]);
            const auto allow = numberOf(w["allow"]);
            const auto deny = numberOf(w["deny"]);
            if (!wv.isObject() || !role || !allow || !deny) return refuse(ReadError::NotATemplate);

            // Single members: a template carries none over, and nobody here is them.
            const QJsonValue type = w["type"];
            if (type.toInt(0) == 1 || type.toString() == QLatin1String("member")) {
                ++d.memberOverwrites;
                continue;
            }

            // A role the template does not have says nothing about anyone.
            if (*role != d.everyoneId && !roleIds.contains(*role)) continue;
            f.item.overwrites.append({ *role, *allow, *deny });
        }

        if (f.item.kind == SourceKind::Forum) {
            f.item.guidelines = o["topic"].toString().trimmed().left(forum::kMaxGuidelinesChars);
            f.item.tags = tagsOf(o["available_tags"], d.shortenedNames);
        }

        if (f.item.isCategory()) categories.append(f);
        else channels.append(f);
    }

    const auto categoryOrder = [](const Found& a, const Found& b) {
        return a.position != b.position ? a.position < b.position : a.item.sourceId < b.item.sourceId;
    };
    std::sort(categories.begin(), categories.end(), categoryOrder);
    std::sort(channels.begin(), channels.end(), shownBefore);

    QSet<quint64> categoryIds;
    for (const Found& c : std::as_const(categories)) categoryIds.insert(c.item.sourceId);

    // Channels in no category are shown above every category, gathered into one.
    const auto placeChannels = [&](int categoryIndex, std::optional<quint64> parent) {
        for (const Found& f : std::as_const(channels)) {
            const bool inNone = !f.hasParent || !categoryIds.contains(f.parent);
            if (parent ? (inNone || f.parent != *parent) : !inNone) continue;

            DraftItem item = f.item;
            item.category = categoryIndex;
            d.items.append(item);
        }
    };

    const bool loose = std::any_of(channels.cbegin(), channels.cend(), [&](const Found& f) {
        return !f.hasParent || !categoryIds.contains(f.parent);
    });
    if (loose) {
        DraftItem gathered;
        gathered.kind = SourceKind::Category;
        gathered.name = fallbackCategory;
        gathered.sourceName = fallbackCategory;
        gathered.synthetic = true;
        d.items.append(gathered);
        placeChannels(d.items.size() - 1, std::nullopt);
    }

    for (const Found& c : std::as_const(categories)) {
        d.items.append(c.item);
        placeChannels(d.items.size() - 1, c.item.sourceId);
    }

    // A category's name is its own on the server.
    freeCategoryNames(d.items, takenCategoryNames);

    // Roles drawn as dividers, which can become real ones.
    findDividers(d.roles, d.items, takenRoleNames, d.shortenedNames);

    // Pinning used to come with managing messages; a template that never mentions it is from then.
    d.pinKnown = (d.everyoneBits & bit::Pin) != 0;
    for (const DraftRole& r : std::as_const(d.roles)) d.pinKnown = d.pinKnown || (r.sourceBits & bit::Pin);
    for (const DraftItem& item : std::as_const(d.items))
        for (const SourceOverwrite& w : item.overwrites) d.pinKnown = d.pinKnown || ((w.allow | w.deny) & bit::Pin);

    result.draft = d;
    return result;
}

// --- Translating -------------------------------------------------------------------

quint64 channelPermissions(quint64 source, bool pinKnown) {
    quint64 out = 0;
    if (source & bit::ViewChannel)     out |= ViewChannel;
    if (source & bit::Send)            out |= SendMessages;
    if (source & bit::Attach)          out |= AttachFiles;
    if (source & bit::MentionEveryone) out |= MentionEveryone;
    if (source & bit::ManageMessages)  out |= ManageMessages;
    if (source & (pinKnown ? bit::Pin : bit::ManageMessages)) out |= PinMessages;
    return out;
}

quint64 serverPermissions(quint64 source, bool pinKnown) {
    quint64 out = channelPermissions(source, pinKnown);
    if (source & bit::Administrator)     out |= Administrator;
    if (source & bit::CreateInvite)      out |= CreateInvites;
    if (source & bit::Kick)              out |= KickMembers;
    if (source & bit::Ban)               out |= BanMembers;
    if (source & bit::ManageChannels)    out |= ManageChannels;
    if (source & bit::ViewAuditLog)      out |= ViewAuditLog;
    if (source & bit::ManageRoles)       out |= ManageRoles | ManagePermissions;
    if (source & bit::ManageExpressions) out |= ManageExpressions;
    if (source & bit::Timeout)           out |= TimeoutMembers;
    return out;
}

quint64 rolePermissions(const Draft& draft, const DraftRole& role) {
    return draft.native ? role.nativeBits & kAllPermissions : serverPermissions(role.sourceBits, draft.pinKnown);
}

QString roleRef(int index) {
    return QLatin1Char('r') + QString::number(index);
}

QJsonObject rolesPageFor(const QJsonObject& page, const std::function<QString(const QString&)>& roleId) {
    return remapRolesPage(page, roleId);
}

QString itemRef(const Draft& draft, int index) {
    return (draft.items[index].isCategory() ? QLatin1Char('k') : QLatin1Char('c')) + QString::number(index);
}

namespace {
    /** @brief The plan for a SynapSYS template: as it was saved, less what is unticked. */
    tmpl::Plan nativePlan(const Draft& d, const Options& options) {
        tmpl::Plan p;
        p.name = d.name;
        p.mode = options.mode;

        QHash<QString, QString> refOf;
        for (int i = 0; i < d.roles.size(); ++i) {
            const DraftRole& r = d.roles[i];
            if (!r.include) continue;

            // A divider is only its name, and no overwrite may name it.
            if (r.divider) {
                p.roles.append({ roleRef(i), r.name, 0, false, false, 0, true });
                continue;
            }

            p.roles.append({ roleRef(i), r.name, r.color, r.hoist, r.mentionable, r.nativeBits & kAllPermissions });
            refOf.insert(r.nativeRef, roleRef(i));
        }

        if (options.useEveryone && d.nativeEveryone) p.everyone = *d.nativeEveryone & kAllPermissions & ~kNeverOnEveryone;

        // Overwrites as saved, for the roles that come along.
        const auto kept = [&](const QVector<tmpl::PlanOverwrite>& list) {
            QVector<tmpl::PlanOverwrite> out;
            for (const tmpl::PlanOverwrite& w : list) {
                const QString ref = w.role == tmpl::everyoneRef() ? w.role : refOf.value(w.role);
                const quint64 allow = w.allow & kChannelPermissions;
                const quint64 deny = w.deny & kChannelPermissions & ~allow;
                if (!ref.isEmpty() && (allow | deny)) out.append({ ref, allow, deny });
            }
            return out;
        };

        for (int i = 0; i < d.items.size(); ++i) {
            const DraftItem& item = d.items[i];
            if (!included(d, i)) continue;
            if (item.isCategory()) {
                p.categories.append({ itemRef(d, i), item.name, kept(item.nativeOverwrites) });
                continue;
            }

            // Following its category, or exactly its own set, as saved.
            const QVector<tmpl::PlanOverwrite> own = item.nativeSynced ? QVector<tmpl::PlanOverwrite>() : kept(item.nativeOverwrites);
            p.channels.append({ itemRef(d, i), itemRef(d, item.category), item.name, item.type, own, item.nativeSynced });
        }
        return p;
    }
}

tmpl::Plan plan(const Draft& d, const Options& options) {
    if (d.native) return nativePlan(d, options);

    tmpl::Plan p;
    p.name = d.name;
    p.mode = options.mode;

    // The kinds of channel there will be: roles get content permissions for those.
    quint32 kinds = 0;
    for (int i = 0; i < d.items.size(); ++i)
        if (!d.items[i].isCategory() && included(d, i)) kinds |= 1u << static_cast<int>(d.items[i].type);

    QHash<quint64, QString> refOf;
    for (int i = 0; i < d.roles.size(); ++i) {
        const DraftRole& r = d.roles[i];
        if (!r.include) continue;

        // A role drawn as a divider becomes one: no overwrite names it, and it gives nothing.
        if (r.dividerLike && options.dividers) {
            p.roles.append({ roleRef(i), r.dividerName, 0, false, false, 0, true });
            continue;
        }

        tmpl::PlanRole role;
        role.ref = roleRef(i);
        role.name = r.name;
        role.color = r.color;
        role.hoist = r.hoist;
        role.mentionable = r.mentionable;
        role.permissions = serverPermissions(r.sourceBits, d.pinKnown) | contentFor(r.sourceBits, kinds);
        p.roles.append(role);
        refOf.insert(r.sourceId, role.ref);
    }

    // @everyone keeps no content permissions of its own, nor what it may never hold, nor
    // making invites: an invite here makes an account.
    if (options.useEveryone)
        p.everyone = serverPermissions(d.everyoneBits, d.pinKnown) & ~(kNeverOnEveryone | CreateInvites | kContentPermissions);

    const auto translate = [&](const QVector<SourceOverwrite>& list, std::optional<ChannelType> type) {
        QVector<tmpl::PlanOverwrite> out;
        for (const SourceOverwrite& w : list) {
            const QString ref = w.role == d.everyoneId ? tmpl::everyoneRef() : refOf.value(w.role);
            if (ref.isEmpty()) continue;

            const quint32 here = type ? 1u << static_cast<int>(*type) : 0;
            const quint64 allow = channelPermissions(w.allow, d.pinKnown) | contentFor(w.allow, here);
            // Where both are said, allowing wins, as it does there.
            const quint64 deny = (channelPermissions(w.deny, d.pinKnown) | contentFor(w.deny, here)) & ~allow;
            if (allow | deny) out.append({ ref, allow, deny });
        }
        return out;
    };

    // What @everyone could do in a channel of the template becomes an overwrite here.
    const auto everyoneShare = [&](const QVector<SourceOverwrite>& list, ChannelType type, QVector<tmpl::PlanOverwrite>& out) {
        quint64 add = 0;
        const std::pair<quint64, quint64> pairs[] = { { createSource(type), createPermission(type) },
                                                      { manageSource(type), managePermission(type) } };
        for (const auto& [source, target] : pairs) {
            if (!source || !target) continue;

            // Sending is judged by the @everyone that will be in effect; the rest by the template's.
            bool held = source == bit::Send && !options.useEveryone ? (options.currentEveryone & SendMessages) != 0
                                                                     : (d.everyoneBits & (source | bit::Administrator)) != 0;
            for (const SourceOverwrite& w : list) {
                if (w.role != d.everyoneId) continue;
                if (w.deny & source) held = false;
                if (w.allow & source) held = true;
            }
            if (held) add |= target;
        }
        if (!add) return;

        for (tmpl::PlanOverwrite& w : out)
            if (w.role == tmpl::everyoneRef()) {
                w.allow |= add;
                w.deny &= ~add;
                return;
            }
        out.append({ tmpl::everyoneRef(), add, 0 });
    };

    for (int ci = 0; ci < d.items.size(); ++ci) {
        const DraftItem& category = d.items[ci];
        if (!category.isCategory() || !included(d, ci)) continue;

        const QVector<tmpl::PlanOverwrite> shared = category.synthetic ? QVector<tmpl::PlanOverwrite>() : translate(category.overwrites, std::nullopt);
        p.categories.append({ itemRef(d, ci), category.name, shared });

        for (int i = ci + 1; i < d.items.size() && !d.items[i].isCategory(); ++i) {
            if (!included(d, i)) continue;
            const DraftItem& channel = d.items[i];

            QVector<tmpl::PlanOverwrite> own = translate(channel.overwrites, channel.type);
            everyoneShare(channel.overwrites, channel.type, own);

            // It follows its category where the two say the same in everything its kind
            // means; otherwise it holds exactly what it says, and nothing of the category's.
            const bool synced = sameIn(own, shared, permissionsIn(channel.type, kChannelPermissions));
            p.channels.append({ itemRef(d, i), itemRef(d, ci), channel.name, channel.type,
                                synced ? QVector<tmpl::PlanOverwrite>() : own, synced });
        }
    }

    return p;
}

// --- For the preview ---------------------------------------------------------------

Facts facts(const Draft& d) {
    Facts f;

    // A SynapSYS template has nothing to translate; only what it hands out is worth a word.
    if (d.native) {
        for (const DraftRole& r : d.roles)
            if (r.include && (r.nativeBits & Administrator)) f.administrators << r.name;
        return f;
    }

    quint64 used = d.everyoneBits;

    for (const DraftRole& r : d.roles) {
        if (!r.include) continue;
        used |= r.sourceBits;
        if (r.sourceBits & bit::Administrator) f.administrators << r.name;
    }

    f.everyoneInvites = (d.everyoneBits & bit::CreateInvite) != 0;
    f.everyoneWithheld = serverPermissions(d.everyoneBits, d.pinKnown) & kNeverOnEveryone;

    for (int i = 0; i < d.items.size(); ++i) {
        const DraftItem& item = d.items[i];
        if (!included(d, i)) continue;

        bool everyoneReads = (d.everyoneBits & (bit::ReadHistory | bit::Administrator)) != 0;
        bool someoneDenied = false;
        for (const SourceOverwrite& w : item.overwrites) {
            used |= w.allow;
            if (w.role == d.everyoneId) {
                if (w.deny & bit::ReadHistory) everyoneReads = false;
                if (w.allow & bit::ReadHistory) everyoneReads = true;
            } else if (w.deny & bit::ReadHistory) {
                someoneDenied = true;
            }
        }

        // Talking keeps no history to hide.
        const bool talks = item.kind == SourceKind::Voice || item.kind == SourceKind::Stage;
        if (!item.isCategory() && !talks && (!everyoneReads || someoneDenied)) f.hiddenHistory << item.name;
    }

    if (used & bit::ManageServer)    f.noCounterpart << QStringLiteral("manageServer");
    if (used & bit::ManageNicknames) f.noCounterpart << QStringLiteral("nicknames");
    if (used & bit::ManageWebhooks)  f.noCounterpart << QStringLiteral("webhooks");
    if (used & bit::Voice)           f.noCounterpart << QStringLiteral("voice");
    return f;
}

bool everyoneCreates(const tmpl::Plan& plan, const QString& ref, quint64 currentEveryone) {
    const auto channel = std::find_if(plan.channels.cbegin(), plan.channels.cend(), [&](const tmpl::PlanChannel& c) { return c.ref == ref; });
    if (channel == plan.channels.cend()) return false;

    const quint64 wanted = createPermission(channel->type);
    if (!wanted) return false;

    // The one set that applies there: its category's while it follows it, else its own.
    QVector<tmpl::PlanOverwrite> applies = channel->overwrites;
    if (channel->synced) {
        applies.clear();
        for (const tmpl::PlanCategory& c : plan.categories)
            if (c.ref == channel->category) applies = c.overwrites;
    }

    // Someone holding no role: only @everyone and its entry count.
    RoleDef everyone = everyoneRole();
    everyone.permissions = plan.everyone.value_or(currentEveryone);

    QVector<Overwrite> everyoneOnly;
    for (const tmpl::PlanOverwrite& w : applies)
        if (w.role == tmpl::everyoneRef()) everyoneOnly.append({ kEveryoneRoleId, w.allow, w.deny });

    const quint64 held = model::channelPermissions({ everyone }, {}, false, 0, everyoneOnly);
    return (held & ViewChannel) && (held & wanted);
}

// --- Saving -----------------------------------------------------------------------

std::optional<QJsonObject> remapReflex(const QJsonObject& definition, const std::function<QString(const QString&)>& role,
                                       const std::function<QString(const QString&)>& channel) {
    // Channel links in its words, {channel:<id or reference>}, gone when the channel does not come along. Read as
    // the server reads a template: "{{" and "}}" are braces, and a link is a whole value, never one made of pieces.
    static const QRegularExpression link(QStringLiteral("\\Achannel:([A-Za-z0-9]{1,24})\\z"));
    const auto words = [&](const QString& text) {
        // Past the last '}' no '{' closes: not searched for again, so a long text of '{' alone stays one pass.
        const qsizetype lastClose = text.lastIndexOf(QLatin1Char('}'));
        QString out;
        for (int i = 0; i < text.size(); ++i) {
            const QChar c = text.at(i);
            if ((c == QLatin1Char('{') || c == QLatin1Char('}')) && i + 1 < text.size() && text.at(i + 1) == c) {
                out += c;
                out += c;
                ++i;
                continue;
            }
            const int close = c == QLatin1Char('{') && i < lastClose ? int(text.indexOf(QLatin1Char('}'), i + 1)) : -1;
            if (close < 0) {
                out += c;
                continue;
            }
            const QString value = text.mid(i + 1, close - i - 1);
            if (const auto m = link.match(value); m.hasMatch()) {
                const QString to = channel(m.captured(1));
                if (!to.isEmpty()) out += QStringLiteral("{channel:%1}").arg(to);
            } else {
                out += text.mid(i, close - i + 1);
            }
            i = close;
        }
        return out;
    };

    // A list that named something and names nothing now would mean everyone or everywhere: such a reflex stays behind.
    bool widened = false;
    const auto list = [&](const QJsonValue& v, const std::function<QString(const QString&)>& map) {
        QJsonArray out;
        for (const QJsonValue& id : v.toArray())
            if (const QString to = map(id.toString()); !to.isEmpty()) out.append(to);
        widened = widened || (out.isEmpty() && !v.toArray().isEmpty());
        return out;
    };

    // Pictures and videos never travel: their keys open files on this server only. A post that said nothing else
    // would say nothing at all, so such a reflex stays behind too.
    bool emptied = false;

    // Everything the definition holds, at any depth: "role", "roles" and a dropdown's "who", "channel" and "channels",
    // and every text.
    std::function<QJsonValue(const QJsonValue&)> walk = [&](const QJsonValue& v) -> QJsonValue {
        if (v.isString()) return words(v.toString());
        if (v.isArray()) {
            QJsonArray out;
            for (const QJsonValue& e : v.toArray()) out.append(walk(e));
            return out;
        }
        if (!v.isObject()) return v;
        QJsonObject out;
        const QJsonObject o = v.toObject();
        if (o.contains(QLatin1String("media"))) {
            const bool words = !o.value(QLatin1String("text")).toString().trimmed().isEmpty()
                            || o.contains(QLatin1String("choices")) || o.value(QLatin1String("style")) == QLatin1String("card");
            emptied = emptied || !words;
        }
        for (auto it = o.begin(); it != o.end(); ++it) {
            if (it.key() == QLatin1String("media")) continue;
            if (it.key() == QLatin1String("role") && it->isString()) out[it.key()] = role(it->toString());
            else if ((it.key() == QLatin1String("roles") || it.key() == QLatin1String("who")) && it->isArray()) out[it.key()] = list(*it, role);
            else if (it.key() == QLatin1String("channel") && it->isString()) out[it.key()] = channel(it->toString());
            else if (it.key() == QLatin1String("category") && it->isString()) {
                // Where a Create channel step makes its channels: a category that does not come along leaves the reflex behind.
                const QString to = channel(it->toString());
                widened = widened || to.isEmpty();
                out[it.key()] = to;
            }
            else if (it.key() == QLatin1String("channels") && it->isArray()) out[it.key()] = list(*it, channel);
            else out[it.key()] = walk(*it);
        }
        return out;
    };
    const QJsonObject out = walk(definition).toObject();
    if (widened || emptied) return std::nullopt;
    return out;
}

QByteArray exportTemplate(const ServerShape& shape) {
    tmpl::Plan plan;
    plan.name = shape.name.left(tmpl::kMaxNameChars);

    // Roles lowest first; the owner's is nobody's to hand on.
    QVector<RoleDef> roles;
    for (const RoleDef& r : shape.roles) {
        if (r.isEveryone()) plan.everyone = r.permissions & kAllPermissions & ~kNeverOnEveryone;
        else if (!r.isOwner()) roles.append(r);
    }
    std::sort(roles.begin(), roles.end(), [](const RoleDef& a, const RoleDef& b) { return a.position < b.position; });

    QHash<quint64, QString> refOf{ { kEveryoneRoleId, tmpl::everyoneRef() } };
    for (int i = 0; i < roles.size(); ++i) {
        const RoleDef& r = roles[i];
        if (r.divider) {
            plan.roles.append({ roleRef(i), r.name, 0, false, false, 0, true });
            continue;
        }

        plan.roles.append({ roleRef(i), r.name, r.color & 0xFFFFFF, r.hoist, r.mentionable, r.permissions & kAllPermissions });
        refOf.insert(r.id, roleRef(i));
    }

    // Roles only: a template names nobody, so members' entries stay behind.
    const auto byRef = [&](const QVector<Overwrite>& list) {
        QVector<tmpl::PlanOverwrite> out;
        for (const Overwrite& w : list) {
            const QString ref = w.member ? QString() : refOf.value(w.id);
            const quint64 allow = w.allow & kChannelPermissions;
            const quint64 deny = w.deny & kChannelPermissions & ~allow;
            if (!ref.isEmpty() && (allow | deny)) out.append({ ref, allow, deny });
        }
        return out;
    };

    // The roles members may pick, and each Roles page with its roles by reference.
    QJsonArray picks;
    for (const RoleDef& r : std::as_const(roles))
        if (r.selfAssignable && !r.divider && refOf.contains(r.id)) picks.append(refOf.value(r.id));
    QJsonObject rolesPages;

    QJsonObject forums;
    QHash<QString, QString> refOfChannel;   // a channel's id → its reference, for the reflexes
    int n = 0;
    for (const ServerShape::Category& c : shape.categories) {
        const QString categoryRef = QLatin1Char('k') + QString::number(n++);
        plan.categories.append({ categoryRef, c.name, byRef(c.overwrites) });
        refOfChannel.insert(QString::number(c.id), categoryRef);

        for (const ServerShape::Channel& ch : c.channels) {
            const QString channelRef = QLatin1Char('c') + QString::number(n++);

            // Following its category it lists nothing; otherwise exactly its own set.
            const QVector<tmpl::PlanOverwrite> own = ch.synced ? QVector<tmpl::PlanOverwrite>() : byRef(ch.overwrites);
            plan.channels.append({ channelRef, categoryRef, ch.name, ch.type, own, ch.synced });
            refOfChannel.insert(QString::number(ch.id), channelRef);
            if (ch.type == ChannelType::Forum && (!ch.guidelines.isEmpty() || !ch.tags.isEmpty()))
                forums[channelRef] = QJsonObject{ {"guidelines", ch.guidelines}, {"tags", QJsonArray::fromStringList(ch.tags)} };
            if (ch.type == ChannelType::Roles && !ch.rolesPage.isEmpty()) {
                const QJsonObject page = remapRolesPage(ch.rolesPage, [&](const QString& id) {
                    const QString ref = refOf.value(id.toULongLong());
                    return ref == tmpl::everyoneRef() ? QString() : ref;
                }, false);
                if (!page.isEmpty()) rolesPages[channelRef] = page;
            }
        }
    }

    // Reflexes, naming roles and channels by reference; one whose list would name only what stays behind does not go.
    QJsonArray reflexes;
    QHash<QString, QString> refOfRole;
    for (auto it = refOf.constBegin(); it != refOf.constEnd(); ++it) refOfRole.insert(QString::number(it.key()), it.value());
    for (const QJsonObject& definition : shape.reflexes) {
        if (reflexes.size() >= kMaxTemplateReflexes) break;
        const auto byRef = remapReflex(definition, [&](const QString& id) { return refOfRole.value(id); },
                                       [&](const QString& id) { return refOfChannel.value(id); });
        if (byRef) reflexes.append(*byRef);
    }

    QJsonObject out{ {"format", QLatin1String(kNativeFormat)}, {"version", kNativeVersion},
                     {"plan", plan.toJson()}, {"forums", forums} };
    if (!rolesPages.isEmpty()) out["rolesPages"] = rolesPages;
    if (!picks.isEmpty()) out["picks"] = picks;
    if (!reflexes.isEmpty()) {
        out["reflexes"] = reflexes;
        out["values"] = QJsonArray(shape.values).size() > kMaxTemplateValues ? QJsonArray() : shape.values;
    }
    return QJsonDocument(out).toJson(QJsonDocument::Indented);
}

}
