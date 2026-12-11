#include "qs_core.h"
#include "qs_io.h"
#include "win_effects.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QImage>
#include <QJSValue>
#include <QPointer>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QThreadPool>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>

// ---- Quickshell

QuickshellGlobal::QuickshellGlobal(const QString &shellDir, QObject *parent)
    : QObject(parent), m_shellDir(shellDir)
{
    QObject::connect(qGuiApp, &QGuiApplication::screenAdded, this, &QuickshellGlobal::screensChanged);
    QObject::connect(qGuiApp, &QGuiApplication::screenRemoved, this, &QuickshellGlobal::screensChanged);
    QObject::connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, &QuickshellGlobal::clipboardTextChanged);
    auto *poll = new QTimer(this);
    poll->setInterval(1500);
    QObject::connect(poll, &QTimer::timeout, this, [this] {
        const bool fs = WinEffects::fullscreenAppRunning();
        if (fs != m_fullscreen) { m_fullscreen = fs; Q_EMIT fullscreenAppChanged(); }
    });
    poll->start();
}

QVariantList QuickshellGlobal::screens() const
{
    QVariantList out;
    for (QScreen *s : QGuiApplication::screens()) out << QVariant::fromValue<QObject *>(s);
    return out;
}

QString QuickshellGlobal::clipboardText() const { return QGuiApplication::clipboard()->text(); }
void QuickshellGlobal::setClipboardText(const QString &t) { QGuiApplication::clipboard()->setText(t); }
void QuickshellGlobal::customFrame(QObject *window) const { WinEffects::useCustomFrame(qobject_cast<QWindow *>(window)); }

QString QuickshellGlobal::env(const QString &name) const { return qEnvironmentVariable(name.toUtf8().constData()); }

// ---- ShellScope

QQmlListProperty<QObject> ShellScope::data()
{
    return QQmlListProperty<QObject>(this, nullptr, &ShellScope::append, &ShellScope::count, &ShellScope::at, &ShellScope::clear);
}

void ShellScope::append(QQmlListProperty<QObject> *l, QObject *o)
{
    auto *self = static_cast<ShellScope *>(l->object);
    if (!o) return;
    // Windows (and other objects) stay alive with the scope.
    if (!o->parent()) o->setParent(self);
    self->m_data.append(o);
}
qsizetype ShellScope::count(QQmlListProperty<QObject> *l) { return static_cast<ShellScope *>(l->object)->m_data.size(); }
QObject *ShellScope::at(QQmlListProperty<QObject> *l, qsizetype i) { return static_cast<ShellScope *>(l->object)->m_data.value(i); }
void ShellScope::clear(QQmlListProperty<QObject> *l) { static_cast<ShellScope *>(l->object)->m_data.clear(); }

// ---- Variants

Variants::~Variants()
{
    for (auto &it : m_items)
        if (it.second) delete it.second;
}

void Variants::setModel(const QVariant &m)
{
    m_model = m;
    Q_EMIT modelChanged();
    if (m_complete) rebuild();
}

void Variants::setDelegate(QQmlComponent *d)
{
    if (d == m_delegate) return;
    m_delegate = d;
    Q_EMIT delegateChanged();
    if (m_complete) rebuild();
}

QList<QObject *> Variants::instances() const
{
    QList<QObject *> out;
    for (const auto &it : m_items)
        if (it.second) out << it.second;
    return out;
}

void Variants::componentComplete()
{
    m_complete = true;
    rebuild();
}

static QVariantList toList(const QVariant &v)
{
    QVariant x = v;
    if (x.metaType() == QMetaType::fromType<QJSValue>()) x = x.value<QJSValue>().toVariant();
    if (x.canConvert<QVariantList>()) return x.toList();
    return {};
}

void Variants::rebuild()
{
    if (!m_delegate) return;
    const QVariantList want = toList(m_model);
    QList<QPair<QVariant, QPointer<QObject>>> next;
    auto old = m_items;
    for (const QVariant &v : want) {
        QPointer<QObject> obj;
        for (int i = 0; i < old.size(); ++i) {
            if (old[i].first == v && old[i].second) {
                obj = old[i].second;
                old.removeAt(i);
                break;
            }
        }
        if (!obj) {
            QQmlContext *ctx = m_delegate->creationContext() ? m_delegate->creationContext() : qmlContext(this);
            QObject *o = m_delegate->createWithInitialProperties({{QStringLiteral("modelData"), v}}, ctx);
            if (!o) {
                qWarning().noquote() << "Afterglow: Variants delegate failed:" << m_delegate->errorString();
                continue;
            }
            o->setParent(this);
            QQmlEngine::setObjectOwnership(o, QQmlEngine::CppOwnership);
            obj = o;
        }
        next.append({v, obj});
    }
    for (auto &it : old)
        if (it.second) it.second->deleteLater();
    m_items = next;
    Q_EMIT instancesChanged();
}

// ---- ColorQuantizer

void ColorQuantizer::setSource(const QVariant &s)
{
    if (s == m_source) return;
    m_source = s;
    Q_EMIT sourceChanged();
    run();
}
void ColorQuantizer::setDepth(int d)
{
    if (d == m_depth) return;
    m_depth = d;
    Q_EMIT depthChanged();
    run();
}
void ColorQuantizer::setRescaleSize(qreal r)
{
    if (r == m_rescale) return;
    m_rescale = r;
    Q_EMIT rescaleSizeChanged();
    run();
}

struct Px { int r, g, b; };

static void medianCut(std::vector<Px> &px, size_t from, size_t to, int depth, QVariantList &out)
{
    if (from >= to) return;
    if (depth <= 0) {
        long long r = 0, g = 0, b = 0;
        for (size_t i = from; i < to; ++i) { r += px[i].r; g += px[i].g; b += px[i].b; }
        const long long n = static_cast<long long>(to - from);
        out << QVariant::fromValue(QColor(int(r / n), int(g / n), int(b / n)));
        return;
    }
    int minR = 255, minG = 255, minB = 255, maxR = 0, maxG = 0, maxB = 0;
    for (size_t i = from; i < to; ++i) {
        minR = std::min(minR, px[i].r); maxR = std::max(maxR, px[i].r);
        minG = std::min(minG, px[i].g); maxG = std::max(maxG, px[i].g);
        minB = std::min(minB, px[i].b); maxB = std::max(maxB, px[i].b);
    }
    const int rr = maxR - minR, gr = maxG - minG, br = maxB - minB;
    auto begin = px.begin() + from, end = px.begin() + to;
    if (rr >= gr && rr >= br) std::sort(begin, end, [](const Px &a, const Px &b) { return a.r < b.r; });
    else if (gr >= br) std::sort(begin, end, [](const Px &a, const Px &b) { return a.g < b.g; });
    else std::sort(begin, end, [](const Px &a, const Px &b) { return a.b < b.b; });
    const size_t mid = from + (to - from) / 2;
    medianCut(px, from, mid, depth - 1, out);
    medianCut(px, mid, to, depth - 1, out);
}

void ColorQuantizer::run()
{
    const int ticket = ++m_ticket;
    QString path;
    QUrl url = m_source.metaType() == QMetaType::fromType<QUrl>() ? m_source.toUrl() : QUrl(m_source.toString());
    if (url.isLocalFile()) path = url.toLocalFile();
    else if (url.scheme() == QLatin1String("qrc")) path = QLatin1Char(':') + url.path();
    else if (url.scheme().isEmpty() || url.scheme().size() == 1) path = m_source.toString(); // C:/...
    if (path.isEmpty()) {
        if (!m_colors.isEmpty()) { m_colors.clear(); Q_EMIT colorsChanged(); }
        return;
    }
    const int depth = std::clamp(m_depth, 0, 8);
    const int size = m_rescale > 0 ? int(m_rescale) : 0;
    QPointer<ColorQuantizer> self(this);
    (void)QtConcurrent::run([self, ticket, path, depth, size] {
        QImage img(path);
        QVariantList cols;
        if (!img.isNull()) {
            if (size > 0 && (img.width() > size || img.height() > size))
                img = img.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            img = img.convertToFormat(QImage::Format_ARGB32);
            std::vector<Px> px;
            px.reserve(size_t(img.width()) * img.height());
            for (int y = 0; y < img.height(); ++y) {
                const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
                for (int x = 0; x < img.width(); ++x)
                    if (qAlpha(line[x]) > 128) px.push_back({qRed(line[x]), qGreen(line[x]), qBlue(line[x])});
            }
            if (!px.empty()) medianCut(px, 0, px.size(), depth, cols);
        }
        QMetaObject::invokeMethod(qApp, [self, ticket, cols] {
            if (!self || ticket != self->m_ticket) return;
            self->m_colors = cols;
            Q_EMIT self->colorsChanged();
        }, Qt::QueuedConnection);
    });
}

// ---- IpcHandler

static QList<IpcHandler *> &ipcHandlers()
{
    static QList<IpcHandler *> list;
    return list;
}

IpcHandler::IpcHandler(QObject *parent) : QObject(parent) { ipcHandlers().append(this); }
IpcHandler::~IpcHandler() { ipcHandlers().removeAll(this); }

bool IpcHandler::call(const QString &target, const QString &fn, QString *error)
{
    for (IpcHandler *h : ipcHandlers()) {
        if (h->m_target != target || !h->m_enabled) continue;
        const QByteArray name = fn.toUtf8();
        if (QMetaObject::invokeMethod(h, name.constData())) return true;
        if (error) *error = QStringLiteral("no function %1 on %2").arg(fn, target);
        return false;
    }
    if (error) *error = QStringLiteral("no target %1").arg(target);
    return false;
}

// ---- Quickshell.Wayland stand-ins

BackgroundEffectAttached::BackgroundEffectAttached(QObject *parent) : QObject(parent) {}

void BackgroundEffectAttached::setBlurRegion(QObject *r)
{
    if (r == m_region) return;
    m_region = r;
    Q_EMIT blurRegionChanged();
    apply();
}

void BackgroundEffectAttached::apply()
{
    auto *win = qobject_cast<QWindow *>(parent());
    if (!win) return;
    const bool on = m_region != nullptr;
    // The native window may not exist yet: apply once it is shown, and again later
    // (Windows forgets some of it when a window is re-created).
    QPointer<QWindow> w(win);
    auto set = [w, on] { if (w) WinEffects::setBlurBehind(w, on); };
    if (win->handle()) set();
    QObject::connect(win, &QWindow::visibleChanged, this, [set](bool v) { if (v) set(); });
}

void WlrLayershellAttached::setLayer(int l)
{
    if (l == m_layer) return;
    m_layer = l;
    Q_EMIT changed();
}

// ---- Registration

void registerMprisTypes();

void registerQuickshellTypes(const QString &shellDir)
{
    const char *qs = "Quickshell";
    qmlRegisterSingletonInstance(qs, 1, 0, "Quickshell", new QuickshellGlobal(shellDir));
    qmlRegisterType<ShellScope>(qs, 1, 0, "Singleton");
    qmlRegisterType<ShellScope>(qs, 1, 0, "ShellRoot");
    qmlRegisterType<ShellScope>(qs, 1, 0, "Scope");
    qmlRegisterType<Variants>(qs, 1, 0, "Variants");
    qmlRegisterType<Region>(qs, 1, 0, "Region");
    qmlRegisterType<ColorQuantizer>(qs, 1, 0, "ColorQuantizer");
    qmlRegisterUncreatableMetaObject(ExclusionModeNs::staticMetaObject, qs, 1, 0, "ExclusionMode", QStringLiteral("enum"));
    qmlRegisterUncreatableType<QScreen>(qs, 1, 0, "ShellScreen", QStringLiteral("screens come from Quickshell.screens"));
    qmlRegisterType(QUrl(QStringLiteral("qrc:/shim/FloatingWindow.qml")), qs, 1, 0, "FloatingWindow");
    qmlRegisterType(QUrl(QStringLiteral("qrc:/shim/PanelWindow.qml")), qs, 1, 0, "PanelWindow");
    qmlRegisterType(QUrl(QStringLiteral("qrc:/shim/PanelAnchors.qml")), qs, 1, 0, "PanelAnchors");

    const char *io = "Quickshell.Io";
    qmlRegisterType<ProcessCore>(io, 1, 0, "ProcessCore");
    qmlRegisterType(QUrl(QStringLiteral("qrc:/shim/Process.qml")), io, 1, 0, "Process");
    qmlRegisterUncreatableType<DataStreamParser>(io, 1, 0, "DataStreamParser", QStringLiteral("abstract"));
    qmlRegisterType<SplitParser>(io, 1, 0, "SplitParser");
    qmlRegisterType<StdioCollector>(io, 1, 0, "StdioCollector");
    qmlRegisterType<FileView>(io, 1, 0, "FileView");
    qmlRegisterType<JsonAdapter>(io, 1, 0, "JsonAdapter");
    qmlRegisterType<IpcHandler>(io, 1, 0, "IpcHandler");
    qmlRegisterUncreatableMetaObject(FileViewErrorNs::staticMetaObject, io, 1, 0, "FileViewError", QStringLiteral("enum"));

    qmlRegisterType(QUrl(QStringLiteral("qrc:/shim/ClippingRectangle.qml")), "Quickshell.Widgets", 1, 0, "ClippingRectangle");

    const char *wl = "Quickshell.Wayland";
    qmlRegisterUncreatableType<BackgroundEffect>(wl, 1, 0, "BackgroundEffect", QStringLiteral("attached"));
    qmlRegisterUncreatableType<WlrLayershell>(wl, 1, 0, "WlrLayershell", QStringLiteral("attached"));
    qmlRegisterUncreatableMetaObject(WlrLayerNs::staticMetaObject, wl, 1, 0, "WlrLayer", QStringLiteral("enum"));
    qmlRegisterUncreatableMetaObject(WlrKeyboardFocusNs::staticMetaObject, wl, 1, 0, "WlrKeyboardFocus", QStringLiteral("enum"));

    const char *hy = "Quickshell.Hyprland";
    qmlRegisterSingletonInstance(hy, 1, 0, "Hyprland", new HyprlandGlobal());
    qmlRegisterUncreatableType<HyprlandToplevel>(hy, 1, 0, "HyprlandToplevel", QStringLiteral("Hyprland only"));

    registerMprisTypes();
}
