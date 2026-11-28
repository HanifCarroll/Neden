#include "fullscreen_controller.h"
#include <QScreen>
#include <QSettings>
#import <AppKit/AppKit.h>

namespace {
void rebuildMouseTracking(QQuickWindow *window) {
    NSView *view = (__bridge NSView *)reinterpret_cast<void *>(window->winId());
    // Changing the titlebar style can leave AppKit's tracking registration stale.
    // Register fresh areas after the new geometry is in place, keeping Qt's
    // event owner and options so movement and hover still use the normal path.
    NSArray<NSTrackingArea *> *areas = [view.trackingAreas copy];
    for (NSTrackingArea *area in areas) {
        if (!(area.options & NSTrackingMouseMoved))
            continue;
        NSTrackingArea *replacement = [[NSTrackingArea alloc] initWithRect:area.rect
                                                                options:area.options
                                                                  owner:area.owner
                                                               userInfo:area.userInfo];
        [view removeTrackingArea:area];
        [view addTrackingArea:replacement];
    }
}
} // namespace

@interface NedenFullscreenTarget : NSObject
@property(nonatomic, assign) FullscreenController *controller;
- (void)toggleFullScreen:(id)sender;
- (void)openSettings:(id)sender;
- (void)togglePreferredFullScreen:(id)sender;
@end

@implementation NedenFullscreenTarget
- (void)toggleFullScreen:(id)sender {
    Q_UNUSED(sender);
    if (self.controller)
        self.controller->toggleNative();
}
- (void)openSettings:(id)sender {
    Q_UNUSED(sender);
    if (self.controller)
        emit self.controller->settingsRequested();
}
- (void)togglePreferredFullScreen:(id)sender {
    Q_UNUSED(sender);
    if (self.controller)
        self.controller->toggle();
}
@end

struct FullscreenController::NativeState {
    bool persistsPreference = true;
    NSApplicationPresentationOptions savedPresentation = NSApplicationPresentationDefault;
    __weak NSButton *zoomButton = nil;
    __weak id savedTarget = nil;
    SEL savedAction = nullptr;
    NedenFullscreenTarget *target = nil;
    NSMenuItem *settingsMenuItem = nil;
    NSMenuItem *viewMenuItem = nil;
    bool ownsViewMenu = false;
    NSMenuItem *fullscreenMenuItem = nil;
    id fullscreenKeyMonitor = nil;
    NSMutableArray *observers = [NSMutableArray new];
};

FullscreenController::FullscreenController(QObject *parent, PreferenceStore preferenceStore)
    : QObject(parent), native(std::make_unique<NativeState>()) {
    native->persistsPreference = preferenceStore == PreferenceStore::System;
    if (native->persistsPreference)
        preferredNativeMode = QSettings("Neden", "QtPlayer").value("nativeFullscreen", false).toBool();
}

void FullscreenController::setNativeMode(bool enabled) {
    if (preferredNativeMode == enabled)
        return;

    preferredNativeMode = enabled;
    if (native->persistsPreference)
        QSettings("Neden", "QtPlayer").setValue("nativeFullscreen", enabled);
    if (window && !fullscreenActive && !transitioning)
        bindZoomButton();
    emit nativeModeChanged();
}

FullscreenController::~FullscreenController() {
    if (native->fullscreenKeyMonitor)
        [NSEvent removeMonitor:native->fullscreenKeyMonitor];
    [native->settingsMenuItem.menu removeItem:native->settingsMenuItem];
    [native->fullscreenMenuItem.menu removeItem:native->fullscreenMenuItem];
    if (native->ownsViewMenu)
        [native->viewMenuItem.menu removeItem:native->viewMenuItem];
    for (id observer in native->observers)
        [[NSNotificationCenter defaultCenter] removeObserver:observer];
    native->target.controller = nullptr;
    if (fullscreenActive && !nativeSession) {
        NSApp.presentationOptions = native->savedPresentation;
    }

    if (native->zoomButton.target == native->target) {
        native->zoomButton.target = native->savedTarget;
        native->zoomButton.action = native->savedAction;
    }
}

void FullscreenController::attach(QQuickWindow *targetWindow) {
    if (window) {
        return;
    }

    // 1. Route the native window button through the shared fullscreen controller.
    window = targetWindow;
    native->target = [NedenFullscreenTarget new];
    native->target.controller = this;
    bindZoomButton();

    // 2. Keep the Mac's Fn/Globe-F shortcut dedicated to native fullscreen.
    native->viewMenuItem = [NSApp.mainMenu itemWithTitle:@"View"];
    if (!native->viewMenuItem) {
        native->viewMenuItem = [[NSMenuItem alloc] initWithTitle:@"View" action:nil keyEquivalent:@""];
        native->viewMenuItem.submenu = [[NSMenu alloc] initWithTitle:@"View"];
        native->ownsViewMenu = true;
        [NSApp.mainMenu addItem:native->viewMenuItem];
    }
    NSMenu *viewMenu = native->viewMenuItem.submenu;
    native->fullscreenMenuItem = [[NSMenuItem alloc] initWithTitle:@"Enter Full Screen"
                                                            action:@selector(toggleFullScreen:)
                                                     keyEquivalent:@"f"];
    native->fullscreenMenuItem.keyEquivalentModifierMask =
        NSEventModifierFlagControl | NSEventModifierFlagCommand;
    native->fullscreenMenuItem.target = native->target;
    [viewMenu addItem:native->fullscreenMenuItem];

    // AppKit reserves Fn menu equivalents for system items. Handle the physical
    // Fn-F event locally before Qt can interpret it as an unmodified F.
    native->fullscreenKeyMonitor = [NSEvent
        addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown
        handler:^NSEvent *(NSEvent *event) {
            if (!window)
                return event;
            const auto otherModifiers = NSEventModifierFlagCommand | NSEventModifierFlagControl |
                                        NSEventModifierFlagOption | NSEventModifierFlagShift;
            NSView *contentView = (__bridge NSView *)reinterpret_cast<void *>(window->winId());
            if (contentView.window.isKeyWindow &&
                (event.modifierFlags & NSEventModifierFlagFunction) &&
                !(event.modifierFlags & otherModifiers) &&
                [event.charactersIgnoringModifiers.lowercaseString isEqualToString:@"f"]) {
                if (!event.isARepeat)
                    toggleNative();
                return nil;
            }
            return event;
        }];

    native->settingsMenuItem = [[NSMenuItem alloc] initWithTitle:@"Settings…"
                                                          action:@selector(openSettings:)
                                                   keyEquivalent:@","];
    native->settingsMenuItem.target = native->target;
    [NSApp.mainMenu.itemArray.firstObject.submenu insertItem:native->settingsMenuItem atIndex:1];

    // 3. Video extends under the transparent titlebar; only native window buttons remain.
    NSView *view = (__bridge NSView *)reinterpret_cast<void *>(window->winId());
    view.window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    view.window.titlebarAppearsTransparent = YES;
    view.window.titleVisibility = NSWindowTitleHidden;
    view.window.backgroundColor = [NSColor colorWithRed:0.09 green:0.115 blue:0.145 alpha:1];

    // 4. Reconcile native exits initiated by macOS, and ignore toggles during animation.
    NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
    for (NSNotificationName name in
         @[ NSWindowWillEnterFullScreenNotification, NSWindowWillExitFullScreenNotification ]) {
        [native->observers addObject:[center addObserverForName:name
                                                         object:view.window
                                                          queue:nil
                                                     usingBlock:^(NSNotification *) {
                                                       transitioning = true;
                                                     }]];
    }
    for (NSNotificationName name in
         @[ NSWindowDidEnterFullScreenNotification, NSWindowDidExitFullScreenNotification ]) {
        [native->observers
            addObject:[center addObserverForName:name
                                          object:view.window
                                           queue:nil
                                      usingBlock:^(NSNotification *) {
                                        transitioning = false;
                                        fullscreenActive =
                                            (view.window.styleMask & NSWindowStyleMaskFullScreen) != 0;
                                        nativeSession = fullscreenActive;
                                        native->fullscreenMenuItem.title =
                                            fullscreenActive ? @"Exit Full Screen" : @"Enter Full Screen";
                                        bindZoomButton();
                                        emit activeChanged();
                                      }]];
    }
}

int FullscreenController::safeTopInset() const {
    if (!window || !fullscreenActive || nativeSession)
        return 0;

    NSView *view = (__bridge NSView *)reinterpret_cast<void *>(window->winId());
    return static_cast<int>(view.window.screen.safeAreaInsets.top);
}

void FullscreenController::bindZoomButton() {
    NSView *view = (__bridge NSView *)reinterpret_cast<void *>(window->winId());
    NSWindow *nativeWindow = view.window;
    nativeWindow.titleVisibility = NSWindowTitleHidden;
    nativeWindow.titlebarAppearsTransparent = YES;
    nativeWindow.collectionBehavior =
        (nativeWindow.collectionBehavior &
         ~(NSWindowCollectionBehaviorFullScreenPrimary | NSWindowCollectionBehaviorFullScreenAuxiliary) &
         ~NSWindowCollectionBehaviorFullScreenNone) |
        (((fullscreenActive || transitioning) ? nativeSession : preferredNativeMode)
             ? NSWindowCollectionBehaviorFullScreenPrimary
             : NSWindowCollectionBehaviorFullScreenNone);
    native->zoomButton = [view.window standardWindowButton:NSWindowZoomButton];
    if (native->zoomButton.target != native->target) {
        native->savedTarget = native->zoomButton.target;
        native->savedAction = native->zoomButton.action;
    }

    native->zoomButton.target = native->target;
    native->zoomButton.action = @selector(togglePreferredFullScreen:);
}

void FullscreenController::toggle() {
    setActive(!fullscreenActive);
}

void FullscreenController::toggleInstant() {
    setActiveInMode(!fullscreenActive, false);
}

void FullscreenController::toggleNative() {
    setActiveInMode(!fullscreenActive, true);
}

void FullscreenController::setActive(bool enabled) {
    setActiveInMode(enabled, preferredNativeMode);
}

void FullscreenController::setActiveInMode(bool enabled, bool useNativeMode) {
    if (!window || transitioning || enabled == fullscreenActive) {
        return;
    }

    // 1. Select the mode on entry; changing the preference never changes an active session.
    if (enabled)
        nativeSession = useNativeMode;
    if (nativeSession) {
        transitioning = true;
        if (enabled) {
            savedVisibility = window->visibility();
            bindZoomButton();
            window->showFullScreen();
        } else if (savedVisibility == QWindow::Maximized) {
            window->showMaximized();
        } else {
            window->showNormal();
        }
        return;
    }

    // 2. Save the complete window state before covering its current screen.
    if (enabled) {
        savedGeometry = window->geometry();
        savedFlags = window->flags();
        savedVisibility = window->visibility();
        native->savedPresentation = NSApp.presentationOptions;
        NSApp.presentationOptions =
            NSApplicationPresentationAutoHideMenuBar | NSApplicationPresentationAutoHideDock;
        window->setFlag(Qt::FramelessWindowHint, true);
        QRect fullscreenGeometry = window->screen()->geometry();
        window->setGeometry(fullscreenGeometry);
    } else {

        // 3. Restore the original chrome, location, size, and system presentation.
        window->setFlags(savedFlags);
        window->setGeometry(savedGeometry);
        if (savedVisibility == QWindow::Maximized) {
            window->showMaximized();
        }
        NSApp.presentationOptions = native->savedPresentation;
    }

    // 4. Keep every application fullscreen control on this same transition path.
    fullscreenActive = enabled;
    // Qt resets the standard button action when window flags change.
    bindZoomButton();
    rebuildMouseTracking(window);
    native->fullscreenMenuItem.title = enabled ? @"Exit Full Screen" : @"Enter Full Screen";
    window->raise();
    window->requestActivate();
    emit activeChanged();
}
