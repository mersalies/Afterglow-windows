// Afterglow for Windows: runs the same QML as the Linux (Quickshell) version on
// plain Qt, with the Quickshell modules it uses provided by this host.
//
//   afterglow                     start (or bring the running one to the front)
//   afterglow glow|lyrics|toggle|next|previous|quit
//   afterglow ipc call afterglow <fn>        (Quickshell's form, also accepted)
//   afterglow --shell-dir <folder>           run the QML from another folder
//   afterglow --spectrum <bars>              internal: audio spectrum for Audio.qml

#include "qs_core.h"
#include "win_effects.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QStandardPaths>
#include <QTextStream>

#include <qt_windows.h>
#include <cstdio>
#include <cstring>
#include <iterator>

int runSpectrum(int bars);

namespace {

QString pipeName()
{
    return QStringLiteral("afterglow-") + qEnvironmentVariable("USERNAME").toLower();
}

// The Path value saved in the registry, %variables% expanded.
QStringList savedPath(HKEY root, const wchar_t *key)
{
    wchar_t buf[32767];
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, key, L"Path", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, nullptr, buf, &size) != ERROR_SUCCESS)
        return {};
    wchar_t out[32767];
    const DWORD n = ExpandEnvironmentStringsW(buf, out, DWORD(std::size(out)));
    const QString s = n ? QString::fromWCharArray(out) : QString::fromWCharArray(buf);
    return s.split(QLatin1Char(';'), Qt::SkipEmptyParts);
}

// Where Afterglow keeps its files, in the XDG variables the QML and the Python
// helpers already read: %APPDATA%\afterglow for settings and data,
// %LOCALAPPDATA%\afterglow for caches. Variables set by the user win.
void setupEnvironment(const QString &exe)
{
    auto fwd = [](const QString &p) { return QDir::fromNativeSeparators(p); };
    auto setDefault = [](const char *name, const QString &value) {
        if (qEnvironmentVariableIsEmpty(name) && !value.isEmpty()) qputenv(name, value.toUtf8());
    };
    const QString appData = fwd(qEnvironmentVariable("APPDATA"));
    const QString local = fwd(qEnvironmentVariable("LOCALAPPDATA"));
    setDefault("HOME", fwd(qEnvironmentVariable("USERPROFILE")));
    setDefault("XDG_CONFIG_HOME", appData);
    setDefault("XDG_DATA_HOME", appData);
    setDefault("XDG_CACHE_HOME", local);
    setDefault("XDG_RUNTIME_DIR", fwd(QDir::tempPath()));
    qputenv("AFTERGLOW_EXE", fwd(exe).toUtf8());
    qputenv("PYTHONUTF8", "1");
    qputenv("PYTHONIOENCODING", "utf-8");
    // yt-dlp and the helpers next to the exe (a portable build) are found first.
    // Then the PATH as it is saved for the user and the system: a terminal or
    // launcher started before yt-dlp / Python were installed hands down a stale one.
    const QString dir = QFileInfo(exe).absolutePath();
    QStringList parts{QDir::toNativeSeparators(dir), QDir::toNativeSeparators(dir + QStringLiteral("/tools"))};
    parts += qEnvironmentVariable("PATH").split(QLatin1Char(';'), Qt::SkipEmptyParts);
    parts += savedPath(HKEY_CURRENT_USER, L"Environment");
    parts += savedPath(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment");
    QStringList unique;
    for (const QString &p : parts)
        if (!unique.contains(p, Qt::CaseInsensitive)) unique << p;
    qputenv("PATH", unique.join(QLatin1Char(';')).toUtf8());
}

// Quickshell finds the singletons of the shell folder by itself; plain Qt needs a
// qmldir that lists them. Written next to shell.qml, only when it changes.
bool writeQmldir(const QString &shellDir)
{
    QStringList lines;
    QDirIterator it(shellDir, {QStringLiteral("*.qml")}, QDir::Files);
    QStringList files;
    while (it.hasNext()) files << it.next();
    files.sort();
    for (const QString &f : files) {
        const QFileInfo fi(f);
        const QString name = fi.completeBaseName();
        if (name.isEmpty() || !name.at(0).isUpper()) continue; // shell.qml and friends
        QFile qml(f);
        bool singleton = false;
        if (qml.open(QIODevice::ReadOnly)) {
            for (int i = 0; i < 12 && !qml.atEnd(); ++i) {
                if (qml.readLine().trimmed() == "pragma Singleton") { singleton = true; break; }
            }
        }
        lines << (singleton ? QStringLiteral("singleton %1 1.0 %1.qml") : QStringLiteral("%1 1.0 %1.qml")).arg(name);
    }
    const QByteArray content = ("# Written by afterglow.exe (Windows host); not used on Linux.\n"
                                + lines.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();
    QFile out(shellDir + QStringLiteral("/qmldir"));
    if (out.open(QIODevice::ReadOnly) && out.readAll() == content) return true;
    out.close();
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    out.write(content);
    return true;
}

void showMessage(const QString &text)
{
    MessageBoxW(nullptr, reinterpret_cast<const wchar_t *>(text.utf16()), L"Afterglow", MB_OK | MB_ICONINFORMATION);
}

void raiseWindows()
{
    for (QWindow *w : QGuiApplication::topLevelWindows()) {
        if (w->flags() & Qt::WindowTransparentForInput) continue; // the edge glow
        if (!w->isVisible()) continue;
        if (w->windowState() & Qt::WindowMinimized) w->showNormal();
        w->raise();
        w->requestActivate();
    }
}

} // namespace

int main(int argc, char *argv[])
{
    if (argc >= 2 && std::strcmp(argv[1], "--spectrum") == 0)
        return runSpectrum(argc >= 3 ? std::atoi(argv[2]) : 24);

    // Transparent windows (the glass, the edge glow) are most reliable on OpenGL here.
    if (qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND"))
        QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("afterglow"));
    app.setApplicationDisplayName(QStringLiteral("Afterglow"));
    app.setDesktopFileName(QStringLiteral("afterglow"));

    // ---- Arguments
    QStringList args = app.arguments().mid(1);
    QString shellDir;
    const int sd = args.indexOf(QStringLiteral("--shell-dir"));
    if (sd >= 0 && sd + 1 < args.size()) {
        shellDir = args.at(sd + 1);
        args.remove(sd, 2);
    }
    const bool debug = args.removeAll(QStringLiteral("--debug")) > 0;
    QString command;
    if (args.size() >= 4 && args[0] == QLatin1String("ipc") && args[1] == QLatin1String("call")) command = args[3];
    else if (!args.isEmpty()) command = args[0];

    // A GUI program has no console: borrow the terminal's for commands and --debug
    // (QML warnings, errors of helpers).
    if ((debug || !command.isEmpty()) && AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE *f = nullptr;
        freopen_s(&f, "CONOUT$", "w", stdout);
        freopen_s(&f, "CONOUT$", "w", stderr);
    }

    // ---- One Afterglow per user: hand the command to the running one.
    {
        QLocalSocket sock;
        sock.connectToServer(pipeName());
        if (sock.waitForConnected(400)) {
            sock.write((command.isEmpty() ? QStringLiteral("show") : command).toUtf8() + '\n');
            sock.flush();
            sock.waitForBytesWritten(500);
            sock.waitForReadyRead(800);
            const QString reply = QString::fromUtf8(sock.readAll()).trimmed();
            if (reply.startsWith(QLatin1String("error"))) {
                std::fprintf(stderr, "%s\n", reply.toUtf8().constData());
                return 1;
            }
            return 0;
        }
    }
    if (!command.isEmpty() && command != QLatin1String("show")) {
        std::fprintf(stderr, "Afterglow is not running\n");
        return 1;
    }

    // ---- Files
    const QString exe = QCoreApplication::applicationFilePath();
    if (shellDir.isEmpty()) {
        shellDir = QCoreApplication::applicationDirPath() + QStringLiteral("/shell");
        if (!QFileInfo::exists(shellDir + QStringLiteral("/shell.qml")))
            shellDir = QCoreApplication::applicationDirPath();
    }
    shellDir = QDir::fromNativeSeparators(QDir(shellDir).absolutePath());
    if (!QFileInfo::exists(shellDir + QStringLiteral("/shell.qml"))) {
        showMessage(QStringLiteral("shell.qml не найден в %1").arg(QDir::toNativeSeparators(shellDir)));
        return 1;
    }
    setupEnvironment(exe);
    if (!writeQmldir(shellDir)) {
        showMessage(QStringLiteral("Не получилось записать qmldir в %1").arg(QDir::toNativeSeparators(shellDir)));
        return 1;
    }

    // ---- QML
    registerQuickshellTypes(shellDir);
    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlEngine::quit, &app, &QCoreApplication::quit, Qt::QueuedConnection);
    QObject::connect(&engine, &QQmlEngine::exit, &app, &QCoreApplication::exit, Qt::QueuedConnection);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    // The glow windows stay up after the main window closes; MainWindow quits on close.
    app.setQuitOnLastWindowClosed(false);
    engine.load(QUrl::fromLocalFile(shellDir + QStringLiteral("/shell.qml")));
    if (engine.rootObjects().isEmpty()) {
        showMessage(QStringLiteral("Не удалось загрузить интерфейс. Запусти afterglow.exe из терминала, чтобы увидеть ошибки QML."));
        return 1;
    }

    // ---- Commands from other invocations
    QLocalServer::removeServer(pipeName());
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!server.listen(pipeName())) qWarning().noquote() << "Afterglow: no command pipe:" << server.errorString();
    QObject::connect(&server, &QLocalServer::newConnection, &app, [&server] {
        while (QLocalSocket *c = server.nextPendingConnection()) {
            QObject::connect(c, &QLocalSocket::disconnected, c, &QObject::deleteLater);
            QObject::connect(c, &QLocalSocket::readyRead, c, [c] {
                if (!c->canReadLine()) return;
                const QString cmd = QString::fromUtf8(c->readLine()).trimmed();
                QString reply = QStringLiteral("ok");
                if (cmd == QLatin1String("quit")) {
                    QMetaObject::invokeMethod(qApp, [] { QCoreApplication::quit(); }, Qt::QueuedConnection);
                } else if (cmd == QLatin1String("show") || cmd.isEmpty()) {
                    raiseWindows();
                } else {
                    QString err;
                    if (!IpcHandler::call(QStringLiteral("afterglow"), cmd, &err)) reply = QStringLiteral("error: ") + err;
                }
                c->write(reply.toUtf8() + '\n');
                c->flush();
                c->disconnectFromServer();
            });
        }
    });

    return app.exec();
}
