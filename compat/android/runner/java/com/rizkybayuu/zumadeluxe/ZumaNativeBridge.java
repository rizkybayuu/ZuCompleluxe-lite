package com.rizkybayuu.zumadeluxe;

import android.view.Surface;

public final class ZumaNativeBridge {
    static {
        try {
            System.loadLibrary("webpdecoder");
        } catch (UnsatisfiedLinkError ignored) {
        }
        System.loadLibrary("zumarunner");
    }

    public static native void nativeSetAotCacheDir(String cacheDir);
    public static native int nativeInit(String gameDir, String nativeLibDir,
                                        int editionLite, int fullGameMode);
    public static native void nativeSurfaceCreated(Surface surface);
    public static native void nativeSurfaceChanged(int width, int height);
    public static native void nativeSurfaceDestroyed();
    public static native void nativeSetDisplayRefreshRate(float hz);
    public static native void nativePointerEvent(int action, float x, float y);
    public static native void nativePointerEventEx(int action, float x, float y, int buttonMask);
    public static native void nativeMouseWheel(float x, float y, int wheelDelta);
    public static native void nativeKeyEvent(int keyCode, boolean down);
    public static native void nativeCharEvent(int ch);
    public static native void nativeSetAppActive(boolean active);
    public static native boolean nativeIsInGameplay();
    public static native boolean nativeIsTextInputActive();
    public static native String nativeGetStatus();
    public static native long nativeGetFramesPresented();
    public static native int nativeGetFrameWidth();
    public static native int nativeGetFrameHeight();
    public static native boolean nativeHasExited();
    public static native boolean nativeIsCleanExit();
    public static native boolean nativeHasCrashReport();
    public static native String nativeGetCrashTitle();
    public static native String nativeGetCrashPath();
    public static native String nativeGetCrashText();
    public static native void nativeRequestStop();
    public static native void nativeShutdown();
    public static native String nativePollOpenUrl();
    public static native void nativeSetActivityHost(Object activity);
    public static native void nativeCompleteSaveFileDialog(String stagedPath);
    public static native void nativeSetHwPointerActive(boolean active);
    public static native int nativeGetCursorGen();
    public static native int nativeGetCursorState(int[] metaOut, int[] pixelsOut);
}
