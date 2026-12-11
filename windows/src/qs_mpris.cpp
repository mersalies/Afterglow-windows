// C++/WinRT first: Qt's keyword macros are off (QT_NO_KEYWORDS) in this project.
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

#include "qs_mpris.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QtQml/qqml.h>
#include <algorithm>
#include <atomic>
#include <chrono>

using namespace winrt;
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::Media::Control;
using namespace winrt::Windows::Storage::Streams;

using Session = GlobalSystemMediaTransportControlsSession;
using SessionManager = GlobalSystemMediaTransportControlsSessionManager;

namespace {

template <class F> void onGui(F &&f)
{
    QMetaObject::invokeMethod(QCoreApplication::instance(), std::forward<F>(f), Qt::QueuedConnection);
}

qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

double secs(TimeSpan t) { return std::chrono::duration<double>(t).count(); }

// "Spotify.exe", "Chrome", "308046B0AF4A39CB" (Firefox) -> a name to show and a
// key that ends up as the MPRIS bus name, which Player.sourceKey() reads.
void identify(const QString &aumid, QString &identity, QString &key)
{
    const QString a = aumid.toLower();
    struct Known { const char *needle; const char *name; const char *key; };
    static const Known known[] = {
        {"spotify", "Spotify", "spotify"},
        {"yandex.music", "Yandex Music", "yandexmusic"},
        {"yandexmusic", "Yandex Music", "yandexmusic"},
        {"yandex", "Yandex Browser", "yandexbrowser"},
        {"msedge", "Microsoft Edge", "msedge"},
        {"chrome", "Google Chrome", "chrome"},
        {"firefox", "Firefox", "firefox"},
        {"308046b0af4a39cb", "Firefox", "firefox"},
        {"opera", "Opera", "opera"},
        {"brave", "Brave", "brave"},
        {"vivaldi", "Vivaldi", "vivaldi"},
        {"zunemusic", "Media Player", "mediaplayer"},
        {"vlc", "VLC", "vlc"},
        {"applemusic", "Apple Music", "applemusic"},
        {"itunes", "iTunes", "itunes"},
    };
    for (const Known &k : known) {
        if (a.contains(QLatin1String(k.needle))) {
            identity = QString::fromUtf8(k.name);
            key = QString::fromLatin1(k.key);
            return;
        }
    }
    QString base = aumid;
    if (base.contains('!')) base = base.section('!', -1);
    base = QFileInfo(base).fileName();
    if (base.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive)) base.chop(4);
    identity = base.isEmpty() ? QStringLiteral("Player") : base;
    key = base.toLower();
    key.remove(QRegularExpression(QStringLiteral("[^a-z0-9_]")));
    if (key.isEmpty()) key = QStringLiteral("player");
}

QString saveArt(const QByteArray &bytes)
{
    static const QString dir = QDir::tempPath() + QStringLiteral("/afterglow-media");
    QDir().mkpath(dir);
    const QString ext = bytes.startsWith("\x89PNG") ? QStringLiteral(".png") : QStringLiteral(".jpg");
    const QString name = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha1).toHex().left(20)) + ext;
    const QString path = dir + QLatin1Char('/') + name;
    if (!QFileInfo::exists(path)) {
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size()) return {};
        // Keep the folder small: the 40 newest covers.
        QFileInfoList all = QDir(dir).entryInfoList(QDir::Files, QDir::Time);
        for (int i = 40; i < all.size(); ++i) QFile::remove(all[i].absoluteFilePath());
    }
    return QStringLiteral("file:///") + path;
}

} // namespace

// ---- One media session

struct MprisPlayer::Impl : std::enable_shared_from_this<MprisPlayer::Impl> {
    Session session{nullptr};
    QString aumid;
    QPointer<MprisPlayer> owner; // GUI thread only
    event_token playbackTok{}, mediaTok{}, timelineTok{};
    std::atomic<int> mediaTicket{0};

    void subscribe()
    {
        std::weak_ptr<Impl> w = weak_from_this();
        try {
            playbackTok = session.PlaybackInfoChanged([w](auto &&, auto &&) { if (auto s = w.lock()) s->refreshPlayback(); });
            mediaTok = session.MediaPropertiesChanged([w](auto &&, auto &&) { if (auto s = w.lock()) s->refreshMedia(); });
            timelineTok = session.TimelinePropertiesChanged([w](auto &&, auto &&) { if (auto s = w.lock()) s->refreshTimeline(); });
        } catch (...) {}
    }

    void unsubscribe()
    {
        try {
            if (playbackTok) session.PlaybackInfoChanged(playbackTok);
            if (mediaTok) session.MediaPropertiesChanged(mediaTok);
            if (timelineTok) session.TimelinePropertiesChanged(timelineTok);
        } catch (...) {}
        playbackTok = mediaTok = timelineTok = {};
    }

    void refreshAll()
    {
        refreshPlayback();
        refreshTimeline();
        refreshMedia();
    }

    void refreshPlayback()
    {
        std::weak_ptr<Impl> w = weak_from_this();
        try {
            const auto info = session.GetPlaybackInfo();
            const auto c = info.Controls();
            const int status = int(info.PlaybackStatus());
            double rate = 1.0;
            if (auto r = info.PlaybackRate()) rate = r.Value();
            const bool play = c.IsPlayEnabled(), pause = c.IsPauseEnabled(), toggle = c.IsPlayPauseToggleEnabled();
            const bool next = c.IsNextEnabled(), prev = c.IsPreviousEnabled(), seek = c.IsPlaybackPositionEnabled();
            onGui([w, status, play, pause, toggle, next, prev, seek, rate] {
                if (auto s = w.lock(); s && s->owner) s->owner->applyPlayback(status, play, pause, toggle, next, prev, seek, rate);
            });
        } catch (...) {}
    }

    void refreshTimeline()
    {
        std::weak_ptr<Impl> w = weak_from_this();
        try {
            const auto tl = session.GetTimelineProperties();
            const double pos = secs(tl.Position() - tl.StartTime());
            const double len = secs(tl.EndTime() - tl.StartTime());
            qint64 at = 0;
            const DateTime upd = tl.LastUpdatedTime();
            if (upd.time_since_epoch().count() > 0)
                at = std::chrono::duration_cast<std::chrono::milliseconds>(clock::to_sys(upd).time_since_epoch()).count();
            onGui([w, pos, len, at] {
                if (auto s = w.lock(); s && s->owner) s->owner->applyTimeline(pos, len, at);
            });
        } catch (...) {}
    }

    void refreshMedia()
    {
        std::weak_ptr<Impl> w = weak_from_this();
        const int ticket = ++mediaTicket;
        try {
            session.TryGetMediaPropertiesAsync().Completed([w, ticket](auto const &op, AsyncStatus st) {
                auto s = w.lock();
                if (!s || st != AsyncStatus::Completed || ticket != s->mediaTicket) return;
                try {
                    const auto p = op.GetResults();
                    const QString title = QString::fromWCharArray(p.Title().c_str());
                    const QString artist = QString::fromWCharArray(p.Artist().c_str());
                    const QString album = QString::fromWCharArray(p.AlbumTitle().c_str());
                    const QString albumArtist = QString::fromWCharArray(p.AlbumArtist().c_str());
                    onGui([w, title, artist, album, albumArtist] {
                        if (auto x = w.lock(); x && x->owner) x->owner->applyTrack(title, artist, album, albumArtist);
                    });
                    s->loadThumbnail(p.Thumbnail(), ticket);
                } catch (...) {}
            });
        } catch (...) {}
    }

    void loadThumbnail(IRandomAccessStreamReference ref, int ticket)
    {
        std::weak_ptr<Impl> w = weak_from_this();
        auto deliver = [w, ticket](const QByteArray &bytes) {
            onGui([w, ticket, bytes] {
                auto s = w.lock();
                if (!s || !s->owner || ticket != s->mediaTicket) return;
                s->owner->applyArt(bytes.isEmpty() ? QString() : saveArt(bytes));
            });
        };
        if (!ref) { deliver({}); return; }
        try {
            ref.OpenReadAsync().Completed([deliver](auto const &op, AsyncStatus st) {
                if (st != AsyncStatus::Completed) { deliver({}); return; }
                try {
                    auto stream = op.GetResults();
                    const uint64_t size = stream.Size();
                    if (size == 0 || size > 20u * 1024 * 1024) { deliver({}); return; }
                    Buffer buf{static_cast<uint32_t>(size)};
                    stream.ReadAsync(buf, uint32_t(size), InputStreamOptions::None)
                        .Completed([deliver, stream](auto const &op2, AsyncStatus st2) {
                            if (st2 != AsyncStatus::Completed) { deliver({}); return; }
                            try {
                                const IBuffer b = op2.GetResults();
                                deliver(QByteArray(reinterpret_cast<const char *>(b.data()), int(b.Length())));
                            } catch (...) { deliver({}); }
                        });
                } catch (...) { deliver({}); }
            });
        } catch (...) { deliver({}); }
    }
};

// ---- MprisPlayer

MprisPlayer::MprisPlayer(std::shared_ptr<Impl> impl, QObject *parent) : QObject(parent), d(std::move(impl)) {}

MprisPlayer::~MprisPlayer()
{
    if (d) d->unsubscribe();
}

void MprisPlayer::applyIdentity(const QString &app)
{
    QString identity, key;
    identify(app, identity, key);
    m_app = app;
    m_identity = identity;
    m_bus = QStringLiteral("org.mpris.MediaPlayer2.") + key;
    Q_EMIT identityChanged();
}

QVariantMap MprisPlayer::metadata() const
{
    // No track ids or page URLs in Windows media sessions.
    return {
        {QStringLiteral("xesam:title"), m_title},
        {QStringLiteral("xesam:artist"), QStringList{m_artist}},
        {QStringLiteral("xesam:album"), m_album},
        {QStringLiteral("mpris:artUrl"), m_art},
        {QStringLiteral("mpris:length"), qlonglong(m_length * 1e6)},
    };
}

void MprisPlayer::applyTrack(const QString &title, const QString &artist, const QString &album, const QString &albumArtist)
{
    if (title == m_title && artist == m_artist && album == m_album && albumArtist == m_albumArtist) return;
    m_title = title;
    m_artist = artist;
    m_album = album;
    m_albumArtist = albumArtist;
    Q_EMIT trackChanged();
}

void MprisPlayer::applyArt(const QString &url)
{
    if (url == m_art) return;
    m_art = url;
    Q_EMIT artChanged();
}

void MprisPlayer::applyPlayback(int status, bool canPlay, bool canPause, bool canToggle, bool canNext, bool canPrev, bool canSeek, double rate)
{
    const bool playing = status == 4; // Playing
    if (playing != m_playing) {
        // Freeze the clock where it is now, then let it run (or not) from here.
        m_pos = position();
        m_posAt = nowMs();
    }
    const bool playChanged = playing != m_playing || status != m_status;
    m_playing = playing;
    m_status = status;
    m_rate = rate > 0 ? rate : 1.0;
    const bool ctl = canPlay != m_canPlay || canPause != m_canPause || canToggle != m_canToggle
                  || canNext != m_canNext || canPrev != m_canPrev || canSeek != m_canSeek;
    m_canPlay = canPlay; m_canPause = canPause; m_canToggle = canToggle;
    m_canNext = canNext; m_canPrev = canPrev; m_canSeek = canSeek;
    if (playChanged) { Q_EMIT playbackChanged(); Q_EMIT positionChanged(); }
    if (ctl) Q_EMIT controlsChanged();
}

void MprisPlayer::applyTimeline(double pos, double length, qint64 updatedMs)
{
    const qint64 now = nowMs();
    m_pos = std::max(0.0, pos);
    m_posAt = (updatedMs > 0 && updatedMs <= now) ? updatedMs : now;
    if (length != m_length) {
        m_length = std::max(0.0, length);
        Q_EMIT lengthChanged();
    }
    Q_EMIT positionChanged();
}

qreal MprisPlayer::position() const
{
    double p = m_pos;
    if (m_playing && m_posAt > 0) p += (nowMs() - m_posAt) / 1000.0 * m_rate;
    if (m_length > 0) p = std::min(p, m_length);
    return std::max(0.0, p);
}

void MprisPlayer::setPosition(qreal sec)
{
    sec = std::max<qreal>(0, sec);
    m_pos = sec;
    m_posAt = nowMs();
    Q_EMIT positionChanged();
    try {
        const auto tl = d->session.GetTimelineProperties();
        const auto ticks = tl.StartTime().count() + int64_t(sec * 1e7);
        d->session.TryChangePlaybackPositionAsync(ticks);
    } catch (...) {}
}

void MprisPlayer::togglePlaying()
{
    try {
        if (m_canToggle) d->session.TryTogglePlayPauseAsync();
        else if (m_playing) d->session.TryPauseAsync();
        else d->session.TryPlayAsync();
    } catch (...) {}
}
void MprisPlayer::play() { try { d->session.TryPlayAsync(); } catch (...) {} }
void MprisPlayer::pause() { try { d->session.TryPauseAsync(); } catch (...) {} }
void MprisPlayer::stop() { try { d->session.TryStopAsync(); } catch (...) {} }
void MprisPlayer::next() { try { d->session.TrySkipNextAsync(); } catch (...) {} }
void MprisPlayer::previous() { try { d->session.TrySkipPreviousAsync(); } catch (...) {} }

// ---- The list of players

QList<QObject *> MprisPlayers::values() const
{
    QList<QObject *> out;
    for (MprisPlayer *p : list) out << p;
    return out;
}

struct Mpris::Manager {
    SessionManager mgr{nullptr};
    event_token sessionsTok{};
    QPointer<Mpris> owner;
    QPointer<MprisPlayers> players;
    std::atomic<bool> alive{true};

    void sync()
    {
        if (!alive || !mgr) return;
        std::vector<Session> sessions;
        try {
            for (const auto &s : mgr.GetSessions()) sessions.push_back(s);
        } catch (...) { return; }
        QPointer<MprisPlayers> ps = players;
        onGui([ps, sessions] {
            if (!ps) return;
            QList<MprisPlayer *> keep;
            bool changed = false;
            for (const Session &s : sessions) {
                MprisPlayer *found = nullptr;
                for (MprisPlayer *p : ps->list) {
                    if (p->impl()->session == s) { found = p; break; }
                }
                if (!found) {
                    auto impl = std::make_shared<MprisPlayer::Impl>();
                    impl->session = s;
                    try { impl->aumid = QString::fromWCharArray(s.SourceAppUserModelId().c_str()); } catch (...) {}
                    found = new MprisPlayer(impl, ps);
                    QQmlEngine::setObjectOwnership(found, QQmlEngine::CppOwnership);
                    impl->owner = found;
                    found->applyIdentity(impl->aumid);
                    impl->subscribe();
                    impl->refreshAll();
                    changed = true;
                }
                keep << found;
            }
            for (MprisPlayer *p : ps->list) {
                if (!keep.contains(p)) {
                    p->impl()->unsubscribe();
                    p->deleteLater();
                    changed = true;
                }
            }
            if (changed || keep != ps->list) {
                ps->list = keep;
                ps->changed();
            }
        });
    }
};

Mpris::Mpris(QObject *parent) : QObject(parent), m_players(new MprisPlayers(this)), m(std::make_unique<Manager>())
{
    m->owner = this;
    m->players = m_players;
    Manager *raw = m.get();
    try {
        SessionManager::RequestAsync().Completed([raw](auto const &op, AsyncStatus st) {
            if (st != AsyncStatus::Completed || !raw->alive) {
                if (st != AsyncStatus::Completed) qWarning("Afterglow: Windows media sessions are not available");
                return;
            }
            try {
                raw->mgr = op.GetResults();
                raw->sessionsTok = raw->mgr.SessionsChanged([raw](auto &&, auto &&) { raw->sync(); });
                raw->sync();
            } catch (...) {}
        });
    } catch (...) {
        qWarning("Afterglow: Windows media sessions are not available");
    }
}

Mpris::~Mpris()
{
    m->alive = false;
    try {
        if (m->mgr && m->sessionsTok) m->mgr.SessionsChanged(m->sessionsTok);
    } catch (...) {}
    for (MprisPlayer *p : m_players->list) p->impl()->unsubscribe();
}

void registerMprisTypes()
{
    const char *uri = "Quickshell.Services.Mpris";
    qmlRegisterSingletonInstance(uri, 1, 0, "Mpris", new Mpris());
    qmlRegisterUncreatableType<MprisPlayer>(uri, 1, 0, "MprisPlayer", QStringLiteral("players come from Mpris.players"));
}
