import os
import sys
from PySide6.QtWidgets import QApplication
from PySide6.QtQml import QQmlApplicationEngine
from PySide6.QtCore import QtMsgType, qInstallMessageHandler, QUrl

from PySide6.QtWebEngineQuick import QtWebEngineQuick


# from PianoBackend import PianoBackend
def qml_logger(msg_type, context, message):
    """Global handler for QML / Qt debug and error messages."""
    prefix = {
        QtMsgType.QtDebugMsg: "  DEBUG",
        QtMsgType.QtWarningMsg: "  WARNING",
        QtMsgType.QtCriticalMsg: "  CRITICAL",
        QtMsgType.QtFatalMsg: "  FATAL",
        QtMsgType.QtInfoMsg: "  INFO",
    }.get(msg_type, "  LOG")

    log_entry = f"[QML{prefix}] {message}"
    if context.file:
        log_entry += f" (at {context.file}:{context.line})"

    print(log_entry, flush=True)
def main():
    os.environ["QT_QUICK_CONTROLS_STYLE"] = "Fusion"
    os.environ["QSG_RHI_BACKEND"] = "opengl"
    os.environ['QML_XHR_ALLOW_FILE_READ'] = '1'
    # 1. Install the logger BEFORE the app starts
    QtWebEngineQuick.initialize()
    qInstallMessageHandler(qml_logger)
    app = QApplication(sys.argv)

    engine = QQmlApplicationEngine()
    # backend = PianoBackend()
    # engine.rootContext().setContextProperty("backend", backend)

    # engine.load(QUrl.fromLocalFile("Main.qml"))
    engine.load(QUrl.fromLocalFile("training_logs.qml"))
    # engine.load(QUrl.fromLocalFile("AnimationsQML.qml"))
    # engine.load(QUrl.fromLocalFile("MandelbulbExplorer.qml"))
    if not engine.rootObjects():
        print("[PY] Error: Could not load QML file.")
        sys.exit(-1)

    sys.exit(app.exec_())

if __name__ == "__main__":
    main()
