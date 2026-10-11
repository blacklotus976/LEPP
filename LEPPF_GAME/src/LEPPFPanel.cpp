// LEPPFPanel.cpp


#define WIN32_LEAN_AND_MEAN
#include <windows.h>


#include "LEPPFPanel.h"
#include "LEPPFBackend.h"
#include "LEPPFQmlLog.h"

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QQuickStyle>
#include <QUrl>
#include <QWindow>
#include <QDir>

namespace {
// Process-wide, constructed once, on whatever thread first calls
// LEPPFPanel::show() -- which must be the host's main thread (see
// LEPPFPanel.h). Never destroyed early, same "shared infra outlives any one
// panel" shape ImGuiPanel uses for GLFW.
QGuiApplication*& sharedApp() {
    static QGuiApplication* app = nullptr;
    return app;
}


// #include <QtWebEngineQuick/QtWebEngineQuick>

// QGuiApplication* ensureApp() {
//     QGuiApplication*& app = sharedApp();
//     if (!app) {
//         // Several plugins in Main.qml customize a Quick Controls item's
//         // `contentItem` (e.g. Elements2DPlugin.qml, PyromaniaPlugin.qml) --
//         // the platform-native style (this process's Qt default on Windows)
//         // does NOT support that and silently renders those controls blank/
//         // white instead ("the settings UI is whitened and errory", confirmed
//         // by the real "current style does not support customization of this
//         // control" warning QML itself emits). Must be set before the first
//         // QGuiApplication/QQuickWindow exists -- Basic is the style Qt's own
//         // docs point at for exactly this customization use case.
//         QQuickStyle::setStyle("Basic");
//         // Qt 6 disables XMLHttpRequest GET on file:// URLs by default.
//         // Main.qml's loadShaderLibrary() reads TRANSFORMATIONS/shaders.json
//         // via XHR over file:// -- without this, that request silently fails,
//         // shaderManifest stays empty, every shader gets zero params, and
//         // ShaderEffect objects end up missing properties the shader's own
//         // template expects (e.g. "'n' does not have a matching property").
//         // Must be set before QGuiApplication is constructed.
//         qputenv("QML_XHR_ALLOW_FILE_READ", "1");
//         qputenv("QSG_RHI_BACKEND", "opengl");
//         static int argc = 1;
//         static char argv0[] = "LEPPF";
//         static char* argv[] = { argv0, nullptr };
//         app = new QGuiApplication(argc, argv);
//     }
//     return app;
// }


// Forward-declare the WebEngineQuick global-function init via its MSVC x64
// mangled name. QtWebEngineQuick::initialize() MUST run before QGuiApplication
// is constructed, or any QML that does `import QtWebEngine` aborts the process.
// We resolve it through LoadLibrary instead of linking because the Qt 6.10.1
// SDK install here doesn't ship WebEngine headers or import libs — PySide6's
// runtime DLL (deployed next to the exe by CMakeLists.txt POST_BUILD) does.
static void initWebEngineQuickFromRuntime() {
    const std::string dll = LEPPFPanel::moduleDir() + "\\Qt6WebEngineQuick.dll";
    HMODULE h = LoadLibraryExA(dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!h) {
        qWarning() << "[LEPPF] Qt6WebEngineQuick.dll not found next to leppf_game.dll;"
                      " QML files that import QtWebEngine will fail to load.";
        return;
    }
    using InitFn = void (*)();
    auto init = reinterpret_cast<InitFn>(
        GetProcAddress(h, "?initialize@QtWebEngineQuick@@YAXXZ"));
    if (!init) {
        qWarning() << "[LEPPF] QtWebEngineQuick::initialize symbol not found"
                      " — DLL version mismatch?";
        return;
    }
    init();
    LEPPF_LOG() << "QtWebEngineQuick initialised from runtime DLL";
}

QGuiApplication* ensureApp() {
    QGuiApplication*& app = sharedApp();
    if (!app) {
        // This game is a DLL loaded into a host exe that knows nothing about
        // Qt: point Qt at the runtime deployed next to leppf_game.dll, not
        // next to the exe. PATH -> Qt's own on-demand DLL loads; library
        // path -> platform/style plugins; WebEngine env -> its helper
        // process and resources. All before QGuiApplication exists.
        const std::string dir = LEPPFPanel::moduleDir();
        const QByteArray path = qgetenv("PATH");
        if (!path.contains(QByteArray::fromStdString(dir)))
            qputenv("PATH", QByteArray::fromStdString(dir) + ";" + path);
        QCoreApplication::addLibraryPath(QString::fromStdString(dir));
        qputenv("QTWEBENGINEPROCESS_PATH", QByteArray::fromStdString(dir + "\\QtWebEngineProcess.exe"));
        qputenv("QTWEBENGINE_RESOURCES_PATH", QByteArray::fromStdString(dir + "\\resources"));
        qputenv("QTWEBENGINE_LOCALES_PATH", QByteArray::fromStdString(dir + "\\translations\\qtwebengine_locales"));
        initWebEngineQuickFromRuntime();   // MUST precede QGuiApplication
        QQuickStyle::setStyle("Basic");
        qputenv("QML_XHR_ALLOW_FILE_READ", "1");
        qputenv("QSG_RHI_BACKEND", "opengl"); // .qsb shaders are GLSL-baked
        static int argc = 1;
        static char argv0[] = "LEPPF";
        static char* argv[] = { argv0, nullptr };
        app = new QGuiApplication(argc, argv);
    }
    return app;
}

std::function<void()>& activeTickCallback() {
    static std::function<void()> cb;
    return cb;
}
} // namespace

void LEPPFPanel::setActiveTickCallback(std::function<void()> cb) {
    activeTickCallback() = std::move(cb);
}

struct LEPPFPanel::Impl {
    // Main.qml's root item is an ApplicationWindow (a real top-level window
    // in its own right), not a plain Item -- QQuickView explicitly refuses
    // that ("QQuickView does not support using a window as a root item",
    // confirmed by a real run of this code) and its own error message
    // points at QQmlApplicationEngine instead, so that's what this uses.
    QQmlApplicationEngine* engine = nullptr;
    LEPPFBackend* backend = nullptr; // not owned
    std::function<void()> onCloseCb;
    bool visible = false;
};

LEPPFPanel::LEPPFPanel() : m_impl(std::make_unique<Impl>()) {}

LEPPFPanel::~LEPPFPanel() {
    hide();
}

std::string LEPPFPanel::moduleDir() {
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(&LEPPFPanel::moduleDir), &self);
    char path[MAX_PATH] = {};
    GetModuleFileNameA(self, path, MAX_PATH);
    std::string dir = path;
    size_t pos = dir.find_last_of("\\/");
    return pos == std::string::npos ? dir : dir.substr(0, pos);
}

void LEPPFPanel::pumpEvents() {
    QGuiApplication* app = sharedApp();
    if (app) app->processEvents();
    if (const auto& cb = activeTickCallback()) cb();
}

bool LEPPFPanel::show(const QString& qmlDir, LEPPFBackend* backend, std::function<void()> onClose) {
    if (isVisible()) return true;
    ensureApp();

    Impl* impl = m_impl.get();
    impl->backend = backend;
    impl->onCloseCb = std::move(onClose);
    backend->m_qmlBaseDir = qmlDir;

    // See LEPPFPanel.h's "WORKING DIRECTORY" comment -- this is what makes
    // Main.qml's own "file:./plugins" etc. actually find anything.
    QDir::setCurrent(qmlDir);

    auto* engine = new QQmlApplicationEngine();
    engine->rootContext()->setContextProperty("backend", backend);
    engine->addImportPath(qmlDir);   // makes qml/QtWebEngine/ we deployed findable

    QObject::connect(engine, &QQmlApplicationEngine::warnings, engine,
        [](const QList<QQmlError>& warnings) {
            for (const auto& w : warnings) LEPPF_WARN() << "QML warning:" << w.toString();
        });

    bool rootCreated = false;
    QObject::connect(engine, &QQmlApplicationEngine::objectCreated, engine,
        [impl, &rootCreated](QObject* obj, const QUrl&) {
            if (!obj) return; // load failed -- QQmlApplicationEngine already logged why
            rootCreated = true;
            // ApplicationWindow's underlying QQuickWindow -- watch its own
            // visibilityChanged so a native X-button close notifies the
            // owner (LEPPFGame) exactly like ImGuiPanel::onClose() does,
            // NOT just hide the window.
            if (auto* win = qobject_cast<QQuickWindow*>(obj)) {
                win->show(); // ApplicationWindow's `visible` isn't guaranteed true by default
                QObject::connect(win, &QQuickWindow::visibilityChanged, win,
                    [impl](QWindow::Visibility v) {
                        if (v == QWindow::Hidden && impl->visible) {
                            impl->visible = false;
                            if (impl->onCloseCb) impl->onCloseCb();
                        }
                    });
            }
        });

    engine->load(QUrl::fromLocalFile(qmlDir + "/Main.qml"));

    if (!rootCreated || engine->rootObjects().isEmpty()) {
        LEPPF_WARN() << "Failed to load" << (qmlDir + "/Main.qml");
        delete engine;
        return false;
    }

    impl->engine = engine;
    impl->visible = true;
    return true;
}

void LEPPFPanel::hide() {
    if (!isVisible()) return;
    Impl* impl = m_impl.get();
    if (impl->engine) {
        // delete (not just hide/close) -- destroys every root object (the
        // ApplicationWindow and its whole scene graph), the QQmlEngine's
        // entire loaded object tree (every plugin instance, every running
        // NumberAnimation, every temp-shader component) so NOTHING from
        // this session keeps running once hidden. This is the load-bearing
        // line for the user's "must not keep running in the background"
        // requirement.
        delete impl->engine; // QQmlApplicationEngine's dtor deletes root objects too
        impl->engine = nullptr;
    }
    impl->visible = false;
}

bool LEPPFPanel::isVisible() const {
    return m_impl->visible;
}
