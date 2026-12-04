#include <QByteArray>

#import <UIKit/UIKit.h>

bool shareInvitePngOnIos(const QByteArray &png)
{
    if (png.isEmpty()) return false;
    NSData *data = [NSData dataWithBytes:png.constData() length:static_cast<NSUInteger>(png.size())];
    dispatch_async(dispatch_get_main_queue(), ^{
        UIApplication *app = UIApplication.sharedApplication;
        UIViewController *presenter = nil;
        for (UIScene *scene in app.connectedScenes) {
            if (![scene isKindOfClass:UIWindowScene.class] ||
                scene.activationState != UISceneActivationStateForegroundActive) continue;
            for (UIWindow *window in ((UIWindowScene *)scene).windows) {
                if (window.isKeyWindow) {
                    presenter = window.rootViewController;
                    break;
                }
            }
            if (presenter) break;
        }
        while (presenter.presentedViewController) presenter = presenter.presentedViewController;
        if (!presenter || presenter.isBeingDismissed) return;
        NSFileManager *manager = NSFileManager.defaultManager;
        NSURL *folder = [[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES]
            URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
        if (![manager createDirectoryAtURL:folder withIntermediateDirectories:NO attributes:nil error:nullptr]) return;
        NSURL *file = [folder URLByAppendingPathComponent:@"Nearline-room-QR.png"];
        if (![data writeToURL:file options:(NSDataWritingAtomic | NSDataWritingFileProtectionComplete) error:nullptr]) {
            [manager removeItemAtURL:folder error:nullptr];
            return;
        }
        UIActivityViewController *share = [[UIActivityViewController alloc]
            initWithActivityItems:@[file] applicationActivities:nil];
        UIPopoverPresentationController *popover = share.popoverPresentationController;
        popover.sourceView = presenter.view;
        const CGRect bounds = presenter.view.bounds;
        popover.sourceRect = CGRectMake(CGRectGetMidX(bounds), CGRectGetMidY(bounds), 1, 1);
        popover.permittedArrowDirections = 0;
        share.completionWithItemsHandler = ^(__unused UIActivityType activity,
            __unused BOOL completed, __unused NSArray *items, __unused NSError *error) {
                [manager removeItemAtURL:folder error:nullptr];
        };
        [presenter presentViewController:share animated:YES completion:nil];
    });
    return true;
}
