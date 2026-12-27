#include "autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

Autostart::Autostart(const QString &file, QObject *parent)
    : QObject(parent),
      m_file(!file.isEmpty() ? file
                             : QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/autostart/kvikk.desktop") {}

bool Autostart::on() const { return QFile::exists(m_file); }

void Autostart::setOn(bool on) {
    if (on == this->on())
        return;
    if (on) {
        // Use the full path, since PATH can be different at login.
        QString program = QStandardPaths::findExecutable("kvikk");
        if (program.isEmpty())
            program = QCoreApplication::applicationFilePath();
        program.replace('\\', "\\\\\\\\").replace('"', "\\\\\"").replace('$', "\\\\$").replace('`', "\\\\`").replace('%', "%%");
        QDir().mkpath(QFileInfo(m_file).path());
        QSaveFile out(m_file);
        out.setDirectWriteFallback(false);
        if (out.open(QIODevice::WriteOnly)) {
            out.write("[Desktop Entry]\nType=Application\nName=Kvikk\nIcon=kvikk\nExec=\"" + program.toUtf8() + "\" --background\n");
            out.commit();
        }
    } else {
        QFile::remove(m_file);
    }
    // Emit it on failure too, so the switch shows the real state.
    emit changed();
}
