#import <UIKit/UIKit.h>

@interface ZcIosGLView : UIView

- (void)startDisplayLoop;
- (void)stopDisplayLoop;
- (void)handleAppDidEnterBackground;
- (void)handleAppWillEnterForeground;
- (void)applyPickedFolderURL:(NSURL *)url;
- (void)setPresentationController:(UIViewController *)vc;

@end
