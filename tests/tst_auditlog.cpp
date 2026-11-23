/**
 * @file tst_auditlog.cpp
 * @brief The audit log section: what each entry says, and how pages are asked for.
 *
 * Read with the English strings, so what is checked is what a reader sees.
 * The server decides what may be known; these check that what it sends,
 * hidden places and deleted accounts included, is said the way it should
 * be, and that nobody's name can become markup or run backwards.
 */

#include <QtTest>
#include <QComboBox>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QStandardItemModel>
#include <QTranslator>

#include "src/model/Role.h"
#include "src/ui/pages/settings/server/AdminUserModel.h"
#include "src/ui/pages/settings/server/AuditLogSection.h"

using namespace synapsys::model;

namespace {
    QJsonObject person(const QString& name, const QString& id = QStringLiteral("100")) {
        return QJsonObject{ {"id", id}, {"name", name} };
    }

    QJsonObject entry(const QString& action, const QJsonObject& actor, int kind = 0,
                      const QJsonObject& target = {}, const QJsonObject& details = {}, const QString& id = QStringLiteral("900")) {
        return QJsonObject{ {"id", id}, {"at", "2026-10-01T12:00:00.000Z"}, {"action", action},
                            {"actor", actor}, {"targetKind", kind}, {"target", target}, {"details", details} };
    }
}

class TestAuditLog : public QObject {
    Q_OBJECT

private:
    QTranslator english_;
    QStandardItemModel* members_ = nullptr;
    AuditLogSection* section_ = nullptr;

    /** @brief Shows the section and returns the request it made. */
    QJsonObject shownAndAsked() {
        QSignalSpy asked(section_, &AuditLogSection::requestAuditLog);
        section_->show();
        if (asked.count() != 1) return {};
        return asked.first().at(0).toJsonObject();
    }

private slots:
    void initTestCase() {
        // The built translations sit beside the application, one up from the tests.
        QVERIFY(english_.load(QStringLiteral("client_en_US"), QStringLiteral(QT_TESTCASE_BUILDDIR "/..")));
        QCoreApplication::installTranslator(&english_);
    }

    void init() {
        members_ = new QStandardItemModel;

        auto add = [this](const QString& name, qint64 id) {
            auto* item = new QStandardItem(name);
            item->setData(id, AdminUserModel::UserIdRole);
            members_->appendRow(item);
        };

        add("zoe", 300);
        add("alice", 100);

        section_ = new AuditLogSection(members_);
    }

    void cleanup() {
        delete section_;
        delete members_;
    }

    void whoDidWhatToWhom() {
        QCOMPARE(AuditLogSection::summary(entry("member.ban", person("alice"), 1, person("bob", "200"))),
                 QString("alice banned bob"));
        QCOMPARE(AuditLogSection::summary(entry("member.register", person("bob"), 1, person("bob"))),
                 QString("bob joined the server"));
        QCOMPARE(AuditLogSection::summary(entry("member.role_add", person("alice"), 1, person("bob"),
                                                { {"role", QJsonObject{ {"id", "5"}, {"name", "Crew"} }} })),
                 QString("alice gave bob the role Crew"));
        QCOMPARE(AuditLogSection::summary(entry("channel.create", person("alice"), 3,
                                                { {"id", "7"}, {"name", "general"} })),
                 QString("alice created #general"));

        // Gone, and named to an administrator: the sentence already says it went.
        QCOMPARE(AuditLogSection::summary(entry("category.delete", person("alice"), 4,
                                                { {"id", "8"}, {"name", "Old"}, {"deleted", true} })),
                 QString("alice deleted the category “Old”"));
        QCOMPARE(AuditLogSection::summary(entry("channel.rename", person("alice"), 3,
                                                { {"id", "7"}, {"name", "old"}, {"deleted", true} })),
                 QString("alice renamed #old (deleted)"));

        QCOMPARE(AuditLogSection::summary(entry("role.reorder", QJsonObject{ {"id", "1"}, {"console", true} })),
                 QString("The server console reordered the roles"));
    }

    void whatTheServerKeptBackStaysBack() {
        // A hidden channel is named as one, and its details never came.
        const QJsonObject hidden = entry("channel.rename", person("alice"), 3, { {"id", "7"}, {"hidden", true} });
        QCOMPARE(AuditLogSection::summary(hidden), QString("alice renamed a hidden channel"));
        QVERIFY(AuditLogSection::detailLines(hidden).isEmpty());

        // A deleted one without its name, as everyone but an administrator gets it.
        QCOMPARE(AuditLogSection::summary(entry("channel.delete", person("alice"), 3, { {"id", "7"}, {"deleted", true} })),
                 QString("alice deleted a channel"));

        // Accounts that are gone, or that asked to be forgotten.
        QCOMPARE(AuditLogSection::summary(entry("member.kick", QJsonObject{ {"id", "0"}, {"forgotten", true} }, 1,
                                                QJsonObject{ {"id", "200"}, {"deleted", true} })),
                 QString("A deleted account kicked a deleted account"));
        QCOMPARE(AuditLogSection::summary(entry("member.self_delete", QJsonObject{ {"id", "0"}, {"forgotten", true} })),
                 QString("An account was deleted by its holder"));

        // One forgotten account still reads as one, by its alias, and only an alias.
        QCOMPARE(AuditLogSection::summary(entry("member.kick", QJsonObject{ {"id", "0"}, {"forgotten", true}, {"alias", "3FA9C1"} }, 1,
                                                person("bob"))),
                 QString("A deleted account (#3FA9C1) kicked bob"));
        QCOMPARE(AuditLogSection::summary(entry("member.kick", QJsonObject{ {"id", "0"}, {"forgotten", true}, {"alias", "\u202Eevil"} }, 1,
                                                person("bob"))),
                 QString("A deleted account kicked bob"));

        // Whose message it was, in a channel the reader cannot see, is not said.
        const QJsonObject unseen = entry("message.delete", person("alice"), 1, QJsonObject{ {"hidden", true} },
                                         { {"inChannel", QJsonObject{ {"hidden", true} }} });
        QCOMPARE(AuditLogSection::summary(unseen), QString("alice deleted a message by someone"));

        // Something this version has not heard of is still shown, not dropped.
        QCOMPARE(AuditLogSection::summary(entry("member.nickname", person("alice"))),
                 QString("alice did something this version does not know yet (member.nickname)"));
    }

    void aRecoveryIsShownWithHowItWasDone() {
        const QJsonObject seed = entry("member.recover", person("bob"), 1, person("bob"), { {"by", "seed"} });
        QCOMPARE(AuditLogSection::summary(seed), QString("bob recovered their account"));
        QCOMPARE(AuditLogSection::detailLines(seed), QStringList{ "With the recovery phrase" });

        const QJsonObject code = entry("member.recover", person("bob"), 1, person("bob"), { {"by", "backupCode"} });
        QCOMPARE(AuditLogSection::detailLines(code), QStringList{ "With a backup code" });
    }

    void whatChangedIsSpelledOut() {
        using namespace synapsys::model;
        const QJsonObject overwrite = entry("overwrite.set", person("alice"), 4, { {"id", "8"}, {"name", "Staff"} }, {
            {"role", QJsonObject{ {"id", "1"}, {"name", "@everyone"} }},
            {"allowBefore", QString::number(SendMessages)}, {"denyBefore", "0"},
            {"allow", "0"}, {"deny", QString::number(ViewChannel)},
        });
        QCOMPARE(AuditLogSection::summary(overwrite), QString("alice changed permissions on the category “Staff”"));
        QCOMPARE(AuditLogSection::detailLines(overwrite),
                 (QStringList{ "Role: @everyone", "Now denied: View channel", "No longer allowed: Send messages" }));

        const QJsonObject role = entry("role.update", person("alice"), 2, { {"id", "5"}, {"name", "Crew"} }, {
            {"name", QJsonObject{ {"from", "Crew"}, {"to", "Deck"} }},
            {"permissions", QJsonObject{ {"added", QString::number(KickMembers)}, {"removed", "0"} }},
            {"hoist", true},
        });
        QCOMPARE(AuditLogSection::detailLines(role),
                 (QStringList{ "From “Crew” to “Deck”", "Permissions given: Kick members",
                               "Now shown separately in the member list" }));

        const QJsonObject move = entry("channel.move", person("alice"), 3, { {"id", "7"}, {"name", "general"} }, {
            {"fromCategory", QJsonObject{ {"id", "8"}, {"hidden", true} }},
            {"toCategory", QJsonObject{ {"id", "9"}, {"name", "Public"} }},
        });
        QCOMPARE(AuditLogSection::detailLines(move), (QStringList{ "From: Hidden", "To: Public" }));

        QCOMPARE(AuditLogSection::detailLines(entry("invite.create", person("alice"), 5, {}, { {"hours", 72} })),
                 QStringList{ "Valid for 72 hours" });

        // Nothing about an invite but how long it lasts: the code is never in the log.
        QCOMPARE(AuditLogSection::summary(entry("invite.create", person("alice"), 5)), QString("alice created an invite"));
    }

    void syncedAndOwnSettingsAreSaid() {
        using namespace synapsys::model;
        const QJsonObject general{ {"id", "7"}, {"name", "general"} };

        // A channel following its category again, and one taking a copy of its own.
        const QJsonObject sync = entry("overwrite.sync", person("alice"), 3, general,
                                       { {"name", "general"}, {"inCategory", QJsonObject{ {"id", "8"}, {"name", "Talk"} }} });
        QCOMPARE(AuditLogSection::summary(sync), QString("alice synced #general with its category"));
        QCOMPARE(AuditLogSection::detailLines(sync), QStringList{ "Category: Talk" });

        const QJsonObject detach = entry("overwrite.detach", person("alice"), 3, general,
                                         { {"name", "general"}, {"inCategory", QJsonObject{ {"id", "8"}, {"hidden", true} }} });
        QCOMPARE(AuditLogSection::summary(detach), QString("alice gave #general settings of its own"));
        QCOMPARE(AuditLogSection::detailLines(detach), QStringList{ "Category: Hidden" });

        // A single member, by name; the change that gave the channel its own copy says so.
        const QJsonObject member = entry("overwrite.set", person("alice"), 3, general, {
            {"member", QJsonObject{ {"id", "300"}, {"name", "bob"} }},
            {"allowBefore", "0"}, {"denyBefore", "0"}, {"allow", "0"}, {"deny", QString::number(SendMessages)},
            {"detached", true},
        });
        QCOMPARE(AuditLogSection::summary(member), QString("alice changed permissions on #general"));
        QCOMPARE(AuditLogSection::detailLines(member),
                 (QStringList{ "Member: bob",
                               "With this change the channel took a copy of its category’s settings as its own",
                               "Now denied: Send messages" }));

        // Members that are gone, as the log says of anyone gone.
        const QJsonObject deleted = entry("overwrite.clear", person("alice"), 3, general, {
            {"member", QJsonObject{ {"id", "300"}, {"deleted", true} }}, {"allowBefore", "0"}, {"denyBefore", QString::number(ViewChannel)},
        });
        QCOMPARE(AuditLogSection::summary(deleted), QString("alice reset permissions on #general"));
        QCOMPARE(AuditLogSection::detailLines(deleted), (QStringList{ "Member: A deleted account", "Had denied: View channel" }));
        const QJsonObject forgotten = entry("overwrite.clear", person("alice"), 3, general,
                                            { {"member", QJsonObject{ {"forgotten", true} }}, {"allowBefore", "0"}, {"denyBefore", "0"} });
        QCOMPARE(AuditLogSection::detailLines(forgotten), QStringList{ "Member: A deleted account" });

        // A name that tries to be two lines stays on one.
        const QJsonObject sneaky = entry("overwrite.set", person("alice"), 3, general, {
            {"member", QJsonObject{ {"id", "300"}, {"name", "bob\nMember: carol"} }}, {"allowBefore", "0"}, {"denyBefore", "0"},
            {"allow", QString::number(ViewChannel)}, {"deny", "0"},
        });
        QCOMPARE(AuditLogSection::detailLines(sneaky).first(), QString("Member: bob Member: carol"));

        // A move says whether the channel follows its new category or kept its own.
        const QJsonObject synced = entry("channel.move", person("alice"), 3, general, {
            {"fromCategory", QJsonObject{ {"id", "8"}, {"name", "Talk"} }}, {"toCategory", QJsonObject{ {"id", "9"}, {"name", "Public"} }},
            {"permissions", "synced"},
        });
        QCOMPARE(AuditLogSection::detailLines(synced),
                 (QStringList{ "From: Talk", "To: Public", "Permissions: synced with the new category" }));
        QJsonObject kept = synced;
        QJsonObject keptDetails = kept["details"].toObject();
        keptDetails["permissions"] = "kept";
        kept["details"] = keptDetails;
        QCOMPARE(AuditLogSection::detailLines(kept).last(), QString("Permissions: kept as its own"));
    }

    void namesAreTextAndNothingElse() {
        // Markup stays as typed, and a name cannot turn the line around.
        // Built, not written: the override would turn this source line around too.
        const QString sneaky = QStringLiteral("<b>mod</b>") + QChar(0x202E) + QStringLiteral("nimda");
        QCOMPARE(AuditLogSection::summary(entry("member.kick", person(sneaky), 1, person("bob", "200"))),
                 QString("<b>mod</b>nimda kicked bob"));
        // A name that looks like an argument stays a name.
        QCOMPARE(AuditLogSection::summary(entry("member.kick", person("%2"), 1, person("bob", "200"))),
                 QString("%2 kicked bob"));

        section_->show();
        QSignalSpy asked(section_, &AuditLogSection::requestAuditLog);
        section_->reload();

        const QString ref = asked.last().at(0).toJsonObject()["ref"].toString();
        section_->onPage({ {"ref", ref}, {"hasMore", false},
                           {"entries", QJsonArray{ entry("member.kick", person(sneaky), 1, person("bob", "200")) }} });

        for (QLabel* label : section_->findChildren<QLabel*>())
            if (label->objectName().startsWith(QLatin1String("audit")))
                QCOMPARE(label->textFormat(), Qt::PlainText);

        QVERIFY(section_->findChild<QLabel*>("auditSummary"));
    }

    void theNewestPageIsAskedForWhenShown() {
        const QJsonObject query = shownAndAsked();
        QVERIFY(!query["ref"].toString().isEmpty());
        QCOMPARE(query["limit"].toInt(), 50);
        QVERIFY(!query.contains("before"));
        QVERIFY(!query.contains("group"));
        QVERIFY(!query.contains("actorId"));
    }

    void filtersGoIntoTheQuery() {
        shownAndAsked();
        QSignalSpy asked(section_, &AuditLogSection::requestAuditLog);

        auto* group = section_->findChild<QComboBox*>("auditGroup");
        group->setCurrentIndex(group->findData("roles"));
        QCOMPARE(asked.last().at(0).toJsonObject()["group"].toString(), QString("roles"));

        // The accounts sorted by name, after anyone and the console.
        auto* actor = section_->findChild<QComboBox*>("auditActor");
        // The console's id, as AuditEntry.h on the server has it.
        QCOMPARE(actor->itemData(1).toString(), QString("2"));
        QCOMPARE(actor->itemText(2), QString("alice"));
        QCOMPARE(actor->itemText(3), QString("zoe"));

        actor->setCurrentIndex(2);
        QCOMPARE(asked.last().at(0).toJsonObject()["actorId"].toString(), QString("100"));
        QCOMPARE(asked.last().at(0).toJsonObject()["group"].toString(), QString("roles"));
    }

    void aRenamedMemberIsRenamedInTheActorList() {
        auto* actor = section_->findChild<QComboBox*>("auditActor");
        section_->show();
        members_->item(1)->setText("anna");
        QTRY_COMPARE(actor->itemText(2), QString("anna"));
        QCOMPARE(actor->itemData(2).toString(), QString("100"));
    }

    void theActorListIsFilledWhenTheSectionComesIntoView() {
        auto* actor = section_->findChild<QComboBox*>("auditActor");

        // Not on screen: nothing is done for a rename.
        members_->item(1)->setText("anna");
        QTest::qWait(20);
        QCOMPARE(actor->itemText(2), QString("alice"));

        // On screen: it is up to date.
        section_->show();
        QCOMPARE(actor->itemText(2), QString("anna"));
    }

    void aChangeThatIsNotANameLeavesTheActorListAlone() {
        auto* actor = section_->findChild<QComboBox*>("auditActor");
        section_->show();

        // A mark only a refill would remove.
        actor->setItemText(2, "marked");
        members_->item(1)->setData(true, AdminUserModel::OnlineRole);
        QTest::qWait(20);
        QCOMPARE(actor->itemText(2), QString("marked"));
    }

    void anOldAnswerIsDropped() {
        const QString first = shownAndAsked()["ref"].toString();
        QSignalSpy asked(section_, &AuditLogSection::requestAuditLog);
        section_->reload();
        const QString second = asked.last().at(0).toJsonObject()["ref"].toString();
        QVERIFY(first != second);

        // The first comes late: under filters since changed, it is not shown.
        section_->onPage({ {"ref", first}, {"hasMore", false}, {"entries", QJsonArray{ entry("role.reorder", person("old")) }} });
        QVERIFY(!section_->findChild<QLabel*>("auditSummary"));
        section_->onPage({ {"ref", second}, {"hasMore", false}, {"entries", QJsonArray{ entry("role.reorder", person("new")) }} });
        QCOMPARE(section_->findChild<QLabel*>("auditSummary")->text(), QString("new reordered the roles"));

        // And nothing answered twice.
        section_->onPage({ {"ref", second}, {"hasMore", false}, {"entries", QJsonArray{ entry("role.reorder", person("again")) }} });
        QCOMPARE(section_->findChildren<QLabel*>("auditSummary").size(), 1);
    }

    void loadMoreAsksForWhatCameBefore() {
        const QString ref = shownAndAsked()["ref"].toString();
        auto* more = section_->findChild<QPushButton*>("auditMore");

        section_->onPage({ {"ref", ref}, {"hasMore", true}, {"entries", QJsonArray{
            entry("role.reorder", person("a"), 0, {}, {}, "905"), entry("role.reorder", person("b"), 0, {}, {}, "903") }} });
        QVERIFY(more->isVisibleTo(section_));

        QSignalSpy asked(section_, &AuditLogSection::requestAuditLog);
        more->click();
        const QJsonObject query = asked.last().at(0).toJsonObject();
        QCOMPARE(query["before"].toString(), QString("903"));

        section_->onPage({ {"ref", query["ref"].toString()}, {"hasMore", false},
                           {"entries", QJsonArray{ entry("role.reorder", person("c"), 0, {}, {}, "901") }} });
        QCOMPARE(section_->findChildren<QLabel*>("auditSummary").size(), 3);
        QVERIFY(!more->isVisibleTo(section_));
    }

    void namesStayOnOneLineAndShowEverything() {
        // Every way to break a line becomes a space: a name cannot start a
        // line of its own that passes for another entry.
        const QString lines = QStringLiteral("eve") + QChar(0x000A) + QStringLiteral("alice banned bob")
                            + QChar(0x000D) + QChar(0x0085) + QChar(0x2028) + QChar(0x2029) + QChar(0x0007)
                            + QChar(0x009B) + QStringLiteral("x");
        const QString said = AuditLogSection::summary(entry("member.kick", person(lines), 1, person("bob", "200")));
        QCOMPARE(said, QStringLiteral("eve alice banned bob") + QString(6, QLatin1Char(' ')) + QStringLiteral("x kicked bob"));

        for (QChar c : said) QVERIFY(c.category() != QChar::Other_Control && c != QChar(0x2028) && c != QChar(0x2029));

        // Invisible format characters go, U+061C and the isolates among them.
        const QString hidden = QStringLiteral("ad") + QChar(0x061C) + QStringLiteral("m") + QChar(0x2066)
                             + QStringLiteral("in") + QChar(0x2069) + QChar(0x200B) + QChar(0xFEFF) + QChar(0x00AD);
        QCOMPARE(AuditLogSection::summary(entry("member.kick", person(hidden), 1, person("bob", "200"))),
                 QString("admin kicked bob"));

        // Cut short between characters: an emoji at the cut is whole or gone,
        // never half a surrogate pair.
        const QString emoji = QString::fromUcs4(U"\U0001F600");
        const QString longName = QString(99, QLatin1Char('a')) + emoji + emoji;
        const QString cut = AuditLogSection::summary(entry("member.kick", person(longName), 1, person("bob", "200")));
        QCOMPARE(cut, QString(99, QLatin1Char('a')) + emoji + QStringLiteral("… kicked bob"));
        QVERIFY(cut.isValidUtf16());
    }

    void aPageIsHeldToWhatWasAskedFor() {
        const QString ref = shownAndAsked()["ref"].toString();

        // Twice the page, some without an id: no more than a page is kept, and
        // none without an id.
        QJsonArray flood;
        for (int i = 0; i < 100; ++i) {
            QJsonObject e = entry("role.reorder", person("p"), 0, {}, {}, QString::number(10000 - i));
            if (i % 10 == 0) e.remove("id");
            if (i % 10 == 5) e["id"] = 5;   // a number is not an id
            flood.append(e);
        }

        section_->onPage({ {"ref", ref}, {"hasMore", true}, {"entries", flood} });
        QCOMPARE(section_->findChildren<QLabel*>("auditSummary").size(), 50);

        // The last entry kept has an id, and paging goes on from it.
        QSignalSpy asked(section_, &AuditLogSection::requestAuditLog);
        auto* more = section_->findChild<QPushButton*>("auditMore");
        QVERIFY(more->isVisibleTo(section_));
        more->click();
        QCOMPARE(asked.size(), 1);
        QVERIFY(!asked.last().at(0).toJsonObject()["before"].toString().isEmpty());
    }

    void pagingStopsAtTheCap() {
        QString ref = shownAndAsked()["ref"].toString();
        auto* more = section_->findChild<QPushButton*>("auditMore");
        int id = 1000000;

        // Page after page, each claiming there is more.
        for (int page = 0; page < 45; ++page) {
            QJsonArray entries;
            for (int i = 0; i < 50; ++i) entries.append(entry("role.reorder", person("p"), 0, {}, {}, QString::number(--id)));
            section_->onPage({ {"ref", ref}, {"hasMore", true}, {"entries", entries} });

            if (!more->isVisibleTo(section_)) break;
            QSignalSpy asked(section_, &AuditLogSection::requestAuditLog);
            more->click();
            if (asked.isEmpty()) break;
            ref = asked.last().at(0).toJsonObject()["ref"].toString();
        }

        QCOMPARE(section_->findChildren<QLabel*>("auditSummary").size(), 2000);
        QVERIFY(!more->isVisibleTo(section_));
    }

    void aRefusalSaysSo() {
        const QString ref = shownAndAsked()["ref"].toString();
        section_->onPage({ {"ref", ref}, {"error", "FORBIDDEN"} });

        auto* status = section_->findChild<QLabel*>("memberNote");
        QCOMPARE(status->text(), QString("The audit log could not be loaded."));
        QVERIFY(!section_->findChild<QLabel*>("auditSummary"));
    }
};

QTEST_MAIN(TestAuditLog)
#include "tst_auditlog.moc"
