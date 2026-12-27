#include "autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>

namespace {

bool save(const QString &path, const QByteArray &contents) {
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size() && file.commit();
}

} // namespace

Autostart::Autostart(const QString &file, QObject *parent) : QObject(parent), m_file(file) {
    if (m_file.isEmpty()) {
        const QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
        m_file = config + "/systemd/user/kvikk.service";
        m_desktopFile = config + "/autostart/kvikk.desktop";
        m_service = qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE");
    }
    m_link = QFileInfo(m_file).path() + "/graphical-session.target.wants/" + QFileInfo(m_file).fileName();
}

bool Autostart::on() const { return QFile::exists(m_link) || (!m_desktopFile.isEmpty() && QFile::exists(m_desktopFile)); }

void Autostart::setOn(bool on) {
    if (on == this->on())
        return;
    // Also removes a link that points to nothing.
    QFile::remove(m_link);
    if (!on) {
        QFile::remove(m_file);
        if (!m_desktopFile.isEmpty())
            QFile::remove(m_desktopFile);
    } else {
        // Use the full path, since PATH can be different at login.
        QString program = QStandardPaths::findExecutable("kvikk");
        if (program.isEmpty())
            program = QCoreApplication::applicationFilePath();
        if (m_service) {
            program.replace('\\', "\\\\").replace('"', "\\\"").replace('$', "$$").replace('%', "%%");
            QDir().mkpath(QFileInfo(m_link).path());
            if (save(m_file, "[Unit]\nDescription=Kvikk\nPartOf=graphical-session.target\nAfter=graphical-session.target\n\n"
                             "[Service]\nExecStart=\"" + program.toUtf8() + "\" --background\n\n"
                             "[Install]\nWantedBy=graphical-session.target\n"))
                QFile::link("../" + QFileInfo(m_file).fileName(), m_link);
        } else {
            program.replace('\\', "\\\\\\\\").replace('"', "\\\\\"").replace('$', "\\\\$").replace('`', "\\\\`").replace('%', "%%");
            QDir().mkpath(QFileInfo(m_desktopFile).path());
            save(m_desktopFile, "[Desktop Entry]\nType=Application\nName=Kvikk\nIcon=kvikk\nExec=\"" + program.toUtf8() + "\" --background\n");
        }
    }
    if (m_service && !m_desktopFile.isEmpty())
        QProcess::startDetached("systemctl", {"--user", "daemon-reload"});
    // Emit it on failure too, so the switch shows the real state.
    emit changed();
}
