/**
 * @file tst_templateimport.cpp
 * @brief Reading another app's server template, and the plan it becomes.
 *
 * The template is untrusted input, so the refusals are checked one by one.
 * The plan decides who may do what on the server, so it is checked to be
 * exactly equivalent to the template: for random templates, and for a real
 * one, every combination of roles is given the same rights in every channel
 * by both sides' rules, in everything that channel's kind means.
 */

#include <QtTest>
#include <QRandomGenerator>

#include "src/model/Role.h"
#include "src/content/TemplateImport.h"

using namespace synapsys::model;
namespace tmpl = synapsys::model::tmpl;
namespace templates = synapsys::templates;

namespace {
    // The other app's bits, as the template carries them.
    constexpr quint64 kInvite = 1ull << 0, kKick = 1ull << 1, kBan = 1ull << 2, kAdmin = 1ull << 3, kChannels = 1ull << 4;
    constexpr quint64 kServer = 1ull << 5, kAudit = 1ull << 7, kView = 1ull << 10, kSend = 1ull << 11;
    constexpr quint64 kManageMessages = 1ull << 13, kAttach = 1ull << 15, kHistory = 1ull << 16, kMention = 1ull << 17;
    constexpr quint64 kConnect = 1ull << 20, kRoles = 1ull << 28, kExpressions = 1ull << 30, kManageEvents = 1ull << 33;
    constexpr quint64 kManageThreads = 1ull << 34, kTimeout = 1ull << 40, kCreateEvents = 1ull << 44, kPin = 1ull << 51;

    /** @brief A template built in code. */
    struct Source {
        struct Role { quint64 id; QString name; quint64 bits; };
        struct Channel { quint64 id; int type; quint64 parent; int position; QString name; QVector<templates::SourceOverwrite> overwrites; };

        quint64 everyone = kView | kSend | kHistory;
        QVector<Role> roles;
        QVector<Channel> channels;

        QByteArray json() const {
            QJsonArray roleList{ QJsonObject{ {"id", 0}, {"name", "@everyone"}, {"permissions", QString::number(everyone)},
                                              {"color", 0}, {"hoist", false}, {"mentionable", false} } };
            for (const Role& r : roles)
                roleList.append(QJsonObject{ {"id", static_cast<qint64>(r.id)}, {"name", r.name}, {"permissions", QString::number(r.bits)},
                                             {"color", 0x112233}, {"hoist", true}, {"mentionable", false} });

            QJsonArray channelList;
            for (const Channel& c : channels) {
                QJsonArray overwrites;
                for (const auto& w : c.overwrites)
                    overwrites.append(QJsonObject{ {"id", static_cast<qint64>(w.role)}, {"type", 0},
                                                   {"allow", QString::number(w.allow)}, {"deny", QString::number(w.deny)} });
                QJsonObject o{ {"id", static_cast<qint64>(c.id)}, {"type", c.type}, {"position", c.position}, {"name", c.name},
                               {"permission_overwrites", overwrites} };
                o["parent_id"] = c.parent ? QJsonValue(static_cast<qint64>(c.parent)) : QJsonValue();
                channelList.append(o);
            }

            const QJsonObject server{ {"name", "Source"}, {"roles", roleList}, {"channels", channelList} };
            return QJsonDocument(QJsonObject{ {"name", "Test template"}, {"serialized_source_guild", server} }).toJson();
        }
    };

    templates::Draft draftOf(const QByteArray& json, const QStringList& taken = {}) {
        const auto result = templates::read(json, taken, QStringLiteral("General"));
        if (!result.draft) qWarning() << "not read:" << static_cast<int>(result.error);
        return result.draft.value_or(templates::Draft());
    }

    QByteArray sample() {
        QFile file(QFINDTESTDATA("data/template-sample.json"));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    const tmpl::PlanChannel* channelNamed(const tmpl::Plan& plan, const QString& name) {
        for (const tmpl::PlanChannel& c : plan.channels)
            if (c.name == name) return &c;
        return nullptr;
    }

    const tmpl::PlanOverwrite* overwriteFor(const QVector<tmpl::PlanOverwrite>& list, const QString& role) {
        for (const tmpl::PlanOverwrite& w : list)
            if (w.role == role) return &w;
        return nullptr;
    }

    /** @brief The other app's rule: a channel's own overwrites on the roles' union. */
    quint64 sourceRights(quint64 everyone, const QVector<quint64>& heldBits, const QVector<quint64>& heldIds,
                         const QVector<templates::SourceOverwrite>& list) {
        quint64 out = everyone;
        for (quint64 b : heldBits) out |= b;
        if (out & kAdmin) return ~0ull;

        for (const auto& w : list)
            if (w.role == 0) out = (out & ~w.deny) | w.allow;

        quint64 allow = 0, deny = 0;
        for (const auto& w : list)
            if (w.role != 0 && heldIds.contains(w.role)) { allow |= w.allow; deny |= w.deny; }
        return (out & ~deny) | allow;
    }

    /**
     * @brief Checks the plan against the template for every combination of roles in every channel.
     *
     * Here the one set that applies is the category's while the channel is
     * synced, else its own; only what the channel's kind means is compared.
     *
     * @return The first difference, or an empty string.
     */
    QString equivalence(const templates::Draft& d, const tmpl::Plan& plan) {
        // The plan's roles, as the server would hold them.
        QVector<RoleDef> roles;
        RoleDef everyone = everyoneRole();
        everyone.permissions = plan.everyone.value_or(0);
        roles.append(everyone);

        QHash<QString, quint64> idOf{ { tmpl::everyoneRef(), kEveryoneRoleId } };
        for (int i = 0; i < plan.roles.size(); ++i) {
            RoleDef r;
            r.id = 100 + i;
            r.name = plan.roles[i].name;
            r.position = i + 1;
            r.permissions = plan.roles[i].permissions;
            roles.append(r);
            idOf.insert(plan.roles[i].ref, r.id);
        }

        const auto overwritesOf = [&](const QVector<tmpl::PlanOverwrite>& list) {
            QVector<Overwrite> out;
            for (const tmpl::PlanOverwrite& w : list) out.append({ idOf.value(w.role), w.allow, w.deny });
            return out;
        };

        const int n = d.roles.size();
        if (n > 12) return QStringLiteral("too many roles to try every combination");

        for (const tmpl::PlanChannel& channel : plan.channels) {
            const int index = channel.ref.mid(1).toInt();
            const templates::DraftItem& item = d.items[index];

            QVector<Overwrite> category;
            for (const tmpl::PlanCategory& c : plan.categories)
                if (c.ref == channel.category) category = overwritesOf(c.overwrites);

            for (int mask = 0; mask < (1 << n); ++mask) {
                QVector<quint64> heldBits, heldIds;
                QVector<quint64> held;
                for (int i = 0; i < n; ++i) {
                    if (!(mask & (1 << i))) continue;
                    heldBits << d.roles[i].sourceBits;
                    heldIds << d.roles[i].sourceId;
                    held << 100 + i;
                }

                const quint64 there = sourceRights(d.everyoneBits, heldBits, heldIds, item.overwrites);
                const quint64 here = synapsys::model::channelPermissions(roles, held, false, 0, channel.synced ? category : overwritesOf(channel.overwrites));

                const quint64 createSrc = channel.type == ChannelType::Calendar || channel.type == ChannelType::Scheduling ? kCreateEvents : kSend;
                const quint64 manageSrc = channel.type == ChannelType::Forum || channel.type == ChannelType::Media ? kManageThreads
                                        : channel.type == ChannelType::Calendar || channel.type == ChannelType::Scheduling ? kManageEvents
                                        : kManageMessages;

                const struct { quint64 source; quint64 target; } pairs[] = {
                    { kView, ViewChannel }, { kSend, SendMessages }, { kAttach, AttachFiles }, { kMention, MentionEveryone },
                    { kManageMessages, ManageMessages }, { d.pinKnown ? kPin : kManageMessages, PinMessages },
                    { createSrc, createPermission(channel.type) }, { manageSrc, managePermission(channel.type) },
                };
                const quint64 meaningful = permissionsIn(channel.type, kChannelPermissions);
                for (const auto& p : pairs) {
                    if (!(p.target & meaningful)) continue;
                    const bool a = (there & p.source) != 0;
                    const bool b = (here & p.target) != 0;
                    if (a != b)
                        return QStringLiteral("#%1, roles %2: bit %3 is %4 there, %5 here")
                            .arg(channel.name).arg(mask).arg(p.target).arg(a).arg(b);
                }
            }
        }
        return {};
    }

    /** @brief A random template: a few roles, categories with and without overwrites, channels synced or not. */
    Source randomSource(QRandomGenerator& rng) {
        const quint64 pool[] = { kView, kSend, kAttach, kMention, kManageMessages, kManageThreads, kCreateEvents, kManageEvents, kPin };
        const auto bits = [&](int odds) {
            quint64 out = 0;
            for (quint64 b : pool) if (rng.bounded(odds) == 0) out |= b;
            return out;
        };

        Source s;
        s.everyone = bits(2);
        const int roleCount = rng.bounded(1, 6);
        for (int i = 0; i < roleCount; ++i)
            s.roles.append({ quint64(10 + i), QStringLiteral("R%1").arg(i), bits(3) | (rng.bounded(25) == 0 ? kAdmin : 0) });

        const auto someOverwrites = [&] {
            QVector<templates::SourceOverwrite> out;
            if (rng.bounded(3) == 0) out.append({ 0, bits(4), 0 });
            for (int i = 0; i < roleCount; ++i) {
                if (rng.bounded(2)) continue;
                const quint64 allow = bits(4);
                out.append({ quint64(10 + i), allow, bits(4) & ~allow });
            }
            for (auto& w : out) w.deny &= ~w.allow;
            return out;
        };

        const int types[] = { 0, 0, 5, 15, 16, 2 };
        quint64 id = 100;
        const int categories = rng.bounded(1, 4);
        for (int c = 0; c < categories; ++c) {
            const quint64 cat = id++;
            const auto shared = someOverwrites();
            s.channels.append({ cat, 4, 0, c, QStringLiteral("cat%1").arg(c), shared });

            const int count = rng.bounded(1, 5);
            for (int k = 0; k < count; ++k) {
                // Synced, synced with more, or a list of its own.
                QVector<templates::SourceOverwrite> list = shared;
                const int how = rng.bounded(3);
                if (how == 1) list += someOverwrites();
                if (how == 2) list = someOverwrites();

                // One entry per role, as a template has.
                QVector<templates::SourceOverwrite> unique;
                for (const auto& w : list) {
                    bool seen = false;
                    for (const auto& u : unique) seen = seen || u.role == w.role;
                    if (!seen) unique.append(w);
                }
                s.channels.append({ id, types[rng.bounded(6)], cat, k, QStringLiteral("ch%1").arg(id), unique });
                ++id;
            }
        }
        return s;
    }
}

class TestTemplateImport : public QObject {
    Q_OBJECT

private slots:
    // --- Reading ---

    void theRealTemplateIsRead() {
        const auto result = templates::read(sample(), {}, QStringLiteral("General"));
        QVERIFY(result.draft);
        const templates::Draft& d = *result.draft;

        QCOMPARE(d.name, QStringLiteral("Syntagma Backup 15. April"));
        QCOMPARE(d.roles.size(), 59);
        QCOMPARE(d.roles.first().name, QStringLiteral("Entry"));
        QCOMPARE(d.roles.last().name, QStringLiteral("ModBot"));
        QVERIFY(d.pinKnown);
        QCOMPARE(d.skippedChannels, 0);
        QCOMPARE(d.includedCategories(), 6);
        QCOMPARE(d.includedChannels(), 37);

        // Text before talking in a category, each by position.
        QCOMPARE(d.items[0].name, QStringLiteral("Syntagma"));
        QVERIFY(d.items[0].isCategory());
        QCOMPARE(d.items[1].name, QStringLiteral("👑-high-command"));
        QCOMPARE(d.items[9].name, QStringLiteral("SYNTAGMA-HQ-VC"));
        QCOMPARE(d.items[9].type, ChannelType::Voice);

        const auto voice = std::find_if(d.items.cbegin(), d.items.cend(), [](const auto& i) { return i.name == QStringLiteral("Voice Channels"); });
        QVERIFY(voice != d.items.cend());
        QCOMPARE((voice + 1)->name, QStringLiteral("🎵-music-bot"));
        QCOMPARE((voice + 2)->name, QStringLiteral("Lounge #1"));

        const auto linux = std::find_if(d.items.cbegin(), d.items.cend(), [](const auto& i) { return i.name == QStringLiteral("🐧-linux"); });
        QCOMPARE(linux->type, ChannelType::Forum);
        QCOMPARE(linux->tags.size(), 5);
        QCOMPARE(linux->tags[0], QStringLiteral("❌ Error"));
    }

    void theRealTemplateBecomesAValidPlan() {
        const templates::Draft d = draftOf(sample());
        const tmpl::Plan plan = templates::plan(d, { tmpl::Mode::Replace, true, 0 });

        QCOMPARE(plan.roles.size(), 59);
        QCOMPARE(plan.categories.size(), 6);
        QCOMPARE(plan.channels.size(), 37);

        // What the server reads back is what was sent.
        const auto back = tmpl::Plan::fromJson(plan.toJson());
        QVERIFY(back);
        QCOMPARE(back->toJson(), plan.toJson());

        // Its two administrators are named.
        const templates::Facts f = templates::facts(d);
        QCOMPARE(f.administrators, (QStringList{ QStringLiteral("Supreme Commander"), QStringLiteral("ModBot") }));
        QVERIFY(f.noCounterpart.contains(QStringLiteral("voice")));
    }

    void theRealTemplatesPermissionsComeOutTheSame() {
        // Every combination of 59 roles is too many; the roles of each channel's
        // overwrites, a dozen at a time, are what can differ.
        const templates::Draft whole = draftOf(sample());
        for (int start = 0; start < whole.roles.size(); start += 10) {
            templates::Draft d = whole;
            for (int i = 0; i < d.roles.size(); ++i) d.roles[i].include = i >= start && i < start + 10;
            d.roles.erase(std::remove_if(d.roles.begin(), d.roles.end(), [](const auto& r) { return !r.include; }), d.roles.end());

            const tmpl::Plan plan = templates::plan(d, { tmpl::Mode::Add, true, 0 });
            const QString difference = equivalence(d, plan);
            QVERIFY2(difference.isEmpty(), qPrintable(difference));
        }
    }

    void randomTemplatesComeOutTheSame() {
        QRandomGenerator rng(20261008);
        for (int round = 0; round < 400; ++round) {
            const Source s = randomSource(rng);
            templates::Draft d = draftOf(s.json());
            QVERIFY(!d.items.isEmpty());

            // Now and then a channel becomes a kind the template did not have.
            for (auto& item : d.items) {
                if (item.isCategory() || rng.bounded(5)) continue;
                const ChannelType kinds[] = { ChannelType::List, ChannelType::Docs, ChannelType::Calendar, ChannelType::Scheduling };
                item.type = kinds[rng.bounded(4)];
            }

            const tmpl::Plan plan = templates::plan(d, { tmpl::Mode::Add, true, 0 });
            QVERIFY(tmpl::Plan::fromJson(plan.toJson()));
            const QString difference = equivalence(d, plan);
            QVERIFY2(difference.isEmpty(), qPrintable(QStringLiteral("round %1: %2").arg(round).arg(difference)));
        }
    }

    void refusals() {
        QCOMPARE(templates::read(QByteArray(templates::kMaxFileBytes + 1, ' '), {}, "G").error, templates::ReadError::TooLarge);
        QCOMPARE(templates::read("{ not json", {}, "G").error, templates::ReadError::NotJson);
        QCOMPARE(templates::read("[1, 2]", {}, "G").error, templates::ReadError::NotATemplate);
        QCOMPARE(templates::read("{\"name\": \"x\"}", {}, "G").error, templates::ReadError::NotATemplate);

        Source s;
        s.roles = { { 5, "A", 0 }, { 5, "B", 0 } };
        QCOMPARE(templates::read(s.json(), {}, "G").error, templates::ReadError::NotATemplate);

        s.roles = { { 5, "A", 0 } };
        s.channels = { { 7, 0, 0, 0, "a", {} }, { 7, 0, 0, 1, "b", {} } };
        QCOMPARE(templates::read(s.json(), {}, "G").error, templates::ReadError::NotATemplate);

        // No @everyone: not a template.
        QJsonObject noEveryone{ {"roles", QJsonArray{ QJsonObject{ {"id", 3}, {"name", "A"}, {"permissions", "0"} } }}, {"channels", QJsonArray()} };
        QCOMPARE(templates::read(QJsonDocument(noEveryone).toJson(), {}, "G").error, templates::ReadError::NotATemplate);

        // A permission that is not a number.
        QJsonObject badBits{ {"roles", QJsonArray{ QJsonObject{ {"id", 0}, {"name", "@everyone"}, {"permissions", "lots"} } }}, {"channels", QJsonArray()} };
        QCOMPARE(templates::read(QJsonDocument(badBits).toJson(), {}, "G").error, templates::ReadError::NotATemplate);

        Source many;
        for (int i = 0; i < templates::kMaxSourceRoles; ++i) many.roles.append({ quint64(i + 1), QStringLiteral("R%1").arg(i), 0 });
        QCOMPARE(templates::read(many.json(), {}, "G").error, templates::ReadError::TooMany);

        Source crowded;
        QVector<templates::SourceOverwrite> lots;
        for (int i = 0; i <= templates::kMaxSourceOverwrites; ++i) lots.append({ 0, kView, 0 });
        crowded.channels = { { 1, 0, 0, 0, "a", lots } };
        QCOMPARE(templates::read(crowded.json(), {}, "G").error, templates::ReadError::TooMany);
    }

    void namesAreCleanedShortenedAndFreed() {
        Source s;
        s.roles = { { 1, "@@Mods", 0 }, { 2, "Commander", 0 }, { 3, "commander", 0 }, { 4, QString(80, QLatin1Char('x')), 0 },
                    { 5, "a\tb\nc", 0 } };
        s.channels = { { 9, 0, 0, 0, QString(130, QLatin1Char('y')), {} } };
        const templates::Draft d = draftOf(s.json(), { QStringLiteral("COMMANDER") });

        QCOMPARE(d.roles[0].name, QStringLiteral("Mods"));
        QCOMPARE(d.roles[1].name, QStringLiteral("Commander 2"));
        QVERIFY(d.roles[1].renamed);
        QCOMPARE(d.roles[2].name, QStringLiteral("commander 3"));
        QCOMPARE(d.roles[3].name.size(), kRoleNameMaxLength);
        QCOMPARE(d.roles[4].name, QStringLiteral("a b c"));
        QCOMPARE(d.items[1].name.size(), tmpl::kMaxNameChars);
        QCOMPARE(d.shortenedNames, 2);
    }

    void namesLoseWhatHidesOrSpoofs() {
        // A right-to-left override and zero-width characters go, as the server takes them out;
        // what looks like markup or a placeholder stays text, for the preview to show as text.
        Source s;
        s.roles = { { 1, QStringLiteral("\u202Enimda\u200B"), 0 }, { 2, QStringLiteral("a\u2066b\u2069\uFEFFc"), 0 },
                    { 3, QStringLiteral("<b>%2</b>"), 0 } };
        s.channels = { { 9, 0, 0, 0, QStringLiteral("x\u2028y\u200Dz"), {} } };
        const templates::Draft d = draftOf(s.json());

        QCOMPARE(d.roles[0].name, QStringLiteral("nimda"));
        QCOMPARE(d.roles[1].name, QStringLiteral("abc"));
        QCOMPARE(d.roles[2].name, QStringLiteral("<b>%2</b>"));
        QCOMPARE(d.items[1].name, QStringLiteral("x yz"));
    }

    void categoryNamesAreMadeUnique() {
        Source s;
        s.channels = { { 1, 4, 0, 0, "Talk", {} }, { 2, 4, 0, 1, "Talk", {} }, { 3, 4, 0, 2, "Info", {} }, { 4, 0, 0, 0, "loose", {} } };
        const auto d = templates::read(s.json(), {}, "General", { "Info", "General" }).draft;
        QVERIFY(d);

        QStringList names;
        for (const auto& item : d->items)
            if (item.isCategory()) names << item.name;
        QCOMPARE(names, (QStringList{ "General 2", "Talk", "Talk 2", "Info 2" }));
        QVERIFY(d->items[0].renamed);
        QCOMPARE(d->items[0].sourceName, QStringLiteral("General"));
    }

    void kindsMapAndUnknownOnesAreSkipped() {
        Source s;
        s.channels = { { 1, 4, 0, 0, "cat", {} }, { 2, 13, 1, 0, "stage", {} }, { 3, 14, 1, 1, "directory", {} },
                       { 4, 5, 1, 2, "news", {} }, { 5, 16, 1, 3, "clips", {} }, { 6, 0, 0, 0, "loose", {} },
                       { 7, 0, 99, 0, "orphan", {} } };
        const templates::Draft d = draftOf(s.json());

        QCOMPARE(d.skippedChannels, 1);
        // The channels in no category come first, gathered into one.
        QVERIFY(d.items[0].synthetic);
        QCOMPARE(d.items[0].name, QStringLiteral("General"));
        QCOMPARE(d.items[1].name, QStringLiteral("loose"));
        QCOMPARE(d.items[2].name, QStringLiteral("orphan"));
        QCOMPARE(d.items[3].name, QStringLiteral("cat"));
        QCOMPARE(d.items[4].type, ChannelType::Announcements);
        QCOMPARE(d.items[5].type, ChannelType::Media);
        QCOMPARE(d.items[6].type, ChannelType::Voice);
        QCOMPARE(d.items[6].kind, templates::SourceKind::Stage);
    }

    // --- Translating ---

    void permissionsWithACounterpartBecomeIt() {
        QCOMPARE(templates::serverPermissions(kAdmin, true), quint64(Administrator));
        QCOMPARE(templates::serverPermissions(kKick | kBan | kChannels | kAudit | kExpressions, true),
                 quint64(KickMembers | BanMembers | ManageChannels | ViewAuditLog | ManageExpressions));
        QCOMPARE(templates::serverPermissions(kRoles, true), quint64(ManageRoles | ManagePermissions));
        QCOMPARE(templates::serverPermissions(kInvite, true), quint64(CreateInvites));
        QCOMPARE(templates::serverPermissions(kTimeout, true), quint64(TimeoutMembers));
        QCOMPARE(templates::serverPermissions(kServer | kConnect | kHistory, true), quint64(0));

        QCOMPARE(templates::channelPermissions(kView | kSend | kAttach | kMention, true),
                 quint64(ViewChannel | SendMessages | AttachFiles | MentionEveryone));
        QCOMPARE(templates::channelPermissions(kManageMessages, true), quint64(ManageMessages));
        QCOMPARE(templates::channelPermissions(kManageMessages, false), quint64(ManageMessages | PinMessages));
        QCOMPARE(templates::channelPermissions(kPin, true), quint64(PinMessages));
        QCOMPARE(templates::channelPermissions(kRoles | kAdmin, true), quint64(0));
    }

    void everyoneNeverHoldsWhatItMayNotNorContentNorInvites() {
        Source s;
        s.everyone = kView | kSend | kInvite | kKick | kChannels | kManageMessages;
        s.channels = { { 1, 4, 0, 0, "cat", {} }, { 2, 15, 1, 0, "help", {} } };
        const templates::Draft d = draftOf(s.json());

        const tmpl::Plan plan = templates::plan(d, { tmpl::Mode::Add, true, 0 });
        QCOMPARE(*plan.everyone, quint64(ViewChannel | SendMessages | ManageMessages | PinMessages));

        const templates::Facts f = templates::facts(d);
        QVERIFY(f.everyoneInvites);
        QCOMPARE(f.everyoneWithheld, quint64(KickMembers | ManageChannels));

        // Its share of the forum is an overwrite there instead.
        const auto* help = channelNamed(plan, "help");
        const auto* w = overwriteFor(help->overwrites, tmpl::everyoneRef());
        QVERIFY(w);
        QCOMPARE(w->allow, quint64(CreateForumPosts));
        QVERIFY(templates::everyoneCreates(plan, help->ref, 0));
    }

    void keepingTodaysEveryoneJudgesSendingByIt() {
        Source s;
        s.everyone = kView | kSend;
        s.channels = { { 1, 4, 0, 0, "cat", {} }, { 2, 5, 1, 0, "news", {} } };
        const templates::Draft d = draftOf(s.json());

        // @everyone here cannot send, so it cannot post either.
        tmpl::Plan plan = templates::plan(d, { tmpl::Mode::Add, false, ViewChannel });
        QVERIFY(!plan.everyone);
        QVERIFY(channelNamed(plan, "news")->overwrites.isEmpty());
        QVERIFY(!templates::everyoneCreates(plan, channelNamed(plan, "news")->ref, ViewChannel));

        plan = templates::plan(d, { tmpl::Mode::Add, false, ViewChannel | SendMessages });
        QVERIFY(templates::everyoneCreates(plan, channelNamed(plan, "news")->ref, ViewChannel | SendMessages));
    }

    void anAnnouncementChannelForModeratorsOnly() {
        Source s;
        s.everyone = kView | kSend;
        s.roles = { { 7, "Mod", kManageMessages } };
        s.channels = { { 1, 4, 0, 0, "cat", {} },
                       { 2, 5, 1, 0, "news", { { 0, 0, kSend }, { 7, kSend, 0 } } } };
        const templates::Draft d = draftOf(s.json());
        const tmpl::Plan plan = templates::plan(d, { tmpl::Mode::Add, true, 0 });

        // The role manages announcements because it manages messages, wherever there are announcement
        // channels; and it pins, since a template that never mentions pinning is from when that came with it.
        QCOMPARE(plan.roles[0].permissions, quint64(ManageMessages | PinMessages | ManageAnnouncements));

        const auto* news = channelNamed(plan, "news");
        const auto* everyone = overwriteFor(news->overwrites, tmpl::everyoneRef());
        const auto* mod = overwriteFor(news->overwrites, plan.roles[0].ref);
        QCOMPARE(everyone->deny, quint64(SendMessages | CreateAnnouncements));
        QCOMPARE(mod->allow, quint64(SendMessages | CreateAnnouncements));
        QVERIFY(!templates::everyoneCreates(plan, news->ref, 0));
    }

    void aChannelSayingWhatItsCategorySaysIsSynced() {
        const QVector<templates::SourceOverwrite> hidden{ { 0, 0, kView }, { 7, kView, 0 } };
        Source s;
        s.roles = { { 7, "Staff", 0 }, { 8, "Guest", 0 } };
        s.channels = { { 1, 4, 0, 0, "staff", hidden }, { 2, 0, 1, 0, "a", hidden }, { 3, 0, 1, 1, "b", { hidden[1], hidden[0] } } };
        tmpl::Plan plan = templates::plan(draftOf(s.json()), { tmpl::Mode::Add, true, 0 });

        // The same, in any order: both follow the category, which keeps its set.
        QCOMPARE(plan.categories[0].overwrites.size(), 2);
        QVERIFY(plan.channels[0].synced && plan.channels[0].overwrites.isEmpty());
        QVERIFY(plan.channels[1].synced && plan.channels[1].overwrites.isEmpty());
        QVERIFY(tmpl::Plan::fromJson(plan.toJson()));
    }

    void aChannelSayingSomethingElseHoldsExactlyItsOwn() {
        const QVector<templates::SourceOverwrite> hidden{ { 0, 0, kView }, { 7, kView, 0 } };
        Source s;
        s.roles = { { 7, "Staff", 0 }, { 8, "Guest", 0 } };
        s.channels = { { 1, 4, 0, 0, "staff", hidden }, { 2, 0, 1, 0, "a", hidden },
                       { 3, 0, 1, 1, "more", { { 0, 0, kView }, { 7, kView | kSend, 0 } } },
                       { 4, 0, 1, 2, "open", {} },
                       { 5, 0, 1, 3, "other", { { 8, 0, kSend } } } };
        const tmpl::Plan plan = templates::plan(draftOf(s.json()), { tmpl::Mode::Add, true, 0 });
        QCOMPARE(plan.categories[0].overwrites.size(), 2);
        QVERIFY(plan.channels[0].synced);

        // Saying more: its own set, the whole of it.
        const auto* more = channelNamed(plan, "more");
        QVERIFY(!more->synced);
        QCOMPARE(more->overwrites.size(), 2);
        QCOMPARE(overwriteFor(more->overwrites, plan.roles[0].ref)->allow, quint64(ViewChannel | SendMessages));
        QCOMPARE(overwriteFor(more->overwrites, tmpl::everyoneRef())->deny, quint64(ViewChannel));

        // Saying nothing where the category hides it: open, with none of the category's.
        const auto* open = channelNamed(plan, "open");
        QVERIFY(!open->synced);
        QVERIFY(open->overwrites.isEmpty());

        // Saying something else entirely: only that.
        const auto* other = channelNamed(plan, "other");
        QVERIFY(!other->synced);
        QCOMPARE(other->overwrites.size(), 1);
        QCOMPARE(other->overwrites[0].role, plan.roles[1].ref);
        QCOMPARE(other->overwrites[0].deny, quint64(SendMessages));

        QVERIFY(tmpl::Plan::fromJson(plan.toJson()));
    }

    void aVoiceChannelsChatCountsAsATextChannelsDoes() {
        // A voice channel keeps a chat below its rooms: sending, said or not, counts there as in text.
        const QVector<templates::SourceOverwrite> category{ { 0, 0, kView }, { 7, kView | kSend, 0 } };
        Source s;
        s.roles = { { 7, "Staff", 0 } };
        s.channels = { { 1, 4, 0, 0, "staff", category }, { 2, 2, 1, 0, "talk", { { 0, 0, kView | kSend }, { 7, kView, 0 } } },
                       { 3, 0, 1, 1, "text", { { 0, 0, kView | kSend }, { 7, kView, 0 } } } };
        const tmpl::Plan plan = templates::plan(draftOf(s.json()), { tmpl::Mode::Add, true, 0 });

        QVERIFY(!channelNamed(plan, "talk")->synced);
        QVERIFY(!channelNamed(plan, "talk")->overwrites.isEmpty());

        // And in a text channel, as ever.
        QVERIFY(!channelNamed(plan, "text")->synced);
        QCOMPARE(channelNamed(plan, "text")->overwrites.size(), 2);
    }

    void memberOverwritesAreNeverImported() {
        Source s;
        s.roles = { { 7, "Staff", 0 } };
        s.channels = { { 1, 4, 0, 0, "cat", { { 7, kView, 0 } } }, { 2, 0, 1, 0, "a", { { 7, kView, 0 } } } };
        QJsonObject top = QJsonDocument::fromJson(s.json()).object();
        QJsonObject server = top["serialized_source_guild"].toObject();
        QJsonArray channels = server["channels"].toArray();
        QJsonObject a = channels[1].toObject();
        QJsonArray list = a["permission_overwrites"].toArray();
        list.append(QJsonObject{ {"id", 555}, {"type", 1}, {"allow", "0"}, {"deny", QString::number(kView)} });
        a["permission_overwrites"] = list;
        channels[1] = a;
        server["channels"] = channels;
        top["serialized_source_guild"] = server;

        const templates::Draft d = draftOf(QJsonDocument(top).toJson());
        QCOMPARE(d.memberOverwrites, 1);

        // Without the member's entry the channel says what its category does.
        const tmpl::Plan plan = templates::plan(d, { tmpl::Mode::Add, true, 0 });
        QVERIFY(plan.channels[0].synced);
    }

    void oneSetAppliesInAChannel() {
        RoleDef everyone = everyoneRole();
        everyone.permissions = ViewChannel | SendMessages;
        RoleDef staff;
        staff.id = 10; staff.name = "Staff"; staff.position = 1;
        const QVector<RoleDef> roles{ everyone, staff };

        const QVector<Overwrite> category{ { kEveryoneRoleId, 0, ViewChannel }, { 10, ViewChannel, 0 } };
        Overwrite quiet{ 77, 0, SendMessages, true };
        const QVector<Overwrite> own{ { kEveryoneRoleId, AttachFiles, 0 }, quiet };

        // Synced: the category's set is the one; @everyone sees nothing, staff see.
        QCOMPARE(synapsys::model::channelPermissions(roles, {}, false, 5, category) & ViewChannel, quint64(0));
        QVERIFY(synapsys::model::channelPermissions(roles, { 10 }, false, 5, category) & ViewChannel);

        // Its own set instead: nothing of the category's is laid underneath.
        const quint64 anyone = synapsys::model::channelPermissions(roles, {}, false, 5, own);
        QCOMPARE(anyone, quint64(ViewChannel | SendMessages | AttachFiles));

        // A member's own entry comes last, over their roles.
        const quint64 member = synapsys::model::channelPermissions(roles, { 10 }, false, 77, own);
        QCOMPARE(member, quint64(ViewChannel | AttachFiles));

        // An administrator is past every set.
        RoleDef admin;
        admin.id = 11; admin.name = "Admin"; admin.position = 2; admin.permissions = Administrator;
        QCOMPARE(synapsys::model::channelPermissions({ everyone, admin }, { 11 }, false, 77, own), kAllPermissions);
    }

    void whatIsUntickedIsLeftOut() {
        Source s;
        s.roles = { { 7, "Staff", kKick }, { 8, "Guest", 0 } };
        s.channels = { { 1, 4, 0, 0, "cat", {} }, { 2, 0, 1, 0, "a", { { 7, kView, 0 }, { 8, 0, kView } } },
                       { 3, 4, 0, 1, "other", {} }, { 4, 0, 3, 0, "b", {} } };
        templates::Draft d = draftOf(s.json());
        d.roles[1].include = false;
        d.items[2].include = false;  // the category "other"…
        QCOMPARE(d.items[2].name, QStringLiteral("other"));

        const tmpl::Plan plan = templates::plan(d, { tmpl::Mode::Add, false, 0 });
        QCOMPARE(plan.roles.size(), 1);
        QCOMPARE(plan.categories.size(), 1);
        QCOMPARE(plan.channels.size(), 1);  // …takes its channels with it
        QCOMPARE(plan.channels[0].overwrites.size(), 1);
        QCOMPARE(plan.channels[0].overwrites[0].role, plan.roles[0].ref);
        QCOMPARE(d.includedChannels(), 1);
        QCOMPARE(d.includedRoles(), 1);
    }

    // --- SynapSYS's own templates ---

    void aSavedServerReadsBackAsItWas() {
        templates::ServerShape shape;
        shape.name = QStringLiteral("Home");

        RoleDef everyone = everyoneRole();
        everyone.permissions = ViewChannel | SendMessages | AttachFiles;
        RoleDef member;
        member.id = 40; member.name = "Member"; member.position = 1; member.permissions = SendMessages | CreateForumPosts;
        RoleDef mod;
        mod.id = 41; mod.name = "Mod"; mod.position = 2; mod.color = 0xce1414; mod.hoist = true;
        mod.permissions = KickMembers | ManageMessages | ManageForumPosts;
        shape.roles = { everyone, ownerRole(), mod, member };

        templates::ServerShape::Category talk;
        talk.id = 7; talk.name = "Talk";
        talk.overwrites = { { kEveryoneRoleId, 0, ViewChannel }, { 40, ViewChannel, 0 }, { 41, ViewChannel, 0 } };
        templates::ServerShape::Channel general;
        general.id = 8; general.name = "general";
        templates::ServerShape::Channel help;
        help.id = 9; help.name = "help"; help.type = ChannelType::Forum;
        help.synced = false;
        help.overwrites = { { 41, ManageForumPosts, 0 }, { 300, 0, ViewChannel, true } };
        help.guidelines = "Search first."; help.tags = { "Bug", "Idea" };
        talk.channels = { general, help };
        shape.categories = { talk };

        const QByteArray saved = templates::exportTemplate(shape);
        const auto result = templates::read(saved, { "Owner" }, "General");
        QVERIFY(result.draft);
        const templates::Draft& d = *result.draft;
        QVERIFY(d.native);
        QCOMPARE(d.name, QStringLiteral("Home"));
        QCOMPARE(d.roles.size(), 2);  // the owner's is nobody's to hand on

        const tmpl::Plan plan = templates::plan(d, { tmpl::Mode::Add, true, 0 });
        QCOMPARE(*plan.everyone, quint64(ViewChannel | SendMessages | AttachFiles));
        QCOMPARE(plan.roles[0].name, QStringLiteral("Member"));
        QCOMPARE(plan.roles[0].permissions, quint64(SendMessages | CreateForumPosts));
        QCOMPARE(plan.roles[1].name, QStringLiteral("Mod"));
        QCOMPARE(plan.roles[1].color, quint32(0xce1414));
        QVERIFY(plan.roles[1].hoist);

        QCOMPARE(plan.categories.size(), 1);
        QCOMPARE(plan.categories[0].overwrites.size(), 3);
        QCOMPARE(overwriteFor(plan.categories[0].overwrites, plan.roles[0].ref)->allow, quint64(ViewChannel));
        QCOMPARE(overwriteFor(plan.categories[0].overwrites, tmpl::everyoneRef())->deny, quint64(ViewChannel));
        QVERIFY(plan.channels[0].synced);
        QVERIFY(plan.channels[0].overwrites.isEmpty());
        QCOMPARE(plan.channels[1].type, ChannelType::Forum);
        QVERIFY(!plan.channels[1].synced);
        QCOMPARE(plan.channels[1].overwrites.size(), 1);  // the member's stays behind
        QCOMPARE(overwriteFor(plan.channels[1].overwrites, plan.roles[1].ref)->allow, quint64(ManageForumPosts));
        QCOMPARE(d.items[2].guidelines, QStringLiteral("Search first."));
        QCOMPARE(d.items[2].tags, (QStringList{ "Bug", "Idea" }));

        // Nothing to translate, so nothing to warn about but what it hands out.
        const templates::Facts f = templates::facts(d);
        QVERIFY(f.administrators.isEmpty() && f.noCounterpart.isEmpty() && f.hiddenHistory.isEmpty() && !f.everyoneInvites);

        // Its roles left out take their overwrites with them.
        templates::Draft without = d;
        without.roles[1].include = false;
        const tmpl::Plan less = templates::plan(without, { tmpl::Mode::Add, false, 0 });
        QVERIFY(!less.everyone);
        QCOMPARE(less.categories[0].overwrites.size(), 2);
        QVERIFY(!less.channels[1].synced);
        QVERIFY(less.channels[1].overwrites.isEmpty());
        QVERIFY(tmpl::Plan::fromJson(less.toJson()));
    }

    void reflexesTravelByReference() {
        templates::ServerShape shape;
        shape.name = QStringLiteral("Home");
        RoleDef mod;
        mod.id = 41; mod.name = "Mod"; mod.position = 1; mod.permissions = ManageMessages;
        shape.roles = { everyoneRole(), ownerRole(), mod };
        templates::ServerShape::Category talk;
        talk.id = 7; talk.name = "Talk";
        templates::ServerShape::Channel general;
        general.id = 8; general.name = "general";
        talk.channels = { general };
        shape.categories = { talk };

        // A role, a channel, a channel linked in words, @everyone, and a channel the template doesn't carry.
        shape.reflexes = { QJsonObject{
            {"name", "Report"}, {"persona", "Reports"},
            {"trigger", QJsonObject{ {"kind", "message_action"}, {"label", "Report"}, {"roles", QJsonArray{ "1", "41" }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "post"}, {"channel", "8"}, {"text", "In {channel:8}, not {channel:99}."},
                                               {"buttons", QJsonArray{ QJsonObject{ {"label", "Delete"}, {"roles", QJsonArray{ "41", "500" }},
                                                                                    {"steps", QJsonArray()} } }} } }} } };
        shape.values = QJsonArray{ QJsonObject{ {"key", "warnings"}, {"kind", "number"}, {"scope", "member"} } };

        const QByteArray saved = templates::exportTemplate(shape);
        QVERIFY(!saved.contains("\"41\"") && !saved.contains("{channel:8}"));
        const auto result = templates::read(saved, { "Owner" }, "General");
        QVERIFY(result.draft);
        const templates::Draft& d = *result.draft;
        QCOMPARE(d.reflexes.size(), 1);
        QCOMPARE(d.values.size(), 1);

        // Back to ids, as an import names them: role 41 is now 141, the channel 108.
        QHash<QString, QString> roles{ { tmpl::everyoneRef(), "1" }, { d.roles[0].nativeRef, "141" } };
        QHash<QString, QString> channels{ { d.items[1].nativeRef, "108" } };
        const auto mapped = templates::remapReflex(d.reflexes[0], [&](const QString& r) { return roles.value(r); },
                                                   [&](const QString& c) { return channels.value(c); });
        QVERIFY(mapped);
        const QJsonObject back = *mapped;
        QCOMPARE(back["trigger"].toObject()["roles"].toArray(), (QJsonArray{ "1", "141" }));
        const QJsonObject post = back["steps"].toArray()[0].toObject();
        QCOMPARE(post["channel"].toString(), QStringLiteral("108"));
        QCOMPARE(post["text"].toString(), QStringLiteral("In {channel:108}, not ."));
        QCOMPARE(post["buttons"].toArray()[0].toObject()["roles"].toArray(), (QJsonArray{ "141" }));

        // The button's only role left out: anyone could press it then, so the reflex stays behind.
        roles.remove(d.roles[0].nativeRef);
        QVERIFY(!templates::remapReflex(d.reflexes[0], [&](const QString& r) { return roles.value(r); },
                                        [&](const QString& c) { return channels.value(c); }));
    }

    void aCreateChannelStepKeepsItsCategoryAndLosesItWithoutOne() {
        // A reflex that makes channels names the category it makes them in: by reference in a template, an id when imported.
        templates::ServerShape shape;
        shape.name = QStringLiteral("Home");
        shape.roles = { everyoneRole(), ownerRole() };
        templates::ServerShape::Category tickets;
        tickets.id = 77; tickets.name = "Tickets";
        templates::ServerShape::Channel general;
        general.id = 8; general.name = "general";
        templates::ServerShape::Category talk;
        talk.id = 7; talk.name = "Talk";
        talk.channels = { general };
        shape.categories = { talk, tickets };
        shape.reflexes = { QJsonObject{ {"name", "Ticket"}, {"persona", "Helpdesk"},
            {"trigger", QJsonObject{ {"kind", "command"}, {"name", "ticket"}, {"roles", QJsonArray{ "1" }} }},
            {"steps", QJsonArray{ QJsonObject{ {"kind", "create_channel"}, {"name", "ticket-{member.name}"}, {"category", "77"},
                                               {"type", "text"} } }} } };

        const QByteArray saved = templates::exportTemplate(shape);
        QVERIFY2(!saved.contains("\"77\""), "a category's id went out in a template");
        const auto result = templates::read(saved, { "Owner" }, "General");
        QVERIFY(result.draft);
        const templates::Draft& d = *result.draft;
        QCOMPARE(d.reflexes.size(), 1);
        int tag = -1;
        for (int i = 0; i < d.items.size(); ++i)
            if (d.items[i].isCategory() && d.items[i].sourceName == QLatin1String("Tickets")) tag = i;
        QVERIFY(tag >= 0 && !d.items[tag].nativeRef.isEmpty());

        // Imported, it names the category the server made.
        QHash<QString, QString> categories{ { d.items[tag].nativeRef, "900" } };
        const auto everyone = [](const QString& r) { return r == tmpl::everyoneRef() ? QStringLiteral("1") : QString(); };
        const auto mapped = templates::remapReflex(d.reflexes[0], everyone, [&](const QString& c) { return categories.value(c); });
        QVERIFY(mapped);
        QCOMPARE((*mapped)["steps"].toArray()[0].toObject()["category"].toString(), QStringLiteral("900"));

        // Without its category it would make channels nowhere: the reflex stays behind.
        QVERIFY(!templates::remapReflex(d.reflexes[0], everyone, [](const QString&) { return QString(); }));
    }

    void aRolesPageTravelsByReferenceAndOnlyEverydayRolesArePicked() {
        // A Roles page names its roles by reference in a template, and the server's new ids once imported.
        templates::ServerShape shape;
        shape.name = QStringLiteral("Home");
        RoleDef gaming;
        gaming.id = 40; gaming.name = "Gaming"; gaming.position = 2; gaming.selfAssignable = true;
        RoleDef helper;
        helper.id = 41; helper.name = "Helper"; helper.position = 3; helper.permissions = synapsys::model::KickMembers;
        shape.roles = { everyoneRole(), ownerRole(), gaming, helper };
        templates::ServerShape::Channel picks;
        picks.id = 9; picks.name = "pick-your-roles"; picks.type = synapsys::model::ChannelType::Roles;
        picks.rolesPage = QJsonObject{ {"channelId", "9"}, {"description", "Pick what you play"}, {"title", "Games"},
            {"groups", QJsonArray{ QJsonObject{ {"name", "Games"}, {"mode", "upto"}, {"max", 2},
                {"roles", QJsonArray{ QJsonObject{ {"id", "40"}, {"about", "Evenings"} }, QJsonObject{ {"id", "41"} },
                                      QJsonObject{ {"id", "1"} } }} } }} };
        templates::ServerShape::Category talk;
        talk.id = 7; talk.name = "Talk";
        talk.channels = { picks };
        shape.categories = { talk };

        const QByteArray saved = templates::exportTemplate(shape);
        QVERIFY2(!saved.contains("\"40\"") && !saved.contains("\"41\""), "a role's id went out in a template");
        const auto result = templates::read(saved, { "Owner" }, "General");
        QVERIFY(result.draft);
        const templates::Draft& d = *result.draft;

        // Members may pick the everyday role only; the one with a moderator's power never.
        QHash<QString, QString> ids;
        for (const templates::DraftRole& r : d.roles) {
            if (r.sourceName == QLatin1String("Gaming")) { QVERIFY(r.selfAssignable); ids.insert(r.nativeRef, "900"); }
            if (r.sourceName == QLatin1String("Helper")) { QVERIFY(!r.selfAssignable); ids.insert(r.nativeRef, "901"); }
        }
        int page = -1;
        for (int i = 0; i < d.items.size(); ++i)
            if (d.items[i].type == synapsys::model::ChannelType::Roles) page = i;
        QVERIFY(page >= 0 && !d.items[page].rolesPage.isEmpty());

        // @everyone never rides along; "up to 2" of what is left still holds back.
        const QJsonObject mapped = templates::rolesPageFor(d.items[page].rolesPage, [&](const QString& ref) { return ids.value(ref); });
        const QJsonArray roles = mapped["groups"].toArray().first().toObject()["roles"].toArray();
        QCOMPARE(roles.size(), 2);
        QCOMPARE(roles[0].toObject()["id"].toString(), QStringLiteral("900"));
        QCOMPARE(roles[0].toObject()["about"].toString(), QStringLiteral("Evenings"));
        QCOMPARE(mapped["title"].toString(), QStringLiteral("Games"));

        // Only one role made: "up to 2" of one is "any of them".
        ids.remove(ids.key("901"));
        const QJsonObject one = templates::rolesPageFor(d.items[page].rolesPage, [&](const QString& ref) { return ids.value(ref); });
        QCOMPARE(one["groups"].toArray().first().toObject()["mode"].toString(), QStringLiteral("many"));

        // None made: no page.
        QVERIFY(templates::rolesPageFor(d.items[page].rolesPage, [](const QString&) { return QString(); }).isEmpty());
    }

    void reflexLinksAreWholeValues() {
        // A link put together from pieces is no link, and braces doubled stay braces.
        const QJsonObject reflex{ {"steps", QJsonArray{ QJsonObject{ {"kind", "post"}, {"channel", "a"},
            {"text", "{chan{channel:x}nel:5} {{channel:a}} {channel:a} {channel:gone}"} } }} };
        const auto mapped = templates::remapReflex(reflex, [](const QString&) { return QString(); },
                                                   [](const QString& c) { return c == QLatin1String("a") ? QStringLiteral("9") : QString(); });
        QVERIFY(mapped);
        const QJsonObject post = (*mapped)["steps"].toArray()[0].toObject();
        QCOMPARE(post["channel"].toString(), QStringLiteral("9"));
        QCOMPARE(post["text"].toString(), QStringLiteral("{chan{channel:x}nel:5} {{channel:a}} {channel:9} "));
    }

    void versionTwoKeepsSyncedAndOwnSets() {
        templates::ServerShape shape;
        shape.name = QStringLiteral("Home");
        RoleDef mod;
        mod.id = 41; mod.name = "Mod"; mod.position = 1; mod.permissions = KickMembers;
        shape.roles = { everyoneRole(), ownerRole(), mod };

        templates::ServerShape::Category talk;
        talk.id = 7; talk.name = "Talk";
        talk.overwrites = { { kEveryoneRoleId, 0, ViewChannel }, { 41, ViewChannel, 0 }, { 500, ViewChannel, 0, true } };

        // Synced: whatever it might carry, it lists nothing.
        templates::ServerShape::Channel general;
        general.id = 8; general.name = "general";
        general.overwrites = { { 41, SendMessages, 0 } };

        // Its own set, and one that is its own but empty: open to everyone who may see the server.
        templates::ServerShape::Channel staff;
        staff.id = 9; staff.name = "staff"; staff.synced = false;
        staff.overwrites = { { kEveryoneRoleId, 0, ViewChannel | SendMessages }, { 41, ViewChannel | SendMessages, 0 } };
        templates::ServerShape::Channel open;
        open.id = 10; open.name = "open"; open.synced = false;
        open.overwrites = { { 600, 0, SendMessages, true } };

        talk.channels = { general, staff, open };
        shape.categories = { talk };

        const QByteArray saved = templates::exportTemplate(shape);
        const QJsonObject top = QJsonDocument::fromJson(saved).object();
        QCOMPARE(top["version"].toInt(), 2);
        const QJsonArray channels = top["plan"].toObject()["channels"].toArray();
        QCOMPARE(channels[0].toObject()["synced"].toBool(), true);
        QCOMPARE(channels[1].toObject()["synced"].toBool(), false);
        QCOMPARE(channels[2].toObject()["synced"].toBool(), false);
        QVERIFY(!saved.contains("userId"));

        const auto result = templates::read(saved, {}, "General");
        QVERIFY(result.draft);
        const tmpl::Plan plan = templates::plan(*result.draft, { tmpl::Mode::Add, false, 0 });

        QCOMPARE(plan.categories[0].overwrites.size(), 2);
        QVERIFY(plan.channels[0].synced && plan.channels[0].overwrites.isEmpty());
        QVERIFY(!plan.channels[1].synced);
        QCOMPARE(plan.channels[1].overwrites.size(), 2);
        QCOMPARE(overwriteFor(plan.channels[1].overwrites, tmpl::everyoneRef())->deny, quint64(ViewChannel | SendMessages));
        QVERIFY(!plan.channels[2].synced && plan.channels[2].overwrites.isEmpty());

        // Saved again from what it became, it says the same.
        const auto back = tmpl::Plan::fromJson(plan.toJson());
        QVERIFY(back);
        QCOMPARE(back->toJson(), plan.toJson());
    }

    void versionOneFoldsTheCategoryIntoAChannelsOwnSet() {
        const auto entry = [](const QString& role, quint64 allow, quint64 deny) {
            return QJsonObject{ {"role", role}, {"allow", QString::number(allow)}, {"deny", QString::number(deny)} };
        };
        const QJsonArray roles{
            QJsonObject{ {"ref", "r0"}, {"name", "Member"}, {"color", 0}, {"hoist", false}, {"mentionable", false}, {"permissions", "0"} },
            QJsonObject{ {"ref", "r1"}, {"name", "Guest"}, {"color", 0}, {"hoist", false}, {"mentionable", false}, {"permissions", "0"} },
        };
        const QJsonArray categories{ QJsonObject{ {"ref", "k0"}, {"name", "Talk"}, {"overwrites", QJsonArray{
            entry("everyone", 0, ViewChannel), entry("r0", ViewChannel | PinMessages, SendMessages) } } } };

        // Version 1 had no "synced": a channel with entries laid them on the category's.
        const QJsonArray channels{
            QJsonObject{ {"ref", "c1"}, {"category", "k0"}, {"name", "plain"}, {"type", "text"}, {"overwrites", QJsonArray()} },
            QJsonObject{ {"ref", "c2"}, {"category", "k0"}, {"name", "mixed"}, {"type", "text"}, {"overwrites", QJsonArray{
                entry("everyone", ViewChannel, 0), entry("r0", SendMessages, PinMessages), entry("r1", 0, SendMessages) } } },
        };
        const QJsonObject plan{ {"name", "Old"}, {"mode", "add"}, {"roles", roles}, {"categories", categories}, {"channels", channels} };
        const QJsonObject file{ {"format", templates::kNativeFormat}, {"version", 1}, {"plan", plan}, {"forums", QJsonObject()} };

        const auto result = templates::read(QJsonDocument(file).toJson(), {}, "General");
        QVERIFY(result.draft);
        const tmpl::Plan p = templates::plan(*result.draft, { tmpl::Mode::Add, false, 0 });

        // Saying nothing: it follows the category.
        QVERIFY(p.channels[0].synced);
        QVERIFY(p.channels[0].overwrites.isEmpty());

        // Saying something: its own set, the channel's bits winning over the category's.
        const tmpl::PlanChannel& mixed = p.channels[1];
        QVERIFY(!mixed.synced);
        QCOMPARE(mixed.overwrites.size(), 3);
        const auto* everyone = overwriteFor(mixed.overwrites, tmpl::everyoneRef());
        QCOMPARE(everyone->allow, quint64(ViewChannel));
        QCOMPARE(everyone->deny, quint64(0));
        // What the channel's @everyone entry sets, it set for every role: the category's roles lose those bits.
        const auto* member = overwriteFor(mixed.overwrites, p.roles[0].ref);
        QCOMPARE(member->allow, quint64(SendMessages));
        QCOMPARE(member->deny, quint64(PinMessages));
        const auto* guest = overwriteFor(mixed.overwrites, p.roles[1].ref);
        QCOMPARE(guest->allow, quint64(0));
        QCOMPARE(guest->deny, quint64(SendMessages));
        QVERIFY(tmpl::Plan::fromJson(p.toJson()));

        // Folded into more than a plan may set: refused, not cut.
        QJsonArray lots;
        QJsonArray manyRoles;
        for (int i = 0; i < 200; ++i) {
            manyRoles.append(QJsonObject{ {"ref", QStringLiteral("r%1").arg(i)}, {"name", QStringLiteral("R%1").arg(i)}, {"color", 0},
                                          {"hoist", false}, {"mentionable", false}, {"permissions", "0"} });
            lots.append(entry(QStringLiteral("r%1").arg(i), ViewChannel, 0));
        }
        QJsonArray manyChannels;
        for (int i = 0; i < 30; ++i)
            manyChannels.append(QJsonObject{ {"ref", QStringLiteral("c%1").arg(i)}, {"category", "k0"}, {"name", QStringLiteral("x%1").arg(i)},
                                             {"type", "text"}, {"overwrites", QJsonArray{ entry("everyone", 0, SendMessages) }} });
        QJsonObject big = plan;
        big["roles"] = manyRoles;
        big["categories"] = QJsonArray{ QJsonObject{ {"ref", "k0"}, {"name", "Talk"}, {"overwrites", lots} } };
        big["channels"] = manyChannels;
        QJsonObject bigFile = file;
        bigFile["plan"] = big;
        QCOMPARE(templates::read(QJsonDocument(bigFile).toJson(), {}, "G").error, templates::ReadError::TooMany);
    }

    void rolesDrawnAsDividersBecomeDividers() {
        Source s;
        s.roles = { { 1, "Member", kSend }, { 2, "-----| ABOUT |-----", 0 }, { 3, "──| Ranks |──", 0 },
                    { 4, "== Pings ==", 0 }, { 5, "About", 0 } };

        // One that a channel names gives something there: it stays a role.
        s.channels = { { 9, 0, 0, 0, "general", { { 4, kView, 0 } } } };
        const templates::Draft d = draftOf(s.json(), { QStringLiteral("RANKS") });

        QCOMPARE(d.dividerLikeRoles(), 2);
        QVERIFY(!d.roles[0].dividerLike);
        QVERIFY(d.roles[1].dividerLike);
        QVERIFY(d.roles[2].dividerLike);
        QVERIFY(!d.roles[3].dividerLike);

        // Each name free, of this server's and of the template's other roles.
        QCOMPARE(d.roles[1].dividerName, QStringLiteral("ABOUT 2"));
        QCOMPARE(d.roles[2].dividerName, QStringLiteral("Ranks 2"));

        const tmpl::Plan plan = templates::plan(d, { tmpl::Mode::Add, false, 0 });
        QVERIFY(plan.roles[1].divider);
        QCOMPARE(plan.roles[1].name, QStringLiteral("ABOUT 2"));
        QCOMPARE(plan.roles[1].permissions, quint64(0));
        QCOMPARE(plan.roles[1].color, quint32(0));
        QVERIFY(!plan.roles[1].hoist);
        QVERIFY(!plan.roles[3].divider);
        QVERIFY(tmpl::Plan::fromJson(plan.toJson()));

        // Unticked, they stay roles under their own names.
        templates::Options keep{ tmpl::Mode::Add, false, 0 };
        keep.dividers = false;
        const tmpl::Plan asRoles = templates::plan(d, keep);
        QVERIFY(!asRoles.roles[1].divider);
        QCOMPARE(asRoles.roles[1].name, d.roles[1].name);
    }

    void aSavedDividerComesBackAsOne() {
        templates::ServerShape shape;
        shape.name = QStringLiteral("Home");

        RoleDef mod;
        mod.id = 41; mod.name = "Mod"; mod.position = 2; mod.permissions = KickMembers;
        RoleDef ranks;
        ranks.id = 42; ranks.name = "Ranks"; ranks.position = 3; ranks.divider = true;
        shape.roles = { everyoneRole(), ownerRole(), ranks, mod };

        const auto result = templates::read(templates::exportTemplate(shape), { "Owner" }, "General");
        QVERIFY(result.draft);
        QCOMPARE(result.draft->roles.size(), 2);
        QVERIFY(!result.draft->roles[0].divider);
        QVERIFY(result.draft->roles[1].divider);

        const tmpl::Plan plan = templates::plan(*result.draft, { tmpl::Mode::Add, false, 0 });
        QVERIFY(plan.roles[1].divider);
        QCOMPARE(plan.roles[1].name, QStringLiteral("Ranks"));
        QCOMPARE(plan.roles[1].permissions, quint64(0));
        QVERIFY(tmpl::Plan::fromJson(plan.toJson()));
    }

    void aSavedTemplateIsCheckedAsStrictlyAsAPlan() {
        QJsonObject saved = QJsonDocument::fromJson(templates::exportTemplate({})).object();
        QVERIFY(templates::read(QJsonDocument(saved).toJson(), {}, "G").draft);

        // What @everyone may never hold, put in by hand.
        QJsonObject tampered = saved;
        QJsonObject plan = tampered["plan"].toObject();
        plan["everyone"] = QString::number(ViewChannel | Administrator);
        tampered["plan"] = plan;
        QCOMPARE(templates::read(QJsonDocument(tampered).toJson(), {}, "G").error, templates::ReadError::NotATemplate);

        QJsonObject later = saved;
        later["version"] = templates::kNativeVersion + 1;
        QCOMPARE(templates::read(QJsonDocument(later).toJson(), {}, "G").error, templates::ReadError::NotATemplate);

        // A version only as a number, and only one there is.
        for (const QJsonValue& version : { QJsonValue(0), QJsonValue("2"), QJsonValue(1.5), QJsonValue() }) {
            QJsonObject odd = saved;
            odd["version"] = version;
            QCOMPARE(templates::read(QJsonDocument(odd).toJson(), {}, "G").error, templates::ReadError::NotATemplate);
        }

        // A synced channel that lists overwrites says two things at once.
        templates::ServerShape shape;
        templates::ServerShape::Category talk;
        talk.name = "Talk";
        templates::ServerShape::Channel general;
        general.name = "general";
        talk.channels = { general };
        shape.categories = { talk };
        QJsonObject both = QJsonDocument::fromJson(templates::exportTemplate(shape)).object();
        QJsonObject bothPlan = both["plan"].toObject();
        QJsonArray bothChannels = bothPlan["channels"].toArray();
        QJsonObject channel = bothChannels[0].toObject();
        channel["overwrites"] = QJsonArray{ QJsonObject{ {"role", "everyone"}, {"allow", "0"}, {"deny", QString::number(ViewChannel)} } };
        bothChannels[0] = channel;
        bothPlan["channels"] = bothChannels;
        both["plan"] = bothPlan;
        QCOMPARE(templates::read(QJsonDocument(both).toJson(), {}, "G").error, templates::ReadError::NotATemplate);
    }

    void hiddenHistoryIsNoted() {
        Source s;
        s.roles = { { 7, "Muted", 0 } };
        s.channels = { { 1, 4, 0, 0, "cat", {} }, { 2, 0, 1, 0, "open", {} }, { 3, 0, 1, 1, "secret", { { 0, 0, kHistory } } },
                       { 4, 0, 1, 2, "some", { { 7, 0, kHistory } } }, { 5, 2, 1, 0, "talk", { { 0, 0, kHistory } } } };
        const templates::Facts f = templates::facts(draftOf(s.json()));
        QCOMPARE(f.hiddenHistory, (QStringList{ QStringLiteral("secret"), QStringLiteral("some") }));
    }
};

QTEST_APPLESS_MAIN(TestTemplateImport)
#include "tst_templateimport.moc"
