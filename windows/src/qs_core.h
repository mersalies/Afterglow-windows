#pragma once
// The parts of Quickshell (core, Widgets helpers, Wayland and Hyprland stubs)
// that Afterglow's QML uses, implemented on plain Qt for Windows.

#include <QColor>
#include <QObject>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlListProperty>
#include <QQmlParserStatus>
#include <QQuickItem>
#include <QScreen>
#include <QUrl>
#include <QVariant>
#include <QtQml/qqml.h>

// ---- Quickshell (singleton)

class QuickshellGlobal : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString shellDir READ shellDir CONSTANT)
    Q_PROPERTY(QString shellRoot READ shellDir CONSTANT)
    Q_PROPERTY(QVariantList screens READ screens NOTIFY screensChanged)
    Q_PROPERTY(QString clipboardText READ clipboardText WRITE setClipboardText NOTIFY clipboardTextChanged)
    Q_PROPERTY(bool watchFiles READ watchFiles WRITE setWatchFiles NOTIFY watchFilesChanged)
    // Windows only (not in Quickshell): a full-screen app (game, video, slides) is in front.
    Q_PROPERTY(bool fullscreenApp READ fullscreenApp NOTIFY fullscreenAppChanged)
public:
    explicit QuickshellGlobal(const QString &shellDir, QObject *parent = nullptr);

    QString shellDir() const { return m_shellDir; }
    QVariantList screens() const;
    QString clipboardText() const;
    void setClipboardText(const QString &t);
    bool watchFiles() const { return false; }
    void setWatchFiles(bool) {}
    bool fullscreenApp() const { return m_fullscreen; }

    Q_INVOKABLE QString env(const QString &name) const;
    Q_INVOKABLE QString shellPath(const QString &rel) const { return m_shellDir + QLatin1Char('/') + rel; }
    Q_INVOKABLE void reload(bool) {}
    Q_INVOKABLE void inhibitReloadPopup() {}
    // Windows only: no system title bar on this window (see WinEffects::useCustomFrame).
    Q_INVOKABLE void customFrame(QObject *window) const;

Q_SIGNALS:
    void screensChanged();
    void clipboardTextChanged();
    void watchFilesChanged();
    void fullscreenAppChanged();

private:
    QString m_shellDir;
    bool m_fullscreen = false;
};

// ---- Singleton / ShellRoot / Scope: plain holders of child objects.

class ShellScope : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQmlListProperty<QObject> data READ data)
    Q_CLASSINFO("DefaultProperty", "data")
public:
    using QObject::QObject;
    QQmlListProperty<QObject> data();
private:
    static void append(QQmlListProperty<QObject> *l, QObject *o);
    static qsizetype count(QQmlListProperty<QObject> *l);
    static QObject *at(QQmlListProperty<QObject> *l, qsizetype i);
    static void clear(QQmlListProperty<QObject> *l);
    QList<QObject *> m_data;
};

// ---- Variants: one delegate instance per model entry, as `modelData`.

class Variants : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(QVariant model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(QQmlComponent *delegate READ delegate WRITE setDelegate NOTIFY delegateChanged)
    Q_PROPERTY(QList<QObject *> instances READ instances NOTIFY instancesChanged)
    Q_CLASSINFO("DefaultProperty", "delegate")
public:
    using QObject::QObject;
    ~Variants() override;
    QVariant model() const { return m_model; }
    void setModel(const QVariant &m);
    QQmlComponent *delegate() const { return m_delegate; }
    void setDelegate(QQmlComponent *d);
    QList<QObject *> instances() const;

    void classBegin() override {}
    void componentComplete() override;

Q_SIGNALS:
    void modelChanged();
    void delegateChanged();
    void instancesChanged();

private:
    void rebuild();
    QVariant m_model;
    QPointer<QQmlComponent> m_delegate;
    QList<QPair<QVariant, QPointer<QObject>>> m_items;
    bool m_complete = false;
};

// ---- Region (blur and input masks; recorded, used by BackgroundEffect)

class Region : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuickItem *item READ item WRITE setItem NOTIFY changed)
    Q_PROPERTY(qreal x MEMBER m_x NOTIFY changed)
    Q_PROPERTY(qreal y MEMBER m_y NOTIFY changed)
    Q_PROPERTY(qreal width MEMBER m_w NOTIFY changed)
    Q_PROPERTY(qreal height MEMBER m_h NOTIFY changed)
    Q_PROPERTY(int radius MEMBER m_radius NOTIFY changed)
    Q_PROPERTY(int shape MEMBER m_shape NOTIFY changed)
    Q_PROPERTY(int intersection MEMBER m_intersection NOTIFY changed)
public:
    using QObject::QObject;
    QQuickItem *item() const { return m_item; }
    void setItem(QQuickItem *i) { m_item = i; Q_EMIT changed(); }
Q_SIGNALS:
    void changed();
private:
    QPointer<QQuickItem> m_item;
    qreal m_x = 0, m_y = 0, m_w = 0, m_h = 0;
    int m_radius = 0, m_shape = 0, m_intersection = 0;
};

namespace ExclusionModeNs {
Q_NAMESPACE
enum Enum { Normal = 0, Ignore = 1, Auto = 2 };
Q_ENUM_NS(Enum)
}

// ---- ColorQuantizer: median cut over a downscaled cover.

class ColorQuantizer : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariant source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(int depth READ depth WRITE setDepth NOTIFY depthChanged)
    Q_PROPERTY(qreal rescaleSize READ rescaleSize WRITE setRescaleSize NOTIFY rescaleSizeChanged)
    Q_PROPERTY(QVariantList colors READ colors NOTIFY colorsChanged)
public:
    using QObject::QObject;
    QVariant source() const { return m_source; }
    void setSource(const QVariant &s);
    int depth() const { return m_depth; }
    void setDepth(int d);
    qreal rescaleSize() const { return m_rescale; }
    void setRescaleSize(qreal r);
    QVariantList colors() const { return m_colors; }
Q_SIGNALS:
    void sourceChanged();
    void depthChanged();
    void rescaleSizeChanged();
    void colorsChanged();
private:
    void run();
    QVariant m_source;
    int m_depth = 0;
    qreal m_rescale = 0;
    QVariantList m_colors;
    int m_ticket = 0;
};

// ---- IpcHandler: `afterglow <fn>` from a terminal or a shortcut.

class IpcHandler : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString target READ target WRITE setTarget NOTIFY targetChanged)
    Q_PROPERTY(bool enabled MEMBER m_enabled NOTIFY enabledChanged)
public:
    explicit IpcHandler(QObject *parent = nullptr);
    ~IpcHandler() override;
    QString target() const { return m_target; }
    void setTarget(const QString &t) { m_target = t; Q_EMIT targetChanged(); }

    // Calls `fn` on the handler for `target`; false when there is none.
    static bool call(const QString &target, const QString &fn, QString *error);
Q_SIGNALS:
    void targetChanged();
    void enabledChanged();
private:
    QString m_target;
    bool m_enabled = true;
};

// ---- Quickshell.Wayland stand-ins

class BackgroundEffectAttached : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *blurRegion READ blurRegion WRITE setBlurRegion NOTIFY blurRegionChanged)
public:
    explicit BackgroundEffectAttached(QObject *parent);
    QObject *blurRegion() const { return m_region; }
    void setBlurRegion(QObject *r);
Q_SIGNALS:
    void blurRegionChanged();
private:
    void apply();
    QPointer<QObject> m_region;
};

class BackgroundEffect : public QObject {
    Q_OBJECT
    QML_ATTACHED(BackgroundEffectAttached)
public:
    using QObject::QObject;
    static BackgroundEffectAttached *qmlAttachedProperties(QObject *o) { return new BackgroundEffectAttached(o); }
};

namespace WlrLayerNs {
Q_NAMESPACE
enum Enum { Background = 0, Bottom = 1, Top = 2, Overlay = 3 };
Q_ENUM_NS(Enum)
}
namespace WlrKeyboardFocusNs {
Q_NAMESPACE
enum Enum { None = 0, Exclusive = 1, OnDemand = 2 };
Q_ENUM_NS(Enum)
}

class WlrLayershellAttached : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString namespace READ layerNamespace WRITE setLayerNamespace NOTIFY changed)
    Q_PROPERTY(int layer READ layer WRITE setLayer NOTIFY changed)
    Q_PROPERTY(int keyboardFocus MEMBER m_focus NOTIFY changed)
public:
    explicit WlrLayershellAttached(QObject *parent) : QObject(parent) {}
    QString layerNamespace() const { return m_ns; }
    void setLayerNamespace(const QString &n) { m_ns = n; Q_EMIT changed(); }
    int layer() const { return m_layer; }
    void setLayer(int l);
Q_SIGNALS:
    void changed();
private:
    QString m_ns;
    int m_layer = WlrLayerNs::Top;
    int m_focus = 0;
};

class WlrLayershell : public QObject {
    Q_OBJECT
    QML_ATTACHED(WlrLayershellAttached)
public:
    using QObject::QObject;
    static WlrLayershellAttached *qmlAttachedProperties(QObject *o) { return new WlrLayershellAttached(o); }
};

// ---- Quickshell.Hyprland stand-ins (never active on Windows)

class ObjectValues : public QObject {
    Q_OBJECT
    Q_PROPERTY(QList<QObject *> values READ values NOTIFY valuesChanged)
public:
    using QObject::QObject;
    QList<QObject *> values() const { return m_values; }
    void setValues(const QList<QObject *> &v) { m_values = v; Q_EMIT valuesChanged(); }
Q_SIGNALS:
    void valuesChanged();
private:
    QList<QObject *> m_values;
};

class HyprlandToplevel : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *workspace READ none CONSTANT)
    Q_PROPERTY(QObject *monitor READ none CONSTANT)
    Q_PROPERTY(QObject *wayland READ none CONSTANT)
    Q_PROPERTY(QVariantMap lastIpcObject READ ipc CONSTANT)
public:
    using QObject::QObject;
    QObject *none() const { return nullptr; }
    QVariantMap ipc() const { return {}; }
};

class HyprlandGlobal : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *toplevels READ toplevels CONSTANT)
    Q_PROPERTY(QObject *workspaces READ toplevels CONSTANT)
    Q_PROPERTY(QObject *monitors READ toplevels CONSTANT)
public:
    explicit HyprlandGlobal(QObject *parent = nullptr) : QObject(parent), m_empty(new ObjectValues(this)) {}
    QObject *toplevels() const { return m_empty; }
    Q_INVOKABLE void refreshWorkspaces() {}
    Q_INVOKABLE void refreshMonitors() {}
    Q_INVOKABLE void refreshToplevels() {}
    Q_INVOKABLE void dispatch(const QString &) {}
private:
    ObjectValues *m_empty;
};

// Registers every Quickshell module type. `shellDir` is the folder of shell.qml.
void registerQuickshellTypes(const QString &shellDir);
