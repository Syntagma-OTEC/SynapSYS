/**
 * @file tst_screencrop.cpp
 * @brief The chosen screen cut out of an X11 capture of the whole desktop.
 */

#include <QtTest>

#include "src/voice/capture/x11/ScreenCrop.h"

using synapsys::voice::screenCrop;

class TestScreenCrop : public QObject {
    Q_OBJECT

private slots:
    void theSecondOfTwoScreensIsCutOut();
    void aFrameOfTheScreenAloneIsKept();
    void aScaledDesktopCountsInDevicePixels();
};

void TestScreenCrop::theSecondOfTwoScreensIsCutOut() {
    // 1920×1080 at the left, 2560×1440 at its right: the capture is the whole 4480×1440 desktop.
    const QRect left(0, 0, 1920, 1080), right(1920, 0, 2560, 1440), desktop(0, 0, 4480, 1440);
    QCOMPARE(screenCrop(QSize(4480, 1440), right, desktop, 1.0), QRect(1920, 0, 2560, 1440));
    QCOMPARE(screenCrop(QSize(4480, 1440), left, desktop, 1.0), QRect(0, 0, 1920, 1080));

    // A desktop that does not start at 0,0 (a screen above or left of the first).
    QCOMPARE(screenCrop(QSize(4480, 1440), QRect(-1920, 0, 1920, 1080), QRect(-1920, 0, 4480, 1440), 1.0), QRect(0, 0, 1920, 1080));
}

void TestScreenCrop::aFrameOfTheScreenAloneIsKept() {
    // Already the screen (one screen, or a platform that captures it alone): nothing to cut.
    QVERIFY(screenCrop(QSize(1920, 1080), QRect(0, 0, 1920, 1080), QRect(0, 0, 1920, 1080), 1.0).isEmpty());
    QVERIFY(screenCrop(QSize(2560, 1440), QRect(1920, 0, 2560, 1440), QRect(0, 0, 4480, 1440), 1.0).isEmpty());
}

void TestScreenCrop::aScaledDesktopCountsInDevicePixels() {
    // At 1.5, a 1280×720 logical screen right of another is 1920×1080 pixels, from x 1920; odd sizes go even.
    QCOMPARE(screenCrop(QSize(3840, 1080), QRect(1280, 0, 1280, 720), QRect(0, 0, 2560, 720), 1.5), QRect(1920, 0, 1920, 1080));
    QCOMPARE(screenCrop(QSize(2001, 1001), QRect(1000, 0, 1001, 1001), QRect(0, 0, 2001, 1001), 1.0).size(), QSize(1000, 1000));
}

QTEST_MAIN(TestScreenCrop)
#include "tst_screencrop.moc"
