#pragma once

#include <QObject>
#include <QString>

// Start at login: on when kvikk.desktop exists in ~/.config/autostart.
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
};
