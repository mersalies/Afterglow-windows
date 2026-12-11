#include "qs_io.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJSEngine>
#include <QJSValue>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMetaProperty>
#include <QQmlEngine>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

// ---- Parsers

void SplitParser::setSplitMarker(const QString &m)
{
    if (m == m_marker) return;
    m_marker = m;
    Q_EMIT splitMarkerChanged();
}

void SplitParser::feed(const QByteArray &data)
{
    m_buf += data;
    const QByteArray marker = (m_marker.isEmpty() ? QStringLiteral("\n") : m_marker).toUtf8();
    qsizetype at;
    while ((at = m_buf.indexOf(marker)) >= 0) {
        QByteArray piece = m_buf.left(at);
        m_buf.remove(0, at + marker.size());
        if (marker == "\n" && piece.endsWith('\r')) piece.chop(1);
        Q_EMIT read(QString::fromUtf8(piece));
    }
}

void SplitParser::finish()
{
    if (!m_buf.isEmpty()) {
        QByteArray piece = m_buf;
        m_buf.clear();
        if (piece.endsWith('\r')) piece.chop(1);
        Q_EMIT read(QString::fromUtf8(piece));
    }
}

void StdioCollector::feed(const QByteArray &data)
{
    m_data += data;
    if (!m_waitForEnd) Q_EMIT dataChanged();
}

void StdioCollector::finish()
{
    Q_EMIT dataChanged();
    Q_EMIT streamFinished();
}

// ---- Process

ProcessCore::ProcessCore(QObject *parent) : QObject(parent) {}

ProcessCore::~ProcessCore()
{
    if (m_proc) {
        m_proc->disconnect(this);
        m_proc->kill();
        m_proc->waitForFinished(300);
        delete m_proc;
    }
}

void ProcessCore::setCommand(const QVariantList &c)
{
    m_command = c;
    Q_EMIT commandChanged();
}

void ProcessCore::setRunning(bool r)
{
    if (r == m_running) return;
    m_running = r;
    if (m_complete) {
        if (r) start();
        else stop();
    }
    Q_EMIT runningChanged();
}

void ProcessCore::componentComplete()
{
    m_complete = true;
    if (m_running) start();
}

QVariant ProcessCore::processId() const
{
    if (m_proc && m_proc->state() != QProcess::NotRunning) return m_proc->processId();
    return {};
}

DataStreamParser *ProcessCore::parser(const char *name) const
{
    return qobject_cast<DataStreamParser *>(property(name).value<QObject *>());
}

QStringList ProcessCore::pythonCommand()
{
    static QStringList cmd;
    if (!cmd.isEmpty()) return cmd;
    const QString forced = qEnvironmentVariable("AFTERGLOW_PYTHON");
    if (!forced.isEmpty()) cmd = {forced};
#ifdef Q_OS_WIN
    else if (!QStandardPaths::findExecutable(QStringLiteral("py")).isEmpty()) cmd = {QStringLiteral("py"), QStringLiteral("-3")};
    else cmd = {QStringLiteral("python")};
#else
    else cmd = {QStringLiteral("python3")};
#endif
    return cmd;
}

// Commands the QML runs that Windows does not have as programs.
bool ProcessCore::runBuiltin(const QString &prog, const QStringList &args)
{
#ifdef Q_OS_WIN
    if (prog == QLatin1String("mkdir")) {
        bool ok = true;
        for (const QString &a : args)
            if (!a.startsWith('-')) ok = QDir().mkpath(a) && ok;
        finishBuiltin(ok ? 0 : 1, {});
        return true;
    }
    if (prog == QLatin1String("cat")) {
        QByteArray out;
        bool ok = true;
        for (const QString &a : args) {
            QFile f(a);
            if (f.open(QIODevice::ReadOnly)) out += f.readAll();
            else ok = false;
        }
        finishBuiltin(ok ? 0 : 1, out);
        return true;
    }
    if (prog == QLatin1String("xdg-open")) {
        if (!args.isEmpty()) {
            const QUrl u = QUrl::fromUserInput(args.first(), QDir::currentPath(), QUrl::AssumeLocalFile);
            QDesktopServices::openUrl(u);
        }
        finishBuiltin(0, {});
        return true;
    }
#else
    Q_UNUSED(prog) Q_UNUSED(args)
#endif
    return false;
}

void ProcessCore::finishBuiltin(int code, const QByteArray &out)
{
    const int gen = m_generation;
    QTimer::singleShot(0, this, [this, gen, code, out] {
        if (gen != m_generation) return;
        auto *so = parser("stdout");
        auto *se = parser("stderr");
        if (so) { so->reset(); if (!out.isEmpty()) so->feed(out); so->finish(); }
        if (se) { se->reset(); se->finish(); }
        if (m_running) { m_running = false; Q_EMIT runningChanged(); }
        Q_EMIT exited(code, 0);
    });
}

void ProcessCore::start()
{
    ++m_generation;
    if (m_proc) {
        // Still dying from an earlier stop: let it go quietly.
        m_proc->disconnect(this);
        QProcess *old = m_proc;
        m_proc = nullptr;
        old->kill();
        QObject::connect(old, &QProcess::finished, old, &QObject::deleteLater);
        QObject::connect(old, &QProcess::errorOccurred, old, &QObject::deleteLater);
    }

    QStringList args;
    for (const QVariant &v : m_command) args << v.toString();
    if (args.isEmpty() || args.first().isEmpty()) {
        qWarning("Afterglow: Process started with an empty command");
        finishBuiltin(-1, {});
        return;
    }
    QString prog = args.takeFirst();
    int timeoutMs = 0;

#ifdef Q_OS_WIN
    // `timeout N cmd ...` (coreutils); Windows' own timeout.exe is something else.
    if (prog == QLatin1String("timeout") && args.size() >= 2) {
        bool ok = false;
        const double secs = args.first().toDouble(&ok);
        if (ok) {
            timeoutMs = int(secs * 1000);
            args.removeFirst();
            prog = args.takeFirst();
        }
    }
    if (prog == QLatin1String("python3") || prog == QLatin1String("python")) {
        QStringList py = pythonCommand();
        prog = py.takeFirst();
        args = py + QStringList{QStringLiteral("-X"), QStringLiteral("utf8")} + args;
    }
#endif
    if (runBuiltin(prog, args)) return;

    auto *so = parser("stdout");
    auto *se = parser("stderr");
    if (so) so->reset();
    if (se) se->reset();

    auto *p = new QProcess(this);
    m_proc = p;
    p->setProgram(prog);
    p->setArguments(args);
    if (!m_cwd.isEmpty()) p->setWorkingDirectory(m_cwd);
    if (!m_env.isEmpty()) {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        for (auto it = m_env.cbegin(); it != m_env.cend(); ++it) {
            if (it.value().isNull()) env.remove(it.key());
            else env.insert(it.key(), it.value().toString());
        }
        p->setProcessEnvironment(env);
    }
    if (!so) p->setStandardOutputFile(QProcess::nullDevice());
    if (!se) p->setStandardErrorFile(QProcess::nullDevice());
#ifdef Q_OS_WIN
    p->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) {
        a->flags |= CREATE_NO_WINDOW;
    });
#endif

    QObject::connect(p, &QProcess::readyReadStandardOutput, this, [this, p] {
        if (auto *o = parser("stdout")) o->feed(p->readAllStandardOutput());
    });
    QObject::connect(p, &QProcess::readyReadStandardError, this, [this, p] {
        if (auto *e = parser("stderr")) e->feed(p->readAllStandardError());
    });
    QObject::connect(p, &QProcess::started, this, [this] {
        Q_EMIT processIdChanged();
        Q_EMIT started();
    });
    QObject::connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus st) {
        finishWith(p, code, st == QProcess::NormalExit ? 0 : 1);
    });
    QObject::connect(p, &QProcess::errorOccurred, this, [this, p, prog](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            qWarning().noquote() << "Afterglow: could not start" << prog;
            finishWith(p, -1, 1);
        }
    });

    if (timeoutMs > 0) {
        if (!m_timeout) {
            m_timeout = new QTimer(this);
            m_timeout->setSingleShot(true);
        }
        m_timeout->disconnect();
        QObject::connect(m_timeout, &QTimer::timeout, p, [p] { p->kill(); });
        m_timeout->start(timeoutMs);
    } else if (m_timeout) {
        m_timeout->stop();
    }

    p->start(m_stdin ? QIODevice::ReadWrite : QIODevice::ReadOnly);
}

void ProcessCore::stop()
{
    ++m_generation;
    if (m_timeout) m_timeout->stop();
    if (m_proc && m_proc->state() != QProcess::NotRunning) {
        // Its exit is still reported (unless another run starts first).
        m_proc->kill();
    }
}

void ProcessCore::finishWith(QProcess *p, int code, int status)
{
    if (p != m_proc) return;
    if (auto *o = parser("stdout")) {
        const QByteArray rest = p->readAllStandardOutput();
        if (!rest.isEmpty()) o->feed(rest);
        o->finish();
    }
    if (auto *e = parser("stderr")) {
        const QByteArray rest = p->readAllStandardError();
        if (!rest.isEmpty()) e->feed(rest);
        e->finish();
    }
    m_proc = nullptr;
    p->disconnect(this);
    p->deleteLater();
    if (m_timeout) m_timeout->stop();
    if (m_running) {
        m_running = false;
        Q_EMIT runningChanged();
    }
    Q_EMIT processIdChanged();
    Q_EMIT exited(code, status);
}

void ProcessCore::write(const QString &data)
{
    if (m_proc) m_proc->write(data.toUtf8());
}

void ProcessCore::signal(int)
{
    if (m_proc) m_proc->kill();
}

void ProcessCore::startDetached()
{
    QStringList args;
    for (const QVariant &v : m_command) args << v.toString();
    if (args.isEmpty()) return;
    QString prog = args.takeFirst();
    if (prog == QLatin1String("python3")) {
        QStringList py = pythonCommand();
        prog = py.takeFirst();
        args = py + args;
    }
    QProcess::startDetached(prog, args, m_cwd);
}

// ---- FileView

FileView::FileView(QObject *parent) : QObject(parent) {}

QObject *FileView::adapter() const { return m_adapter; }

void FileView::setAdapter(QObject *a)
{
    auto *ja = qobject_cast<JsonAdapter *>(a);
    if (ja == m_adapter) return;
    m_adapter = ja;
    if (ja) {
        ja->setParent(this);
        ja->setView(this);
    }
    Q_EMIT adapterChanged();
}

void FileView::setPath(const QString &p)
{
    QString np = p;
    if (np.startsWith(QLatin1String("file://"))) np = QUrl(np).toLocalFile();
    if (np == m_path) return;
    m_path = np;
    Q_EMIT pathChanged();
    if (m_complete) load(false);
}

void FileView::setWatchChanges(bool w)
{
    if (w == m_watch) return;
    m_watch = w;
    Q_EMIT watchChangesChanged();
    if (m_complete) rewatch();
}

void FileView::componentComplete()
{
    m_complete = true;
    // Adapter values are applied right away so the first bindings see the saved
    // settings; the signals follow on the next turn of the event loop.
    load(true);
}

void FileView::load(bool sync)
{
    Q_UNUSED(sync)
    if (m_path.isEmpty()) return;
    QFileInfo fi(m_path);
    int error = FileViewErrorNs::Success;
    if (!fi.exists()) error = FileViewErrorNs::FileNotFound;
    else if (!fi.isFile()) error = FileViewErrorNs::NotAFile;
    QByteArray bytes;
    if (!error) {
        QFile f(m_path);
        if (f.open(QIODevice::ReadOnly)) bytes = f.readAll();
        else error = FileViewErrorNs::PermissionDenied;
    }
    rewatch();
    if (error) {
        m_data.clear();
        QTimer::singleShot(0, this, [this, error] { Q_EMIT loadFailed(error); });
        return;
    }
    m_data = bytes;
    if (m_adapter) m_adapter->deserialize(bytes);
    const bool was = m_loaded;
    m_loaded = true;
    QTimer::singleShot(0, this, [this, was] {
        if (!was) Q_EMIT loadedChanged();
        Q_EMIT loaded();
    });
}

void FileView::reload() { load(false); }

void FileView::rewatch()
{
    if (!m_watch || m_path.isEmpty()) {
        if (m_watcher) { delete m_watcher; m_watcher = nullptr; }
        return;
    }
    if (!m_watcher) {
        m_watcher = new QFileSystemWatcher(this);
        auto changed = [this] {
            // A replaced file (atomic save) drops out of the watch list: add it back.
            QTimer::singleShot(50, this, [this] {
                rewatch();
                Q_EMIT fileChanged();
            });
        };
        QObject::connect(m_watcher, &QFileSystemWatcher::fileChanged, this, changed);
    }
    if (!m_watcher->files().contains(m_path) && QFileInfo::exists(m_path)) m_watcher->addPath(m_path);
}

bool FileView::writeFile(const QByteArray &bytes)
{
    if (m_path.isEmpty()) return false;
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile f(m_path);
    f.setDirectWriteFallback(true);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit()) {
        if (m_printErrors) qWarning().noquote() << "Afterglow: could not write" << m_path;
        QTimer::singleShot(0, this, [this] { Q_EMIT saveFailed(FileViewErrorNs::Unknown); });
        return false;
    }
    m_data = bytes;
    rewatch();
    QTimer::singleShot(0, this, [this] { Q_EMIT saved(); });
    return true;
}

void FileView::setText(const QString &text) { writeFile(text.toUtf8()); }
void FileView::setData(const QByteArray &data) { writeFile(data); }

void FileView::writeAdapter()
{
    if (m_adapter) writeFile(m_adapter->serialize());
}

void FileView::notifyAdapterUpdated() { Q_EMIT adapterUpdated(); }

// ---- JsonAdapter

static int firstOwnProperty(const QObject *o)
{
    // Properties declared in QML come after the C++ ones of JsonAdapter.
    return JsonAdapter::staticMetaObject.propertyCount();
    Q_UNUSED(o)
}

void JsonAdapter::componentComplete()
{
    if (m_connected) return;
    m_connected = true;
    const QMetaObject *mo = metaObject();
    const int slot = mo->indexOfSlot("propertyTouched()");
    for (int i = firstOwnProperty(this); i < mo->propertyCount(); ++i) {
        const QMetaProperty p = mo->property(i);
        if (p.hasNotifySignal()) QMetaObject::connect(this, p.notifySignalIndex(), this, slot);
    }
}

void JsonAdapter::propertyTouched()
{
    if (m_applying || !m_view) return;
    m_view->notifyAdapterUpdated();
}

static QVariant plain(const QVariant &v)
{
    if (v.metaType() == QMetaType::fromType<QJSValue>()) return v.value<QJSValue>().toVariant(QJSValue::ConvertJSObjects);
    return v;
}

QByteArray JsonAdapter::serialize() const
{
    QJsonObject obj;
    const QMetaObject *mo = metaObject();
    for (int i = firstOwnProperty(this); i < mo->propertyCount(); ++i) {
        const QMetaProperty p = mo->property(i);
        obj.insert(QString::fromLatin1(p.name()), QJsonValue::fromVariant(plain(p.read(this))));
    }
    return QJsonDocument(obj).toJson(QJsonDocument::Indented);
}

void JsonAdapter::deserialize(const QByteArray &json)
{
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (!doc.isObject()) {
        if (!json.trimmed().isEmpty())
            qWarning().noquote() << "Afterglow: bad JSON in" << (m_view ? m_view->path() : QString()) << err.errorString();
        return;
    }
    const QJsonObject obj = doc.object();
    QJSEngine *engine = qjsEngine(this);
    m_applying = true;
    const QMetaObject *mo = metaObject();
    for (int i = firstOwnProperty(this); i < mo->propertyCount(); ++i) {
        const QMetaProperty p = mo->property(i);
        const QString key = QString::fromLatin1(p.name());
        if (!obj.contains(key)) continue;
        const QVariant v = obj.value(key).toVariant();
        if (p.metaType() == QMetaType::fromType<QVariant>() || p.metaType() == QMetaType::fromType<QJSValue>()) {
            // `property var`: hand QML a real JS object or array.
            if (engine) p.write(this, QVariant::fromValue(engine->toScriptValue(v)));
            else p.write(this, v);
        } else if (p.metaType().id() == QMetaType::QString) {
            p.write(this, v.toString());
        } else {
            QVariant c = v;
            if (c.convert(p.metaType())) p.write(this, c);
        }
    }
    m_applying = false;
}
