#include "autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>

Autostart::Autostart(const QString &file, QObject *parent) : QObject(parent), m_file(file) {
    if (m_file.isEmpty()) {
        const QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
        m_file = config + "/systemd/user/kvikk.service";
        m_old = config + "/autostart/kvikk.desktop";
    }
    m_link = QFileInfo(m_file).path() + "/graphical-session.target.wants/" + QFileInfo(m_file).fileName();
}

bool Autostart::on() const { return QFile::exists(m_link) || (!m_old.isEmpty() && QFile::exists(m_old)); }

void Autostart::setOn(bool on) {
    if (on == this->on())
        return;
    // Also removes a link that points to nothing.
    QFile::remove(m_link);
    if (on) {
        // Use the full path, since PATH can be different at login.
        QString program = QStandardPaths::findExecutable("kvikk");
        if (program.isEmpty())
            program = QCoreApplication::applicationFilePath();
        program.replace('\\', "\\\\").replace('"', "\\\"").replace('$', "$$").replace('%', "%%");
        QDir().mkpath(QFileInfo(m_link).path());
        QSaveFile out(m_file);
        out.setDirectWriteFallback(false);
        if (out.open(QIODevice::WriteOnly)) {
            out.write("[Unit]\nDescription=Kvikk\nPartOf=graphical-session.target\nAfter=graphical-session.target\n\n"
                      "[Service]\nExecStart=\"" + program.toUtf8() + "\" --background\n\n"
                      "[Install]\nWantedBy=graphical-session.target\n");
            if (out.commit())
                QFile::link("../" + QFileInfo(m_file).fileName(), m_link);
        }
    } else {
        QFile::remove(m_file);
        if (!m_old.isEmpty())
            QFile::remove(m_old);
    }
    if (!m_old.isEmpty())
        QProcess::startDetached("systemctl", {"--user", "daemon-reload"});
    // Emit it on failure too, so the switch shows the real state.
    emit changed();
}
