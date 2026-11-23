#include <QtTest>
#include <QUrl>

#include "src/content/MessageMarkup.h"

using namespace synapsys::utils;

class TestMessageMarkup : public QObject {
    Q_OBJECT

    static quint64 idFor(const QString& name) {
        static const QHash<QString, quint64> ids = {
            { QStringLiteral("alice"), 11 }, { QStringLiteral("bob.smith"), 22 }, { QStringLiteral("x-9"), 33 } };
        return ids.value(name.toLower(), 0);
    }

    static QString nameFor(quint64 id) {
        static const QHash<quint64, QString> names = {
            { 11, QStringLiteral("alice") }, { 22, QStringLiteral("bob.smith") }, { 33, QStringLiteral("x-9") } };
        return names.value(id, QStringLiteral("unknown"));
    }

private slots:
    void replyHeaderRoundTrips() {
        const QString text = MessageMarkup::withReply(QStringLiteral("123456789"), QStringLiteral("hi there"));
        QCOMPARE(text, QStringLiteral("<reply:123456789>hi there"));
        QCOMPARE(MessageMarkup::replyRef(text), QStringLiteral("123456789"));
        QCOMPARE(MessageMarkup::body(text), QStringLiteral("hi there"));
    }

    void aReplyCanMentionItsParentsAuthor() {
        const QString text = MessageMarkup::withReply(QStringLiteral("123"), QStringLiteral("sure"), 11);
        QCOMPARE(text, QStringLiteral("<reply:123@11>sure"));
        QCOMPARE(MessageMarkup::replyRef(text), QStringLiteral("123"));
        QCOMPARE(MessageMarkup::replyPing(text), quint64(11));
        QCOMPARE(MessageMarkup::body(text), QStringLiteral("sure"));

        QVERIFY(MessageMarkup::mentions(text, 11));
        QVERIFY(!MessageMarkup::mentions(text, 22));

        const QString quiet = MessageMarkup::withReply(QStringLiteral("123"), QStringLiteral("sure"), 0);
        QCOMPARE(quiet, QStringLiteral("<reply:123>sure"));
        QCOMPARE(MessageMarkup::replyPing(quiet), quint64(0));
        QVERIFY(!MessageMarkup::mentions(quiet, 11));
        QVERIFY(MessageMarkup::mentions(QStringLiteral("<reply:1>hi <@22>"), 22));
    }

    void onlyALeadingHeaderIsAReply() {
        QVERIFY(MessageMarkup::replyRef(QStringLiteral(" <reply:1>x")).isEmpty());
        QVERIFY(MessageMarkup::replyRef(QStringLiteral("x<reply:1>")).isEmpty());
        QVERIFY(MessageMarkup::replyRef(QStringLiteral("<reply:abc>x")).isEmpty());
        QCOMPARE(MessageMarkup::body(QStringLiteral("plain")), QStringLiteral("plain"));
        QCOMPARE(MessageMarkup::withReply(QString(), QStringLiteral("plain")), QStringLiteral("plain"));
    }

    void typedNamesBecomeTokens() {
        QCOMPARE(MessageMarkup::encodeMentions(QStringLiteral("hey @alice and @Bob.Smith."), idFor),
                 QStringLiteral("hey <@11> and <@22>."));
        QCOMPARE(MessageMarkup::encodeMentions(QStringLiteral("@x-9!"), idFor), QStringLiteral("<@33>!"));
    }

    void unknownNamesAndAddressesStayAsTyped() {
        QCOMPARE(MessageMarkup::encodeMentions(QStringLiteral("@nobody here"), idFor), QStringLiteral("@nobody here"));
        QCOMPARE(MessageMarkup::encodeMentions(QStringLiteral("mail alice@alice.org"), idFor),
                 QStringLiteral("mail alice@alice.org"));
        QCOMPARE(MessageMarkup::encodeMentions(QStringLiteral("@@alice"), idFor), QStringLiteral("@@alice"));
    }

    void renderingNamesTheAccountAndMarksTheSpan() {
        const auto r = MessageMarkup::render(QStringLiteral("hi <@11>, see <@99>"), nameFor);
        QCOMPARE(r.text, QStringLiteral("hi @alice, see @unknown"));
        QCOMPARE(r.mentions.size(), 2);

        QCOMPARE(r.mentions[0].start, 3);
        QCOMPARE(r.mentions[0].length, 6);
        QCOMPARE(r.mentions[0].userId, quint64(11));
        QCOMPARE(r.text.mid(r.mentions[1].start, r.mentions[1].length), QStringLiteral("@unknown"));
    }

    void everyoneAndHereNeedPermission() {
        const QString typed = QStringLiteral("@everyone and @here, ping @alice");
        QCOMPARE(MessageMarkup::encodeMentions(typed, idFor, true),
                 QStringLiteral("<@everyone> and <@here>, ping <@11>"));
        QCOMPARE(MessageMarkup::encodeMentions(typed, idFor, false),
                 QStringLiteral("@everyone and @here, ping <@11>"));

        const auto r = MessageMarkup::render(QStringLiteral("<@everyone> <@here>"), nameFor);
        QCOMPARE(r.text, QStringLiteral("@everyone @here"));
        QCOMPARE(r.mentions.size(), 2);

        QVERIFY(r.mentions[0].kind == MessageMarkup::Mention::Kind::Everyone);
        QVERIFY(r.mentions[1].kind == MessageMarkup::Mention::Kind::Here);
        QCOMPARE(r.mentions[1].start, 10);

        QVERIFY(MessageMarkup::mentionsEveryone(QStringLiteral("hi <@everyone>")));
        QVERIFY(MessageMarkup::mentionsHere(QStringLiteral("hi <@here>")));
        QVERIFY(!MessageMarkup::mentionsHere(QStringLiteral("hi @here")));
        QVERIFY(MessageMarkup::mentionedUsers(QStringLiteral("<@everyone>")).isEmpty());
    }

    void editingRestoresWhatWasTyped() {
        const QString typed = QStringLiteral("ping @alice about @bob.smith");
        const QString encoded = MessageMarkup::encodeMentions(typed, idFor);
        QCOMPARE(MessageMarkup::decodeMentions(encoded, nameFor), typed);
    }

    void mentionedUsersAreCollectedOnce() {
        const QSet<quint64> ids = MessageMarkup::mentionedUsers(QStringLiteral("<@11> <@22> <@11> <@0> <@x>"));
        QCOMPARE(ids, (QSet<quint64>{ 11, 22 }));
    }

    void lineBreaksBecomeHardButCodeIsLeftAlone() {
        QCOMPARE(MessageMarkup::withHardLineBreaks(QStringLiteral("one\ntwo\n\nthree")),
                 QStringLiteral("one  \ntwo  \n\nthree  "));
        QCOMPARE(MessageMarkup::withHardLineBreaks(QStringLiteral("a\n```\ncode\nmore\n```\nb")),
                 QStringLiteral("a  \n```\ncode\nmore\n```\nb  "));
        QCOMPARE(MessageMarkup::withHardLineBreaks(QStringLiteral("> quoted\n> more\nafter")),
                 QStringLiteral("> quoted  \n> more  \n\nafter  "));
        QCOMPARE(MessageMarkup::withHardLineBreaks(QStringLiteral("> one\n\n> two")),
                 QStringLiteral("> one  \n\n\u200B\n\n> two  "));
    }

    void tasksAreCountedAndToggledOutsideCode() {
        const QString text = QStringLiteral(
            "<reply:1>plan\n- [ ] first\n* [x] second\n```\n- [ ] not a task\n```\n> 1. [ ] quoted\n- [] nope");
        QCOMPARE(MessageMarkup::taskCount(text), 3);

        const QString once = MessageMarkup::toggleTask(text, 0);
        QVERIFY(once.contains(QStringLiteral("- [x] first")));
        QVERIFY(once.startsWith(QStringLiteral("<reply:1>")));
        QCOMPARE(MessageMarkup::toggleTask(once, 0), text);

        QVERIFY(MessageMarkup::toggleTask(text, 1).contains(QStringLiteral("* [ ] second")));
        QVERIFY(MessageMarkup::toggleTask(text, 2).contains(QStringLiteral("> 1. [x] quoted")));
        QVERIFY(MessageMarkup::toggleTask(text, 2).contains(QStringLiteral("- [ ] not a task")));
        QCOMPARE(MessageMarkup::toggleTask(text, 3), text);
        QCOMPARE(MessageMarkup::toggleTask(text, -1), text);
    }

    void typedChannelsBecomeTokens() {
        const QVector<QPair<QString, quint64>> channels = { {"general", 7}, {"Off Topic", 8}, {"Off", 9} };
        // Longest name first, ignoring case, so a name with a space wins over its first word.
        QCOMPARE(MessageMarkup::encodeChannelMentions(QStringLiteral("look in #general, #off topic and #Off."), channels),
                 QStringLiteral("look in <#7>, <#8> and <#9>."));
        // Colours, entities, a hash inside a word and unknown channels stay as typed.
        QCOMPARE(MessageMarkup::encodeChannelMentions(QStringLiteral("#ff0000 &#39; a#general #generalized #nowhere"), channels),
                 QStringLiteral("#ff0000 &#39; a#general #generalized #nowhere"));
    }

    void channelTokensShowTheCurrentName() {
        auto nameForChannel = [](quint64 id) { return id == 7 ? QStringLiteral("General Chat") : QString(); };
        const auto r = MessageMarkup::render(QStringLiteral("<@11> see <#7>"), nameFor, nameForChannel);
        QCOMPARE(r.text, QStringLiteral("@alice see #General Chat"));
        QCOMPARE(r.mentions.size(), 1);

        // Without a way to name channels, the token stays.
        QCOMPARE(MessageMarkup::render(QStringLiteral("see <#7>"), nameFor).text, QStringLiteral("see <#7>"));
        QCOMPARE(MessageMarkup::decodeMentions(QStringLiteral("<#7>!"), nameFor, nameForChannel), QStringLiteral("#General Chat!"));
    }

    void typedRolesBecomeTokens() {
        const QVector<QPair<QString, quint64>> roles = { {"Moderator", 4}, {"Server Staff", 30}, {"Server", 31} };
        // Longest name first, ignoring case, so a name with a space wins over its first word.
        QCOMPARE(MessageMarkup::encodeRoleMentions(QStringLiteral("ping @moderator, @Server Staff and @server."), roles),
                 QStringLiteral("ping <@&4>, <@&30> and <@&31>."));
        // An address, a word that only starts with the name, an unknown role
        // and an '@' already inside a user token stay as typed.
        QCOMPARE(MessageMarkup::encodeRoleMentions(QStringLiteral("mail a@moderator.org, @Moderators, @nobody, <@11>"), roles),
                 QStringLiteral("mail a@moderator.org, @Moderators, @nobody, <@11>"));
    }

    void roleTokensShowTheCurrentNameAndAreListedOnce() {
        auto nameForRole = [](quint64 id) { return id == 4 ? QStringLiteral("Moderator") : QStringLiteral("deleted role"); };
        const auto r = MessageMarkup::render(QStringLiteral("<@11> and <@&4>"), nameFor, {}, nameForRole);

        QCOMPARE(r.text, QStringLiteral("@alice and @Moderator"));
        QCOMPARE(r.mentions.size(), 2);
        QCOMPARE(int(r.mentions[1].kind), int(MessageMarkup::Mention::Kind::Role));
        QCOMPARE(r.mentions[1].userId, quint64(4));
        QCOMPARE(r.mentions[1].start, 11);

        // Without a way to name roles, the token stays; a role is never a user.
        QCOMPARE(MessageMarkup::render(QStringLiteral("hi <@&4>"), nameFor).text, QStringLiteral("hi <@&4>"));
        QVERIFY(!MessageMarkup::mentionedUsers(QStringLiteral("<@&4>")).contains(4));
        QCOMPARE(MessageMarkup::decodeMentions(QStringLiteral("<@&4>!"), nameFor, {}, nameForRole), QStringLiteral("@Moderator!"));
        QCOMPARE(MessageMarkup::mentionedRoles(QStringLiteral("<@&4> <@&9> <@&4> <@4>")), (QVector<quint64>{ 4, 9 }));
    }

    void aLinkPreviewRoundTripsBehindTheImages() {
        MessageMarkup::LinkPreview p;
        p.url = QStringLiteral("https://example.org/a:b?c=1&d=<2>");
        p.site = QStringLiteral("Example: The Site");
        p.title = QStringLiteral("A title > with: colons");
        p.description = QStringLiteral("Line one\nline two\x01");
        p.imageId = QStringLiteral("0123456789abcdef0123456789abcdef");

        const QString text = MessageMarkup::withReply(QStringLiteral("5"), MessageMarkup::withLinkPreview(p, QStringLiteral("see https://example.org")));
        const MessageMarkup::LinkPreview back = MessageMarkup::linkPreview(text);

        QCOMPARE(back.url, p.url);
        QCOMPARE(back.site, p.site);
        QCOMPARE(back.title, p.title);
        // Control characters go, and the lines are joined into one.
        QCOMPARE(back.description, QStringLiteral("Line one line two"));
        QCOMPARE(back.imageId, p.imageId);
        // The token is not part of what was typed.
        QCOMPARE(MessageMarkup::body(text), QStringLiteral("see https://example.org"));
        QCOMPARE(MessageMarkup::replyRef(text), QStringLiteral("5"));
    }

    void aLinkPreviewIsCutAndOnlyForHttps() {
        MessageMarkup::LinkPreview p;
        p.url = QStringLiteral("http://example.org");
        p.title = QStringLiteral("t");

        QCOMPARE(MessageMarkup::withLinkPreview(p, QStringLiteral("x")), QStringLiteral("x"));
        p.url = QStringLiteral("javascript:alert(1)");
        QCOMPARE(MessageMarkup::withLinkPreview(p, QStringLiteral("x")), QStringLiteral("x"));

        p.url = QStringLiteral("https://example.org");
        p.title = QString(500, QLatin1Char('t'));
        p.imageId = QStringLiteral("not an id");

        const auto back = MessageMarkup::linkPreview(MessageMarkup::withLinkPreview(p, QStringLiteral("x")));
        QCOMPARE(back.title.size(), MessageMarkup::kPreviewTitleMax);
        QVERIFY(back.imageId.isEmpty());

        // A preview with nothing to say is no preview.
        p.title.clear();
        QVERIFY(!MessageMarkup::linkPreview(MessageMarkup::withLinkPreview(p, QStringLiteral("x"))).isValid());
        // A forged token with an http link is refused on the way in too.
        QVERIFY(!MessageMarkup::linkPreview(QStringLiteral("<link:http%3A%2F%2Fexample.org::t::>x")).isValid());
    }

    void aPreviewIsOnlyForALinkTheMessageShows() {
        MessageMarkup::LinkPreview p;
        p.url = QStringLiteral("https://bank.example/login");
        p.title = QStringLiteral("Sign in");

        QVERIFY(MessageMarkup::previewFitsBody(p, QStringLiteral("see https://bank.example/login")));
        // A mention inside the path became a token; the host is still the one shown.
        QVERIFY(MessageMarkup::previewFitsBody(p, QStringLiteral("https://BANK.example/<@123>")));

        QVERIFY(!MessageMarkup::previewFitsBody(p, QStringLiteral("no link at all")));
        QVERIFY(!MessageMarkup::previewFitsBody(p, QStringLiteral("https://bank.example.elsewhere.test/login")));
        QVERIFY(!MessageMarkup::previewFitsBody(p, QStringLiteral("http://bank.example/login")));
        QVERIFY(!MessageMarkup::previewFitsBody(p, QStringLiteral("https://bank.example@elsewhere.test/")));
    }

    void aPreviewShowsItsRealHostFirst() {
        MessageMarkup::LinkPreview p;
        p.url = QStringLiteral("https://elsewhere.test/x");
        p.title = QStringLiteral("t");

        p.site = QStringLiteral("Your Bank");
        QCOMPARE(MessageMarkup::previewSiteLine(p), QStringLiteral("elsewhere.test · Your Bank"));
        p.site = QStringLiteral("ELSEWHERE.test");
        QCOMPARE(MessageMarkup::previewSiteLine(p), QStringLiteral("elsewhere.test"));

        // Another script's letters are shown as punycode, which passes for nothing.
        p.url = QStringLiteral("https://bаnk.example/");
        p.site.clear();
        QVERIFY(MessageMarkup::previewSiteLine(p).startsWith(QStringLiteral("xn--")));

        // The fields come back on one line, without anything that hides or turns text around.
        p.url = QStringLiteral("https://example.org");
        p.title = QStringLiteral("gpj") + QChar(0x202E) + QStringLiteral(".exe") + QChar(0x2028) + QStringLiteral("x");
        QCOMPARE(MessageMarkup::linkPreview(MessageMarkup::withLinkPreview(p, QString())).title, QStringLiteral("gpj.exe x"));
    }

    void theFirstPreviewableLinkIsHttpsAndOutsideCode() {
        QCOMPARE(MessageMarkup::firstPreviewableLink(QStringLiteral("look (https://example.org/a_(b)) now.")),
                 QStringLiteral("https://example.org/a_(b)"));
        QCOMPARE(MessageMarkup::firstPreviewableLink(QStringLiteral("see https://example.org/page.")),
                 QStringLiteral("https://example.org/page"));
        QCOMPARE(MessageMarkup::firstPreviewableLink(QStringLiteral("<https://example.org/x>")), QStringLiteral("https://example.org/x"));
        QCOMPARE(MessageMarkup::firstPreviewableLink(QStringLiteral("[text](https://example.org/y)")), QStringLiteral("https://example.org/y"));

        QVERIFY(MessageMarkup::firstPreviewableLink(QStringLiteral("http://example.org")).isEmpty());
        QVERIFY(MessageMarkup::firstPreviewableLink(QStringLiteral("`https://example.org` and\n```\nhttps://example.net\n```")).isEmpty());
        QVERIFY(MessageMarkup::firstPreviewableLink(QStringLiteral("xhttps://example.org")).isEmpty());
    }

    void anAttachmentNameIsAFileNameAndNothingMore() {
        // Written by whoever sent the message, and put in front of the saver
        // as the suggested name: no directories, nothing hidden or special.
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral("../../.config/autostart/x.desktop")), QStringLiteral("x.desktop"));
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral("C:\\Users\\me\\..\\.bashrc")), QStringLiteral("bashrc"));
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral("-rf important.png")), QStringLiteral("rf important.png"));
        // A space in front is no way past the dots.
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral(" .bashrc")), QStringLiteral("bashrc"));
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral(". . -~.profile")), QStringLiteral("profile"));
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral("cat\x01\x02.png")), QStringLiteral("cat.png"));
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral("holiday photo.jpg")), QStringLiteral("holiday photo.jpg"));
        QVERIFY(MessageMarkup::safeFileName(QString(200, QLatin1Char('a'))).size() <= 64);
        QVERIFY(MessageMarkup::safeFileName(QStringLiteral("...")).isEmpty());

        // Applied where the token is read, so nothing downstream sees the raw name.
        const QString token = QStringLiteral("<img:0123456789abcdef0123456789abcdef:%1:png:4x4:10:%2>")
            .arg(QString::fromLatin1(QByteArray(32, 'k').toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)),
                 QString::fromLatin1(QUrl::toPercentEncoding(QStringLiteral("../evil.png"))));

        const auto images = MessageMarkup::attachments(token);
        QCOMPARE(images.size(), 1);
        QCOMPARE(images[0].name, QStringLiteral("evil.png"));
    }

    void aTaskRightAfterTheHeaderIsStillATask() {
        const QString text = QStringLiteral("<reply:1>- [ ] first line");
        QCOMPARE(MessageMarkup::taskCount(text), 1);
        QCOMPARE(MessageMarkup::toggleTask(text, 0), QStringLiteral("<reply:1>- [x] first line"));
    }

    void imagesRoundTripBehindTheReplyHeader() {
        MessageMarkup::Attachment a;
        a.id = QStringLiteral("0123456789abcdef0123456789abcdef");
        a.key = QByteArray(32, '\xA5');
        a.type = QStringLiteral("webp");
        a.width = 1920;
        a.height = 1080;
        a.bytes = 345678;
        a.name = QStringLiteral("Bildschirmfoto 12-3 ä.png");

        MessageMarkup::Attachment b = a;
        b.id = QStringLiteral("fedcba9876543210fedcba9876543210");
        b.type = QStringLiteral("gif");
        b.name.clear();

        const QString text = MessageMarkup::withReply(QStringLiteral("77"),
            MessageMarkup::withAttachments({ a, b }, QStringLiteral("- [ ] look")), 11);
        QVERIFY(text.startsWith(QStringLiteral("<reply:77@11><img:")));

        QCOMPARE(MessageMarkup::replyRef(text), QStringLiteral("77"));
        QCOMPARE(MessageMarkup::body(text), QStringLiteral("- [ ] look"));
        QCOMPARE(MessageMarkup::attachments(text), (QVector<MessageMarkup::Attachment>{ a, b }));
        QCOMPARE(MessageMarkup::taskCount(text), 1);
        QCOMPARE(MessageMarkup::attachments(MessageMarkup::toggleTask(text, 0)), (QVector<MessageMarkup::Attachment>{ a, b }));
    }

    void filesAndVideosRoundTripBetweenTheImagesAndThePreview() {
        MessageMarkup::Attachment poster;
        poster.id = QStringLiteral("0123456789abcdef0123456789abcdef");
        poster.key = QByteArray(32, '\x11');
        poster.type = QStringLiteral("jpeg");
        poster.width = 640;
        poster.height = 360;
        poster.bytes = 20000;

        MessageMarkup::FileAttachment video;
        video.kind = MessageMarkup::FileAttachment::Kind::Video;
        video.id = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
        video.key = QByteArray(32, '\x22');
        video.bytes = 24ll * 1024 * 1024;
        video.name = QStringLiteral("Urlaub Tag 1 - Tag 2.mp4");
        video.width = 1920;
        video.height = 1080;
        video.durationMs = 83450;
        video.posterId = poster.id;

        MessageMarkup::FileAttachment file;
        file.id = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
        file.key = QByteArray(32, '\x33');
        file.bytes = 5ll * 1024 * 1024 * 1024;   // past 32 bits, as an operator may allow
        file.name = QStringLiteral("Bericht ä.pdf");

        MessageMarkup::LinkPreview p;
        p.url = QStringLiteral("https://example.org");
        p.title = QStringLiteral("t");

        const QString text = MessageMarkup::withReply(QStringLiteral("9"), MessageMarkup::withAttachments({ poster },
            MessageMarkup::withFiles({ video, file }, MessageMarkup::withLinkPreview(p, QStringLiteral("- [ ] watch")))));
        QCOMPARE(MessageMarkup::files(text), (QVector<MessageMarkup::FileAttachment>{ video, file }));
        QCOMPARE(MessageMarkup::attachments(text), (QVector<MessageMarkup::Attachment>{ poster }));
        QVERIFY(MessageMarkup::linkPreview(text).isValid());

        QCOMPARE(MessageMarkup::body(text), QStringLiteral("- [ ] watch"));
        QCOMPARE(MessageMarkup::replyRef(text), QStringLiteral("9"));
        QCOMPARE(MessageMarkup::taskCount(text), 1);
        QCOMPARE(MessageMarkup::files(MessageMarkup::toggleTask(text, 0)), (QVector<MessageMarkup::FileAttachment>{ video, file }));

        // A video need not have a poster.
        video.posterId.clear();
        QCOMPARE(MessageMarkup::files(MessageMarkup::withFiles({ video }, QString())), (QVector<MessageMarkup::FileAttachment>{ video }));
    }

    void aSoundRoundTripsWithOrWithoutItsCover() {
        MessageMarkup::FileAttachment sound;
        sound.kind = MessageMarkup::FileAttachment::Kind::Audio;
        sound.id = QStringLiteral("cccccccccccccccccccccccccccccccc");
        sound.key = QByteArray(32, '\x44');
        sound.bytes = 4200000;
        sound.name = QStringLiteral("Late night mix.ogg");
        sound.durationMs = 222000;
        sound.posterId = QStringLiteral("0123456789abcdef0123456789abcdef");

        MessageMarkup::FileAttachment file;
        file.id = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
        file.key = QByteArray(32, '\x33');
        file.bytes = 10;
        file.name = QStringLiteral("a.txt");

        const QString text = MessageMarkup::withFiles({ sound, file }, QStringLiteral("x"));
        QVERIFY(text.startsWith(QStringLiteral("<audio:")));
        QCOMPARE(MessageMarkup::files(text), (QVector<MessageMarkup::FileAttachment>{ sound, file }));
        QCOMPARE(MessageMarkup::body(text), QStringLiteral("x"));

        sound.posterId.clear();
        QCOMPARE(MessageMarkup::files(MessageMarkup::withFiles({ sound }, QString())), (QVector<MessageMarkup::FileAttachment>{ sound }));

        // A sound has no picture size to claim.
        QVERIFY(MessageMarkup::files(QStringLiteral("<audio:cccccccccccccccccccccccccccccccc:%1:1x1:5:5::a.ogg>")
                                         .arg(QString(43, QLatin1Char('A')))).isEmpty());
    }

    void aFileNameIsSafeAndKeepsItsExtension() {
        MessageMarkup::FileAttachment f;
        f.id = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
        f.key = QByteArray(32, '\x33');
        f.bytes = 10;
        f.name = QStringLiteral("../../.local/bin/") + QString(300, QLatin1Char('x')) + QStringLiteral(".tar.gz");

        const auto back = MessageMarkup::files(MessageMarkup::withFiles({ f }, QString()));
        QCOMPARE(back.size(), 1);
        QCOMPARE(back[0].name.size(), MessageMarkup::kFileNameMax);
        QVERIFY(back[0].name.endsWith(QStringLiteral("x.gz")));
        QVERIFY(!back[0].name.contains(QLatin1Char('/')));

        QCOMPARE(MessageMarkup::safeFileName(QString(100, QLatin1Char('n')) + QStringLiteral(".png")).size(), 64);
        QVERIFY(MessageMarkup::safeFileName(QString(100, QLatin1Char('n')) + QStringLiteral(".png")).endsWith(QStringLiteral(".png")));
    }

    void onlyWellFormedFilesAfterTheImagesCount() {
        const QString key(43, QLatin1Char('A'));
        const QString file = QStringLiteral("<file:0123456789abcdef0123456789abcdef:%1:300:x.bin>").arg(key);
        const QString image = QStringLiteral("<img:fedcba9876543210fedcba9876543210:%1:png:10x20:300:x.png>").arg(key);

        QCOMPARE(MessageMarkup::files(image + file + QStringLiteral("hi")).size(), 1);
        QCOMPARE(MessageMarkup::body(image + file + QStringLiteral("hi")), QStringLiteral("hi"));

        // Before an image, or later in the text, it is just text.
        QCOMPARE(MessageMarkup::files(file + image).size(), 1);
        QCOMPARE(MessageMarkup::attachments(file + image).size(), 0);
        QCOMPARE(MessageMarkup::files(QStringLiteral("hi ") + file).size(), 0);

        QString shortKey = file;
        shortKey.replace(key, QString(42, QLatin1Char('A')));
        QCOMPARE(MessageMarkup::files(shortKey).size(), 0);
        QCOMPARE(MessageMarkup::body(shortKey), shortKey);
    }

    void aCraftedMessageCarriesNoMoreThanTheComposerAllows() {
        const QString key(43, QLatin1Char('A'));
        QString images, files;
        for (int i = 0; i < 700; ++i) {
            images += QStringLiteral("<img:%1:%2:png:10x20:300:x.png>").arg(QString::number(i, 16).rightJustified(32, QLatin1Char('0')), key);
            files += QStringLiteral("<file:%1:%2:300:x.bin>").arg(QString::number(i, 16).rightJustified(32, QLatin1Char('0')), key);
        }

        QCOMPARE(MessageMarkup::attachments(images + files + QStringLiteral("hi")).size(), MessageMarkup::kMaxPerMessage);
        QCOMPARE(MessageMarkup::files(images + files + QStringLiteral("hi")).size(), MessageMarkup::kMaxPerMessage);

        // All the tokens are still the markup, not the words.
        QCOMPARE(MessageMarkup::body(images + files + QStringLiteral("hi")), QStringLiteral("hi"));
    }

    void onlyWellFormedLeadingImagesCount() {
        const QString key(43, QLatin1Char('A'));
        const QString good = QStringLiteral("<img:0123456789abcdef0123456789abcdef:%1:png:10x20:300:x.png>").arg(key);

        // Later in the text it is just text, as typed.
        QCOMPARE(MessageMarkup::attachments(QStringLiteral("hi ") + good).size(), 0);
        QCOMPARE(MessageMarkup::body(QStringLiteral("hi ") + good), QStringLiteral("hi ") + good);
        QCOMPARE(MessageMarkup::attachments(good + QStringLiteral("hi")).size(), 1);

        QString badType = good;
        badType.replace(QStringLiteral(":png:"), QStringLiteral(":svg:"));
        QCOMPARE(MessageMarkup::attachments(badType).size(), 0);
        QCOMPARE(MessageMarkup::body(badType), badType);

        QString zero = good;
        zero.replace(QStringLiteral("10x20"), QStringLiteral("0x20"));
        QCOMPARE(MessageMarkup::attachments(zero).size(), 0);
    }

    void claimedDimensionsHaveToBePossible() {
        // The numbers size layouts and buffers before a pixel is decoded, so
        // a message cannot claim a picture wider than any this client makes,
        // or one so thin it is a line.
        const QString key(43, QLatin1Char('A'));
        auto image = [&](const QString& dims) {
            return QStringLiteral("<img:0123456789abcdef0123456789abcdef:%1:png:%2:300:x.png>").arg(key, dims);
        };

        QCOMPARE(MessageMarkup::attachments(image(QStringLiteral("16384x16384"))).size(), 1);
        QCOMPARE(MessageMarkup::attachments(image(QStringLiteral("16385x100"))).size(), 0);
        QCOMPARE(MessageMarkup::attachments(image(QStringLiteral("100x16385"))).size(), 0);
        QCOMPARE(MessageMarkup::attachments(image(QStringLiteral("2000000000x1"))).size(), 0);
        QCOMPARE(MessageMarkup::attachments(image(QStringLiteral("200x10"))).size(), 1);
        QCOMPARE(MessageMarkup::attachments(image(QStringLiteral("201x10"))).size(), 0);

        auto video = [&](const QString& dims) {
            return QStringLiteral("<video:0123456789abcdef0123456789abcdef:%1:%2:1000:5000:0123456789abcdef0123456789abcdee:v.mp4>")
                .arg(key, dims);
        };

        QCOMPARE(MessageMarkup::files(video(QStringLiteral("1920x1080"))).size(), 1);
        QCOMPARE(MessageMarkup::files(video(QStringLiteral("99999x1080"))).size(), 0);
    }

    void aFileNameCannotHideWhatItIs() {
        // Windows' forbidden characters, and the invisible ones that reorder
        // or hide a name: "gpj.exe" shown as "exe.jpg" is not a picture.
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral("a<b>c:d\"e|f?g*h.txt")), QStringLiteral("abcdefgh.txt"));

        // Every invisible format character goes, not only the ones once listed:
        // U+061C turns a name around as well as U+202E does.
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral("photo") + QChar(0x061C) + QStringLiteral("gpj.exe")),
                 QStringLiteral("photogpj.exe"));
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral("a") + QChar(0x2067) + QChar(0x00AD) + QChar(0x180E)
                                             + QStringLiteral("b.txt")), QStringLiteral("ab.txt"));

        // C1 controls and the line separators too.
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral("a") + QChar(0x0085) + QChar(0x009B) + QChar(0x2028)
                                             + QChar(0x2029) + QStringLiteral("b.txt")), QStringLiteral("ab.txt"));

        // Cut by whole characters: no half of a surrogate pair at the end.
        QString emoji;
        for (int i = 0; i < 40; ++i) emoji += QString::fromUcs4(U"\U0001F600");

        for (int max : { 9, 10, 11, 63, 64 }) {
            const QString cut = MessageMarkup::safeFileName(emoji, max);
            QVERIFY(cut.size() <= max);
            QVERIFY(cut.isValidUtf16());
            const QString withExt = MessageMarkup::safeFileName(emoji + QStringLiteral(".png"), max);
            QVERIFY(withExt.size() <= max);
            QVERIFY(withExt.isValidUtf16());
        }

        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral("photo\u202Egpj.exe")), QStringLiteral("photogpj.exe"));
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral("a\u200Bb\uFEFFc.png")), QStringLiteral("abc.png"));

        // Trailing dots and spaces are dropped by Windows; the name is what is left.
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral("report.pdf. . ")), QStringLiteral("report.pdf"));

        // Device names are not files, whatever their extension.
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral("CON")), QStringLiteral("_CON"));
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral("lpt1.txt")), QStringLiteral("_lpt1.txt"));
        QCOMPARE(MessageMarkup::safeFileName(QStringLiteral("console.txt")), QStringLiteral("console.txt"));
    }
};

QTEST_APPLESS_MAIN(TestMessageMarkup)
#include "tst_messagemarkup.moc"
