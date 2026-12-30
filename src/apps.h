#pragma once

#include <QDBusConnection>
#include <QJsonArray>
#include <QObject>
#include <QPoint>
#include <QString>
#include <QStringList>
#include <QThread>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>

// Knows which app is in front, which windows are open and where the pointer is, on KDE and GNOME.
// Neither tells normal apps, so a small script inside KWin or our GNOME extension calls us over
// D-Bus. All functions can be called from any thread, but the answers arrive on our own.
class Apps : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "com.aava9.Kvikk")

public:
    // The class of the app in front changed. Called on our own thread, like found.
    using InFront = std::function<void(const QString &app)>;
    // We heard from the desktop for the first time.
    using Found = std::function<void()>;

    Apps(InFront inFront, Found found);
    ~Apps() override;

    static bool onKde();
    static bool onGnome();

    bool known() const { return m_known; }
    QJsonArray windows();
    std::optional<QPoint> pointer();
    // Brings our own window to the front. Apps can't always do that themselves.
    void focus();
    // The desktop's own hotkeys, in the form Hyprland lists them.
    static QJsonArray binds();
    static QJsonObject bindFromQt(int keys, const QString &description);
    static QJsonArray bindsFromGsettings(const QString &list);
    // Turns on the GNOME extension. It's only found after logging in again if it was just
    // installed.
    static void turnOnExtension();

public slots:
    Q_SCRIPTABLE void Front(const QString &app);
    Q_SCRIPTABLE void Windows(const QString &json);
    Q_SCRIPTABLE void Pointer(int x, int y, int width, int height);

private:
    void start();
    void send(const QString &what);
    bool ask(const QString &what);
    void runInKWin(const QString &what);

    InFront m_inFront;
    Found m_found;
    QDBusConnection m_bus;
    QString m_scripts;
    QThread m_thread;
    std::atomic<bool> m_known{false};

    std::mutex m_asking; // one question at a time
    std::mutex m_mutex;  // for the next three
    std::condition_variable m_arrived;
    QString m_answered;
    QJsonArray m_windows;
    std::optional<QPoint> m_pointer;
};
