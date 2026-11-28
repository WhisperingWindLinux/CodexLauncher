#include "AppDiscovery.h"

#import <AppKit/AppKit.h>
#include <QDir>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSet>
#import <Security/Security.h>

namespace probe {
namespace {

SecRequirementRef signingRequirement()
{
    // The identifier alone is an editable Info.plist field. Bind it to the
    // Developer ID chain and the OpenAI team observed on the official install.
    SecRequirementRef requirement = nullptr;
    const OSStatus status = SecRequirementCreateWithString(
        CFSTR("anchor apple generic and identifier \"com.openai.codex\""
              " and certificate leaf[subject.OU] = \"2DC432GLL2\""
              " and certificate 1[field.1.2.840.113635.100.6.2.6] exists"
              " and certificate leaf[field.1.2.840.113635.100.6.1.13] exists"),
        kSecCSDefaultFlags, &requirement);
    return status == errSecSuccess ? requirement : nullptr;
}

bool isSignedCodexBundle(NSURL *url)
{
    const auto requirement = signingRequirement();
    if (!requirement) {
        return false;
    }
    const auto releaseRequirement = qScopeGuard([&] {
        CFRelease(requirement);
    });
    SecStaticCodeRef code = nullptr;
    if (SecStaticCodeCreateWithPath((__bridge CFURLRef)url, kSecCSDefaultFlags, &code) !=
        errSecSuccess) {
        return false;
    }
    const auto releaseCode = qScopeGuard([&] {
        CFRelease(code);
    });
    constexpr SecCSFlags flags =
        kSecCSStrictValidate | kSecCSCheckAllArchitectures | kSecCSCheckNestedCode;
    return SecStaticCodeCheckValidity(code, flags, requirement) == errSecSuccess;
}

void addCandidate(QSet<QString> &paths, const QString &candidate)
{
    const QString path = QFileInfo(candidate).canonicalFilePath();
    if (path.isEmpty()) {
        return;
    }
    NSBundle *bundle = [NSBundle bundleWithPath:path.toNSString()];
    if ([bundle.bundleIdentifier isEqualToString:codexBundleId.toNSString()]) {
        paths.insert(path);
    }
}

QSet<QString> installationCandidates(const QString &home)
{
    QSet<QString> paths;
    for (NSURL *url in [NSWorkspace.sharedWorkspace
             URLsForApplicationsWithBundleIdentifier:codexBundleId.toNSString()]) {
        if (url.isFileURL) {
            addCandidate(paths, QString::fromNSString(url.path));
        }
    }

    // An app may be installed before LaunchServices has indexed it.
    QStringList roots{QStringLiteral("/Applications")};
    if (!home.isEmpty()) {
        roots.append(home + QStringLiteral("/Applications"));
    }
    for (const auto &root : roots) {
        const QDir applications(root);
        for (const auto &entry : applications.entryList({QStringLiteral("*.app")}, QDir::Dirs)) {
            addCandidate(paths, applications.filePath(entry));
        }
    }
    return paths;
}

QString infoString(NSBundle *bundle, NSString *key)
{
    id value = bundle.infoDictionary[key];
    return [value isKindOfClass:NSString.class] ? QString::fromNSString(value) : QString();
}

Result validateBundle(const QString &path, AppBundle &app)
{
    NSBundle *bundle = [NSBundle bundleWithPath:path.toNSString()];
    if (![bundle.bundleIdentifier isEqualToString:codexBundleId.toNSString()]) {
        return {Outcome::Blocked, QStringLiteral("Bundle identifier is not com.openai.codex.")};
    }

    const QString name = infoString(bundle, @"CFBundleExecutable");
    const QString version = infoString(bundle, @"CFBundleShortVersionString");
    const QString build = infoString(bundle, @"CFBundleVersion");
    if (name.isEmpty() || name.contains(u'/') || version.isEmpty() || build.isEmpty()) {
        return {Outcome::Blocked, QStringLiteral("Bundle executable name or version is invalid.")};
    }
    const QFileInfo file(path + QStringLiteral("/Contents/MacOS/") + name);
    if (!file.isFile() || file.canonicalFilePath() != file.filePath()) {
        return {Outcome::Blocked, QStringLiteral("Bundle executable is missing or linked.")};
    }
    if (!isSignedCodexBundle(bundle.bundleURL)) {
        return {Outcome::Blocked,
                QStringLiteral("Bundle failed strict OpenAI signature validation.")};
    }
    if (!file.isExecutable() || QString::fromNSString(bundle.executablePath) != file.filePath()) {
        return {Outcome::Blocked,
                QStringLiteral("Bundle executable disagrees with signed metadata.")};
    }
    app = {path, file.filePath(), version, build};
    return {Outcome::Ok, {}};
}

} // namespace

Result discoverApp(const QString &explicitPath, const QString &home, AppBundle &app)
{
    @autoreleasepool {
        if (!explicitPath.isEmpty()) {
            const QString path = QFileInfo(explicitPath).canonicalFilePath();
            if (path.isEmpty() || !QFileInfo(path).isDir()) {
                return {Outcome::Blocked, QStringLiteral("Explicit app bundle was not found.")};
            }
            return validateBundle(path, app);
        }

        const auto paths = installationCandidates(home);
        if (paths.size() != 1) {
            return {Outcome::Blocked,
                    paths.isEmpty()
                        ? QStringLiteral("No Codex bundle was found. Use --app.")
                        : QStringLiteral("Multiple Codex bundles were found. Use --app.")};
        }
        return validateBundle(*paths.cbegin(), app);
    }
}

bool isSignedCodexProcess(int pid)
{
    @autoreleasepool {
        const auto requirement = signingRequirement();
        if (!requirement) {
            return false;
        }
        const auto releaseRequirement = qScopeGuard([&] {
            CFRelease(requirement);
        });
        NSDictionary *attributes = @{(__bridge NSString *)kSecGuestAttributePid : @(pid)};
        SecCodeRef code = nullptr;
        if (SecCodeCopyGuestWithAttributes(nullptr, (__bridge CFDictionaryRef)attributes,
                                           kSecCSDefaultFlags, &code) != errSecSuccess) {
            return false;
        }
        const auto releaseCode = qScopeGuard([&] {
            CFRelease(code);
        });
        return SecCodeCheckValidity(code, kSecCSDefaultFlags, requirement) == errSecSuccess;
    }
}

} // namespace probe
