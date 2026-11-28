#pragma once

#include "ProfileManager.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <sys/stat.h>
#include <unistd.h>

inline void writeFile(const QString &path, const QByteArray &contents)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size()) {
        throw ProfileError("Cannot write fixture: " + path);
    }
}

inline QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        throw ProfileError("Cannot read fixture: " + path);
    }
    return file.readAll();
}

inline mode_t permissions(const QString &path)
{
    struct stat info = {};

    if (lstat(QFile::encodeName(path).constData(), &info) != 0) {
        throw ProfileError("Cannot stat fixture: " + path);
    }
    return info.st_mode & 0777;
}

struct TestHome
{
    QTemporaryDir temporary;
    ProfileStorage storage{temporary.path()};
    ProfileManager manager{temporary.path()};

    TestHome()
    {
        if (!temporary.isValid() || !QDir().mkdir(storage.activePath()) ||
            !QDir().mkdir(storage.activePath() + "/nested")) {
            throw ProfileError("Cannot create temporary home.");
        }
        writeFile(storage.activePath() + "/auth.json", "synthetic-original-auth");
        writeFile(storage.activePath() + "/auth.json.bak", "synthetic-backup-auth");
        writeFile(storage.activePath() + "/nested/history", "synthetic-history");
        writeFile(storage.activePath() + "/state.sqlite-wal", "synthetic-wal");
        writeFile(storage.activePath() + "/state.sqlite-shm", "synthetic-shm");
        writeFile(storage.activePath() + "/.hidden", "hidden");
        writeFile(storage.activePath() + "/config.toml", "keep unchanged\n");
    }

    QString addProfile()
    {
        manager.createProfile("Work");
        return manager.load().activeProfileId;
    }
};
