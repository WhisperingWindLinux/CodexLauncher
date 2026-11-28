#pragma once

#include <QString>
#include <sys/types.h>

namespace probe {

class FileDescriptor
{
public:
    explicit FileDescriptor(int descriptor = -1);
    ~FileDescriptor();
    FileDescriptor(const FileDescriptor &) = delete;
    FileDescriptor &operator=(const FileDescriptor &) = delete;
    FileDescriptor(FileDescriptor &&other) noexcept;
    FileDescriptor &operator=(FileDescriptor &&other) noexcept;

    int get() const;
    bool valid() const;

private:
    int descriptor_;
};

// Child entries are resolved from pinned directory descriptors without following links.
FileDescriptor openPrivateDirectory(int parent, const QByteArray &name);
FileDescriptor createPrivateDirectory(int parent, const QByteArray &name);
FileDescriptor openCanonicalHome(const QString &home);
bool verifyPrivateTree(int directory);

} // namespace probe
