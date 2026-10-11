from PySide6.QtCore import QtMsgType


def qml_logger(msg_type, context, message, forward_func=None):
    prefix = {
        QtMsgType.QtDebugMsg:    "[QML DEBUG]",
        QtMsgType.QtInfoMsg:     "[QML INFO]",
        QtMsgType.QtWarningMsg:  "[QML WARNING]",
        QtMsgType.QtCriticalMsg: "[QML CRITICAL]",
        QtMsgType.QtFatalMsg:    "[QML FATAL]",
    }.get(msg_type, "[QML LOG]")

    full_msg = f"{prefix} {message}"
    print(full_msg)

    if context.file:
        loc = f"    at {context.file}:{context.line}"
        print(loc)
    else:
        loc = ""

    if forward_func:
        try:
            forward_func(f"{full_msg} {loc}")
        except Exception as e:
            print(f"[QML LOGGER ERROR] {e}")
