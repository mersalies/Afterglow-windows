#pragma once
// Quickshell.Services.Mpris on Windows, backed by the system media sessions
// (GlobalSystemMediaTransportControls): Spotify, browsers, Yandex Music, any
// app that shows up in the Windows media flyout.

#include <QDateTime>
#include <QObject>
#include <QVariantMap>
#include <memory>

class MprisPlayer : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString identity READ identity NOTIFY identityChanged)
    Q_PROPERTY(QString dbusName READ dbusName NOTIFY identityChanged)
    Q_PROPERTY(QString desktopEntry READ desktopEntry NOTIFY identityChanged)
    Q_PROPERTY(QString uniqueId READ dbusName NOTIFY identityChanged)
    Q_PROPERTY(bool isPlaying READ isPlaying WRITE setPlaying NOTIFY playbackChanged)
    Q_PROPERTY(int playbackState READ playbackState NOTIFY playbackChanged)
    Q_PROPERTY(QString trackTitle READ trackTitle NOTIFY trackChanged)
    Q_PROPERTY(QString trackArtist READ trackArtist NOTIFY trackChanged)
    Q_PROPERTY(QString trackAlbum READ trackAlbum NOTIFY trackChanged)
    Q_PROPERTY(QString trackAlbumArtist READ trackAlbumArtist NOTIFY trackChanged)
    Q_PROPERTY(QString trackArtUrl READ trackArtUrl NOTIFY artChanged)
    Q_PROPERTY(QVariantMap metadata READ metadata NOTIFY trackChanged)
    Q_PROPERTY(qreal length READ length NOTIFY lengthChanged)
    Q_PROPERTY(bool lengthSupported READ lengthSupported NOTIFY lengthChanged)
    Q_PROPERTY(qreal position READ position WRITE setPosition NOTIFY positionChanged)
    Q_PROPERTY(bool positionSupported READ canSeek NOTIFY controlsChanged)
    Q_PROPERTY(bool canSeek READ canSeek NOTIFY controlsChanged)
    Q_PROPERTY(bool canTogglePlaying READ canTogglePlaying NOTIFY controlsChanged)
    Q_PROPERTY(bool canPlay READ canPlay NOTIFY controlsChanged)
    Q_PROPERTY(bool canPause READ canPause NOTIFY controlsChanged)
    Q_PROPERTY(bool canGoNext READ canGoNext NOTIFY controlsChanged)
    Q_PROPERTY(bool canGoPrevious READ canGoPrevious NOTIFY controlsChanged)
    Q_PROPERTY(bool canControl READ canControl CONSTANT)
    Q_PROPERTY(bool canRaise READ no CONSTANT)
    Q_PROPERTY(bool canQuit READ no CONSTANT)
    Q_PROPERTY(bool volumeSupported READ no CONSTANT)
    Q_PROPERTY(qreal volume READ volume WRITE setVolume NOTIFY volumeChanged)
public:
    struct Impl;
    explicit MprisPlayer(std::shared_ptr<Impl> impl, QObject *parent = nullptr);
    ~MprisPlayer() override;

    QString identity() const { return m_identity; }
    QString dbusName() const { return m_bus; }
    QString desktopEntry() const { return m_app; }
    bool isPlaying() const { return m_playing; }
    void setPlaying(bool p) { if (p) play(); else pause(); }
    int playbackState() const { return m_playing ? 1 : (m_status == 3 ? 2 : 0); }
    QString trackTitle() const { return m_title; }
    QString trackArtist() const { return m_artist; }
    QString trackAlbum() const { return m_album; }
    QString trackAlbumArtist() const { return m_albumArtist; }
    QString trackArtUrl() const { return m_art; }
    QVariantMap metadata() const;
    qreal length() const { return m_length; }
    bool lengthSupported() const { return m_length > 0; }
    qreal position() const;
    void setPosition(qreal sec);
    bool canSeek() const { return m_canSeek; }
    bool canTogglePlaying() const { return m_canToggle || m_canPlay || m_canPause; }
    bool canPlay() const { return m_canPlay; }
    bool canPause() const { return m_canPause; }
    bool canGoNext() const { return m_canNext; }
    bool canGoPrevious() const { return m_canPrev; }
    bool canControl() const { return true; }
    bool no() const { return false; }
    qreal volume() const { return 1.0; }
    void setVolume(qreal) {}

    Q_INVOKABLE void togglePlaying();
    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void next();
    Q_INVOKABLE void previous();
    Q_INVOKABLE void raise() {}
    Q_INVOKABLE void quit() {}

    // Called on the GUI thread with fresh data from the session.
    void applyIdentity(const QString &app);
    void applyTrack(const QString &title, const QString &artist, const QString &album, const QString &albumArtist);
    void applyArt(const QString &url);
    void applyPlayback(int status, bool canPlay, bool canPause, bool canToggle, bool canNext, bool canPrev, bool canSeek, double rate);
    void applyTimeline(double pos, double length, qint64 updatedMs);

    std::shared_ptr<Impl> impl() const { return d; }

Q_SIGNALS:
    void identityChanged();
    void playbackChanged();
    void trackChanged();
    void artChanged();
    void lengthChanged();
    void positionChanged();
    void controlsChanged();
    void volumeChanged();

private:
    std::shared_ptr<Impl> d;
    QString m_identity, m_bus, m_app;
    QString m_title, m_artist, m_album, m_albumArtist, m_art;
    bool m_playing = false;
    int m_status = 0;
    bool m_canPlay = false, m_canPause = false, m_canToggle = false, m_canNext = false, m_canPrev = false, m_canSeek = false;
    double m_rate = 1.0;
    double m_pos = 0, m_length = 0;
    qint64 m_posAt = 0; // ms since epoch when m_pos was true
};

class MprisPlayers : public QObject {
    Q_OBJECT
    Q_PROPERTY(QList<QObject *> values READ values NOTIFY valuesChanged)
public:
    using QObject::QObject;
    QList<QObject *> values() const;
    QList<MprisPlayer *> list;
    void changed() { Q_EMIT valuesChanged(); }
Q_SIGNALS:
    void valuesChanged();
};

class Mpris : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *players READ players CONSTANT)
public:
    explicit Mpris(QObject *parent = nullptr);
    ~Mpris() override;
    QObject *players() const { return m_players; }

    struct Manager;
private:
    MprisPlayers *m_players;
    std::unique_ptr<Manager> m;
};
