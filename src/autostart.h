#pragma once

#include <QObject>
#include <QString>

// Start at login. Uses a systemd user service on Hyprland, which doesn't read ~/.config/autostart on
// its own, and a file in there on other desktops.
class Autostart : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool on READ on WRITE setOn NOTIFY changed)

public:
    // Tests use their own file.
    explicit Autostart(const QString &file = {}, QObject *parent = nullptr);

    bool on() const;
    void setOn(bool on);

signals:
    void changed();

private:
    QString m_file;
    QString m_link;
    QString m_desktopFile;
    bool m_service = true;
};
