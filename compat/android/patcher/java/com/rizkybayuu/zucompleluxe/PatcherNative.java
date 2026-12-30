package com.rizkybayuu.zucompleluxe;

import android.view.Surface;

public final class PatcherNative {
    static {
        System.loadLibrary("zupatcher");
    }

    public static native int nativeIsLite();
    public static native boolean nativeIsFullGameMode();
    public static native void nativeInitApp(PatcherActivity activity, String configDir, String defaultDir);
    public static native void nativeUploadFontAtlas(
            int atlasW, int atlasH, float basePxSize,
            float[] advances, float[] u0, float[] v0, float[] u1, float[] v1,
            float[] gw, float[] gh, float[] ascents, float[] lineHs,
            byte[] rgbaPixels);

    public static native void nativeSurfaceCreated(Surface surface);
    public static native void nativeSurfaceChanged(int width, int height, float density);
    public static native void nativeSurfaceDestroyed();
    public static native void nativeRenderFrame(float dtSec);

    public static native void nativeOnTouch(int action, float x, float y);
    public static native void nativeOnRightClick(float x, float y);
    public static native void nativeOnScroll(float x, float y, float dx, float dy);
    public static native boolean nativeOnBackPressed();

    public static native void nativeSetPermissions(boolean allFiles, boolean installUnknown);
    public static native void nativeSetFolder(String dirPath);
    public static native void nativeApplyTextEdit(int targetId, String text);
    public static native String nativeGetAppName();
    public static native void nativeLog(String msg);
    public static native void nativeSetStatus(int ledKind, String statusText);
    public static native String nativeRunPePatchAndExtractIcon(String assetsRootDir, String outIconPngPath);
    public static native String nativeGetLastPatchedExePath();
    public static native boolean nativeCompileAotElf(String exePath, String abi, String outElfPath);
    public static native boolean nativeCompileAotBundle(String exePath, String abi, String cacheDir);
    public static native boolean nativeEnsureAotBundleSilent(String exePath, String abi, String cacheDir);
    public static native void nativeFinishBusy(int ledKind, String statusText);
    public static native boolean nativeRunRestore();

    public static native void nativeSetSystemDarkMode(boolean isDark);
    public static native int nativeGetAutoUpdateMode();
    public static native void nativeSetRepoSession(
            int provider, boolean connected, boolean busy,
            boolean repoChecked, boolean repoOk,
            String username, String statusLine, String detailLine);
    public static native void nativeSetRepoFlowState(
            int provider, int mode, String userCode, String verificationUri);
    public static native void nativeRepoPasteToken(int provider, String text);
    public static native String nativeGetActiveGameDir();
    public static native void nativeSetUpdateState(
            int state, int provider, boolean authRequired,
            String latestTag, String title, String notes, String htmlUrl,
            String downloadUrl, String assetName, String statusMsg,
            int progressPct, boolean openModal);
    public static native boolean nativeOnShortcut(int shortcutId);
    public static native boolean nativeConsumeAutoRepatch(String curVer);
    public static native void nativeRecordPatchedVersion(String curVer);
    public static native void nativeMarkPendingAutoRepatch();
}
