#include "MacLaunch.h"

#import <AppKit/AppKit.h>
#include <QElapsedTimer>
#include <QSemaphore>
#include <memory>

namespace probe {
namespace {

struct Completion
{
    QSemaphore ready;
    OpenResult value{{Outcome::Unknown, QStringLiteral("LaunchServices returned no application.")}};
};

NSWorkspaceOpenConfiguration *workspaceConfiguration(const LaunchPlan &plan)
{
    auto *configuration = [NSWorkspaceOpenConfiguration configuration];
    configuration.createsNewApplicationInstance = NO;
    configuration.allowsRunningApplicationSubstitution = NO;
    configuration.activates = YES;
    configuration.addsToRecentItems = NO;
    configuration.promptsUserIfNeeded = NO;

    NSMutableArray<NSString *> *arguments = [NSMutableArray array];
    for (const auto &argument : plan.arguments) {
        [arguments addObject:argument.toNSString()];
    }
    configuration.arguments = arguments;

    NSMutableDictionary<NSString *, NSString *> *environment = [NSMutableDictionary dictionary];
    for (auto it = plan.environment.cbegin(); it != plan.environment.cend(); ++it) {
        environment[it.key().toNSString()] = it.value().toNSString();
    }
    configuration.environment = environment;
    return configuration;
}

bool waitForCompletion(Completion &completion, int timeoutMs)
{
    QElapsedTimer deadline;
    deadline.start();
    do {
        if (completion.ready.tryAcquire()) {
            return true;
        }
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    } while (deadline.elapsed() < timeoutMs);
    return completion.ready.tryAcquire();
}

} // namespace

OpenResult openWithWorkspace(const QString &bundle, const LaunchPlan &plan, int timeoutMs)
{
    @autoreleasepool {
        // LaunchServices can reply after our deadline. The block owns its
        // result state, so a late callback has no access to the caller's stack.
        const auto completion = std::make_shared<Completion>();
        [NSWorkspace.sharedWorkspace
            openApplicationAtURL:[NSURL fileURLWithPath:bundle.toNSString()]
                   configuration:workspaceConfiguration(plan)
               completionHandler:^(NSRunningApplication *app, NSError *error) {
                 if (error) {
                     completion->value = {
                         {app ? Outcome::Unknown : Outcome::Failed,
                          QStringLiteral("LaunchServices error %1 (underlying %2).")
                              .arg(error.code)
                              .arg([error.userInfo[NSUnderlyingErrorKey] code])}};
                 } else if (app && app.processIdentifier > 0) {
                     completion->value = {{Outcome::Ok, {}}, app.processIdentifier};
                 }
                 completion->ready.release();
               }];

        if (!waitForCompletion(*completion, timeoutMs)) {
            return {
                {Outcome::Unknown, QStringLiteral("LaunchServices did not reply before timeout.")}};
        }
        return completion->value;
    }
}

} // namespace probe
