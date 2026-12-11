#pragma once
// Quickshell.Io for Windows: Process, SplitParser, StdioCollector, FileView,
// JsonAdapter, FileViewError. Same names and behaviour the Afterglow QML uses.

#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QQmlParserStatus>
#include <QFileSystemWatcher>
#include <QTimer>
#include <QVariant>

class DataStreamParser : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual void reset() {}
    virtual void feed(const QByteArray &data) = 0;
    virtual void finish() = 0;
};

class SplitParser : public DataStreamParser {
    Q_OBJECT
    Q_PROPERTY(QString splitMarker READ splitMarker WRITE setSplitMarker NOTIFY splitMarkerChanged)
public:
    using DataStreamParser::DataStreamParser;
    QString splitMarker() const { return m_marker; }
    void setSplitMarker(const QString &m);
    void reset() override { m_buf.clear(); }
    void feed(const QByteArray &data) override;
    void finish() override;
Q_SIGNALS:
    void read(const QString &data);
    void splitMarkerChanged();
private:
    QString m_marker = QStringLiteral("\n");
    QByteArray m_buf;
};

class StdioCollector : public DataStreamParser {
    Q_OBJECT
    Q_PROPERTY(QString text READ text NOTIFY dataChanged)
    Q_PROPERTY(QByteArray data READ data NOTIFY dataChanged)
    Q_PROPERTY(bool waitForEnd READ waitForEnd WRITE setWaitForEnd NOTIFY waitForEndChanged)
public:
    using DataStreamParser::DataStreamParser;
    QString text() const { return QString::fromUtf8(m_data); }
    QByteArray data() const { return m_data; }
    bool waitForEnd() const { return m_waitForEnd; }
    void setWaitForEnd(bool w) { if (w != m_waitForEnd) { m_waitForEnd = w; Q_EMIT waitForEndChanged(); } }
    void reset() override { m_data.clear(); }
    void feed(const QByteArray &data) override;
    void finish() override;
Q_SIGNALS:
    void dataChanged();
    void streamFinished();
    void waitForEndChanged();
private:
    QByteArray m_data;
    bool m_waitForEnd = true;
};

// The C++ half of Process. Process.qml adds the `stdout` / `stderr` properties
// (their names clash with C macros on Windows, so they live in QML).
class ProcessCore : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(QVariantList command READ command WRITE setCommand NOTIFY commandChanged)
    Q_PROPERTY(bool running READ running WRITE setRunning NOTIFY runningChanged)
    Q_PROPERTY(QString workingDirectory READ workingDirectory WRITE setWorkingDirectory NOTIFY workingDirectoryChanged)
    Q_PROPERTY(QVariantMap environment READ environment WRITE setEnvironment NOTIFY environmentChanged)
    Q_PROPERTY(bool stdinEnabled READ stdinEnabled WRITE setStdinEnabled NOTIFY stdinEnabledChanged)
    Q_PROPERTY(QVariant processId READ processId NOTIFY processIdChanged)
public:
    explicit ProcessCore(QObject *parent = nullptr);
    ~ProcessCore() override;

    QVariantList command() const { return m_command; }
    void setCommand(const QVariantList &c);
    bool running() const { return m_running; }
    void setRunning(bool r);
    QString workingDirectory() const { return m_cwd; }
    void setWorkingDirectory(const QString &d) { if (d != m_cwd) { m_cwd = d; Q_EMIT workingDirectoryChanged(); } }
    QVariantMap environment() const { return m_env; }
    void setEnvironment(const QVariantMap &e) { m_env = e; Q_EMIT environmentChanged(); }
    bool stdinEnabled() const { return m_stdin; }
    void setStdinEnabled(bool s) { if (s != m_stdin) { m_stdin = s; Q_EMIT stdinEnabledChanged(); } }
    QVariant processId() const;

    Q_INVOKABLE void write(const QString &data);
    Q_INVOKABLE void signal(int sig);
    Q_INVOKABLE void startDetached();

    void classBegin() override {}
    void componentComplete() override;

    // The interpreter for "python3" commands (py launcher or python.exe).
    static QStringList pythonCommand();

Q_SIGNALS:
    void commandChanged();
    void runningChanged();
    void workingDirectoryChanged();
    void environmentChanged();
    void stdinEnabledChanged();
    void processIdChanged();
    void started();
    void exited(int exitCode, int exitStatus);

private:
    void start();
    void stop();
    void finishWith(QProcess *p, int code, int status);
    void finishBuiltin(int code, const QByteArray &out);
    DataStreamParser *parser(const char *name) const;
    bool runBuiltin(const QString &prog, const QStringList &args);

    QVariantList m_command;
    bool m_running = false;
    bool m_complete = false;
    bool m_stdin = false;
    QString m_cwd;
    QVariantMap m_env;
    QPointer<QProcess> m_proc;
    QTimer *m_timeout = nullptr;
    int m_generation = 0;
};

// FileViewError.FileNotFound and friends.
namespace FileViewErrorNs {
Q_NAMESPACE
enum FileViewError { Success = 0, Unknown = 1, FileNotFound = 2, PermissionDenied = 3, NotAFile = 4 };
Q_ENUM_NS(FileViewError)
}

class JsonAdapter;

class FileView : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(bool watchChanges READ watchChanges WRITE setWatchChanges NOTIFY watchChangesChanged)
    Q_PROPERTY(bool blockLoading MEMBER m_blockLoading NOTIFY ignoredChanged)
    Q_PROPERTY(bool blockWrites MEMBER m_blockWrites NOTIFY ignoredChanged)
    Q_PROPERTY(bool atomicWrites MEMBER m_atomicWrites NOTIFY ignoredChanged)
    Q_PROPERTY(bool printErrors MEMBER m_printErrors NOTIFY ignoredChanged)
    Q_PROPERTY(bool preload MEMBER m_preload NOTIFY ignoredChanged)
    Q_PROPERTY(bool loaded READ isLoaded NOTIFY loadedChanged)
    Q_PROPERTY(QObject *adapter READ adapter WRITE setAdapter NOTIFY adapterChanged)
    Q_CLASSINFO("DefaultProperty", "adapter")
public:
    explicit FileView(QObject *parent = nullptr);

    QString path() const { return m_path; }
    void setPath(const QString &p);
    bool watchChanges() const { return m_watch; }
    void setWatchChanges(bool w);
    bool isLoaded() const { return m_loaded; }
    QObject *adapter() const;
    void setAdapter(QObject *a);

    Q_INVOKABLE void reload();
    Q_INVOKABLE QString text() const { return QString::fromUtf8(m_data); }
    Q_INVOKABLE QByteArray data() const { return m_data; }
    Q_INVOKABLE void setText(const QString &text);
    Q_INVOKABLE void setData(const QByteArray &data);
    Q_INVOKABLE void writeAdapter();

    void classBegin() override {}
    void componentComplete() override;

    void notifyAdapterUpdated();

Q_SIGNALS:
    void pathChanged();
    void watchChangesChanged();
    void ignoredChanged();
    void loadedChanged();
    void adapterChanged();
    void loaded();
    void loadFailed(int error);
    void fileChanged();
    void adapterUpdated();
    void saved();
    void saveFailed(int error);

private:
    void load(bool sync);
    bool writeFile(const QByteArray &bytes);
    void rewatch();

    QString m_path;
    bool m_watch = false;
    bool m_blockLoading = false, m_blockWrites = false, m_atomicWrites = true, m_printErrors = true, m_preload = true;
    bool m_loaded = false;
    bool m_complete = false;
    QByteArray m_data;
    QPointer<JsonAdapter> m_adapter;
    QFileSystemWatcher *m_watcher = nullptr;
};

// Every property declared on it in QML is a key of the JSON object in the file.
class JsonAdapter : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
public:
    using QObject::QObject;
    void classBegin() override {}
    void componentComplete() override;

    QByteArray serialize() const;
    void deserialize(const QByteArray &json);
    void setView(FileView *v) { m_view = v; }

public Q_SLOTS:
    void propertyTouched();

private:
    QPointer<FileView> m_view;
    bool m_applying = false;
    bool m_connected = false;
};
