// LEPPFBackend.cpp
#include "LEPPFBackend.h"
#include "LEPPFQmlLog.h"
#include <QVariantList>
#include <QJSValueIterator>
#include <QTemporaryFile>
#include <QUrl>
#include <QDir>
#include <QFile>

namespace {
// Mirrors Python's str(float(x)) for the numeric case: PySide/QJSEngine both
// hand JS numbers to their respective languages as double -- Python's
// str(float(x)) ALWAYS shows a decimal point (str(float(5)) == "5.0"),
// whereas Qt's QString::number(double) defaults to 'g' formatting, which
// strips a trailing ".0" (QString::number(5.0) == "5"). Without this, the
// generated QML text differs from Python's output for every whole-number
// parameter -- functionally harmless to QML (real 5 == real 5.0), but not
// the byte-identical output the port is supposed to produce.
QString formatQmlNumber(double d) {
    QString s = QString::number(d, 'g', 15);
    if (!s.contains('.') && !s.contains('e') && !s.contains('E')) s += ".0";
    return s;
}
} // namespace

LEPPFBackend::LEPPFBackend(QObject* parent) : QObject(parent) {}

QVariantMap LEPPFBackend::backendConfig() const {
    // The REAL config -- copied exactly from C:\Users\james\PycharmProjects\
    // LEPP\APP_CONFIG (read by configuration.py, which lives OUTSIDE
    // new_attempt/ -- a sibling of it, not inside it, which is why the
    // first port of this file never saw it and stubbed in a guessed
    // 2-octave C3..B4 range instead. The real range is the full 88-key
    // piano, A0..C8 -- that size difference is what made the piano (and
    // everything sized relative to it) look wrong/tiny.
    QVariantList whiteKeys = {
        "A0","B0","C1","D1","E1","F1","G1","A1","B1","C2","D2","E2","F2","G2","A2","B2",
        "C3","D3","E3","F3","G3","A3","B3","C4","D4","E4","F4","G4","A4","B4",
        "C5","D5","E5","F5","G5","A5","B5","C6","D6","E6","F6","G6","A6","B6",
        "C7","D7","E7","F7","G7","A7","B7","C8"
    };
    // "" entries mark "no black key here" (between E/F and B/C) -- QML
    // already filters those out (Main.qml: `config.BLACK_KEYS.filter(n =>
    // n !== "")`) -- same length as whiteKeys (52), same index alignment,
    // matching the original exactly.
    QVariantList blackKeys = {
        "A#0","","C#1","D#1","","F#1","G#1","A#1","","C#2","D#2","","F#2","G#2","A#2","",
        "C#3","D#3","","F#3","G#3","A#3","","C#4","D#4","","F#4","G#4","A#4","",
        "C#5","D#5","","F#5","G#5","A#5","","C#6","D#6","","F#6","G#6","A#6","",
        "C#7","D#7","","F#7","G#7","A#7",""
    };

    QVariantMap cfg;
    cfg["WHITE_KEYS"] = whiteKeys;
    cfg["BLACK_KEYS"] = blackKeys;
    // KEYBOARD_BINDINGS kept as an empty map -- the port is mouse-only
    // (keyboard input was explicitly stripped), so this data is now dead
    // weight for QML's purposes even though the real config has it.
    cfg["KEYBOARD_BINDINGS"] = QVariantMap();
    cfg["SHOW_NOTE_LABELS"] = false; // matches APP_CONFIG exactly (was wrongly true before)
    return cfg;
}

void LEPPFBackend::note_on(const QString& noteName) {
    // Matches python_backend.py's note_on() exactly: sound only, NO
    // noteEvent emit. Python's noteEvent-equivalent signal is fired only
    // from _fire_note(), a separate method used exclusively for scheduled/
    // external playback -- never for a direct mouse click. Emitting it
    // here too (as this used to) double-fired every plugin's onNoteEvent()
    // per click: once from the skin's own direct root.broadcastNote() call,
    // once again from this emit round-tripping through QML's
    // Connections{onNoteEvent}. pushExternalNoteEvent() is this class's
    // real _fire_note() equivalent and remains the only thing that emits
    // noteEvent, for MIDI playback/DAW/cache-driven notes.
    if (m_localNoteObserver) m_localNoteObserver(noteName.toStdString(), true);
    if (m_noteSink) m_noteSink(noteName.toStdString(), true, 100.0f, 0);
}

void LEPPFBackend::note_off(const QString& noteName) {
    // See note_on()'s comment -- same fix, same reasoning.
    if (m_localNoteObserver) m_localNoteObserver(noteName.toStdString(), false);
    if (m_noteSink) m_noteSink(noteName.toStdString(), false, 0.0f, 0);
}

void LEPPFBackend::toggleMute() {
    m_muted = !m_muted;
    Q_EMIT mutedChanged();
}

void LEPPFBackend::setMidiLoadedState(bool loaded) {
    if (loaded == m_midiLoaded) return;
    m_midiLoaded = loaded;
    Q_EMIT midiLoadedChanged();
}

void LEPPFBackend::setPlayingState(bool playing) {
    if (playing == m_playing) return;
    m_playing = playing;
    Q_EMIT playingChanged();
}

// ─── Dynamic shader codegen — C++ port of python_backend.py's getShaderCode()
// and writeTempShader(). This is the user's flagged "weird shader code
// generation" — kept as a line-for-line structural match to the Python
// original (same ShaderEffect{} skeleton, same per-param property emission,
// same nested-dict-becomes-NumberAnimation rule) rather than a redesign.
QString LEPPFBackend::getShaderCode(const QString& qsbFilename, QJSValue params) {
    QString qsbPath = m_qmlBaseDir + "/TRANSFORMATIONS/" + qsbFilename;
    QString qsbUrl = QUrl::fromLocalFile(qsbPath).toString();

    QStringList lines;
    QStringList animations;
    lines << "import QtQuick 6.5";
    lines << "ShaderEffect {";
    lines << "    property Item source: null";
    lines << QString("    fragmentShader: \"%1\"").arg(qsbUrl);

    // QJSValueIterator walks the JS object's own properties in the SAME
    // insertion order the QML side declared them in -- unlike QVariantMap
    // (QMap-backed, alphabetically sorted), this matches Python dict
    // iteration order exactly, so the generated property/NumberAnimation
    // declaration order below is byte-identical to the original.
    QJSValueIterator it(params);
    while (it.hasNext()) {
        it.next();
        const QString key = it.name();
        QJSValue value = it.value();

        if (value.isObject() && !value.isArray() && !value.isCallable()) {
            // A nested object means "animate this property" -- same rule as
            // python_backend.py: value.get("from", 0) seeds the base
            // property, the rest of the dict becomes a NumberAnimation block.
            QJSValue fromVal = value.hasProperty("from") ? value.property("from") : QJSValue(0);
            QString startStr = fromVal.isNumber() ? formatQmlNumber(fromVal.toNumber()) : fromVal.toString();
            lines << QString("    property real %1: %2").arg(key, startStr);

            QStringList animLines;
            animLines << QString("    NumberAnimation on %1 {").arg(key);
            QJSValueIterator ait(value);
            while (ait.hasNext()) {
                ait.next();
                if (ait.name() == "target_property") continue; // internal-only key, same as Python
                QJSValue av = ait.value();
                QString formatted;
                if (av.isBool()) {
                    formatted = av.toBool() ? "true" : "false";
                } else if (av.isNumber()) {
                    formatted = formatQmlNumber(av.toNumber());
                } else {
                    formatted = av.toString();
                }
                animLines << QString("        %1: %2").arg(ait.name(), formatted);
            }
            animLines << "    }";
            animations << animLines.join("\n");
        } else {
            QString val;
            if (value.isBool()) {
                val = value.toBool() ? "true" : "false";
            } else if (value.isNumber()) {
                val = formatQmlNumber(value.toNumber());
            } else {
                val = QString("\"%1\"").arg(value.toString());
            }
            lines << QString("    property real %1: %2").arg(key, val);
        }
    }

    if (!animations.isEmpty()) lines << animations;
    lines << "}"; // exactly one closing brace, same as Python

    QString qmlCode = lines.join("\n");
    LEPPF_LOG() << "Generated shader QML:\n" << qmlCode;
    return qmlCode;
}

QString LEPPFBackend::writeTempShader(const QString& qmlCode) {
    // Written into m_qmlBaseDir (next to Main.qml), exactly where
    // python_backend.py wrote its temp files (dir=os.path.dirname(__file__))
    // -- so Qt.createComponent(tempPath) resolves "import QtQuick 6.5" etc.
    // relative to the same directory Main.qml itself lives in.
    QTemporaryFile* tmp = new QTemporaryFile(m_qmlBaseDir + "/XXXXXX.qml");
    tmp->setAutoRemove(false); // ownership: caller deletes via deleteTempShader()
    if (!tmp->open()) {
        LEPPF_WARN() << "Failed to open temp shader file";
        delete tmp;
        return QString();
    }
    tmp->write(qmlCode.toUtf8());
    QString path = tmp->fileName();
    tmp->close();
    delete tmp;

    QString url = QUrl::fromLocalFile(path).toString();
    LEPPF_LOG() << "Temp shader written:" << url;
    return url;
}

void LEPPFBackend::deleteTempShader(const QString& urlStr) {
    QString path = QUrl(urlStr).toLocalFile();
    if (!path.isEmpty() && QFile::exists(path)) {
        QFile::remove(path);
    }
}
