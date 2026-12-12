/**
 * @file tst_pages.cpp
 * @brief Pages over the main window, and overlays over it.
 * @author SashexSRB
 *
 * What the single-window interface rests on: a page opens over the chat and
 * closes back to it with the focus where it was, the end of a login closes
 * its pages and overlays, nothing behind an overlay can be reached while it
 * is open, a settings page shows the section chosen from its list, the
 * prompts every controller asks through wait or not as they promise, and the
 * login page switches between signing in, registering and recovering.
 */

#include "src/ui/composer/DynQTextEdit.h"
#include "src/ui/shell/Overlay.h"
#include "src/ui/shell/OverlayMessages.h"
#include "src/ui/shell/Page.h"
#include "src/ui/shell/PageStack.h"
#include "src/ui/pages/settings/SettingsPage.h"
#include "src/ui/prompts/QtUserPrompts.h"
#include "src/ui/pages/login/LoginPage.h"
#include "src/ui/pages/startup/RecoveryDetailsPage.h"
#include "src/ui/pages/login/RecoveryForm.h"
#include "src/ui/pages/login/RegisterForm.h"
#include "src/ui/pages/settings/server/InvitesSection.h"
#include "src/ui/pages/settings/server/VoiceChannelEditor.h"
#include "src/ui/pages/settings/server/MembersSection.h"
#include "src/ui/people/MemberCard.h"
#include "src/ui/people/RolePicker.h"
#include "src/ui/people/RolePill.h"
#include "src/ui/pages/settings/server/AdminUserModel.h"
#include "src/session/ClientSession.h"
#include "src/model/Role.h"
#include "src/crypto/Bip39.h"
#include "ui_loginPage.h"

#include <algorithm>
#include <QClipboard>
#include <QApplication>
#include <QColorDialog>
#include <QDateTime>
#include <QFrame>
#include <QComboBox>
#include <QDialog>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QHelpEvent>
#include <QListView>
#include <QListWidget>
#include <QMenu>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QSpinBox>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QFontDatabase>
#include <QFontInfo>
#include <QTest>
#include <QTextDocument>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QTranslator>
#include <QVBoxLayout>

using synapsys::ui::Overlay;
using synapsys::ui::OverlayOptions;
using synapsys::ui::Page;
using synapsys::ui::PageStack;
using synapsys::ui::Scope;
using synapsys::ui::SettingsPage;

namespace {

    /**
     * @class TestPage
     * @brief A page with one field, whose answer to canClose() the test sets.
     */
    class TestPage : public Page {
    public:
        explicit TestPage(const QString& key, Scope scope = Scope::Session) : Page(key, scope) {
            auto* layout = new QVBoxLayout(body());
            field = new QLineEdit(body());
            layout->addWidget(field);
        }

        bool canClose() override { ++asked; return allowClose; }

        QLineEdit* field = nullptr;
        bool allowClose = true;
        int asked = 0;
        int retranslated = 0;

    protected:
        void retranslate() override { ++retranslated; }
    };

    /**
     * @class TestDialog
     * @brief A dialog of two fields and OK/Cancel, as the client's dialogs are built.
     */
    class TestDialog : public QDialog {
    public:
        TestDialog() {
            auto* layout = new QVBoxLayout(this);
            first = new QLineEdit(this);
            second = new QLineEdit(this);
            buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);

            layout->addWidget(first);
            layout->addWidget(second);
            layout->addWidget(buttons);

            connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
            connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        }

        QLineEdit* first = nullptr;
        QLineEdit* second = nullptr;
        QDialogButtonBox* buttons = nullptr;
    };

    /**
     * @class AnyTranslator
     * @brief Translates nothing, but installing it tells every widget the language changed.
     */
    class AnyTranslator : public QTranslator {
    public:
        bool isEmpty() const override { return false; }
        QString translate(const char*, const char*, const char*, int) const override { return {}; }
    };

}

class TestPages : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void openShowsThePageAndCloseGoesBack();
    void aPinnedPageStaysOnTopUntilItCloses();
    void closeRestoresTheFocus();
    void escAndTheCloseButtonClose();
    void canCloseCanRefuse();
    void forceDoesNotAsk();
    void sameKeyIsRaisedNotOpenedTwice();
    void pagesStackAndUnwind();
    void baseChangesUnderOpenPages();
    void endOfLoginClosesSessionPagesOnly();
    void pageDeletedElsewhereLeaves();
    void languageSwitchReachesOpenPages();

    void overlayCoversTheWindowAndFollowsIt();
    void dialogIsEmbeddedAndAcceptReportsBack();
    void escRejectsADialog();
    void clickBesideTheCardDismisses();
    void notDismissibleStaysOpen();
    void tabStaysInsideTheOverlay();
    void focusTakenFromBehindComesBack();
    void shortcutsBehindDoNotFire();
    void shiftEnterStartsALineTheMessageKeeps();
    void shortcutsInsideStillFire();
    void stackedOverlaysHandFocusDown();
    void endOfLoginClosesSessionOverlays();
    void plainWidgetClosesItsOverlay();
    void overlayDeletedWithItsWindow();
    void overlayShowsTheDialogsTitle();
    void overlayKeepsTheDialogsChosenFocus();

    void noticeShowsAndCloses();
    void noticeShowsMarkupAsText();
    void confirmRunsOnlyOnYes();
    void confirmIsDroppedWithItsAsker();

    void settingsShowsTheFirstSection();
    void settingsSwitchesSectionsAndTitle();
    void settingsRenamesForALanguageSwitch();
    void settingsSectionsScroll();
    void settingsActionsAreButtons();
    void settingsPageTakesTheFocusItself();
    void settingsHidesSectionsAndMovesOff();
    void settingsFillTheWidthOthersStayCentred();

    void textIsAskedForAndGiven();
    void textAskedForCanBeCancelled();
    void colourPickerStaysInTheWindow();
    void itemIsAskedForAndChosen();
    void itemIsChosenByPlaceNotByText();
    void askedTextLabelsAreText();
    void overlayHeadingCanBeLeftOff();

    void promptNoticeReturnsAndOutlastsTheLogin();
    void promptQuestionWaitsForTheAnswer();
    void promptQuestionDismissedIsNo();
    void serverIdentityShowsTheFingerprintFirstAndAlone();
    void serverIdentityQuestionCanBeWithdrawn();
    void promptDmRequestAcceptAndReject();
    void promptQuestionEndsWithItsWindow();

    void loginStartsOnSignInAndSwitches();
    void loginNamesTheServer();
    void loginEnterSignsIn();
    void loginAfterRegisteringFillsTheName();
    void registerChecksBeforeSending();
    void recoveryChecksBeforeSending();
    void recoveryByPhraseChecksThePhrase();
    void recoveryRefusesAnAccountIdThatIsNotOne();
    void loginFormsForgetWhatWasTypedWhenLeft();

    void pageThatCannotBeClosedByTheUser();
    void recoveryDetailsOutlastTheLogin();
    void recoveryDetailsShowWhatTheyHave();

    void invitesPickTheLengthAndKeepEarlierCodes();
    void invitesAreLetGoWhenTheConnectionEnds();
    void aVoiceEditorWithoutSettingsHoldsNothingOfAnotherChannel();
    void invitesShowCodesAsText();
    void settingsHeadingsAreText();

    void membersShowRoleNamesAsText();
    void rolePickerTicksSeveralAndAddsThem();
    void memberCardGrowsForSeveralRolesAndCopiesTheId();

private:
    /** @return The page the stack shows. */
    QWidget* shown() const { return host->currentWidget(); }

    QMainWindow* window = nullptr;
    QStackedWidget* host = nullptr;
    QWidget* login = nullptr;
    QWidget* chat = nullptr;
    QLineEdit* composer = nullptr;
    PageStack* pages = nullptr;
};

void TestPages::init() {
    window = new QMainWindow;
    host = new QStackedWidget(window);
    window->setCentralWidget(host);

    login = new QWidget(host);
    chat = new QWidget(host);
    auto* chatLayout = new QVBoxLayout(chat);
    composer = new QLineEdit(chat);
    chatLayout->addWidget(composer);

    host->addWidget(login);
    host->addWidget(chat);
    pages = new PageStack(host);
    pages->setBase(chat);

    window->resize(1000, 700);
    window->show();
    QVERIFY(QTest::qWaitForWindowActive(window));

    composer->setFocus();
    QTRY_COMPARE(QApplication::focusWidget(), composer);
}

void TestPages::cleanup() {
    delete window;
    window = nullptr;

    // Whatever was closed is deleted later; let it go before the next test.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void TestPages::openShowsThePageAndCloseGoesBack() {
    QSignalSpy top(pages, &PageStack::topChanged);
    auto* page = new TestPage("profile");
    pages->open(page);

    QCOMPARE(shown(), page);
    QCOMPARE(pages->top(), page);
    QCOMPARE(pages->count(), 1);
    QCOMPARE(top.count(), 1);

    QVERIFY(pages->close(page));
    QCOMPARE(shown(), chat);
    QCOMPARE(pages->top(), nullptr);
    QCOMPARE(host->indexOf(page), -1);
    QCOMPARE(top.count(), 2);
    QCOMPARE(top.last().first().value<Page*>(), nullptr);
}

void TestPages::aPinnedPageStaysOnTopUntilItCloses() {
    auto* lock = new TestPage("lock");
    pages->openPinned(lock);
    QCOMPARE(shown(), lock);

    // What opens, or is raised, meanwhile goes in under it, out of sight.
    auto* settings = new TestPage("settings");
    pages->open(settings);
    QCOMPARE(shown(), lock);
    QCOMPARE(pages->top(), lock);
    QVERIFY(pages->raise("settings"));
    QCOMPARE(shown(), lock);
    QTRY_COMPARE(QApplication::focusWidget(), lock->field);

    // Once it closes, what opened under it shows, and opening is as before.
    QVERIFY(pages->close(lock, true));
    QCOMPARE(shown(), settings);
    auto* profile = new TestPage("profile");
    pages->open(profile);
    QCOMPARE(shown(), profile);
}

void TestPages::closeRestoresTheFocus() {
    auto* page = new TestPage("profile");
    pages->open(page);

    // The page's first control has it while it is open.
    QTRY_COMPARE(QApplication::focusWidget(), page->field);

    pages->close(page);
    QTRY_COMPARE(QApplication::focusWidget(), composer);
}

void TestPages::escAndTheCloseButtonClose() {
    auto* page = new TestPage("profile");
    pages->open(page);
    QTRY_COMPARE(QApplication::focusWidget(), page->field);

    // A field does not take Esc, so it reaches the page.
    QTest::keyClick(page->field, Qt::Key_Escape);
    QCOMPARE(shown(), chat);

    auto* again = new TestPage("profile");
    pages->open(again);

    auto* close = again->findChild<QAbstractButton*>("pageClose");
    QVERIFY(close);
    QVERIFY(!close->toolTip().isEmpty());
    QTest::mouseClick(close, Qt::LeftButton);
    QCOMPARE(shown(), chat);
}

void TestPages::canCloseCanRefuse() {
    auto* page = new TestPage("roles");
    page->allowClose = false;
    pages->open(page);

    QTest::keyClick(page->field, Qt::Key_Escape);
    QCOMPARE(page->asked, 1);
    QCOMPARE(shown(), page);

    QVERIFY(!pages->close(page));
    QCOMPARE(shown(), page);

    page->allowClose = true;
    QVERIFY(pages->close(page));
    QCOMPARE(shown(), chat);
}

void TestPages::forceDoesNotAsk() {
    auto* page = new TestPage("roles");
    page->allowClose = false;
    pages->open(page);

    QVERIFY(pages->close(page, true));
    QCOMPARE(page->asked, 0);
    QCOMPARE(shown(), chat);
}

void TestPages::sameKeyIsRaisedNotOpenedTwice() {
    auto* first = new TestPage("roles");
    auto* other = new TestPage("users");
    pages->open(first);
    pages->open(other);

    QCOMPARE(shown(), other);

    QPointer<TestPage> duplicate = new TestPage("roles");
    pages->open(duplicate);
    QCOMPARE(pages->count(), 2);
    QCOMPARE(shown(), first);
    QCOMPARE(pages->find("roles"), first);

    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(!duplicate);

    QVERIFY(pages->raise("users"));
    QCOMPARE(shown(), other);
    QVERIFY(!pages->raise("nothing"));
}

void TestPages::pagesStackAndUnwind() {
    auto* lower = new TestPage("server");
    pages->open(lower);
    QTRY_COMPARE(QApplication::focusWidget(), lower->field);

    auto* upper = new TestPage("permissions");
    pages->open(upper);
    QCOMPARE(shown(), upper);

    pages->close(upper);
    QCOMPARE(shown(), lower);
    QTRY_COMPARE(QApplication::focusWidget(), lower->field);

    pages->close(lower);
    QCOMPARE(shown(), chat);
    QTRY_COMPARE(QApplication::focusWidget(), composer);

    // Closing one below the top leaves the top where it is.
    auto* a = new TestPage("a");
    auto* b = new TestPage("b");
    pages->open(a);
    pages->open(b);

    pages->close(a);
    QCOMPARE(shown(), b);
    QCOMPARE(pages->count(), 1);
}

void TestPages::baseChangesUnderOpenPages() {
    auto* page = new TestPage("settings", Scope::App);
    pages->open(page);
    pages->setBase(login);

    // Logging out, say, while the page is up: it stays up, over the new base.
    QCOMPARE(shown(), page);
    pages->close(page);
    QCOMPARE(shown(), login);
}

void TestPages::endOfLoginClosesSessionPagesOnly() {
    auto* app = new TestPage("register", Scope::App);
    auto* session = new TestPage("roles", Scope::Session);
    session->allowClose = false;
    pages->open(app);
    pages->open(session);

    pages->closeAll(Scope::Session);
    QCOMPARE(session->asked, 0);
    QCOMPARE(pages->count(), 1);
    QCOMPARE(pages->top(), app);
    QCOMPARE(shown(), app);
}

void TestPages::pageDeletedElsewhereLeaves() {
    auto* page = new TestPage("profile");
    pages->open(page);
    QSignalSpy top(pages, &PageStack::topChanged);

    delete page;
    QCOMPARE(pages->count(), 0);
    QCOMPARE(shown(), chat);
    QCOMPARE(top.count(), 1);
}

void TestPages::languageSwitchReachesOpenPages() {
    auto* page = new TestPage("profile");
    pages->open(page);

    AnyTranslator translator;
    QCoreApplication::installTranslator(&translator);
    QCoreApplication::removeTranslator(&translator);
    QTRY_VERIFY(page->retranslated >= 1);
}

void TestPages::overlayCoversTheWindowAndFollowsIt() {
    auto* overlay = Overlay::open(new TestDialog, composer);
    QCOMPARE(overlay->parentWidget(), window);
    QCOMPARE(overlay->geometry(), window->rect());
    QCOMPARE(Overlay::topmost(window), overlay);

    window->resize(1200, 800);
    QTRY_COMPARE(overlay->geometry(), window->rect());

    // The card fits its content and sits in the middle.
    auto* card = overlay->findChild<QFrame*>("overlayCard");
    QVERIFY(card);
    QTRY_VERIFY(card->width() < window->width() / 2);
    QVERIFY(qAbs(card->geometry().center().x() - overlay->rect().center().x()) <= 1);
    QVERIFY(qAbs(card->geometry().center().y() - overlay->rect().center().y()) <= 1);
}

void TestPages::dialogIsEmbeddedAndAcceptReportsBack() {
    auto* dialog = new TestDialog;
    QSignalSpy finished(dialog, &QDialog::finished);
    QPointer<Overlay> overlay = Overlay::open(dialog, composer);
    QSignalSpy closed(overlay.data(), &Overlay::closed);

    QVERIFY(!dialog->isWindow());
    QVERIFY(dialog->isVisible());
    QTRY_COMPARE(QApplication::focusWidget(), dialog->first);

    // Enter presses the default button, as it does in a dialog window.
    dialog->buttons->button(QDialogButtonBox::Ok)->setDefault(true);
    QTest::keyClick(dialog->first, Qt::Key_Return);

    QCOMPARE(finished.count(), 1);
    QCOMPARE(finished.first().first().toInt(), int(QDialog::Accepted));
    QCOMPARE(closed.count(), 1);
    QCOMPARE(Overlay::topmost(window), nullptr);
    QTRY_COMPARE(QApplication::focusWidget(), composer);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(!overlay);
}

void TestPages::escRejectsADialog() {
    auto* dialog = new TestDialog;
    QSignalSpy finished(dialog, &QDialog::finished);
    Overlay::open(dialog, composer);
    QTRY_COMPARE(QApplication::focusWidget(), dialog->first);

    QTest::keyClick(dialog->first, Qt::Key_Escape);
    QCOMPARE(finished.count(), 1);
    QCOMPARE(finished.first().first().toInt(), int(QDialog::Rejected));
    QCOMPARE(Overlay::topmost(window), nullptr);
}

void TestPages::clickBesideTheCardDismisses() {
    auto* dialog = new TestDialog;
    QSignalSpy finished(dialog, &QDialog::finished);
    auto* overlay = Overlay::open(dialog, composer);
    auto* card = overlay->findChild<QFrame*>("overlayCard");
    QTRY_VERIFY(card->geometry().top() > 10);

    // On the card: nothing.
    QTest::mouseClick(overlay, Qt::LeftButton, {}, card->geometry().center());
    QCOMPARE(finished.count(), 0);
    // Beside it: rejected, as Esc would.
    QTest::mouseClick(overlay, Qt::LeftButton, {}, QPoint(5, 5));
    QCOMPARE(finished.count(), 1);
    QCOMPARE(finished.first().first().toInt(), int(QDialog::Rejected));
}

void TestPages::notDismissibleStaysOpen() {
    auto* content = new QLineEdit;
    OverlayOptions options;
    options.dismissible = false;
    auto* overlay = Overlay::open(content, composer, options);

    QTest::mouseClick(overlay, Qt::LeftButton, {}, QPoint(5, 5));
    QTest::keyClick(content, Qt::Key_Escape);
    QCOMPARE(Overlay::topmost(window), overlay);
    QVERIFY(content->isVisible());
}

void TestPages::tabStaysInsideTheOverlay() {
    auto* dialog = new TestDialog;
    Overlay::open(dialog, composer);
    QTRY_COMPARE(QApplication::focusWidget(), dialog->first);

    // Round and round the dialog's own controls, never out to the composer.
    QSet<QWidget*> reached;
    for (int i = 0; i < 12; ++i) {
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
        QWidget* now = QApplication::focusWidget();
        QVERIFY(now);
        QVERIFY2(dialog->isAncestorOf(now), qPrintable(now->metaObject()->className()));
        reached.insert(now);
    }

    QVERIFY(reached.contains(dialog->first));
    QVERIFY(reached.contains(dialog->second));

    for (int i = 0; i < 12; ++i) {
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Backtab);
        QVERIFY(dialog->isAncestorOf(QApplication::focusWidget()));
    }
}

void TestPages::focusTakenFromBehindComesBack() {
    auto* dialog = new TestDialog;
    Overlay::open(dialog, composer);
    QTRY_COMPARE(QApplication::focusWidget(), dialog->first);

    // Something behind grabs the focus, as code reacting to a message might.
    composer->setFocus();
    QTRY_VERIFY(dialog->isAncestorOf(QApplication::focusWidget()));
}

void TestPages::shiftEnterStartsALineTheMessageKeeps() {
    DynQTextEdit input(chat);
    input.show();
    input.setFocus();
    QTest::keyClicks(&input, QStringLiteral("```"));
    QTest::keyClick(&input, Qt::Key_Return, Qt::ShiftModifier);
    QTest::keyClicks(&input, QStringLiteral("code"));
    QTest::keyClick(&input, Qt::Key_Enter, Qt::ShiftModifier | Qt::KeypadModifier);
    QTest::keyClicks(&input, QStringLiteral("```"));
    QCOMPARE(input.typedText(), QStringLiteral("```\ncode\n```"));
    QCOMPARE(input.document()->blockCount(), 3);

    // Pasted text may still hold a soft break; it is sent as a line all the same.
    input.clear();
    input.insertPlainText(QStringLiteral("a") + QChar(QChar::LineSeparator) + QStringLiteral("b"));
    QCOMPARE(input.typedText(), QStringLiteral("a\nb"));
}

void TestPages::shortcutsBehindDoNotFire() {
    auto* behind = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_K), chat);
    QSignalSpy fired(behind, &QShortcut::activated);
    QTest::keyClick(composer, Qt::Key_K, Qt::ControlModifier);
    QCOMPARE(fired.count(), 1);

    auto* dialog = new TestDialog;
    Overlay::open(dialog, composer);
    QTRY_COMPARE(QApplication::focusWidget(), dialog->first);
    QTest::keyClick(dialog->first, Qt::Key_K, Qt::ControlModifier);
    QCOMPARE(fired.count(), 1);

    dialog->reject();
    QTRY_COMPARE(QApplication::focusWidget(), composer);
    QTest::keyClick(composer, Qt::Key_K, Qt::ControlModifier);
    QCOMPARE(fired.count(), 2);
}

void TestPages::shortcutsInsideStillFire() {
    auto* dialog = new TestDialog;
    auto* inside = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_J), dialog);
    QSignalSpy fired(inside, &QShortcut::activated);
    Overlay::open(dialog, composer);
    QTRY_COMPARE(QApplication::focusWidget(), dialog->first);
    QTest::keyClick(dialog->first, Qt::Key_J, Qt::ControlModifier);
    QCOMPARE(fired.count(), 1);
}

void TestPages::stackedOverlaysHandFocusDown() {
    auto* lower = new TestDialog;
    auto* lowerOverlay = Overlay::open(lower, composer);
    QTRY_COMPARE(QApplication::focusWidget(), lower->first);
    lower->second->setFocus();
    QTRY_COMPARE(QApplication::focusWidget(), lower->second);

    // A confirmation asked from inside a dialog.
    auto* upper = new TestDialog;
    auto* upperOverlay = Overlay::open(upper, lower->second);
    QCOMPARE(Overlay::topmost(window), upperOverlay);
    QTRY_COMPARE(QApplication::focusWidget(), upper->first);
    // The lower one is behind too, like everything else.
    lower->first->setFocus();
    QTRY_VERIFY(upper->isAncestorOf(QApplication::focusWidget()));

    upper->reject();
    QCOMPARE(Overlay::topmost(window), lowerOverlay);
    QTRY_VERIFY(lower->isAncestorOf(QApplication::focusWidget()));

    lower->reject();
    QCOMPARE(Overlay::topmost(window), nullptr);
    QTRY_COMPARE(QApplication::focusWidget(), composer);
}

void TestPages::endOfLoginClosesSessionOverlays() {
    auto* sessionDialog = new TestDialog;
    QSignalSpy finished(sessionDialog, &QDialog::finished);
    QPointer<Overlay> session = Overlay::open(sessionDialog, composer);
    QSignalSpy closed(session.data(), &Overlay::closed);

    OverlayOptions appOptions;
    appOptions.scope = Scope::App;
    QPointer<Overlay> app = Overlay::open(new TestDialog, composer, appOptions);

    Overlay::closeAll(window, Scope::Session);
    QCOMPARE(closed.count(), 1);
    QCOMPARE(finished.count(), 0);
    QCOMPARE(Overlay::topmost(window), app.data());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(!session);
    QVERIFY(app);
}

void TestPages::plainWidgetClosesItsOverlay() {
    auto* content = new QPushButton("Done");
    connect(content, &QPushButton::clicked, content, &QWidget::close);
    auto* overlay = Overlay::open(content, composer);
    QSignalSpy closed(overlay, &Overlay::closed);

    QTest::mouseClick(content, Qt::LeftButton);
    QCOMPARE(closed.count(), 1);

    // Minimised with its window is not closed.
    auto* field = new QLineEdit;
    auto* other = Overlay::open(field, composer);
    window->showMinimized();
    QCoreApplication::processEvents();
    window->showNormal();
    QCoreApplication::processEvents();
    QCOMPARE(Overlay::topmost(window), other);
}

void TestPages::overlayDeletedWithItsWindow() {
    auto* dialog = new TestDialog;
    QPointer<TestDialog> watch = dialog;
    Overlay::open(dialog, composer);
    delete window;
    window = nullptr;
    QVERIFY(!watch);

    // Nothing it left behind gets in the way of the next window.
    QMainWindow next;
    auto* field = new QLineEdit(&next);
    next.setCentralWidget(field);
    auto* shortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_K), &next);
    QSignalSpy fired(shortcut, &QShortcut::activated);

    next.show();
    QVERIFY(QTest::qWaitForWindowActive(&next));
    QTest::keyClick(field, Qt::Key_K, Qt::ControlModifier);
    QCOMPARE(fired.count(), 1);
}

void TestPages::overlayShowsTheDialogsTitle() {
    auto* dialog = new TestDialog;
    dialog->setWindowTitle("Edit Image");
    auto* overlay = Overlay::open(dialog, composer);

    auto* title = overlay->findChild<QLabel*>("overlayTitle");
    QVERIFY(title);
    QCOMPARE(title->text(), QString("Edit Image"));
    QVERIFY(title->isVisible());

    // It follows a retitled dialog, as one retranslated is.
    dialog->setWindowTitle("Bild bearbeiten");
    QCOMPARE(title->text(), QString("Bild bearbeiten"));

    // None, no heading.
    auto* plain = Overlay::open(new QLineEdit, composer);
    QVERIFY(!plain->findChild<QLabel*>("overlayTitle")->isVisible());
}

void TestPages::overlayKeepsTheDialogsChosenFocus() {
    // A dialog that put the focus on its second field, as one asking for a password does.
    auto* dialog = new TestDialog;
    dialog->second->setFocus();
    Overlay::open(dialog, composer);
    QTRY_COMPARE(QApplication::focusWidget(), dialog->second);
}

void TestPages::noticeShowsAndCloses() {
    synapsys::ui::showNotice(composer, synapsys::ui::Notice::Warning, "Invalid Image", "That file could not be read as an image.");
    Overlay* overlay = Overlay::topmost(window);
    QVERIFY(overlay);

    auto* box = qobject_cast<QMessageBox*>(overlay->content());
    QVERIFY(box);
    QCOMPARE(box->text(), QString("That file could not be read as an image."));
    QCOMPARE(overlay->findChild<QLabel*>("overlayTitle")->text(), QString("Invalid Image"));

    QTRY_VERIFY(box->isAncestorOf(QApplication::focusWidget()));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
    QCOMPARE(Overlay::topmost(window), nullptr);
}

void TestPages::noticeShowsMarkupAsText() {
    // What a server sends is shown as it is: no link to click, no formatting.
    const QString body = QStringLiteral("<a href=\"file:///etc/passwd\">Verify your account</a>");
    synapsys::ui::showNotice(composer, synapsys::ui::Notice::Info, "<b>Official</b>", body);

    Overlay* overlay = Overlay::topmost(window);
    auto* box = qobject_cast<QMessageBox*>(overlay->content());
    QVERIFY(box);
    QCOMPARE(box->textFormat(), Qt::PlainText);

    auto* label = box->findChild<QLabel*>("qt_msgbox_label");
    QVERIFY(label);
    QCOMPARE(label->textFormat(), Qt::PlainText);
    QCOMPARE(label->text(), body);
    QCOMPARE(overlay->findChild<QLabel*>("overlayTitle")->textFormat(), Qt::PlainText);

    overlay->finish();

    synapsys::ui::askToConfirm(composer, "Question", body, [] {});
    box = qobject_cast<QMessageBox*>(Overlay::topmost(window)->content());
    QCOMPARE(box->textFormat(), Qt::PlainText);
    Overlay::topmost(window)->finish();
}

void TestPages::confirmRunsOnlyOnYes() {
    int yes = 0;
    const auto ask = [&] {
        synapsys::ui::askToConfirm(composer, "Generate new backup codes?", "All eight stop working.", [&] { ++yes; });
        return qobject_cast<QMessageBox*>(Overlay::topmost(window)->content());
    };

    // Enter takes the default, which is no.
    QMessageBox* box = ask();
    QTRY_VERIFY(box->isAncestorOf(QApplication::focusWidget()));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
    QCOMPARE(yes, 0);

    // Esc is no.
    box = ask();
    QTRY_VERIFY(box->isAncestorOf(QApplication::focusWidget()));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    QCOMPARE(yes, 0);
    QCOMPARE(Overlay::topmost(window), nullptr);

    // A click beside it is no.
    box = ask();
    QTest::mouseClick(Overlay::topmost(window), Qt::LeftButton, {}, QPoint(5, 5));
    QCOMPARE(yes, 0);

    box = ask();
    QTest::mouseClick(box->button(QMessageBox::Yes), Qt::LeftButton);
    QCOMPARE(yes, 1);
    QCOMPARE(Overlay::topmost(window), nullptr);
}

void TestPages::confirmIsDroppedWithItsAsker() {
    auto* asker = new QLineEdit(chat);
    asker->show();
    int yes = 0;
    synapsys::ui::askToConfirm(asker, "Delete?", "Really?", [&] { ++yes; });
    auto* box = qobject_cast<QMessageBox*>(Overlay::topmost(window)->content());

    delete asker;
    QTest::mouseClick(box->button(QMessageBox::Yes), Qt::LeftButton);
    QCOMPARE(yes, 0);
}

namespace {
    /** @brief A settings page of two headings, three sections and one action. */
    class TestSettings : public SettingsPage {
    public:
        TestSettings() : SettingsPage("settings") {
            addHeading("User settings");
            profileField = new QLineEdit;
            profile = addSection(profileField, "Profile");

            tall = new QWidget;
            tall->setMinimumHeight(3000);
            security = addSection(tall, "Security");

            addHeading("App settings");
            display = addSection(new QLabel("Display"), "Display");

            addSeparator();
            disconnect = addAction("Disconnect");
        }
        int profile, security, display;
        QLineEdit* profileField;
        QWidget* tall;
        QPushButton* disconnect;
    };

    /** @return The list entry that says @p text. */
    QPushButton* entry(QWidget* page, const QString& text) {
        for (auto* b : page->findChildren<QPushButton*>())
            if (b->text() == text && b->property("class") == "navItem") return b;
        return nullptr;
    }
}

void TestPages::settingsShowsTheFirstSection() {
    auto* page = new TestSettings;
    pages->open(page);

    QCOMPARE(page->currentSection(), page->profile);
    QCOMPARE(page->title(), QString("Profile"));
    QVERIFY(entry(page, "Profile")->isChecked());
    QVERIFY(page->profileField->isVisible());
    QVERIFY(!page->tall->isVisible());

    // The list sits on the page's left panel, left of the heading.
    QVERIFY(entry(page, "Profile")->mapTo(page, QPoint()).x() < page->findChild<QLabel*>("pageTitle")->mapTo(page, QPoint()).x());
}

void TestPages::settingsSwitchesSectionsAndTitle() {
    auto* page = new TestSettings;
    pages->open(page);
    QSignalSpy changed(page, &SettingsPage::currentSectionChanged);

    QTest::mouseClick(entry(page, "Display"), Qt::LeftButton);
    QCOMPARE(page->currentSection(), page->display);
    QCOMPARE(page->title(), QString("Display"));
    QCOMPARE(changed.count(), 1);
    QVERIFY(!entry(page, "Profile")->isChecked());
    QVERIFY(entry(page, "Display")->isChecked());

    page->setCurrentSection(page->security);
    QCOMPARE(page->title(), QString("Security"));
    QVERIFY(page->tall->isVisible());

    // The same one again changes nothing.
    page->setCurrentSection(page->security);
    QCOMPARE(changed.count(), 2);
    page->setCurrentSection(99);
    QCOMPARE(page->currentSection(), page->security);
}

void TestPages::settingsRenamesForALanguageSwitch() {
    auto* page = new TestSettings;
    pages->open(page);
    page->setSectionTitle(page->profile, "Profil");
    page->setSectionTitle(page->display, "Anzeige");
    QCOMPARE(page->title(), QString("Profil"));
    QVERIFY(entry(page, "Anzeige"));

    // A language switch reads every title and heading again from its key.
    page->retranslateNav();
    QCOMPARE(page->title(), QString("Profile"));
    QVERIFY(entry(page, "Display"));
    bool headed = false;
    for (auto* l : page->findChildren<QLabel*>("navHeading")) headed |= l->text() == "User settings";
    QVERIFY(headed);
}

void TestPages::settingsSectionsScroll() {
    auto* page = new TestSettings;
    pages->open(page);
    page->setCurrentSection(page->security);

    // Taller than the window, it scrolls inside the page instead of stretching it.
    QScrollArea* scroll = nullptr;
    for (QWidget* w = page->tall; w && !scroll; w = w->parentWidget()) scroll = qobject_cast<QScrollArea*>(w);
    QVERIFY(scroll);
    QTRY_VERIFY(scroll->verticalScrollBar()->maximum() > 0);
    QVERIFY(page->height() <= window->height());
}

void TestPages::settingsActionsAreButtons() {
    auto* page = new TestSettings;
    pages->open(page);
    QSignalSpy clicked(page->disconnect, &QPushButton::clicked);
    QTest::mouseClick(page->disconnect, Qt::LeftButton);
    QCOMPARE(clicked.count(), 1);

    // Not a section: what is shown stays.
    QCOMPARE(page->currentSection(), page->profile);
    QVERIFY(!page->disconnect->isCheckable());
}

void TestPages::settingsPageTakesTheFocusItself() {
    auto* page = new TestSettings;
    pages->open(page);

    // Not the first entry of the list, which would show a focus frame on opening.
    QTRY_COMPARE(QApplication::focusWidget(), page);
    QTest::keyClick(page, Qt::Key_Escape);
    QCOMPARE(shown(), chat);
}

void TestPages::settingsFillTheWidthOthersStayCentred() {
    window->resize(2560, 1080);
    auto* settings = new TestSettings;
    pages->open(settings);
    QTRY_VERIFY(settings->body()->width() > 2000);

    // The list's panel keeps its own width, a panel's gap from the window's left edge.
    auto* side = settings->findChild<QWidget*>("pageSide");
    QCOMPARE(side->x(), 8);
    QVERIFY(side->width() < 300);

    // A page without a list stays as wide as it reads well, centred.
    auto* plain = new TestPage("plain");
    pages->open(plain);
    QTRY_VERIFY(plain->body()->width() > 0);
    QVERIFY(plain->body()->width() <= 960);
    const QRect column = plain->findChild<QWidget*>("pageColumn")->geometry();
    const int middle = plain->findChild<QWidget*>("pageMain")->mapTo(plain, column.center()).x();
    QVERIFY(qAbs(middle - plain->width() / 2) < 200);
}

void TestPages::settingsHidesSectionsAndMovesOff() {
    auto* page = new TestSettings;
    pages->open(page);
    QVERIFY(page->hasVisibleSection());

    // The one shown goes: the first one still listed is shown instead.
    page->setSectionVisible(page->profile, false);
    QVERIFY(!page->isSectionVisible(page->profile));
    QVERIFY(!entry(page, "Profile")->isVisible());
    QCOMPARE(page->currentSection(), page->security);
    QCOMPARE(page->title(), QString("Security"));

    // One not listed cannot be shown.
    page->setCurrentSection(page->profile);
    QCOMPARE(page->currentSection(), page->security);

    page->setSectionVisible(page->security, false);
    page->setSectionVisible(page->display, false);
    QVERIFY(!page->hasVisibleSection());

    // Back again, and listed where it was.
    page->setSectionVisible(page->profile, true);
    QVERIFY(entry(page, "Profile")->isVisible());
    page->setCurrentSection(page->profile);
    QCOMPARE(page->title(), QString("Profile"));
}

void TestPages::textIsAskedForAndGiven() {
    QString given;
    synapsys::ui::askForText(composer, "New Category", "Category name:", "General", [&](const QString& t) { given = t; });

    auto* dialog = qobject_cast<QInputDialog*>(Overlay::topmost(window)->content());
    QVERIFY(dialog);
    QVERIFY(!dialog->isWindow());
    QCOMPARE(Overlay::topmost(window)->findChild<QLabel*>("overlayTitle")->text(), QString("New Category"));

    auto* field = dialog->findChild<QLineEdit*>();
    QTRY_COMPARE(QApplication::focusWidget(), field);
    QCOMPARE(field->text(), QString("General"));

    field->selectAll();
    QTest::keyClicks(field, "announcements");
    QTest::keyClick(field, Qt::Key_Return);
    QCOMPARE(given, QString("announcements"));
    QCOMPARE(Overlay::topmost(window), nullptr);
}

void TestPages::textAskedForCanBeCancelled() {
    bool called = false;
    synapsys::ui::askForText(composer, "Rename", "New name:", "old", [&](const QString&) { called = true; });

    auto* field = Overlay::topmost(window)->content()->findChild<QLineEdit*>();
    QTRY_COMPARE(QApplication::focusWidget(), field);
    QTest::keyClick(field, Qt::Key_Escape);
    QVERIFY(!called);
    QCOMPARE(Overlay::topmost(window), nullptr);
}

void TestPages::colourPickerStaysInTheWindow() {
    auto* picker = new QColorDialog(Qt::red);
    QSignalSpy selected(picker, &QColorDialog::colorSelected);
    Overlay::open(picker, composer);
    // Qt's own picker, embedded, not one of the platform's in a window of its own.
    QVERIFY(picker->testOption(QColorDialog::DontUseNativeDialog));
    QVERIFY(!picker->isWindow());
    QVERIFY(picker->isVisible());

    picker->setCurrentColor(Qt::blue);
    picker->accept();
    QCOMPARE(selected.count(), 1);
    QCOMPARE(selected.first().first().value<QColor>(), QColor(Qt::blue));
    QCOMPARE(Overlay::topmost(window), nullptr);
}

void TestPages::itemIsAskedForAndChosen() {
    int chosen = -1;
    synapsys::ui::askForItem(composer, "Move Messages", "Channel:", { "Text / general", "Text / random" },
                             [&](int index) { chosen = index; });

    auto* dialog = qobject_cast<QInputDialog*>(Overlay::topmost(window)->content());
    QVERIFY(dialog);
    auto* box = dialog->findChild<QComboBox*>();
    QVERIFY(box);
    QCOMPARE(box->count(), 2);

    box->setCurrentIndex(1);
    dialog->accept();
    QCOMPARE(chosen, 1);
}

void TestPages::overlayHeadingCanBeLeftOff() {
    auto* dialog = new TestDialog;
    dialog->setWindowTitle("Image");

    OverlayOptions options;
    options.heading = false;
    options.fill = true;
    auto* overlay = Overlay::open(dialog, composer, options);
    QVERIFY(!overlay->findChild<QLabel*>("overlayTitle")->isVisible());

    // Filling the window, less its margin.
    auto* card = overlay->findChild<QFrame*>("overlayCard");
    QTRY_VERIFY(card->width() > window->width() - 100);
}

namespace {
    /** @brief The question box in the overlay in front, once there is one. */
    QMessageBox* frontBox(QWidget* window) {
        Overlay* top = Overlay::topmost(window);
        return top ? qobject_cast<QMessageBox*>(top->content()) : nullptr;
    }

    /** @brief Answers the question in front with a button, from inside the wait. */
    void answerLater(QWidget* window, std::function<void(QMessageBox*)> answer) {
        auto* poll = new QTimer(window);
        QObject::connect(poll, &QTimer::timeout, poll, [poll, window, answer] {
            if (QMessageBox* box = frontBox(window); box && box->isVisible()) {
                poll->stop();
                poll->deleteLater();
                answer(box);
            }
        });

        poll->start(10);
    }
}

void TestPages::promptNoticeReturnsAndOutlastsTheLogin() {
    synapsys::ui::QtUserPrompts prompts(window);
    prompts.warn("Kicked", "You were removed from the server.");

    // Returned at once, and shown.
    QMessageBox* box = frontBox(window);
    QVERIFY(box);
    QCOMPARE(box->icon(), QMessageBox::Warning);
    QCOMPARE(box->text(), QString("You were removed from the server."));
    // The login ends, as it does right after such a notice: it stays.
    Overlay::closeAll(window, Scope::Session);
    QCOMPARE(frontBox(window), box);
}

void TestPages::promptQuestionWaitsForTheAnswer() {
    synapsys::ui::QtUserPrompts prompts(window);
    answerLater(window, [](QMessageBox* box) { box->button(QMessageBox::Yes)->click(); });
    QVERIFY(prompts.confirm("Delete Message", "Delete this message?"));
    QCOMPARE(Overlay::topmost(window), nullptr);

    answerLater(window, [](QMessageBox* box) { box->button(QMessageBox::No)->click(); });
    QVERIFY(!prompts.confirm("Delete Message", "Delete this message?"));
}

void TestPages::promptQuestionDismissedIsNo() {
    synapsys::ui::QtUserPrompts prompts(window);
    // Esc.
    answerLater(window, [](QMessageBox* box) { QTest::keyClick(box, Qt::Key_Escape); });
    QVERIFY(!prompts.confirm("Leave", "Leave the conversation?"));

    // A click beside it.
    answerLater(window, [this](QMessageBox*) { QTest::mouseClick(Overlay::topmost(window), Qt::LeftButton, {}, QPoint(5, 5)); });
    QVERIFY(!prompts.confirm("Leave", "Leave the conversation?"));
}

void TestPages::promptDmRequestAcceptAndReject() {
    synapsys::ui::QtUserPrompts prompts(window);
    answerLater(window, [](QMessageBox* box) {
        for (QAbstractButton* b : box->buttons()) if (box->buttonRole(b) == QMessageBox::AcceptRole) b->click();
    });
    QVERIFY(prompts.askAcceptDmRequest("bob"));

    answerLater(window, [](QMessageBox* box) {
        for (QAbstractButton* b : box->buttons()) if (box->buttonRole(b) == QMessageBox::RejectRole) b->click();
    });
    QVERIFY(!prompts.askAcceptDmRequest("bob"));
}

void TestPages::promptQuestionEndsWithItsWindow() {
    synapsys::ui::QtUserPrompts prompts(window);
    // The window goes while the question is up, as at quitting: no, and no hang.
    QTimer::singleShot(50, this, [this] { delete window; window = nullptr; });
    QVERIFY(!prompts.confirm("Quit", "Still there?"));

    // And with no window, nothing is shown and the answer is no.
    QVERIFY(!prompts.confirm("Quit", "Still there?"));
    prompts.info("Gone", "Nothing to show this over.");
}

namespace {
    /** @brief The dialog in the overlay in front, once there is one and it is shown. */
    QDialog* frontDialog(QWidget* window, const QString& name) {
        Overlay* top = Overlay::topmost(window);
        auto* dialog = top ? qobject_cast<QDialog*>(top->content()) : nullptr;
        return dialog && dialog->objectName() == name && dialog->isVisible() ? dialog : nullptr;
    }

    /** @brief Does something with the dialog in front, from inside the wait. */
    void withDialogLater(QWidget* window, const QString& name, std::function<void(QDialog*)> act) {
        auto* poll = new QTimer(window);
        QObject::connect(poll, &QTimer::timeout, poll, [poll, window, name, act] {
            if (QDialog* dialog = frontDialog(window, name)) {
                poll->stop();
                poll->deleteLater();
                act(dialog);
            }
        });

        poll->start(10);
    }
}

namespace {
    /**
     * @class EnglishStrings
     * @brief The built English strings for one test, where what is checked is a sentence with a name in it.
     */
    class EnglishStrings {
    public:
        EnglishStrings() {
            // The built translations sit beside the application, one up from the tests.
            loaded = translator.load(QStringLiteral("client_en_US"), QStringLiteral(QT_TESTCASE_BUILDDIR "/.."));
            if (loaded) QCoreApplication::installTranslator(&translator);
        }
        ~EnglishStrings() { if (loaded) QCoreApplication::removeTranslator(&translator); }
        QTranslator translator;
        bool loaded = false;
    };
}

void TestPages::serverIdentityShowsTheFingerprintFirstAndAlone() {
    EnglishStrings english;
    QVERIFY(english.loaded);
    synapsys::ui::QtUserPrompts prompts(window);

    // A name made to look like the question, with a fingerprint of its own.
    const QString fake = QStringLiteral("<b>x</b> Fingerprint: 00:00:00");
    const QString print = QStringLiteral("AB:CD:EF:01");
    QString seenPrint, seenName, printFamily;
    int printAt = -1, nameAt = -1;
    bool allPlain = true, found = false;
    // The bundled face, registered as the app does: the fingerprint must be drawn in it, not merely ask for it.
    QVERIFY(QFontDatabase::addApplicationFont(QStringLiteral(":/style/assets/fonts/IBMPlexMono-Regular.ttf")) >= 0);

    withDialogLater(window, "serverIdentityQuestion", [&](QDialog* dialog) {
        // Read, then answered no matter what: a failed check in here would
        // leave the question up and the test waiting on it.
        auto* printLabel = dialog->findChild<QLabel*>("serverFingerprint");
        auto* nameLabel = dialog->findChild<QLabel*>("serverClaimedName");
        found = printLabel && nameLabel;
        if (found) {
            seenPrint = printLabel->text();
            seenName = nameLabel->text();
            printFamily = QFontInfo(printLabel->font()).family();
            // Each in a box of its own: their boxes' places in the dialog.
            printAt = dialog->layout()->indexOf(printLabel->parentWidget());
            nameAt = dialog->layout()->indexOf(nameLabel->parentWidget());
            found = printLabel->parentWidget() != nameLabel->parentWidget() && printLabel->accessibleDescription() == print;
        }

        for (QLabel* l : dialog->findChildren<QLabel*>()) allPlain &= l->textFormat() == Qt::PlainText;

        // No is where Enter lands, and Esc says no.
        QTest::keyClick(dialog, Qt::Key_Escape);
    });
    QVERIFY(!prompts.confirmNewServerIdentity(fake, print));
    QVERIFY(found);
    QVERIFY(allPlain);

    QCOMPARE(printFamily, QStringLiteral("IBM Plex Mono"));
    // The fingerprint stands alone, before the name, which cannot reach it.
    QCOMPARE(seenPrint, print);
    QVERIFY(seenName.contains(fake));
    QVERIFY(printAt >= 0 && nameAt > printAt);

    withDialogLater(window, "serverIdentityQuestion", [](QDialog* dialog) {
        if (auto* yes = dialog->findChild<QPushButton*>("serverTrustYes")) yes->click();
        else dialog->reject();
    });
    QVERIFY(prompts.confirmNewServerIdentity("Syntagma HQ", print));
    QCOMPARE(Overlay::topmost(window), nullptr);
}

void TestPages::serverIdentityQuestionCanBeWithdrawn() {
    synapsys::ui::QtUserPrompts prompts(window);
    // The connection that asked goes while the question is up: it answers no.
    withDialogLater(window, "serverIdentityQuestion", [&prompts](QDialog*) { prompts.withdrawServerIdentityQuestion(); });
    QVERIFY(!prompts.confirmNewServerIdentity("Syntagma HQ", "AB:CD"));
    QTRY_COMPARE(Overlay::topmost(window), nullptr);

    // With none up, withdrawing does nothing.
    prompts.withdrawServerIdentityQuestion();
}

void TestPages::itemIsChosenByPlaceNotByText() {
    // Two choices that read the same: the second is the second, not the first.
    int chosen = -1;
    synapsys::ui::askForItem(composer, "Move Messages", "Channel:", { "Text / general", "Text / general" },
                             [&](int index) { chosen = index; });

    auto* dialog = qobject_cast<QInputDialog*>(Overlay::topmost(window)->content());
    QVERIFY(dialog);
    dialog->findChild<QComboBox*>()->setCurrentIndex(1);
    dialog->accept();
    QCOMPARE(chosen, 1);
}

void TestPages::askedTextLabelsAreText() {
    // A label can name a channel or a person: shown as typed, never as markup.
    const QString label = QStringLiteral("<img src=\"//host/x\"> Rename:");
    synapsys::ui::askForText(composer, "Rename Channel", label, "general", [](const QString&) {});
    auto* dialog = qobject_cast<QInputDialog*>(Overlay::topmost(window)->content());
    QVERIFY(dialog);

    bool found = false;
    for (QLabel* l : dialog->findChildren<QLabel*>()) {
        QCOMPARE(l->textFormat(), Qt::PlainText);
        found |= l->text() == label;
    }
    QVERIFY(found);
    dialog->reject();

    synapsys::ui::askForItem(composer, "Move Messages", label, { "a" }, [](int) {});
    auto* items = qobject_cast<QInputDialog*>(Overlay::topmost(window)->content());
    for (QLabel* l : items->findChildren<QLabel*>()) QCOMPARE(l->textFormat(), Qt::PlainText);
    items->reject();
}

namespace {
    /** @brief A login page in the test's window, as the main window holds one. */
    LoginPage* loginIn(QStackedWidget* host) {
        auto* page = new LoginPage;
        host->addWidget(page);
        host->setCurrentWidget(page);
        return page;
    }
}

void TestPages::loginStartsOnSignInAndSwitches() {
    LoginPage* page = loginIn(host);
    auto* form = page->form();
    QTRY_VERIFY(form->signInView->isVisible());
    QVERIFY(!page->registerForm()->isVisible());
    QVERIFY(!page->recoveryForm()->isVisible());

    page->showRegister();
    QVERIFY(page->registerForm()->isVisible());
    QVERIFY(!form->signInView->isVisible());

    // The card is as tall as what it shows, not as the tallest view.
    const int registerHeight = form->loginCard->sizeHint().height();
    page->showRecovery();
    QVERIFY(page->recoveryForm()->isVisible());
    QVERIFY(form->loginCard->sizeHint().height() != registerHeight);

    // Back to signing in from either form's link.
    QPushButton* back = nullptr;
    for (auto* b : page->recoveryForm()->findChildren<QPushButton*>())
        if (b->property("class") == "link") back = b;
    QVERIFY(back);

    QTest::mouseClick(back, Qt::LeftButton);
    QVERIFY(form->signInView->isVisible());
    QVERIFY(!page->recoveryForm()->isVisible());
}

void TestPages::loginNamesTheServer() {
    LoginPage* page = loginIn(host);
    const QString none = page->form()->loginSubtitle->text();

    page->setServerName("Syntagma HQ");
    QVERIFY(page->form()->loginSubtitle->text().contains("Syntagma HQ") || page->form()->loginSubtitle->text() != none);
    page->setServerName(QString());
    QCOMPARE(page->form()->loginSubtitle->text(), none);
}

void TestPages::loginEnterSignsIn() {
    LoginPage* page = loginIn(host);
    QSignalSpy clicked(page->form()->btnLogin, &QPushButton::clicked);

    page->form()->inputPass->setFocus();
    QTest::keyClick(page->form()->inputPass, Qt::Key_Return);
    QTest::keyClick(page->form()->inputUname, Qt::Key_Enter);
    QCOMPARE(clicked.count(), 2);
}

void TestPages::loginAfterRegisteringFillsTheName() {
    LoginPage* page = loginIn(host);
    page->showRegister();
    page->showSignIn("alice");

    QVERIFY(page->form()->signInView->isVisible());
    QCOMPARE(page->form()->inputUname->text(), QString("alice"));
    QTRY_COMPARE(QApplication::focusWidget(), page->form()->inputPass);
}

void TestPages::registerChecksBeforeSending() {
    LoginPage* page = loginIn(host);
    page->showRegister();
    RegisterForm* form = page->registerForm();

    QSignalSpy sent(form, &RegisterForm::submitted);
    auto fields = form->findChildren<QLineEdit*>();
    QCOMPARE(fields.size(), 4); // username, password, confirmation, invite
    QPushButton* submit = form->findChild<QPushButton*>("loginPrimary");

    // Something missing: nothing to send yet, by the button or by Enter.
    fields[0]->setText("alice");
    QVERIFY(!submit->isEnabled());
    QTest::keyClick(fields[0], Qt::Key_Return);
    QCOMPARE(sent.count(), 0);

    // A password short of the rules is not sent either, whatever else is filled in.
    fields[1]->setText("hunter2");
    fields[2]->setText("hunter2");
    fields[3]->setText("INVITE-1");
    QVERIFY(!submit->isEnabled());
    QTest::keyClick(fields[3], Qt::Key_Return);
    QCOMPARE(sent.count(), 0);

    // Nor one typed differently the second time.
    fields[1]->setText("Tq9!vR2#mLx");
    fields[2]->setText("Tq9!vR2#mLy");
    QVERIFY(!submit->isEnabled());

    fields[2]->setText("Tq9!vR2#mLx");
    QVERIFY(submit->isEnabled());
    QTest::keyClick(fields[3], Qt::Key_Return);
    QCOMPARE(sent.count(), 1);
    QCOMPARE(sent.first().at(0).toString(), QString("alice"));
    QCOMPARE(sent.first().at(1).toString(), QString("Tq9!vR2#mLx"));
    QCOMPARE(sent.first().at(2).toString(), QString("INVITE-1"));

    // Kept until the account is made, then cleared.
    QCOMPARE(fields[0]->text(), QString("alice"));
    form->clear();
    QVERIFY(fields[0]->text().isEmpty());
    QVERIFY(fields[2]->text().isEmpty());
}

void TestPages::recoveryChecksBeforeSending() {
    LoginPage* page = loginIn(host);
    page->showRecovery();
    RecoveryForm* form = page->recoveryForm();

    QSignalSpy byCode(form, &RecoveryForm::backupCodeRecoveryRequested);
    auto fields = form->findChildren<QLineEdit*>();
    QCOMPARE(fields.size(), 4); // account, code, new password, confirmation
    QPushButton* submit = form->findChild<QPushButton*>("loginPrimary");

    fields[0]->setText(" 0123456789abcdef0123456789abcdef ");
    fields[1]->setText(" xxxx-yyyy-zzzz ");
    fields[2]->setText("Tq9!vR2#mLx");
    fields[3]->setText("Tq9!vR2#mLy");
    QTest::mouseClick(submit, Qt::LeftButton);
    QCOMPARE(byCode.count(), 0);
    Overlay::topmost(window)->finish();

    // The same twice, but short of the rules: still not sent.
    fields[2]->setText("new-pass");
    fields[3]->setText("new-pass");
    QTest::mouseClick(submit, Qt::LeftButton);
    QCOMPARE(byCode.count(), 0);
    Overlay::topmost(window)->finish();

    fields[2]->setText("Tq9!vR2#mLx");
    fields[3]->setText("Tq9!vR2#mLx");
    QTest::mouseClick(submit, Qt::LeftButton);
    QCOMPARE(byCode.count(), 1);

    // Trimmed and upper-cased, as the vault expects them.
    QCOMPARE(byCode.first().at(0).toString(), QString("0123456789ABCDEF0123456789ABCDEF"));
    QCOMPARE(byCode.first().at(1).toString(), QString("XXXX-YYYY-ZZZZ"));
    QCOMPARE(byCode.first().at(2).toString(), QString("Tq9!vR2#mLx"));
}

void TestPages::recoveryByPhraseChecksThePhrase() {
    LoginPage* page = loginIn(host);
    page->showRecovery();
    RecoveryForm* form = page->recoveryForm();
    QSignalSpy byPhrase(form, &RecoveryForm::seedPhraseRecoveryRequested);

    QPushButton* chip = nullptr;
    for (auto* b : form->findChildren<QPushButton*>())
        if (b->objectName() == QLatin1String("chip") && !b->isChecked()) chip = b;
    QVERIFY(chip);
    QTest::mouseClick(chip, Qt::LeftButton);

    auto* phrase = form->findChild<QTextEdit*>();
    QTRY_VERIFY(phrase->isVisible());

    auto fields = form->findChildren<QLineEdit*>();
    QPushButton* submit = form->findChild<QPushButton*>("loginPrimary");
    fields[0]->setText("0123456789abcdef0123456789abcdef");
    fields[2]->setText("Tq9!vR2#mLx");
    fields[3]->setText("Tq9!vR2#mLx");

    phrase->setPlainText("not a real phrase at all just ten words here ok");
    QTest::mouseClick(submit, Qt::LeftButton);
    QCOMPARE(byPhrase.count(), 0);
    Overlay::topmost(window)->finish();

    const QStringList words = synapsys::crypto::generateMnemonic();
    phrase->setPlainText(QStringLiteral("  ") + words.join(QStringLiteral("   ")).toUpper());

    // A good phrase is asked about first, since it costs this device's
    // direct messages: no sends nothing.
    QTest::mouseClick(submit, Qt::LeftButton);
    auto* box = qobject_cast<QMessageBox*>(Overlay::topmost(window)->content());
    QVERIFY(box);
    QTest::mouseClick(box->button(QMessageBox::No), Qt::LeftButton);
    QCOMPARE(byPhrase.count(), 0);

    QTest::mouseClick(submit, Qt::LeftButton);
    box = qobject_cast<QMessageBox*>(Overlay::topmost(window)->content());
    QVERIFY(box);
    QTest::mouseClick(box->button(QMessageBox::Yes), Qt::LeftButton);
    QCOMPARE(byPhrase.count(), 1);
    QCOMPARE(byPhrase.first().at(1).toStringList(), words);
}

void TestPages::recoveryRefusesAnAccountIdThatIsNotOne() {
    LoginPage* page = loginIn(host);
    page->showRecovery();
    RecoveryForm* form = page->recoveryForm();
    QSignalSpy byCode(form, &RecoveryForm::backupCodeRecoveryRequested);
    auto fields = form->findChildren<QLineEdit*>();
    QPushButton* submit = form->findChild<QPushButton*>("loginPrimary");

    auto* error = form->findChild<QLabel*>("fieldError");
    QVERIFY(error);
    QVERIFY(!error->isVisibleTo(form));

    fields[1]->setText("xxxx-yyyy-zzzz");
    fields[2]->setText("Tq9!vR2#mLx");
    fields[3]->setText("Tq9!vR2#mLx");

    // Too short, too long, not hex, and a path: none is sent, the field says why.
    for (const QString& bad : { QStringLiteral("abcd1234"), QString(33, QLatin1Char('a')),
                                QString(32, QLatin1Char('g')), QStringLiteral("../../../../etc/passwd0000000000") }) {
        fields[0]->setText(bad);
        QTest::mouseClick(submit, Qt::LeftButton);
        QCOMPARE(byCode.count(), 0);
        QVERIFY(error->isVisibleTo(form));
        QCOMPARE(error->text(), QString("errorMsg.invalidAccountId"));
        QCOMPARE(Overlay::topmost(window), nullptr);   // beside the field, not a notice
    }

    // Typing again takes the error away; a real one goes.
    QTest::keyClicks(fields[0], "x");
    QVERIFY(!error->isVisibleTo(form));
    fields[0]->setText(QString(32, QLatin1Char('f')));
    QTest::mouseClick(submit, Qt::LeftButton);
    QCOMPARE(byCode.count(), 1);
    QVERIFY(!error->isVisibleTo(form));
}

void TestPages::loginFormsForgetWhatWasTypedWhenLeft() {
    LoginPage* page = loginIn(host);
    const auto backFrom = [](QWidget* form) {
        for (auto* b : form->findChildren<QPushButton*>())
            if (b->property("class") == "link") QTest::mouseClick(b, Qt::LeftButton);
    };

    page->showRegister();
    auto fields = page->registerForm()->findChildren<QLineEdit*>();
    for (QLineEdit* field : fields) {
        field->setFocus();
        QTest::keyClicks(field, "secret");
    }

    backFrom(page->registerForm());
    QVERIFY(page->form()->signInView->isVisible());

    page->showRegister();
    for (QLineEdit* field : fields) {
        QVERIFY(field->text().isEmpty());
        // Not to be brought back with Ctrl+Z either.
        QVERIFY(!field->isUndoAvailable());
    }

    page->showRecovery();
    RecoveryForm* recovery = page->recoveryForm();
    fields = recovery->findChildren<QLineEdit*>();
    for (QLineEdit* field : fields) {
        field->setFocus();
        QTest::keyClicks(field, "secret");
    }

    auto* phrase = recovery->findChild<QTextEdit*>();
    phrase->setFocus();
    QTest::keyClicks(phrase, "abandon ability able");

    // Signing in shown by anything else wipes it as well.
    page->showSignIn("alice");
    page->showRecovery();
    for (QLineEdit* field : fields) {
        QVERIFY(field->text().isEmpty());
        QVERIFY(!field->isUndoAvailable());
    }
    QVERIFY(phrase->toPlainText().isEmpty());
    QVERIFY(!phrase->document()->isUndoAvailable());
}

void TestPages::pageThatCannotBeClosedByTheUser() {
    auto* page = new TestPage("forcePassword");
    page->setClosable(false);
    pages->open(page);

    QVERIFY(!page->findChild<QAbstractButton*>("pageClose")->isVisible());
    QTest::keyClick(page->field, Qt::Key_Escape);
    QCOMPARE(shown(), page);
    // It closes itself once it has been dealt with.
    page->requestClose();
    QCOMPARE(shown(), chat);
}

void TestPages::recoveryDetailsOutlastTheLogin() {
    const QStringList codes{ "AAAA-1111-AAAA", "BBBB-2222-BBBB", "CCCC-3333-CCCC", "DDDD-4444-DDDD" };
    const QStringList words = synapsys::crypto::generateMnemonic();
    auto* page = new RecoveryDetailsPage(RecoveryDetailsPage::Occasion::NewAccount, "ACCOUNT-ID-1", codes, words);
    pages->open(page);

    QVERIFY(!page->findChild<QAbstractButton*>("pageClose")->isVisible());
    QTest::keyClick(page, Qt::Key_Escape);
    QCOMPARE(shown(), page);

    // The connection drops before anything is saved: the codes stay up.
    pages->closeAll(Scope::Session);
    pages->setBase(login);
    QCOMPARE(shown(), page);

    QPushButton* done = page->findChild<QPushButton*>("stepNext");
    QVERIFY(done);
    QTest::mouseClick(done, Qt::LeftButton);
    QCOMPARE(shown(), login);
}

void TestPages::recoveryDetailsShowWhatTheyHave() {
    const QStringList codes{ "AAAA-1111-AAAA", "BBBB-2222-BBBB", "CCCC-3333-CCCC" };
    const QStringList words = synapsys::crypto::generateMnemonic();
    auto values = [](QWidget* page) {
        QStringList shown;
        for (auto* l : page->findChildren<QLabel*>("recoveryValue")) shown << l->text();
        return shown;
    };

    auto* all = new RecoveryDetailsPage(RecoveryDetailsPage::Occasion::NewAccount, "ACCOUNT-ID-1", codes, words);
    QCOMPARE(values(all).size(), codes.size() + words.size());
    QVERIFY(values(all).contains("AAAA-1111-AAAA"));
    // The words numbered, so they are written down in order.
    QVERIFY(values(all).contains(QStringLiteral(" 1. ") + words.first()));
    QCOMPARE(all->findChild<QLabel*>("recoveryAccountId")->text(), QString("ACCOUNT-ID-1"));
    delete all;

    // Backup codes alone: no account id, no phrase.
    auto* codesOnly = new RecoveryDetailsPage(RecoveryDetailsPage::Occasion::NewBackupCodes, QString(), codes, {});
    QCOMPARE(values(codesOnly).size(), codes.size());
    QVERIFY(!codesOnly->findChild<QLabel*>("recoveryAccountId"));
    QCOMPARE(codesOnly->findChildren<QFrame*>("recoveryCard").size(), 1);
    delete codesOnly;
}

void TestPages::aVoiceEditorWithoutSettingsHoldsNothingOfAnotherChannel() {
    VoiceChannelEditor editor;
    editor.show();
    QSignalSpy saves(&editor, &VoiceChannelEditor::saveRequested);

    // Channel 5's settings, changed.
    VoiceChannelEditor::Values five;
    five.bitrate = 128;
    five.maxRooms = 7;
    editor.setValues(5, five);
    QVERIFY(editor.isEnabled());
    editor.findChild<QSpinBox*>()->setValue(3);
    QVERIFY(editor.dirty());

    // Channel 6 is picked and its settings have not come: nothing of 5's is shown under it, and nothing is changed.
    editor.clear(6);
    QCOMPARE(editor.channel(), quint64(6));
    QVERIFY(!editor.isEnabled());
    QVERIFY(!editor.dirty());
    for (auto* b : editor.findChildren<QPushButton*>())
        if (b->isVisibleTo(&editor) && b->property("class").toString() == "primary") b->click();
    QCOMPARE(saves.size(), 0);

    // Once they come, it is theirs.
    VoiceChannelEditor::Values six;
    six.maxRooms = 11;
    editor.setValues(6, six);
    QVERIFY(editor.isEnabled());
    QVERIFY(!editor.dirty());
    QCOMPARE(editor.findChild<QSpinBox*>()->value(), 11);
}

void TestPages::invitesAreLetGoWhenTheConnectionEnds() {
    InvitesSection section;
    section.resize(600, 600);
    section.show();

    QPushButton* create = nullptr;
    for (auto* b : section.findChildren<QPushButton*>())
        if (!create && b->text() == "dialog.invite.create.button") create = b;
    QVERIFY(create);

    // Waiting for an answer: no second click.
    create->click();
    QVERIFY(!create->isEnabled());

    // The connection ended: the answer never comes, so the button is back.
    section.onConnectionEnded();
    QVERIFY(create->isEnabled());
}

void TestPages::invitesPickTheLengthAndKeepEarlierCodes() {
    InvitesSection section;
    section.resize(600, 600);
    section.show();

    auto button = [&](const QString& text) -> QPushButton* {
        for (auto* b : section.findChildren<QPushButton*>()) if (b->text() == text) return b;
        return nullptr;
    };

    auto* spin = section.findChild<QSpinBox*>();
    QVERIFY(spin);

    // Three days to begin with; a length is one click, Custom shows the hours.
    QCOMPARE(section.hours(), 72);
    QVERIFY(!spin->isVisibleTo(&section));
    button("button.invite1Week")->click();
    QCOMPARE(section.hours(), 168);
    button("button.inviteCustom")->click();
    QVERIFY(spin->isVisibleTo(&section));
    spin->setValue(5);
    QCOMPARE(section.hours(), 5);

    QSignalSpy asked(&section, &InvitesSection::requestInvite);
    QPushButton* create = button("dialog.invite.create.button");
    create->click();
    QCOMPARE(asked.size(), 1);
    QCOMPARE(asked.first().at(0).toInt(), 5);
    QVERIFY(!create->isEnabled());

    // Each code is a row of the list, the newest at the top.
    auto codes = [&] {
        QApplication::processEvents();
        QList<QLabel*> shown;
        for (auto* l : section.findChildren<QLabel*>("inviteRowCode"))
            if (l->isVisibleTo(&section)) shown << l;
        std::sort(shown.begin(), shown.end(), [&](QLabel* a, QLabel* b) {
            return a->mapTo(&section, QPoint()).y() < b->mapTo(&section, QPoint()).y();
        });
        QStringList out;
        for (QLabel* l : shown) out << l->text();
        return out;
    };

    // The list is the server's, oldest first; shown newest first, without what has run out.
    const QString soon = QDateTime::currentDateTimeUtc().addDays(1).toString(Qt::ISODate);
    const QString gone = QDateTime::currentDateTimeUtc().addSecs(-60).toString(Qt::ISODate);
    const auto invite = [](const QString& code, const QString& expires, const QString& by = QString()) {
        return QJsonObject{ {"code", code}, {"expiresAt", expires}, {"by", by} };
    };
    section.setOwnUserId(7);
    section.onInviteCreated("AAAA-1111", soon);
    QVERIFY(create->isEnabled());
    QCOMPARE(codes(), QStringList());
    section.setInvites(QJsonArray{ invite("AAAA-1111", soon, "7") });
    QCOMPARE(codes(), QStringList{ "AAAA-1111" });

    section.setInvites(QJsonArray{ invite("OLDD-0000", gone), invite("AAAA-1111", soon, "7"), invite("BBBB-2222", soon, "9") });
    QCOMPARE(codes(), (QStringList{ "BBBB-2222", "AAAA-1111" }));

    // Copying says so on the row's button.
    QLabel* newest = nullptr;
    for (auto* l : section.findChildren<QLabel*>("inviteRowCode"))
        if (l->text() == QLatin1String("BBBB-2222")) newest = l;
    QVERIFY(newest);
    QPushButton* copy = newest->parentWidget()->findChild<QPushButton*>();
    QVERIFY(copy);
    copy->click();

    QCOMPARE(QApplication::clipboard()->text(), QString("BBBB-2222"));
    QCOMPARE(copy->text(), QString("button.copied"));
    QTRY_COMPARE_WITH_TIMEOUT(copy->text(), QString("button.copy"), 3000);

    // Revoking asks the server at once; the list follows from its answer.
    QSignalSpy revoked(&section, &InvitesSection::requestInviteRevoke);
    QPushButton* revoke = nullptr;
    for (auto* b : newest->parentWidget()->findChildren<QPushButton*>())
        if (b->text() == QLatin1String("button.revokeInvite")) revoke = b;
    QVERIFY(revoke);
    revoke->click();
    QCOMPARE(revoked.size(), 1);
    QCOMPARE(revoked.first().at(0).toString(), QString("BBBB-2222"));

    // Without the permission, no codes at all.
    section.setPermissions(false, false);
    QCOMPARE(codes(), QStringList());
}

QTEST_MAIN(TestPages)
#include "tst_pages.moc"

void TestPages::invitesShowCodesAsText() {
    InvitesSection section;
    section.resize(600, 600);
    section.show();

    const QString soon = QDateTime::currentDateTimeUtc().addDays(1).toString(Qt::ISODate);
    const QString markup = QStringLiteral("<img src=\"//host/x\">");
    section.setMemberNames([&](quint64) { return markup; });
    section.setInvites(QJsonArray{ QJsonObject{ {"code", markup}, {"expiresAt", soon}, {"by", "5"} },
                                   QJsonObject{ {"code", "BBBB-2222"}, {"expiresAt", soon} } });

    // Every code, and who made it, is plain text.
    for (auto* hint : section.findChildren<QLabel*>("settingsRowHint"))
        if (hint->parentWidget()->property("code").isValid()) QCOMPARE(hint->textFormat(), Qt::PlainText);
    bool sawMarkup = false;
    for (auto* code : section.findChildren<QLabel*>("inviteRowCode")) {
        QCOMPARE(code->textFormat(), Qt::PlainText);
        if (code->text() == markup) sawMarkup = true;
    }
    QVERIFY(sawMarkup);
}

void TestPages::settingsHeadingsAreText() {
    // A heading can be a server's name.
    auto* page = new SettingsPage("settings", Scope::Session);
    const QString name = QStringLiteral("<img src=\"file:///etc/passwd\">Syntagma");
    static const QByteArray key = name.toUtf8();  // Keys live as long as the page, as literals do.
    page->addHeading(key.constData());
    page->addSection(new QWidget, "Overview");

    pages->open(page);
    for (QLabel* l : page->findChildren<QLabel*>("navHeading")) {
        QCOMPARE(l->textFormat(), Qt::PlainText);
        QCOMPARE(l->text(), name);
    }

    page->retranslateNav();
    QCOMPARE(page->findChild<QLabel*>("navHeading")->textFormat(), Qt::PlainText);
    QCOMPARE(page->findChild<QLabel*>("pageTitle")->textFormat(), Qt::PlainText);
}

void TestPages::membersShowRoleNamesAsText() {
    using namespace synapsys::model;
    EnglishStrings english;
    QVERIFY(english.loaded);

    // The actor: owner of the server, so every role is in reach.
    synapsys::session::ClientSession session;
    session.setUser(synapsys::model::User::fromJsonObject(QJsonObject{
        {"userId", "10"}, {"username", "admin"}, {"roles", QJsonArray{ QString::number(kOwnerRoleId) }} }));

    RoleDef everyone; everyone.id = kEveryoneRoleId; everyone.name = "@everyone"; everyone.position = 0;
    RoleDef owner; owner.id = kOwnerRoleId; owner.name = "Owner"; owner.position = 100; owner.permissions = Administrator;
    RoleDef evil; evil.id = 500; evil.position = 5; evil.name = QStringLiteral("<img src=\"//host/x\">mods");
    RoleDef rnd; rnd.id = 501; rnd.position = 4; rnd.name = QStringLiteral("R&D");
    session.setRoles({ everyone, owner, evil, rnd });

    AdminUserModel model;
    model.setRoles(session.roles());
    model.updateFromJson(QJsonObject{ {"activeUsers", QJsonArray{
        QJsonObject{ {"userId", "20"}, {"username", "<b>bob</b>"}, {"accountId", "<img src=x>"},
                     {"roles", QJsonArray{ "500" }}, {"isActive", true} } }} });

    MembersSection section(&model, &session);
    section.resize(900, 600);
    section.show();

    auto* list = section.findChild<QListView*>("memberList");
    QVERIFY(list);
    QCOMPARE(list->model()->rowCount(), 1);

    list->setCurrentIndex(list->model()->index(0, 0));

    // The name, the username line and the account id: literally, never an image fetched from a host.
    for (QLabel* l : section.findChildren<QLabel*>()) {
        if (l->text().contains(QLatin1String("<b>bob</b>")) || l->text() == QLatin1String("<img src=x>"))
            QCOMPARE(l->textFormat(), Qt::PlainText);
    }

    // The chip that removes the role: the name painted, the tooltip escaped.
    synapsys::ui::Chip* chip = nullptr;
    for (auto* c : section.findChildren<synapsys::ui::Chip*>())
        if (!chip && c->parentWidget()->objectName() == QLatin1String("memberRoleChips")) chip = c;
    QVERIFY(chip);
    QHelpEvent help(QEvent::ToolTip, QPoint(4, chip->height() / 2), chip->mapToGlobal(QPoint(4, chip->height() / 2)));
    QApplication::sendEvent(chip, &help);
    QVERIFY(QToolTip::text().contains(QStringLiteral("&lt;img src=&quot;//host/x&quot;&gt;mods")));
    QVERIFY(!QToolTip::text().contains(QStringLiteral("<img")));
    QToolTip::hideText();

    // Both ids, the user id first, each with a button that copies it.
    auto* copyUser = section.findChild<QPushButton*>("memberCopyUserId");
    auto* copyAccount = section.findChild<QPushButton*>("memberCopyAccountId");
    QVERIFY(copyUser && copyAccount);
    QWidget* userRow = copyUser->parentWidget();
    QWidget* accountRow = copyAccount->parentWidget();
    QLabel* userId = nullptr;
    for (QLabel* l : userRow->findChildren<QLabel*>())
        if (l->text() == QLatin1String("20")) userId = l;
    QVERIFY(userId);
    QVERIFY(userRow->isVisible() && accountRow->isVisible());
    QVERIFY(userRow->y() < accountRow->y());
    copyUser->click();
    QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("20"));
    copyAccount->click();
    QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("<img src=x>"));

    // The "+" opens the picker: "R&D" listed, its tooltip escaped; Space
    // ticks it and Enter gives it, one add_role for it.
    QSignalSpy asked(&section, &MembersSection::requestUserAction);
    auto* plus = section.findChild<QPushButton*>("memberCardAdd");
    QVERIFY(plus && plus->isEnabled());
    plus->click();
    auto* picker = section.findChild<RolePicker*>();
    QVERIFY(picker && picker->isVisible());
    auto* rows = picker->findChild<QListWidget*>("rolePickerList");
    QVERIFY(rows);
    bool listed = false;
    for (int i = 0; i < rows->count(); ++i)
        if (rows->item(i)->toolTip().contains(QStringLiteral("R&amp;D"))) listed = true;
    QVERIFY(listed);

    auto* find = picker->findChild<QLineEdit*>("rolePickerSearch");
    QTest::keyClick(find, Qt::Key_Space);
    QTest::keyClick(find, Qt::Key_Return);
    QVERIFY(!picker->isVisible());
    QCOMPARE(asked.size(), 1);
    QCOMPARE(asked.at(0).at(0).toString(), QStringLiteral("add_role"));
    QCOMPARE(asked.at(0).at(1).toString(), QStringLiteral("20"));
    QCOMPARE(asked.at(0).at(2).toString(), QStringLiteral("501"));
}

namespace {
    /** @brief A role for the picker tests. */
    synapsys::model::RoleDef pickerRole(quint64 id, int position, const QString& name, bool divider = false) {
        synapsys::model::RoleDef r;
        r.id = id;
        r.position = position;
        r.name = name;
        r.divider = divider;
        return r;
    }

    /** @brief Clicks a row of the picker's list, as the pointer would. */
    void clickPickerRow(QListWidget* rows, int row) {
        QTest::mouseClick(rows->viewport(), Qt::LeftButton, {}, rows->visualItemRect(rows->item(row)).center());
    }
}

void TestPages::rolePickerTicksSeveralAndAddsThem() {
    EnglishStrings english;
    QVERIFY(english.loaded);

    // Alpha and Beta, then the divider "About" over Gamma.
    const QVector<synapsys::model::RoleDef> roles = {
        pickerRole(1, 10, "Alpha"), pickerRole(2, 9, "Beta"), pickerRole(3, 8, "About", true), pickerRole(4, 7, "Gamma") };
    RolePicker picker;
    QSignalSpy picked(&picker, &RolePicker::picked);
    auto* rows = picker.findChild<QListWidget*>("rolePickerList");
    auto* add = picker.findChild<QPushButton*>("rolePickerAdd");
    auto* find = picker.findChild<QLineEdit*>("rolePickerSearch");
    QVERIFY(rows && add && find);

    picker.popUp(roles, { 1, 2, 4 }, QRect(100, 100, 10, 10));
    QVERIFY(picker.isVisible());
    QCOMPARE(rows->count(), 4);
    QVERIFY(!add->isEnabled());

    // Clicks tick, and the picker stays open; the heading is not a role.
    clickPickerRow(rows, 2);
    clickPickerRow(rows, 3);
    clickPickerRow(rows, 1);
    QVERIFY(picker.isVisible());
    QVERIFY(picked.isEmpty());
    QVERIFY(add->isEnabled());
    QCOMPARE(add->text(), QStringLiteral("Add roles (2)"));

    // A second click unticks; the button then gives the rest, highest first.
    clickPickerRow(rows, 0);
    clickPickerRow(rows, 0);
    QCOMPARE(add->text(), QStringLiteral("Add roles (2)"));
    add->click();
    QVERIFY(!picker.isVisible());
    QCOMPARE(picked.size(), 1);
    QCOMPARE(picked.at(0).at(0).value<QVector<quint64>>(), (QVector<quint64>{ 2, 4 }));

    // Each opening starts with nothing ticked; Enter then gives the role under the cursor.
    picker.popUp(roles, { 1, 2, 4 }, QRect(100, 100, 10, 10));
    QVERIFY(!add->isEnabled());
    QTest::keyClick(find, Qt::Key_Down);
    QTest::keyClick(find, Qt::Key_Return);
    QCOMPARE(picked.size(), 2);
    QCOMPARE(picked.at(1).at(0).value<QVector<quint64>>(), (QVector<quint64>{ 2 }));

    // A search keeps what was ticked: Alpha by Space, then Gamma found and clicked.
    picker.popUp(roles, { 1, 2, 4 }, QRect(100, 100, 10, 10));
    QTest::keyClick(find, Qt::Key_Space);
    QTest::keyClicks(find, QStringLiteral("gam"));
    QCOMPARE(rows->count(), 2);
    clickPickerRow(rows, 1);
    QCOMPARE(add->text(), QStringLiteral("Add roles (2)"));
    find->clear();
    QTest::keyClick(find, Qt::Key_Enter);
    QCOMPARE(picked.size(), 3);
    QCOMPARE(picked.at(2).at(0).value<QVector<quint64>>(), (QVector<quint64>{ 1, 4 }));

    // Typed after a search, a space is part of the name looked for.
    picker.popUp(roles, { 1, 2, 4 }, QRect(100, 100, 10, 10));
    QTest::keyClicks(find, QStringLiteral("al"));
    QTest::keyClick(find, Qt::Key_Space);
    QCOMPARE(find->text(), QStringLiteral("al "));
    QVERIFY(!add->isEnabled());

    // Esc gives nothing.
    find->clear();
    QTest::keyClick(find, Qt::Key_Space);
    QTest::keyClick(&picker, Qt::Key_Escape);
    QVERIFY(!picker.isVisible());
    QCOMPARE(picked.size(), 3);
}

void TestPages::memberCardGrowsForSeveralRolesAndCopiesTheId() {
    using namespace synapsys::model;
    EnglishStrings english;
    QVERIFY(english.loaded);

    // The owner looks at someone else's card.
    synapsys::session::ClientSession session;
    session.setUser(User::fromJsonObject(QJsonObject{
        {"userId", "10"}, {"username", "admin"}, {"roles", QJsonArray{ QString::number(kOwnerRoleId) }} }));

    RoleDef everyone; everyone.id = kEveryoneRoleId; everyone.name = "@everyone"; everyone.position = 0;
    RoleDef owner; owner.id = kOwnerRoleId; owner.name = "Owner"; owner.position = 100; owner.permissions = Administrator;
    QVector<RoleDef> roles = { everyone, owner };
    for (int i = 0; i < 6; ++i) roles.append(pickerRole(600 + i, 20 - i, QStringLiteral("Quite a long role %1").arg(i)));
    session.setRoles(roles);

    MemberCard card(&session);
    QSignalSpy given(&card, &MemberCard::roleAddRequested);
    MemberCard::Info info;
    info.userId = 20;
    info.username = QStringLiteral("mira");
    info.roles = { 600 };
    card.showFor(info, QRect(600, 300, 1, 1));
    QVERIFY(card.isVisible());
    const int before = card.height();

    // Several given at once: the card is taller at once, every chip inside it.
    card.setRoles({ 600, 601, 602, 603, 604 });
    QVERIFY(card.height() > before);
    for (synapsys::ui::Chip* pill : card.findChildren<synapsys::ui::Chip*>()) {
        if (!pill->isVisible()) continue;
        QVERIFY(pill->mapTo(&card, QPoint(0, pill->height())).y() <= card.height());
    }

    // Two ticked in the picker: one request each.
    card.findChild<QPushButton*>("memberCardAdd")->click();
    auto* picker = card.findChild<RolePicker*>();
    QVERIFY(picker && picker->isVisible());
    auto* rows = picker->findChild<QListWidget*>("rolePickerList");
    QCOMPARE(rows->count(), 1);
    clickPickerRow(rows, 0);
    picker->findChild<QPushButton*>("rolePickerAdd")->click();
    QCOMPARE(given.size(), 1);
    QCOMPARE(given.at(0).at(1).toULongLong(), quint64(605));

    // A moderator copies the id from beside the username.
    auto* copy = card.findChild<QToolButton*>("memberCardCopyId");
    QVERIFY(copy && copy->isVisible());
    QCOMPARE(copy->toolTip(), QStringLiteral("Copy user ID"));
    copy->click();
    QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("20"));
    card.hide();

    // Someone with no say over members does not see it.
    session.setUser(User::fromJsonObject(QJsonObject{
        {"userId", "11"}, {"username", "sam"}, {"roles", QJsonArray{}} }));
    card.showFor(info, QRect(600, 300, 1, 1));
    QVERIFY(!copy->isVisible());
}
