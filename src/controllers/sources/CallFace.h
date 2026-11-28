#pragma once

#include "src/prefs/VoiceSettings.h"
#include "src/ui/base/rows/ServerIcon.h"

#include <QPixmap>
#include <QString>
#include <QtGlobal>

using StreamShow = synapsys::voice::settings::StreamShow;

/** @brief One person in a call, as every call view shows them; each view reads what it needs. */
struct CallFace {
    quint64 userId = 0;
    QString name;      ///< What they are shown as.
    QString username;  ///< For their picture and initial.
    QString avatar;    ///< Their picture, base64; empty for their initial.
    synapsys::ui::ServerFace server;   ///< A linked server's person: their server, as a badge after the name; empty name for none.
    QPixmap picture;   ///< Their face, already drawn, where a list needs it ready.
    bool you = false;
    bool speaking = false;

    bool muted = false;
    bool deafened = false;
    bool serverMuted = false;
    bool serverDeafened = false;
    bool whispering = false;      ///< Whispering to this device now.
    bool onStage = false;         ///< In a stage room: one of its speakers.
    qint64 handSinceMs = 0;       ///< In a stage room's audience: when they raised a hand; 0 for none.
    bool onlyWatching = false;    ///< In a streaming call without talking along.

    bool live = false;            ///< Showing a screen or a camera.
    bool screen = false;
    bool camera = false;
    QString title;                ///< Their stream's title; may be empty.
    qint64 liveSinceMs = 0;
    int othersInCall = 0;         ///< How many others are in the call.
    bool paused = false;          ///< Not received, for this device only.
    StreamShow show = StreamShow::Both;
    QString quality;              ///< How it is received: "Auto quality".
    bool sound = false;           ///< Their stream carries sound.
    bool soundMuted = false;      ///< Its sound is muted for this device.
    bool poppedOut = false;       ///< Shown in a window of its own instead.
    QString detail;               ///< The People tab's second line; empty for none.
};
