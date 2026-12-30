#import "zc_ios_appdelegate.h"
#import <AVFoundation/AVFoundation.h>
#include "zc_ios_audio.h"

void zc_ios_audio_configure_session(void) {
    AVAudioSession *sess = [AVAudioSession sharedInstance];
    NSError *err = nil;
    [sess setCategory:AVAudioSessionCategoryPlayback
          withOptions:AVAudioSessionCategoryOptionMixWithOthers
                error:&err];
    [sess setActive:YES error:&err];
}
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

- (BOOL)prefersHomeIndicatorAutoHidden {
    return YES;
}

- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures {
    return UIRectEdgeAll;
}

- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
    (void)controller;
    if (urls.count > 0) {
        [self.glView applyPickedFolderURL:urls.firstObject];
    }
}

@end

@implementation ZcIosAppDelegate

- (void)onAudioInterruption:(NSNotification *)note {
    NSNumber *typeNum = note.userInfo[AVAudioSessionInterruptionTypeKey];
    if (!typeNum) return;
    AVAudioSessionInterruptionType t = (AVAudioSessionInterruptionType)[typeNum unsignedIntegerValue];
    if (t == AVAudioSessionInterruptionTypeBegan) {
        zc_audio_ios_handle_interruption(1);
    } else if (t == AVAudioSessionInterruptionTypeEnded) {
        zc_audio_ios_handle_interruption(0);
    }
}

- (void)onAudioRouteChange:(NSNotification *)note {
    (void)note;
    zc_audio_ios_ensure_running();
}

- (void)onMediaServicesReset:(NSNotification *)note {
    (void)note;
    zc_ios_audio_configure_session();
    zc_audio_ios_reset_queue();
}

- (void)dealloc {
    [[NSNotificationCenter defaultCenter] removeObserver:self];
}

- (BOOL)application:(UIApplication *)application didFinishLaunchingWithOptions:(NSDictionary *)launchOptions {
    (void)application; (void)launchOptions;
    zc_ios_audio_configure_session();
    NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
    [nc addObserver:self selector:@selector(onAudioInterruption:) name:AVAudioSessionInterruptionNotification object:nil];
    [nc addObserver:self selector:@selector(onAudioRouteChange:) name:AVAudioSessionRouteChangeNotification object:nil];
    [nc addObserver:self selector:@selector(onMediaServicesReset:) name:AVAudioSessionMediaServicesWereResetNotification object:nil];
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
    zc_ios_audio_configure_session();
    ZcRootViewController *rvc = (ZcRootViewController *)self.window.rootViewController;
    [rvc.glView handleAppWillEnterForeground];
}

@end
