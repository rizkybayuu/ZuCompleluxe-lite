#import "zc_ios_appdelegate.h"
#import "zc_ios_glview.h"

@interface ZcRootViewController : UIViewController <UIDocumentPickerDelegate>
@property (nonatomic, strong) ZcIosGLView *glView;
@end

@implementation ZcRootViewController

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = [UIColor colorWithRed:0.086 green:0.106 blue:0.133 alpha:1.0];
    self.glView = [[ZcIosGLView alloc] initWithFrame:self.view.bounds];
    self.glView.translatesAutoresizingMaskIntoConstraints = NO;
    [self.glView setPresentationController:self];
    [self.view addSubview:self.glView];
    UILayoutGuide *safe = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [self.glView.topAnchor constraintEqualToAnchor:safe.topAnchor],
        [self.glView.bottomAnchor constraintEqualToAnchor:safe.bottomAnchor],
        [self.glView.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor],
        [self.glView.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor],
    ]];
    [self.glView startDisplayLoop];
}

- (BOOL)prefersStatusBarHidden {
    return YES;
}

- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
    (void)controller;
    if (urls.count > 0) {
        [self.glView applyPickedFolderURL:urls.firstObject];
    }
}

@end

@implementation ZcIosAppDelegate

- (BOOL)application:(UIApplication *)application didFinishLaunchingWithOptions:(NSDictionary *)launchOptions {
    (void)application; (void)launchOptions;
    self.window = [[UIWindow alloc] initWithFrame:[UIScreen mainScreen].bounds];
    self.window.rootViewController = [[ZcRootViewController alloc] init];
    [self.window makeKeyAndVisible];
    return YES;
}

- (void)applicationDidEnterBackground:(UIApplication *)application {
    (void)application;
    ZcRootViewController *rvc = (ZcRootViewController *)self.window.rootViewController;
    [rvc.glView handleAppDidEnterBackground];
}

- (void)applicationWillEnterForeground:(UIApplication *)application {
    (void)application;
    ZcRootViewController *rvc = (ZcRootViewController *)self.window.rootViewController;
    [rvc.glView handleAppWillEnterForeground];
}

@end
