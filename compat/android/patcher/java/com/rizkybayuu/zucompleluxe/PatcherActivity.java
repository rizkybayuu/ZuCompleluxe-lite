package com.rizkybayuu.zucompleluxe;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.DownloadManager;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.graphics.drawable.Icon;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.DocumentsContract;
import android.provider.Settings;
import android.text.InputType;
import android.view.HapticFeedbackConstants;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowInsets;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.Toast;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;

public class PatcherActivity extends Activity implements SurfaceHolder.Callback {
    private static final int REQ_OPEN_DOC_TREE = 1001;
    private static final int REQ_STORAGE_PERM = 1002;

    private static final long LONG_PRESS_MS = 420L;

    private final Handler touchHandler = new Handler(Looper.getMainLooper());
    private boolean touchGestureActive = false;
    private boolean touchSingleMoved = false;
    private boolean touchLongPressFired = false;
    private int touchMaxPtrs = 0;
    private float touchAnchorX = 0.0f;
    private float touchAnchorY = 0.0f;
    private float lastTouchX = 0.0f;
    private float lastTouchY = 0.0f;
    private Runnable longPressRunnable = null;
    private boolean mouseRightDown = false;

    private void cancelLongPressTimers() {
        if (longPressRunnable != null) {
            touchHandler.removeCallbacks(longPressRunnable);
            longPressRunnable = null;
        }
    }

    private SurfaceView surfaceView;
    private volatile boolean surfaceAlive = false;
    private Thread renderThread;
    private float screenDensity = 2.5f;
    private Handler uiHandler;
    private File unpackedAssetsDir;
    private volatile String lastUpdateHtmlUrl = "";
    private volatile String lastUpdateTag = "";
    private volatile boolean updateDownloadInFlight = false;
    private boolean autoRepatchChecked = false;
    private final String[] activeDeviceCode = new String[] { "", "" };
    private final String[] activeDeviceUri = new String[] { "", "" };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        screenDensity = getResources().getDisplayMetrics().density;
        uiHandler = new Handler(Looper.getMainLooper());
        unpackedAssetsDir = new File(getFilesDir(), "zc_assets");

        File appDir = getExternalFilesDir(null);
        if (appDir == null) appDir = getFilesDir();
        appDir.mkdirs();
        String appDirPath = appDir.getAbsolutePath();
        PatcherNative.nativeInitApp(this, appDirPath, appDirPath);
        syncSystemDarkMode();
        bakeAndUploadFontAtlas();
        syncPermissionsToNative();

        final FrameLayout rootContainer = new FrameLayout(this);
        rootContainer.setBackgroundColor(0xFF16181C);
        surfaceView = new SurfaceView(this);
        surfaceView.getHolder().addCallback(this);
        final float density = Math.max(1.0f, getResources().getDisplayMetrics().density);
        final float singleSlop = Math.max(12.0f, 14.0f * density);
        surfaceView.setOnTouchListener(new View.OnTouchListener() {
            @Override
            public boolean onTouch(View v, MotionEvent event) {
                int act = event.getActionMasked();
                boolean isMouse = event.isFromSource(InputDevice.SOURCE_MOUSE)
                        || event.isFromSource(InputDevice.SOURCE_MOUSE_RELATIVE);
                if (isMouse) {
                    int bs = event.getButtonState();
                    if (act == MotionEvent.ACTION_DOWN && (bs & MotionEvent.BUTTON_SECONDARY) != 0) {
                        mouseRightDown = true;
                        PatcherNative.nativeOnRightClick(event.getX(), event.getY());
                        return true;
                    }
                    if (mouseRightDown) {
                        if (act == MotionEvent.ACTION_UP || act == MotionEvent.ACTION_CANCEL) {
                            mouseRightDown = false;
                        }
                        return true;
                    }
                }
                switch (act) {
                    case MotionEvent.ACTION_DOWN: {
                        cancelLongPressTimers();
                        final float rx = event.getX(0);
                        final float ry = event.getY(0);
                        touchAnchorX = rx;
                        touchAnchorY = ry;
                        lastTouchX = rx;
                        lastTouchY = ry;
                        touchGestureActive = true;
                        touchSingleMoved = false;
                        touchLongPressFired = false;
                        touchMaxPtrs = 1;
                        PatcherNative.nativeOnTouch(0, rx, ry);
                        if (!isMouse) {
                            longPressRunnable = new Runnable() {
                                @Override
                                public void run() {
                                    longPressRunnable = null;
                                    if (touchGestureActive && touchMaxPtrs == 1
                                            && !touchSingleMoved && !touchLongPressFired) {
                                        touchLongPressFired = true;
                                        PatcherNative.nativeOnTouch(3, lastTouchX, lastTouchY);
                                        surfaceView.performHapticFeedback(HapticFeedbackConstants.LONG_PRESS);
                                        PatcherNative.nativeOnRightClick(lastTouchX, lastTouchY);
                                    }
                                }
                            };
                            touchHandler.postDelayed(longPressRunnable, LONG_PRESS_MS);
                        }
                        return true;
                    }
                    case MotionEvent.ACTION_POINTER_DOWN: {
                        cancelLongPressTimers();
                        int pcount = event.getPointerCount();
                        if (pcount > touchMaxPtrs) touchMaxPtrs = pcount;
                        return true;
                    }
                    case MotionEvent.ACTION_MOVE: {
                        if (!touchGestureActive) return true;
                        float rx = event.getX(0);
                        float ry = event.getY(0);
                        lastTouchX = rx;
                        lastTouchY = ry;
                        float dx = rx - touchAnchorX;
                        float dy = ry - touchAnchorY;
                        if (dx * dx + dy * dy > singleSlop * singleSlop) {
                            touchSingleMoved = true;
                            cancelLongPressTimers();
                        }
                        if (!touchLongPressFired) {
                            PatcherNative.nativeOnTouch(2, rx, ry);
                        }
                        return true;
                    }
                    case MotionEvent.ACTION_UP: {
                        cancelLongPressTimers();
                        if (touchGestureActive && !touchLongPressFired) {
                            PatcherNative.nativeOnTouch(1, event.getX(0), event.getY(0));
                        }
                        touchGestureActive = false;
                        touchSingleMoved = false;
                        touchLongPressFired = false;
                        touchMaxPtrs = 0;
                        return true;
                    }
                    case MotionEvent.ACTION_CANCEL: {
                        cancelLongPressTimers();
                        if (touchGestureActive && !touchLongPressFired) {
                            PatcherNative.nativeOnTouch(3, lastTouchX, lastTouchY);
                        }
                        touchGestureActive = false;
                        touchSingleMoved = false;
                        touchLongPressFired = false;
                        touchMaxPtrs = 0;
                        return true;
                    }
                    default:
                        return true;
                }
            }
        });
        surfaceView.setOnGenericMotionListener(new View.OnGenericMotionListener() {
            @Override
            public boolean onGenericMotion(View v, MotionEvent event) {
                int act = event.getActionMasked();
                if (act == MotionEvent.ACTION_SCROLL) {
                    PatcherNative.nativeOnScroll(
                            event.getX(), event.getY(),
                            event.getAxisValue(MotionEvent.AXIS_HSCROLL),
                            event.getAxisValue(MotionEvent.AXIS_VSCROLL));
                    return true;
                }
                return false;
            }
        });
        rootContainer.addView(surfaceView, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));
        rootContainer.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
            @Override
            public WindowInsets onApplyWindowInsets(View v, WindowInsets insets) {
                if (Build.VERSION.SDK_INT >= 30) {
                    Insets sys = insets.getInsets(
                            WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                    v.setPadding(sys.left, sys.top, sys.right, sys.bottom);
                } else {
                    v.setPadding(
                            insets.getSystemWindowInsetLeft(),
                            insets.getSystemWindowInsetTop(),
                            insets.getSystemWindowInsetRight(),
                            insets.getSystemWindowInsetBottom());
                }
                return insets;
            }
        });
        setContentView(rootContainer);
        rootContainer.requestApplyInsets();

        if (PatcherNative.nativeGetAutoUpdateMode() >= 1) {
            new Handler(Looper.getMainLooper()).postDelayed(new Runnable() {
                @Override
                public void run() {
                    onNativeCheckUpdates(false);
                }
            }, 1500L);
        }

        maybeTriggerAutoRepatch();
    }

    @Override
    protected void onPause() {
        cancelLongPressTimers();
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        cancelLongPressTimers();
        super.onDestroy();
    }

    private void syncSystemDarkMode() {
        int nightMask = getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK;
        PatcherNative.nativeSetSystemDarkMode(nightMask == Configuration.UI_MODE_NIGHT_YES);
    }

    private void syncRepoSessionsToNative() {
        PatcherUpdateManager.setActiveGameDirHint(PatcherNative.nativeGetActiveGameDir());
        for (int prov = 0; prov <= 1; prov++) {
            String u = PatcherUpdateManager.getSavedUser(this, prov);
            String tok = PatcherUpdateManager.getSavedToken(this, prov);
            String pname = (prov == PatcherUpdateManager.PROVIDER_GITLAB) ? "GitLab" : "GitHub";
            if (!u.isEmpty() && !tok.isEmpty()) {
                PatcherNative.nativeSetRepoSession(prov, true, false, false, false,
                        u, "Connected as @" + u,
                        "Saved " + pname + " session is ready. Tap 'Verify Access' to confirm private repository permissions.");
                PatcherNative.nativeSetRepoFlowState(prov, 4, "", "");
            } else {
                String pscope = (prov == PatcherUpdateManager.PROVIDER_GITLAB) ? "read_api" : "repo";
                PatcherNative.nativeSetRepoSession(prov, false, false, false, false,
                        "", "Enter " + pname + " Personal Access Token",
                        "Tap 'Open Token Page' to generate a token with " + pscope
                                + " access, paste it below, and tap 'Verify & Connect'.");
                PatcherNative.nativeSetRepoFlowState(prov, 2, "", "");
            }
        }
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        syncSystemDarkMode();
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (event != null && event.isCtrlPressed()) {
            int sid = 0;
            if (keyCode == KeyEvent.KEYCODE_O) sid = 1;
            else if (keyCode == KeyEvent.KEYCODE_P) sid = event.isShiftPressed() ? 7 : 2;
            else if (keyCode == KeyEvent.KEYCODE_R) sid = 3;
            else if (keyCode == KeyEvent.KEYCODE_L) sid = 4;
            else if (keyCode == KeyEvent.KEYCODE_T) sid = 5;
            else if (keyCode == KeyEvent.KEYCODE_COMMA) sid = 6;
            else if (keyCode == KeyEvent.KEYCODE_H) sid = 8;
            if (sid != 0 && PatcherNative.nativeOnShortcut(sid)) {
                return true;
            }
        }
        return super.onKeyDown(keyCode, event);
    }

    @Override
    protected void onResume() {
        super.onResume();
        syncPermissionsToNative();
        maybeTriggerAutoRepatch();
    }

    private boolean hasStoragePermission() {
        return (Build.VERSION.SDK_INT >= 30)
                ? Environment.isExternalStorageManager()
                : hasLegacyStorageGranted();
    }

    private void maybeTriggerAutoRepatch() {
        if (autoRepatchChecked || !hasStoragePermission()) return;
        autoRepatchChecked = true;
        if (PatcherNative.nativeConsumeAutoRepatch(PatcherUpdateManager.APP_VERSION)) {
            onNativeStartPatch();
        }
    }

    @Override
    public void onBackPressed() {
        if (!PatcherNative.nativeOnBackPressed()) {
            super.onBackPressed();
        }
    }

    private boolean hasLegacyStorageGranted() {
        return checkSelfPermission(android.Manifest.permission.READ_EXTERNAL_STORAGE)
                    == android.content.pm.PackageManager.PERMISSION_GRANTED
            && checkSelfPermission(android.Manifest.permission.WRITE_EXTERNAL_STORAGE)
                    == android.content.pm.PackageManager.PERMISSION_GRANTED;
    }

    private void syncPermissionsToNative() {
        boolean allFiles = (Build.VERSION.SDK_INT >= 30)
                ? Environment.isExternalStorageManager()
                : hasLegacyStorageGranted();
        PatcherNative.nativeSetPermissions(allFiles, true);
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        final Surface surf = holder.getSurface();
        surfaceAlive = true;
        renderThread = new Thread(new Runnable() {
            @Override
            public void run() {
                PatcherNative.nativeSurfaceCreated(surf);
                long prev = System.nanoTime();
                try {
                    while (surfaceAlive) {
                        long now = System.nanoTime();
                        float dt = (now - prev) / 1_000_000_000.0f;
                        prev = now;
                        PatcherNative.nativeRenderFrame(dt);
                        try {
                            Thread.sleep(16);
                        } catch (InterruptedException ignored) {
                            break;
                        }
                    }
                } finally {
                    PatcherNative.nativeSurfaceDestroyed();
                }
            }
        }, "ClayRenderThread");
        renderThread.start();
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        PatcherNative.nativeSurfaceChanged(width, height, screenDensity);
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        surfaceAlive = false;
        if (renderThread != null) {
            renderThread.interrupt();
            try {
                renderThread.join(1500);
            } catch (InterruptedException ignored) {}
            renderThread = null;
        }
    }

    private void bakeAndUploadFontAtlas() {
        final String[] assetPaths = {
            "fonts/AtkinsonHyperlegible-Regular.ttf",
            "fonts/AtkinsonHyperlegible-Bold.ttf",
            "fonts/JetBrainsMono-Regular.ttf",
            "fonts/JetBrainsMono-Bold.ttf",
            "fonts/AtkinsonHyperlegible-Bold.ttf"
        };
        final int FONT_COUNT = 5;
        final int FIRST_CH = 32;
        final int CHAR_CNT = 95;
        final int ATLAS_W = 1024;
        final int ATLAS_H = 1024;
        final float BASE_PX = 34.0f;

        float[] advances = new float[FONT_COUNT * CHAR_CNT];
        float[] u0 = new float[FONT_COUNT * CHAR_CNT];
        float[] v0 = new float[FONT_COUNT * CHAR_CNT];
        float[] u1 = new float[FONT_COUNT * CHAR_CNT];
        float[] v1 = new float[FONT_COUNT * CHAR_CNT];
        float[] gw = new float[FONT_COUNT * CHAR_CNT];
        float[] gh = new float[FONT_COUNT * CHAR_CNT];
        float[] ascents = new float[FONT_COUNT];
        float[] lineHs = new float[FONT_COUNT];

        Bitmap bmp = Bitmap.createBitmap(ATLAS_W, ATLAS_H, Bitmap.Config.ARGB_8888);
        bmp.eraseColor(Color.TRANSPARENT);
        Canvas canvas = new Canvas(bmp);
        Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
        paint.setColor(Color.WHITE);
        paint.setTextSize(BASE_PX);

        int penX = 2;
        int penY = 2;
        int rowH = 0;

        for (int f = 0; f < FONT_COUNT; f++) {
            Typeface tf;
            try {
                tf = Typeface.createFromAsset(getAssets(), assetPaths[f]);
            } catch (Exception e) {
                tf = (f == 2 || f == 3) ? Typeface.MONOSPACE : Typeface.SANS_SERIF;
            }
            paint.setTypeface(tf);
            Paint.FontMetrics fm = paint.getFontMetrics();
            float asc = -fm.ascent;
            float lh = (fm.descent - fm.ascent) + 2.0f;
            ascents[f] = asc;
            lineHs[f] = lh;
            int cellH = (int) Math.ceil(lh) + 2;

            for (int c = 0; c < CHAR_CNT; c++) {
                String ch = String.valueOf((char) (FIRST_CH + c));
                float adv = paint.measureText(ch);
                int cellW = Math.max(4, (int) Math.ceil(adv) + 4);
                if (penX + cellW + 2 >= ATLAS_W) {
                    penX = 2;
                    penY += rowH + 2;
                    rowH = 0;
                }
                if (cellH > rowH) rowH = cellH;

                canvas.drawText(ch, penX + 1.0f, penY + asc, paint);

                int idx = f * CHAR_CNT + c;
                advances[idx] = adv;
                gw[idx] = adv + 2.0f;
                gh[idx] = lh;
                u0[idx] = (float) (penX + 1) / (float) ATLAS_W;
                v0[idx] = (float) penY / (float) ATLAS_H;
                u1[idx] = (float) (penX + 1 + adv + 2.0f) / (float) ATLAS_W;
                v1[idx] = (float) (penY + lh) / (float) ATLAS_H;

                penX += cellW + 2;
            }
        }

        int[] argb = new int[ATLAS_W * ATLAS_H];
        bmp.getPixels(argb, 0, ATLAS_W, 0, 0, ATLAS_W, ATLAS_H);
        bmp.recycle();

        byte[] alpha = new byte[ATLAS_W * ATLAS_H];
        for (int i = 0; i < argb.length; i++) {
            alpha[i] = (byte) ((argb[i] >>> 24) & 0xFF);
        }

        PatcherNative.nativeUploadFontAtlas(
                ATLAS_W, ATLAS_H, BASE_PX,
                advances, u0, v0, u1, v1, gw, gh, ascents, lineHs, alpha);
    }

    private void unpackAssetsTree(String assetSubdir, File dstDir) {
        try {
            String[] entries = getAssets().list(assetSubdir);
            if (entries == null || entries.length == 0) {
                File outFile = dstDir;
                if (outFile.exists() && outFile.length() > 0) return;
                if (outFile.getParentFile() != null) outFile.getParentFile().mkdirs();
                try (InputStream in = getAssets().open(assetSubdir);
                     FileOutputStream out = new FileOutputStream(outFile)) {
                    byte[] buf = new byte[16384];
                    int n;
                    while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
                }
                return;
            }
            dstDir.mkdirs();
            for (String e : entries) {
                unpackAssetsTree(assetSubdir + "/" + e, new File(dstDir, e));
            }
        } catch (Exception ignored) {}
    }

    /* Native C UI -> Android Activity callbacks */

    @SuppressWarnings("unused")
    public void onNativeRequestPermissions() {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (Build.VERSION.SDK_INT < 30 && !hasLegacyStorageGranted()) {
                    try {
                        requestPermissions(new String[] {
                                android.Manifest.permission.READ_EXTERNAL_STORAGE,
                                android.Manifest.permission.WRITE_EXTERNAL_STORAGE
                        }, REQ_STORAGE_PERM);
                        return;
                    } catch (Exception e) {
                        PatcherNative.nativeLog("[ERROR] Failed to request Storage permissions: " + e.getMessage());
                    }
                }
                if (Build.VERSION.SDK_INT >= 30 && !Environment.isExternalStorageManager()) {
                    try {
                        startActivity(new Intent(
                                Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                                Uri.parse("package:" + getPackageName())));
                    } catch (Exception e) {
                        PatcherNative.nativeLog("[ERROR] Failed to open All Files Access settings: " + e.getMessage());
                    }
                }
            }
        });
    }

    @SuppressWarnings("unused")
    public void onNativeBrowseFolder() {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                try {
                    Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
                    startActivityForResult(i, REQ_OPEN_DOC_TREE);
                } catch (Exception e) {
                    PatcherNative.nativeLog("[ERROR] Folder picker unavailable: " + e.getMessage());
                }
            }
        });
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == REQ_STORAGE_PERM) {
            syncPermissionsToNative();
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_OPEN_DOC_TREE && resultCode == RESULT_OK && data != null) {
            Uri uri = data.getData();
            if (uri != null) {
                String docId = DocumentsContract.getTreeDocumentId(uri);
                String resolved = resolveTreeDocPath(docId);
                if (resolved != null) {
                    PatcherNative.nativeSetFolder(resolved);
                } else {
                    PatcherNative.nativeLog("[WARN] Unsupported storage volume (" + docId
                            + "). Enter a local /storage/emulated/0/... path.");
                }
            }
        }
    }

    private static String resolveTreeDocPath(String docId) {
        if (docId == null) return null;
        String path = null;
        if (docId.startsWith("primary:")) {
            path = "/storage/emulated/0/" + docId.substring("primary:".length());
        } else if ("primary".equals(docId)) {
            path = "/storage/emulated/0";
        } else if (docId.startsWith("home:")) {
            path = "/storage/emulated/0/Documents/" + docId.substring("home:".length());
        } else if ("home".equals(docId)) {
            path = "/storage/emulated/0/Documents";
        } else if (docId.startsWith("raw:")) {
            path = docId.substring("raw:".length());
        } else {
            int colon = docId.indexOf(':');
            if (colon > 0) {
                String vol = docId.substring(0, colon);
                String rel = docId.substring(colon + 1);
                File cand = new File("/storage/" + vol + "/" + rel);
                if (cand.exists()) path = cand.getAbsolutePath();
            }
        }
        while (path != null && path.length() > 1 && path.endsWith("/")) {
            path = path.substring(0, path.length() - 1);
        }
        return path;
    }

    @SuppressWarnings("unused")
    public void onNativeRequestTextEdit(final int targetId, final String title,
                                        final String initialVal, final boolean numericOnly) {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                final EditText et = new EditText(PatcherActivity.this);
                et.setText(initialVal != null ? initialVal : "");
                if (numericOnly) {
                    et.setInputType(InputType.TYPE_CLASS_NUMBER);
                } else if (targetId == 7 || targetId == 8) {
                    et.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
                    et.setSingleLine(true);
                    et.setHint(targetId == 8 ? "glpat-... (read_api scope)" : "ghp_... / github_pat_... (repo scope)");
                }
                et.setSelection(et.getText().length());
                final AlertDialog dlg = new AlertDialog.Builder(PatcherActivity.this)
                        .setTitle(title)
                        .setView(et)
                        .setPositiveButton("Apply", new DialogInterface.OnClickListener() {
                            @Override
                            public void onClick(DialogInterface dialog, int which) {
                                PatcherNative.nativeApplyTextEdit(targetId, et.getText().toString().trim());
                            }
                        })
                        .setNeutralButton("Clear", null)
                        .setNegativeButton("Cancel", null)
                        .create();
                dlg.setOnShowListener(new DialogInterface.OnShowListener() {
                    @Override
                    public void onShow(DialogInterface dialog) {
                        Button clearBtn = dlg.getButton(DialogInterface.BUTTON_NEUTRAL);
                        if (clearBtn != null) {
                            clearBtn.setOnClickListener(new View.OnClickListener() {
                                @Override
                                public void onClick(View v) {
                                    et.setText("");
                                    et.requestFocus();
                                }
                            });
                        }
                    }
                });
                dlg.show();
            }
        });
    }

    private String getApkBuildFingerprint() {
        try {
            PackageInfo pi = getPackageManager().getPackageInfo(getPackageName(), 0);
            long srcLen = 0L;
            if (getApplicationInfo() != null && getApplicationInfo().sourceDir != null) {
                srcLen = new File(getApplicationInfo().sourceDir).length();
            }
            return PatcherUpdateManager.APP_VERSION + ":" + pi.lastUpdateTime + ":" + srcLen;
        } catch (Exception e) {
            return PatcherUpdateManager.APP_VERSION;
        }
    }

    private static void deleteRecursive(File f) {
        if (f == null || !f.exists()) return;
        if (f.isDirectory()) {
            File[] kids = f.listFiles();
            if (kids != null) {
                for (File k : kids) deleteRecursive(k);
            }
        }
        f.delete();
    }

    private static String readStampString(File f) {
        if (f == null || !f.isFile()) return "";
        try (FileInputStream fis = new FileInputStream(f)) {
            ByteArrayOutputStream baos = new ByteArrayOutputStream();
            byte[] buf = new byte[512];
            int n;
            while ((n = fis.read(buf)) > 0 && baos.size() < 4096) {
                baos.write(buf, 0, n);
            }
            return new String(baos.toByteArray(), StandardCharsets.UTF_8).trim();
        } catch (Exception e) {
            return "";
        }
    }

    private static void writeStampString(File f, String content) {
        if (f == null) return;
        try {
            if (f.getParentFile() != null) f.getParentFile().mkdirs();
            try (FileOutputStream fos = new FileOutputStream(f, false)) {
                fos.write((content != null ? content : "").getBytes(StandardCharsets.UTF_8));
            }
        } catch (Exception ignored) {}
    }

    private void ensureAssetsUnpacked(boolean needFullGame) {
        String fp = getApkBuildFingerprint();
        File modDir = new File(unpackedAssetsDir, "modules");
        File modStamp = new File(modDir, ".unpacked_modules_v08");
        if (!fp.equals(readStampString(modStamp))) {
            PatcherNative.nativeLog("[ASSETS] Unpacking updated sidecar DLL modules...");
            deleteRecursive(modDir);
            unpackAssetsTree("modules", modDir);
            writeStampString(modStamp, fp);
        }
        File poDir = new File(unpackedAssetsDir, "patch-only");
        File poStamp = new File(poDir, ".unpacked_v08");
        if (!fp.equals(readStampString(poStamp))) {
            PatcherNative.nativeLog("[ASSETS] Unpacking updated patch-only definitions...");
            deleteRecursive(poDir);
            unpackAssetsTree("patch-only", poDir);
            writeStampString(poStamp, fp);
        }
        if (needFullGame) {
            File fgDir = new File(unpackedAssetsDir, "full-game");
            File fgStamp = new File(fgDir, ".unpacked_v08");
            if (!fp.equals(readStampString(fgStamp))) {
                PatcherNative.nativeLog("[ASSETS] Unpacking Full-Game assets...");
                deleteRecursive(fgDir);
                unpackAssetsTree("full-game", fgDir);
                writeStampString(fgStamp, fp);
            }
        }
    }

    private static String normalizeShortcutLabel(String raw) {
        String s = (raw != null) ? raw.trim() : "";
        if (s.endsWith(".exe") || s.endsWith(".EXE")) s = s.substring(0, s.length() - 4).trim();
        return s.isEmpty() ? "Zuma Deluxe" : s;
    }

    private Intent buildRunnerLaunchIntent(String gameDir, boolean fullGame, boolean isLite, boolean forHomeShortcut) {
        Intent launch = new Intent(this, com.rizkybayuu.zumadeluxe.ZumaRunnerActivity.class);
        launch.setAction(Intent.ACTION_VIEW);
        launch.putExtra(com.rizkybayuu.zumadeluxe.ZumaRunnerActivity.EXTRA_GAME_DIR, gameDir != null ? gameDir : "");
        launch.putExtra(com.rizkybayuu.zumadeluxe.ZumaRunnerActivity.EXTRA_MODE, fullGame ? "full_game" : "patch_only");
        launch.putExtra(com.rizkybayuu.zumadeluxe.ZumaRunnerActivity.EXTRA_EDITION, isLite ? "lite" : "full");
        if (forHomeShortcut) {
            launch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP);
        } else {
            launch.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP);
        }
        return launch;
    }

    private void tryPinHomeShortcut(String label, String gameDir, boolean fullGame, boolean isLite, File iconPng) {
        if (Build.VERSION.SDK_INT < 26) return;
        try {
            ShortcutManager sm = getSystemService(ShortcutManager.class);
            if (sm == null || !sm.isRequestPinShortcutSupported()) return;
            String rawKey = (gameDir != null ? gameDir : "") + "|" + label + "|" + (isLite ? "lite" : "full");
            String sid = "zc_" + Integer.toHexString(rawKey.hashCode());
            Icon scIcon = null;
            if (iconPng != null && iconPng.isFile()) {
                Bitmap bm = BitmapFactory.decodeFile(iconPng.getAbsolutePath());
                if (bm != null) scIcon = Icon.createWithBitmap(bm);
            }
            if (scIcon == null) {
                scIcon = Icon.createWithResource(this, getApplicationInfo().icon);
            }
            ShortcutInfo info = new ShortcutInfo.Builder(this, sid)
                    .setShortLabel(label)
                    .setLongLabel(label)
                    .setIcon(scIcon)
                    .setIntent(buildRunnerLaunchIntent(gameDir, fullGame, isLite, true))
                    .build();
            sm.requestPinShortcut(info, null);
            PatcherNative.nativeLog("[SHORTCUT] Requested Home Screen shortcut \"" + label + "\" (Zuma.exe icon).");
        } catch (Exception e) {
            PatcherNative.nativeLog("[WARN] Could not pin Home shortcut: " + e.getMessage());
        }
    }

    @SuppressWarnings("unused")
    public void onNativeStartPatch() {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                syncPermissionsToNative();
                if (Build.VERSION.SDK_INT >= 30 && !Environment.isExternalStorageManager()) {
                    PatcherNative.nativeLog("[WARN] Grant All Files Access before patching.");
                    onNativeRequestPermissions();
                    return;
                }

                final boolean needFullGame = PatcherNative.nativeIsFullGameMode();
                final boolean isLite = (PatcherNative.nativeIsLite() != 0);
                final String appName = normalizeShortcutLabel(PatcherNative.nativeGetAppName());
                final String activeDir = PatcherNative.nativeGetActiveGameDir();
                new Thread(new Runnable() {
                    @Override
                    public void run() {
                        try {
                            ensureAssetsUnpacked(needFullGame);
                            File iconOut = new File(getCacheDir(), "zuma_extracted_icon.png");
                            String cfg = PatcherNative.nativeRunPePatchAndExtractIcon(
                                    unpackedAssetsDir.getAbsolutePath(),
                                    iconOut.getAbsolutePath());
                            if (cfg == null) {
                                return;
                            }

                            writeStampString(new File(getFilesDir(), "zc_launch_config.txt"), cfg);

                            String exePath = PatcherNative.nativeGetLastPatchedExePath();
                            String targetAbi = "arm64-v8a";
                            for (String abi : Build.SUPPORTED_ABIS) {
                                if ("arm64-v8a".equals(abi) || "x86_64".equals(abi)) {
                                    targetAbi = abi;
                                    break;
                                }
                            }
                            File aotCacheDir = new File(getFilesDir(), "aot_cache");
                            aotCacheDir.mkdirs();
                            if (!PatcherNative.nativeCompileAotBundle(exePath, targetAbi, aotCacheDir.getAbsolutePath())) {
                                return;
                            }

                            tryPinHomeShortcut(appName, activeDir, needFullGame, isLite, iconOut);
                            PatcherNative.nativeRecordPatchedVersion(PatcherUpdateManager.APP_VERSION);
                            PatcherNative.nativeFinishBusy(1, "Patched & AOT ready - Tap Launch Game");
                        } catch (Exception e) {
                            PatcherNative.nativeLog("[ERROR] Patch/AOT setup error: " + e.toString());
                            PatcherNative.nativeFinishBusy(3, "Patch/AOT error");
                        }
                    }
                }, "ZcPatchWorker").start();
            }
        });
    }

    @SuppressWarnings("unused")
    public void onNativeStartRestore() {
        if (Build.VERSION.SDK_INT >= 30 && !Environment.isExternalStorageManager()) {
            PatcherNative.nativeLog("[WARN] Grant All Files Access before restoring.");
            onNativeRequestPermissions();
            return;
        }
        new Thread(new Runnable() {
            @Override
            public void run() {
                PatcherNative.nativeRunRestore();
            }
        }, "ZcRestoreWorker").start();
    }

    @SuppressWarnings("unused")
    public void onNativeLaunchGame() {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                String appName = normalizeShortcutLabel(PatcherNative.nativeGetAppName());
                String gameDir = PatcherNative.nativeGetActiveGameDir();
                boolean fullGame = PatcherNative.nativeIsFullGameMode();
                boolean isLite = (PatcherNative.nativeIsLite() != 0);
                try {
                    Intent launch = buildRunnerLaunchIntent(gameDir, fullGame, isLite, false);
                    PatcherNative.nativeLog("[LAUNCH] Starting \"" + appName + "\"...");
                    startActivity(launch);
                } catch (Exception e) {
                    PatcherNative.nativeLog("[ERROR] Failed to launch ZumaRunnerActivity: " + e.getMessage());
                }
            }
        });
    }

    @SuppressWarnings("unused")
    public void onNativeOpenUrl(final String url) {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                try {
                    startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
                } catch (Exception e) {
                    PatcherNative.nativeLog("[WARN] Could not open browser: " + e.getMessage());
                }
            }
        });
    }

    @SuppressWarnings("unused")
    public void onNativeExitApp() {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                finishAffinity();
            }
        });
    }

    @SuppressWarnings("unused")
    public void onNativeCopyText(final String text, final String toastMsg) {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                try {
                    ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
                    if (cm != null) {
                        cm.setPrimaryClip(ClipData.newPlainText("ZuCompleluxe", text != null ? text : ""));
                    }
                    if (toastMsg != null && !toastMsg.isEmpty()) {
                        Toast.makeText(PatcherActivity.this, toastMsg, Toast.LENGTH_SHORT).show();
                    }
                } catch (Exception e) {
                    PatcherNative.nativeLog("[WARN] Clipboard unavailable: " + e.getMessage());
                }
            }
        });
    }

    @SuppressWarnings("unused")
    public void onNativeRepoTokenSubmitted(final int provider, final String token) {
        final int p = (provider == PatcherUpdateManager.PROVIDER_GITLAB) ? 1 : 0;
        final String pname = (p == 1) ? "GitLab" : "GitHub";
        String activeDir = PatcherNative.nativeGetActiveGameDir();
        PatcherUpdateManager.setActiveGameDirHint(activeDir);
        PatcherUpdateManager.cancelOAuthFlow(p);
        PatcherNative.nativeSetRepoSession(p, false, true, false, false,
                "", "Verifying " + pname + " token...", "Contacting " + pname + " API...");
        PatcherNative.nativeSetRepoFlowState(p, 3, "", "");
        PatcherUpdateManager.verifyTokenAsync(this, p, token, true, new PatcherUpdateManager.AuthCallback() {
            @Override
            public void onComplete(int prov, boolean connected, String username,
                                   boolean repoChecked, boolean repoOk, int httpStatus, String detailMsg) {
                PatcherNative.nativeSetRepoSession(prov, connected, false, repoChecked, repoOk,
                        username, connected ? ("Connected as @" + username) : "Authentication Failed", detailMsg);
                PatcherNative.nativeSetRepoFlowState(prov, connected ? 4 : 2, "", "");
                PatcherNative.nativeLog((connected ? "[OK] " : "[ERROR] ") + pname + ": " + detailMsg);
            }
        });
    }

    @SuppressWarnings("unused")
    public void onNativeRepoAuthAction(final int provider, final int action) {
        final int p = (provider == PatcherUpdateManager.PROVIDER_GITLAB) ? 1 : 0;
        final String pname = (p == PatcherUpdateManager.PROVIDER_GITLAB) ? "GitLab" : "GitHub";
        String activeDir = PatcherNative.nativeGetActiveGameDir();
        PatcherUpdateManager.setActiveGameDirHint(activeDir);

        if (action == 3) { /* ZC_REPO_ACT_OPEN_TOKEN_PAGE */
            onNativeOpenUrl(PatcherUpdateManager.getTokenCreateUrl(p));
            return;
        }
        if (action == 4) { /* ZC_REPO_ACT_OPEN_DEVICE_URI */
            String uri = activeDeviceUri[p];
            if (uri == null || uri.isEmpty()) {
                uri = (p == 1) ? "https://gitlab.com/oauth/device" : "https://github.com/login/device";
            }
            onNativeOpenUrl(uri);
            return;
        }
        if (action == 5) { /* ZC_REPO_ACT_COPY_DEVICE_CODE */
            String code = activeDeviceCode[p];
            if (code != null && !code.isEmpty()) {
                onNativeCopyText(code, pname + " device code copied");
            }
            return;
        }
        if (action == 6) { /* ZC_REPO_ACT_CANCEL_FLOW */
            PatcherUpdateManager.cancelOAuthFlow(p);
            activeDeviceCode[p] = "";
            activeDeviceUri[p] = "";
            syncRepoSessionsToNative();
            return;
        }
        if (action == 7) { /* ZC_REPO_ACT_PASTE_TOKEN */
            runOnUiThread(new Runnable() {
                @Override
                public void run() {
                    try {
                        ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
                        if (cm != null && cm.hasPrimaryClip() && cm.getPrimaryClip() != null
                                && cm.getPrimaryClip().getItemCount() > 0) {
                            CharSequence cs = cm.getPrimaryClip().getItemAt(0).coerceToText(PatcherActivity.this);
                            if (cs != null && cs.length() > 0) {
                                PatcherNative.nativeRepoPasteToken(p, cs.toString().trim());
                                Toast.makeText(PatcherActivity.this, "Pasted token from clipboard", Toast.LENGTH_SHORT).show();
                                return;
                            }
                        }
                        Toast.makeText(PatcherActivity.this, "Clipboard is empty", Toast.LENGTH_SHORT).show();
                    } catch (Exception e) {
                        PatcherNative.nativeLog("[WARN] Clipboard paste failed: " + e.getMessage());
                    }
                }
            });
            return;
        }
        if (action == 2) { /* ZC_REPO_ACT_DISCONNECT */
            PatcherUpdateManager.cancelOAuthFlow(p);
            activeDeviceCode[p] = "";
            activeDeviceUri[p] = "";
            PatcherUpdateManager.clearSession(this, p);
            syncRepoSessionsToNative();
            PatcherNative.nativeLog("[AUTH] Disconnected from " + pname + ".");
            return;
        }
        if (action == 1) { /* ZC_REPO_ACT_VERIFY_ACCESS */
            String tok = PatcherUpdateManager.getSavedToken(this, p);
            if (tok.isEmpty()) {
                PatcherNative.nativeLog("[WARN] No saved " + pname + " token found. Enter a token first.");
                return;
            }
            PatcherNative.nativeSetRepoSession(p, true, true, false, false,
                    PatcherUpdateManager.getSavedUser(this, p),
                    "Verifying " + pname + " access...", "Contacting " + pname + " API...");
            PatcherNative.nativeSetRepoFlowState(p, 3, "", "");
            PatcherUpdateManager.verifyTokenAsync(this, p, tok, true, new PatcherUpdateManager.AuthCallback() {
                @Override
                public void onComplete(int prov, boolean connected, String username,
                                       boolean repoChecked, boolean repoOk, int httpStatus, String detailMsg) {
                    PatcherNative.nativeSetRepoSession(prov, connected, false, repoChecked, repoOk,
                            username, connected ? ("Connected as @" + username) : "Verification Failed", detailMsg);
                    PatcherNative.nativeSetRepoFlowState(prov, connected ? 4 : 2, "", "");
                    PatcherNative.nativeLog((connected ? "[OK] " : "[ERROR] ") + pname + " auth: " + detailMsg);
                }
            });
            return;
        }
        if (action == 0) { /* ZC_REPO_ACT_START_BROWSER_LOGIN (token-only fallback) */
            onNativeOpenUrl(PatcherUpdateManager.getTokenCreateUrl(p));
        }
    }

    @SuppressWarnings("unused")
    public void onNativeCheckUpdates(final boolean isManual) {
        PatcherUpdateManager.setActiveGameDirHint(PatcherNative.nativeGetActiveGameDir());
        final boolean isLite = (PatcherNative.nativeIsLite() != 0);
        if (isManual) {
            PatcherNative.nativeSetUpdateState(1, PatcherUpdateManager.PROVIDER_GITHUB, false,
                    "", "", "", PatcherUpdateManager.getRepoUrl(PatcherUpdateManager.PROVIDER_GITHUB, isLite) + "/releases",
                    "", "", "Connecting to GitHub & GitLab Releases...", 0, true);
            PatcherNative.nativeLog("[UPDATE] Checking GitHub & GitLab Releases for "
                    + (isLite ? "ZuCompleluxe Lite" : "ZuCompleluxe") + "...");
        }
        PatcherUpdateManager.checkForUpdatesAsync(this, isLite, isManual, new PatcherUpdateManager.UpdateCheckCallback() {
            @Override
            public void onResult(PatcherUpdateManager.UpdateResult res) {
                int mode = PatcherNative.nativeGetAutoUpdateMode();
                if (!res.networkOk) {
                    if (isManual) {
                        PatcherNative.nativeSetUpdateState(6, res.provider, false,
                                "", "", "", res.htmlUrl, "", "",
                                "Could not reach GitHub or GitLab Releases: " + res.message, 0, true);
                        PatcherNative.nativeLog("[ERROR] Update check failed: " + res.message);
                    }
                    return;
                }
                if (!res.hasRelease) {
                    if (isManual) {
                        PatcherNative.nativeSetUpdateState(6, res.provider, false,
                                "", "", "", res.htmlUrl, "", "",
                                "No published release found (" + res.message + ").", 0, true);
                    }
                    return;
                }
                if (!res.updateAvailable) {
                    if (isManual) {
                        PatcherNative.nativeSetUpdateState(2, res.provider, false,
                                res.latestTag, res.releaseTitle, res.releaseNotes, res.htmlUrl,
                                "", "", "Latest release " + res.latestTag + " matches installed version " + PatcherUpdateManager.APP_VERSION + ".",
                                0, true);
                        PatcherNative.nativeLog("[UPDATE] Already on latest release (" + PatcherUpdateManager.APP_VERSION + ", server=" + res.latestTag + ").");
                    }
                    return;
                }

                lastUpdateHtmlUrl = (res.htmlUrl != null) ? res.htmlUrl : "";
                lastUpdateTag = (res.latestTag != null) ? res.latestTag : "";
                String notesPreview = res.releaseNotes != null ? res.releaseNotes : "";
                if (notesPreview.length() > 700) {
                    notesPreview = notesPreview.substring(0, 700) + "\n...";
                }
                boolean showPopup = isManual || (mode == 1);
                String msg = "Found release " + res.latestTag + (res.releaseTitle.isEmpty() ? "" : (" - " + res.releaseTitle));
                PatcherNative.nativeSetUpdateState(3, res.provider, false,
                        res.latestTag, res.releaseTitle, notesPreview, res.htmlUrl,
                        res.downloadUrl, res.assetName, msg, 0, showPopup);
                PatcherNative.nativeLog("[UPDATE] " + msg);
                if (!isManual && mode == 2 && !res.downloadUrl.isEmpty()) {
                    onNativeDownloadUpdate(res.provider, res.downloadUrl, res.assetName);
                }
            }
        });
    }

    @SuppressWarnings("unused")
    public void onNativeDownloadUpdate(final int provider, final String downloadUrl, final String assetName) {
        if (updateDownloadInFlight) return;
        PatcherUpdateManager.setActiveGameDirHint(PatcherNative.nativeGetActiveGameDir());
        final boolean isLite = (PatcherNative.nativeIsLite() != 0);
        final String targetUrl = (downloadUrl != null) ? downloadUrl.trim() : "";
        final String targetAsset = (assetName != null) ? assetName.trim() : "";
        if (targetUrl.isEmpty()) {
            String fallbackUrl = (lastUpdateHtmlUrl != null && !lastUpdateHtmlUrl.isEmpty())
                    ? lastUpdateHtmlUrl
                    : (PatcherUpdateManager.getRepoUrl(provider, isLite) + "/releases");
            onNativeOpenUrl(fallbackUrl);
            return;
        }
        startInAppUpdateDownload(provider, targetUrl, targetAsset);
    }

    private void startInAppUpdateDownload(final int provider, final String downloadUrl, final String assetName) {
        if (updateDownloadInFlight) return;
        updateDownloadInFlight = true;
        final boolean isLite = (PatcherNative.nativeIsLite() != 0);
        PatcherNative.nativeSetUpdateState(5, provider, false,
                null, null, null, null, downloadUrl, assetName,
                "Downloading update package...", 0, true);
        PatcherNative.nativeLog("[UPDATE] Downloading update package from "
                + ((provider == PatcherUpdateManager.PROVIDER_GITLAB) ? "GitLab" : "GitHub") + "...");

        PatcherUpdateManager.downloadUpdateApkAsync(this, isLite, provider, downloadUrl, assetName,
                new PatcherUpdateManager.DownloadProgressCallback() {
                    @Override
                    public void onProgress(int pct, String statusMsg) {
                        PatcherNative.nativeSetUpdateState(5, provider, false,
                                null, null, null, null, null, null, statusMsg, pct, true);
                    }
                },
                new PatcherUpdateManager.DownloadDoneCallback() {
                    @Override
                    public void onDone(boolean ok, File apkFile, String errorMsg) {
                        if (!ok || apkFile == null) {
                            updateDownloadInFlight = false;
                            PatcherNative.nativeSetUpdateState(6, provider, false,
                                    null, "Update Failed", errorMsg, null, null, null, errorMsg, 0, true);
                            PatcherNative.nativeLog("[ERROR] " + errorMsg);
                            return;
                        }
                        String verifyErr = PatcherUpdateManager.verifyUpdateApkForSelfInstall(PatcherActivity.this, apkFile);
                        if (verifyErr != null && !verifyErr.isEmpty()) {
                            apkFile.delete();
                            updateDownloadInFlight = false;
                            PatcherNative.nativeSetUpdateState(6, provider, false,
                                    null, "Update Rejected", verifyErr, null, null, null, verifyErr, 0, true);
                            PatcherNative.nativeLog("[SECURITY] " + verifyErr);
                            return;
                        }
                        String savedPath = PatcherUpdateManager.exportVerifiedApkToDownloads(
                                PatcherActivity.this, apkFile, isLite, lastUpdateTag);
                        apkFile.delete();
                        updateDownloadInFlight = false;
                        if (savedPath == null || savedPath.isEmpty()) {
                            String err = "Failed to save verified APK to Download/ZuCompleluxe/.";
                            PatcherNative.nativeSetUpdateState(6, provider, false,
                                    null, "Save Failed", err, null, null, null, err, 0, true);
                            PatcherNative.nativeLog("[ERROR] " + err);
                            return;
                        }
                        String doneMsg = "Verified APK saved to " + savedPath
                                + "\nTap the APK in Downloads / Files to install the update.";
                        PatcherNative.nativeMarkPendingAutoRepatch();
                        PatcherNative.nativeLog("[UPDATE] Verified update APK saved to " + savedPath + ". Opening Downloads...");
                        PatcherNative.nativeSetUpdateState(2, provider, false,
                                (lastUpdateTag != null && !lastUpdateTag.isEmpty()) ? lastUpdateTag : PatcherUpdateManager.APP_VERSION,
                                null, null, null, null, null, doneMsg, 100, true);
                        openSystemDownloads();
                    }
                });
    }

    private void openSystemDownloads() {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                try {
                    Intent i = new Intent(DownloadManager.ACTION_VIEW_DOWNLOADS);
                    i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                    startActivity(i);
                } catch (Exception e) {
                    try {
                        Intent fb = new Intent(Intent.ACTION_GET_CONTENT);
                        fb.setType("*/*");
                        fb.addCategory(Intent.CATEGORY_OPENABLE);
                        startActivity(Intent.createChooser(fb, "Open Downloads (Download/ZuCompleluxe)"));
                    } catch (Exception e2) {
                        PatcherNative.nativeLog("[INFO] Open Download/ZuCompleluxe in your Files app to install the downloaded APK.");
                    }
                }
            }
        });
    }
}
