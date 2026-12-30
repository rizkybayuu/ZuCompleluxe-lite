package com.rizkybayuu.zumadeluxe;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ActivityInfo;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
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
import android.text.SpannableStringBuilder;
import android.text.Spanned;
import android.text.TextUtils;
import android.text.style.ForegroundColorSpan;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.Display;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.CompoundButton;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStreamReader;
import java.io.RandomAccessFile;
import java.net.URLEncoder;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

public class ZumaRunnerActivity extends Activity implements SurfaceHolder.Callback {
    private static final int ZRES_MAGIC = 0x53455A52; /* 'RZES' little-endian */
    private static final int GAMEPLAY_MODULE_COUNT = 22;
    private static final String ZUCOMPLELUXE_VERSION = "v0.9.3";
    private static final String GITHUB_URL = "https://github.com/rizkybayuu";
    private static final String GITLAB_URL = "https://gitlab.com/rizkybayuu";

    /* Pointer actions matching zuma_runner_jni.c */
    private static final int ACT_MOVE   = 0;
    private static final int ACT_L_DOWN = 1;
    private static final int ACT_L_UP   = 2;
    private static final int ACT_R_DOWN = 3;
    private static final int ACT_R_UP   = 4;
    private static final int ACT_M_DOWN = 5;
    private static final int ACT_M_UP   = 6;

    private static final long LONG_PRESS_MS      = 420L;
    private static final long MULTI_TAP_MAX_MS   = 450L;
    private static final long CLICK_HOLD_MS      = 50L;
    private static final long TAP_DRAG_WINDOW_MS = 320L;
    private static final long TAP_MAX_DURATION_MS = 280L;
    private static final long BACK_EXIT_WINDOW_MS = 2000L;
    private static final int  MAX_TRACKED_PTRS   = 10;
    private static final int  REQ_PICK_GAME_DIR  = 2001;
    private static final int  REQ_STORAGE_PERM   = 2002;
    private static final int  REQ_SAVE_EXPORT_DOC = 2003;
    private static final String PREFS_NAME         = "zc_runner_prefs";
    private static final String KEY_LAST_DEF_DIR   = "last_default_game_dir";
    private static final String KEY_CUSTOM_DIR     = "custom_game_dir";
    public static final String EXTRA_GAME_DIR      = "zc_game_dir";
    public static final String EXTRA_MODE          = "zc_mode";
    public static final String EXTRA_EDITION       = "zc_edition";

    private static final class ModuleDep {
        final String filename;
        final String desc;
        final boolean mandatory;
        final boolean liteExcluded;
        boolean exists;
        boolean enabled;

        ModuleDep(String filename, String desc, boolean mandatory, boolean liteExcluded) {
            this.filename = filename;
            this.desc = desc;
            this.mandatory = mandatory;
            this.liteExcluded = liteExcluded;
            this.exists = false;
            this.enabled = true;
        }
    }

    private FrameLayout rootLayout;
    private SurfaceView surfaceView;
    private TextView statusOverlay;
    private LinearLayout statusContainer;
    private LinearLayout aotTipCard;
    private TextView aotTipTitleView;
    private TextView aotTipBodyView;
    private TextView aotTipIdxView;
    private String[][] aotTipsDeck;
    private int[] aotTipOrder;
    private int aotTipPos = 0;
    private Runnable aotTipRotator;
    private View checkerOverlay;
    private View errorOverlay = null;
    private ModuleDep[] currentModules = null;
    private String currentModulesDir = "";
    private Handler uiHandler;
    private Runnable statusPoller;
    private boolean nativeStarted = false;
    private boolean aotPrepareRunning = false;
    private boolean checkerCompleted = false;
    private volatile boolean quitting = false;
    private boolean softKeyboardVisible = false;
    private boolean lastTextInputActive = false;
    private boolean hwPointerActive = false;
    private int lastCursorGen = -1;
    private final int[] cursorMetaBuf = new int[6];
    private final int[] cursorPixelBuf = new int[128 * 128];

    private String defaultGameDir = "";
    private String gameDir = "";
    private int editionLite = 0;
    private int fullGameMode = 1;
    private int defaultCfgWidth = 640;
    private int defaultCfgHeight = 480;
    private int cfgWidth = 640;
    private int cfgHeight = 480;
    private String detectedAspect = "4:3 Standard";
    private boolean detectedHasZres = false;

    /* Authentic PE & partner metadata for DLL Checker */
    private String peProduct = "Zuma Deluxe";
    private String pePublisher = "PopCap Games, Inc. (detected)";
    private String peVersion = "1.0.0.1";
    private String peSpecialBuild = "None detected";
    private String peTargetPath = "Zuma.exe";

    private int viewW = 1;
    private int viewH = 1;

    /* Touch-to-mouse gesture state */
    private final float[] anchorX = new float[MAX_TRACKED_PTRS];
    private final float[] anchorY = new float[MAX_TRACKED_PTRS];
    private final boolean[] anchorValid = new boolean[MAX_TRACKED_PTRS];
    private boolean gestureActive = false;
    private int maxPointers = 0;
    private boolean singleMoved = false;
    private boolean multiDragged = false;
    private boolean longPressFired = false;
    private long gestureStartMs = 0L;
    private float lastGx = 320.0f;
    private float lastGy = 240.0f;
    private float multiGx = 320.0f;
    private float multiGy = 240.0f;
    private float multiLastY = 0.0f;
    private float multiScrollAccum = 0.0f;
    private Runnable longPressRunnable;
    private Runnable multiLongPressRunnable;
    private int activeMouseButtons = 0;
    private boolean touchDragging = false;
    private long lastSingleTapUpMs = 0L;
    private float lastSingleTapRawX = 0.0f;
    private float lastSingleTapRawY = 0.0f;
    private Runnable pendingClickUpRunnable = null;
    private int pendingClickUpAct = -1;
    private float pendingClickUpGx = 0.0f;
    private float pendingClickUpGy = 0.0f;
    private long lastBackExitPromptMs = 0L;
    private int backPressCount = 0;
    private Runnable rehideSystemBarsRunnable;
    private Runnable stubbornBarCheckRunnable;
    private boolean appFocusPaused = false;
    private volatile Uri pendingSaveExportUri = null;
    private volatile String pendingSaveStagePath = null;

    private static ModuleDep[] createModuleList() {
        return new ModuleDep[] {
            new ModuleDep("zumadllchecker.dll",  "Core Gatekeeper & Integrity Checker",    true,  false),
            new ModuleDep("zumacplxcredit.dll",  "Developer Credits Screen Mod",           false, false),
            new ModuleDep("zumacustommap.dll",   "Gauntlet Custom Map Extender",           false, false),
            new ModuleDep("zumatestingkit.dll",  "Dev Testing Kit & Secret Temple 5",      false, false),
            new ModuleDep("zumawebploader.dll",  "Universal WebP->PNG->JPG->GIF Loader",   false, true),
            new ModuleDep("zumawebpplayer.dll",  "Universal Animated WebP Engine",         false, true),
            new ModuleDep("zumaoverlay.dll",     "Stacked Overlay Engine (_overlay..N)",   false, true),
            new ModuleDep("zumatransition.dll",  "Hybrid WebP Screen Transition Engine",   false, true),
            new ModuleDep("zumaextracurve.dll",  "Multi-Curve Track Engine (4-10)",        false, false),
            new ModuleDep("zumaextracolor.dll",  "12-Ball Color Pipeline Engine",          false, false),
            new ModuleDep("zumapriority.dll",    "Priority 0..20 Layer & Bake Engine",     false, false),
            new ModuleDep("zumablends.dll",      "33 Affinity Blend Modes Engine",         false, false),
            new ModuleDep("zumapathattr.dll",    "Curve Engine & Teleport Driver",         false, false),
            new ModuleDep("zumaextraoption.dll", "Adaptive 3-D Visual & Extended Options", false, false),
            new ModuleDep("zumacolorblind.dll",  "Colorblind Symbol Overlay Engine",       false, false),
            new ModuleDep("zumaerrorreport.dll", "Modern Clay Error & Crash Reporter",     false, false),
            new ModuleDep("zumaextraskin.dll",   "Parameterized Level Variants & Skins",   false, false),
            new ModuleDep("zumacustompath.dll",  "Relative Level Asset Path Engine",       false, false),
            new ModuleDep("zumacolorramp.dll",   "Dynamic Color Ramp-Up & Balance Engine", false, false),
            new ModuleDep("zumaachievement.dll", "Achievements, Trophies & Rewards Engine", false, false),
            new ModuleDep("zumaextraadv.dll",    "Extra Adventure Progression Engine",     false, false),
            new ModuleDep("zumapopup.dll",       "Loading Screen Tips Popup Engine",       false, false),
            new ModuleDep("zumadisplay.dll",     "Display & Window Driver (F11/DD)",       false, false),
            new ModuleDep("zumareshandler.dll",  "Resolution & UI Layout Patcher",         false, false)
        };
    }

    private final class GameSurfaceView extends SurfaceView {
        GameSurfaceView(Context ctx) {
            super(ctx);
        }

        @Override
        public boolean onCheckIsTextEditor() {
            return true;
        }

        @Override
        public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
            outAttrs.inputType = InputType.TYPE_CLASS_TEXT
                    | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
                    | InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD;
            outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_FULLSCREEN
                    | EditorInfo.IME_FLAG_NO_EXTRACT_UI
                    | EditorInfo.IME_ACTION_DONE;
            return new BaseInputConnection(this, false) {
                @Override
                public boolean commitText(CharSequence text, int newCursorPosition) {
                    if (text != null && nativeStarted) {
                        for (int i = 0; i < text.length(); i++) {
                            char c = text.charAt(i);
                            if (c == '\n') {
                                ZumaNativeBridge.nativeKeyEvent(KeyEvent.KEYCODE_ENTER, true);
                                ZumaNativeBridge.nativeKeyEvent(KeyEvent.KEYCODE_ENTER, false);
                            } else if (c >= 0x20 && c <= 0x7E) {
                                ZumaNativeBridge.nativeCharEvent((int) c);
                            }
                        }
                    }
                    return true;
                }

                @Override
                public boolean setComposingText(CharSequence text, int newCursorPosition) {
                    return commitText(text, newCursorPosition);
                }

                @Override
                public boolean deleteSurroundingText(int beforeLength, int afterLength) {
                    if (nativeStarted) {
                        int count = Math.min(Math.max(beforeLength, 1), 16);
                        for (int i = 0; i < count; i++) {
                            ZumaNativeBridge.nativeKeyEvent(KeyEvent.KEYCODE_DEL, true);
                            ZumaNativeBridge.nativeKeyEvent(KeyEvent.KEYCODE_DEL, false);
                        }
                    }
                    return true;
                }

                @Override
                public boolean sendKeyEvent(KeyEvent event) {
                    if (event != null) {
                        return ZumaRunnerActivity.this.dispatchKeyEvent(event);
                    }
                    return super.sendKeyEvent(event);
                }

                @Override
                public boolean performEditorAction(int actionCode) {
                    if (nativeStarted) {
                        ZumaNativeBridge.nativeKeyEvent(KeyEvent.KEYCODE_ENTER, true);
                        ZumaNativeBridge.nativeKeyEvent(KeyEvent.KEYCODE_ENTER, false);
                    }
                    hideSoftKeyboard();
                    return true;
                }
            };
        }
    }

    private void showSoftKeyboard() {
        if (surfaceView == null) return;
        surfaceView.requestFocus();
        surfaceView.post(new Runnable() {
            @Override
            public void run() {
                if (quitting || isFinishing() || surfaceView == null) return;
                try {
                    surfaceView.requestFocus();
                    InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
                    if (imm != null) {
                        boolean ok = imm.showSoftInput(surfaceView, InputMethodManager.SHOW_IMPLICIT);
                        if (!ok) {
                            imm.showSoftInput(surfaceView, InputMethodManager.SHOW_FORCED);
                        }
                        softKeyboardVisible = true;
                    }
                } catch (Throwable ignored) {
                }
            }
        });
        if (uiHandler != null) {
            uiHandler.postDelayed(new Runnable() {
                @Override
                public void run() {
                    if (quitting || isFinishing() || surfaceView == null || !lastTextInputActive) return;
                    try {
                        surfaceView.requestFocus();
                        InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
                        if (imm != null && !imm.isActive(surfaceView)) {
                            imm.showSoftInput(surfaceView, InputMethodManager.SHOW_FORCED);
                        }
                    } catch (Throwable ignored) {
                    }
                }
            }, 120);
        }
    }

    private void hideSoftKeyboard() {
        softKeyboardVisible = false;
        if (surfaceView == null) return;
        try {
            InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
            if (imm != null) {
                imm.hideSoftInputFromWindow(surfaceView.getWindowToken(), 0);
            }
        } catch (Throwable ignored) {
        }
        if (checkerCompleted) {
            applyImmersiveSystemUi();
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        ZumaNativeBridge.nativeSetActivityHost(this);
        loadLaunchConfig();
        uiHandler = new Handler(Looper.getMainLooper());

        rootLayout = new FrameLayout(this);
        rootLayout.setBackgroundColor(Color.BLACK);
        installSystemBarInsetProtection();

        surfaceView = new GameSurfaceView(this);
        surfaceView.setFocusable(true);
        surfaceView.setFocusableInTouchMode(true);
        surfaceView.getHolder().addCallback(this);
        installTouchControls();

        rootLayout.addView(surfaceView, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));

        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT);
        lp.gravity = Gravity.CENTER;
        rootLayout.addView(buildStatusOverlayContainer(false), lp);

        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        setContentView(rootLayout);
        requestMaxDisplayRefreshRate();
        startStatusPolling();
        ensureStorageAndStart();
    }

    private void mapToGame(float rawX, float rawY, float[] outXY) {
        float vw = Math.max(1.0f, viewW);
        float vh = Math.max(1.0f, viewH);
        int liveW = ZumaNativeBridge.nativeGetFrameWidth();
        int liveH = ZumaNativeBridge.nativeGetFrameHeight();
        float gw = (liveW > 0) ? (float) liveW : (float) cfgWidth;
        float gh = (liveH > 0) ? (float) liveH : (float) cfgHeight;
        float scale = Math.min(vw / gw, vh / gh);
        float ox = (vw - gw * scale) * 0.5f;
        float oy = (vh - gh * scale) * 0.5f;
        float gx = (rawX - ox) / scale;
        float gy = (rawY - oy) / scale;
        if (gx < 0.0f) gx = 0.0f;
        if (gx > gw - 1.0f) gx = gw - 1.0f;
        if (gy < 0.0f) gy = 0.0f;
        if (gy > gh - 1.0f) gy = gh - 1.0f;
        outXY[0] = gx;
        outXY[1] = gy;
    }

    private void flushPendingClickUp() {
        if (pendingClickUpRunnable != null) {
            uiHandler.removeCallbacks(pendingClickUpRunnable);
            pendingClickUpRunnable = null;
            if (pendingClickUpAct >= 0) {
                ZumaNativeBridge.nativePointerEvent(pendingClickUpAct, pendingClickUpGx, pendingClickUpGy);
                pendingClickUpAct = -1;
            }
        }
    }

    private void fireMouseClick(final int downAct, final int upAct, final float gx, final float gy) {
        flushPendingClickUp();
        ZumaNativeBridge.nativePointerEvent(ACT_MOVE, gx, gy);
        ZumaNativeBridge.nativePointerEvent(downAct, gx, gy);
        pendingClickUpAct = upAct;
        pendingClickUpGx = gx;
        pendingClickUpGy = gy;
        pendingClickUpRunnable = new Runnable() {
            @Override
            public void run() {
                pendingClickUpRunnable = null;
                pendingClickUpAct = -1;
                ZumaNativeBridge.nativePointerEvent(upAct, gx, gy);
            }
        };
        uiHandler.postDelayed(pendingClickUpRunnable, CLICK_HOLD_MS);
    }

    private void releaseTouchDragIfActive() {
        if (touchDragging) {
            touchDragging = false;
            ZumaNativeBridge.nativePointerEventEx(ACT_L_UP, lastGx, lastGy, 0);
        }
    }

    private void releaseMouseButtonsIfActive() {
        if (activeMouseButtons != 0) {
            int oldMask = activeMouseButtons;
            activeMouseButtons = 0;
            emitMouseButtonTransitions(oldMask, 0, lastGx, lastGy);
        }
    }

    private void cancelLongPressTimer() {
        if (longPressRunnable != null) {
            uiHandler.removeCallbacks(longPressRunnable);
            longPressRunnable = null;
        }
        if (multiLongPressRunnable != null) {
            uiHandler.removeCallbacks(multiLongPressRunnable);
            multiLongPressRunnable = null;
        }
    }

    private static boolean isMouseEvent(MotionEvent ev) {
        if (ev == null) return false;
        if (ev.isFromSource(InputDevice.SOURCE_MOUSE) ||
            ev.isFromSource(InputDevice.SOURCE_MOUSE_RELATIVE)) {
            return true;
        }
        return (ev.getPointerCount() > 0 && ev.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE);
    }

    private static int androidButtonsToWinMask(MotionEvent ev) {
        int bs = ev.getButtonState();
        int act = ev.getActionMasked();
        if (bs == 0 && (act == MotionEvent.ACTION_DOWN || act == MotionEvent.ACTION_POINTER_DOWN)) {
            return 0x0001;
        }
        int mask = 0;
        if ((bs & MotionEvent.BUTTON_PRIMARY) != 0)   mask |= 0x0001;
        if ((bs & MotionEvent.BUTTON_SECONDARY) != 0) mask |= 0x0002;
        if ((bs & MotionEvent.BUTTON_TERTIARY) != 0)  mask |= 0x0010;
        return mask;
    }

    private void emitMouseButtonTransitions(int oldMask, int newMask, float gx, float gy) {
        int changed = oldMask ^ newMask;
        if ((changed & 0x0001) != 0) {
            ZumaNativeBridge.nativePointerEventEx((newMask & 0x0001) != 0 ? ACT_L_DOWN : ACT_L_UP, gx, gy, newMask);
        }
        if ((changed & 0x0002) != 0) {
            ZumaNativeBridge.nativePointerEventEx((newMask & 0x0002) != 0 ? ACT_R_DOWN : ACT_R_UP, gx, gy, newMask);
        }
        if ((changed & 0x0010) != 0) {
            ZumaNativeBridge.nativePointerEventEx((newMask & 0x0010) != 0 ? ACT_M_DOWN : ACT_M_UP, gx, gy, newMask);
        }
    }

    private void openExternalUrl(String url) {
        if (url == null) return;
        final String trimmed = url.trim();
        if (!trimmed.startsWith("http://") && !trimmed.startsWith("https://")) return;
        android.util.Log.i("ZuRunner", "Opening external URL: " + trimmed);
        try {
            Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(trimmed));
            intent.addCategory(Intent.CATEGORY_BROWSABLE);
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            startActivity(intent);
        } catch (Throwable primaryErr) {
            try {
                Intent fallback = new Intent(Intent.ACTION_VIEW, Uri.parse(trimmed));
                fallback.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                startActivity(fallback);
            } catch (Throwable err) {
                android.util.Log.w("ZuRunner", "Failed to open external URL: " + trimmed, err);
            }
        }
    }

    private void syncAndroidPointerIcon(boolean force) {
        if (Build.VERSION.SDK_INT < 24 || surfaceView == null || !nativeStarted || !hwPointerActive) {
            return;
        }
        int gen = ZumaNativeBridge.nativeGetCursorGen();
        if (!force && gen == lastCursorGen) {
            return;
        }
        ZumaNativeBridge.nativeGetCursorState(cursorMetaBuf, cursorPixelBuf);
        lastCursorGen = cursorMetaBuf[0];
        int mode = cursorMetaBuf[1];
        int cw = cursorMetaBuf[2];
        int ch = cursorMetaBuf[3];
        int hx = cursorMetaBuf[4];
        int hy = cursorMetaBuf[5];
        try {
            PointerIcon icon;
            if (mode == 5) {
                icon = PointerIcon.getSystemIcon(this, PointerIcon.TYPE_NULL);
            } else if (mode == 4) {
                icon = PointerIcon.getSystemIcon(this, PointerIcon.TYPE_NO_DROP);
            } else if (mode == 1) {
                icon = PointerIcon.getSystemIcon(this, PointerIcon.TYPE_HAND);
            } else if (mode == 2) {
                icon = PointerIcon.getSystemIcon(this, PointerIcon.TYPE_TEXT);
            } else if (mode == 3 && cw > 0 && ch > 0 && cw <= 128 && ch <= 128) {
                Bitmap bmp = Bitmap.createBitmap(cursorPixelBuf, cw, ch, Bitmap.Config.ARGB_8888);
                float gw = Math.max(1.0f, (float) ZumaNativeBridge.nativeGetFrameWidth());
                float gh = Math.max(1.0f, (float) ZumaNativeBridge.nativeGetFrameHeight());
                float s = Math.min(Math.max(1.0f, Math.min(viewW / gw, viewH / gh)), 2.0f);
                int bw = Math.min(128, Math.max(1, Math.round(cw * s)));
                int bh = Math.min(128, Math.max(1, Math.round(ch * s)));
                int shx = Math.max(0, Math.min(bw - 1, Math.round(hx * ((float) bw / cw))));
                int shy = Math.max(0, Math.min(bh - 1, Math.round(hy * ((float) bh / ch))));
                Bitmap scaled = (bw != cw || bh != ch) ? Bitmap.createScaledBitmap(bmp, bw, bh, true) : bmp;
                icon = PointerIcon.create(scaled, shx, shy);
                if (scaled != bmp) bmp.recycle();
            } else {
                icon = PointerIcon.getSystemIcon(this, PointerIcon.TYPE_ARROW);
            }
            surfaceView.setPointerIcon(icon);
        } catch (Throwable ignored) {
        }
    }

    private boolean handleMouseMotionEvent(MotionEvent ev) {
        cancelLongPressTimer();
        flushPendingClickUp();
        releaseTouchDragIfActive();
        lastSingleTapUpMs = 0L;
        if (!hwPointerActive) {
            hwPointerActive = true;
            ZumaNativeBridge.nativeSetHwPointerActive(true);
            syncAndroidPointerIcon(true);
        } else {
            syncAndroidPointerIcon(false);
        }
        if (gestureActive) {
            gestureActive = false;
            maxPointers = 0;
            for (int i = 0; i < MAX_TRACKED_PTRS; i++) anchorValid[i] = false;
        }
        float[] xy = new float[2];
        mapToGame(ev.getX(), ev.getY(), xy);
        lastGx = xy[0];
        lastGy = xy[1];

        int act = ev.getActionMasked();
        int newMask;
        if (act == MotionEvent.ACTION_CANCEL || act == MotionEvent.ACTION_UP) {
            newMask = 0;
        } else if (act == MotionEvent.ACTION_MOVE && ev.getButtonState() == 0 && activeMouseButtons != 0) {
            newMask = activeMouseButtons;
        } else {
            newMask = androidButtonsToWinMask(ev);
        }
        int oldMask = activeMouseButtons;
        activeMouseButtons = newMask;

        ZumaNativeBridge.nativePointerEventEx(ACT_MOVE, lastGx, lastGy, newMask);
        if (oldMask != newMask) {
            emitMouseButtonTransitions(oldMask, newMask, lastGx, lastGy);
        }
        return true;
    }

    private void installTouchControls() {
        final float singleSlop  = Math.max(12.0f, dp(this, 14));
        final float multiSlop   = Math.max(20.0f, dp(this, 24));
        final float dragTapSlop = Math.max(36.0f, dp(this, 36));
        final float[] tmpXY     = new float[2];

        surfaceView.setOnGenericMotionListener(new View.OnGenericMotionListener() {
            @Override
            public boolean onGenericMotion(View v, MotionEvent ev) {
                if (!checkerCompleted) return true;
                if (ev.getActionMasked() == MotionEvent.ACTION_SCROLL) {
                    float[] xy = new float[2];
                    mapToGame(ev.getX(), ev.getY(), xy);
                    float vscroll = ev.getAxisValue(MotionEvent.AXIS_VSCROLL);
                    int delta = Math.round(vscroll * 120.0f);
                    if (delta != 0) {
                        ZumaNativeBridge.nativeMouseWheel(xy[0], xy[1], delta);
                    }
                    return true;
                }
                if (isMouseEvent(ev)) {
                    return handleMouseMotionEvent(ev);
                }
                return false;
            }
        });

        surfaceView.setOnTouchListener(new View.OnTouchListener() {
            @Override
            public boolean onTouch(View v, MotionEvent ev) {
                if (!checkerCompleted) return true;
                if (isMouseEvent(ev)) {
                    return handleMouseMotionEvent(ev);
                }
                int act = ev.getActionMasked();
                long now = SystemClock.uptimeMillis();

                switch (act) {
                    case MotionEvent.ACTION_DOWN: {
                        cancelLongPressTimer();
                        releaseMouseButtonsIfActive();
                        if (hwPointerActive) {
                            hwPointerActive = false;
                            ZumaNativeBridge.nativeSetHwPointerActive(false);
                        }
                        if (lastTextInputActive) {
                            showSoftKeyboard();
                        }
                        for (int i = 0; i < MAX_TRACKED_PTRS; i++) anchorValid[i] = false;
                        int pid = ev.getPointerId(0);
                        float rx = ev.getX(0);
                        float ry = ev.getY(0);
                        if (pid >= 0 && pid < MAX_TRACKED_PTRS) {
                            anchorX[pid] = rx;
                            anchorY[pid] = ry;
                            anchorValid[pid] = true;
                        }
                        mapToGame(rx, ry, tmpXY);
                        lastGx = tmpXY[0];
                        lastGy = tmpXY[1];
                        multiGx = lastGx;
                        multiGy = lastGy;

                        gestureActive = true;
                        maxPointers = 1;
                        singleMoved = false;
                        multiDragged = false;
                        longPressFired = false;
                        gestureStartMs = now;

                        float tdx = rx - lastSingleTapRawX;
                        float tdy = ry - lastSingleTapRawY;
                        boolean startDrag = (lastSingleTapUpMs != 0L)
                                && (now - lastSingleTapUpMs <= TAP_DRAG_WINDOW_MS)
                                && (tdx * tdx + tdy * tdy <= dragTapSlop * dragTapSlop);
                        if (startDrag) {
                            lastSingleTapUpMs = 0L;
                            flushPendingClickUp();
                            touchDragging = true;
                            ZumaNativeBridge.nativePointerEvent(ACT_MOVE, lastGx, lastGy);
                            ZumaNativeBridge.nativePointerEventEx(ACT_L_DOWN, lastGx, lastGy, 0x0001);
                            surfaceView.performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK);
                        } else {
                            touchDragging = false;
                            /* Move/hover ONLY on press-down so user can aim smoothly before release */
                            ZumaNativeBridge.nativePointerEvent(ACT_MOVE, lastGx, lastGy);

                            longPressRunnable = new Runnable() {
                                @Override
                                public void run() {
                                    if (gestureActive && !touchDragging && maxPointers == 1 && !singleMoved && !longPressFired) {
                                        longPressFired = true;
                                        surfaceView.performHapticFeedback(HapticFeedbackConstants.LONG_PRESS);
                                        fireMouseClick(ACT_R_DOWN, ACT_R_UP, lastGx, lastGy);
                                    }
                                }
                            };
                            uiHandler.postDelayed(longPressRunnable, LONG_PRESS_MS);
                        }
                        return true;
                    }

                    case MotionEvent.ACTION_POINTER_DOWN: {
                        if (!gestureActive) return true;
                        cancelLongPressTimer();
                        releaseTouchDragIfActive();
                        lastSingleTapUpMs = 0L;
                        int pcount = ev.getPointerCount();
                        if (pcount > maxPointers) maxPointers = pcount;

                        int idx = ev.getActionIndex();
                        int pid = ev.getPointerId(idx);
                        if (pid >= 0 && pid < MAX_TRACKED_PTRS) {
                            anchorX[pid] = ev.getX(idx);
                            anchorY[pid] = ev.getY(idx);
                            anchorValid[pid] = true;
                        }

                        float sx = 0.0f, sy = 0.0f;
                        for (int i = 0; i < pcount; i++) {
                            sx += ev.getX(i);
                            sy += ev.getY(i);
                        }
                        mapToGame(sx / Math.max(1, pcount), sy / Math.max(1, pcount), tmpXY);
                        lastGx = tmpXY[0];
                        lastGy = tmpXY[1];
                        multiGx = lastGx;
                        multiGy = lastGy;
                        multiLastY = sy / Math.max(1, pcount);
                        multiScrollAccum = 0.0f;
                        ZumaNativeBridge.nativePointerEvent(ACT_MOVE, lastGx, lastGy);

                        if (pcount == 2 && maxPointers == 2 && !multiDragged && !longPressFired) {
                            multiLongPressRunnable = new Runnable() {
                                @Override
                                public void run() {
                                    if (gestureActive && maxPointers == 2 && !multiDragged && !longPressFired) {
                                        longPressFired = true;
                                        surfaceView.performHapticFeedback(HapticFeedbackConstants.LONG_PRESS);
                                        fireMouseClick(ACT_M_DOWN, ACT_M_UP, multiGx, multiGy);
                                    }
                                }
                            };
                            uiHandler.postDelayed(multiLongPressRunnable, LONG_PRESS_MS);
                        }
                        return true;
                    }

                    case MotionEvent.ACTION_MOVE: {
                        if (!gestureActive) return true;
                        int pcount = ev.getPointerCount();
                        if (pcount > maxPointers) maxPointers = pcount;

                        if (touchDragging && pcount == 1 && maxPointers == 1) {
                            mapToGame(ev.getX(0), ev.getY(0), tmpXY);
                            lastGx = tmpXY[0];
                            lastGy = tmpXY[1];
                            ZumaNativeBridge.nativePointerEventEx(ACT_MOVE, lastGx, lastGy, 0x0001);
                            return true;
                        }

                        float sx = 0.0f, sy = 0.0f;
                        for (int i = 0; i < pcount; i++) {
                            float px = ev.getX(i);
                            float py = ev.getY(i);
                            sx += px;
                            sy += py;
                            int pid = ev.getPointerId(i);
                            if (pid >= 0 && pid < MAX_TRACKED_PTRS && anchorValid[pid]) {
                                float dx = px - anchorX[pid];
                                float dy = py - anchorY[pid];
                                float distSq = dx * dx + dy * dy;
                                if (maxPointers == 1 && distSq > singleSlop * singleSlop) {
                                    singleMoved = true;
                                    cancelLongPressTimer();
                                } else if (maxPointers >= 2 && distSq > multiSlop * multiSlop) {
                                    multiDragged = true;
                                    cancelLongPressTimer();
                                }
                            }
                        }
                        mapToGame(sx / Math.max(1, pcount), sy / Math.max(1, pcount), tmpXY);
                        lastGx = tmpXY[0];
                        lastGy = tmpXY[1];
                        if (pcount >= 2) {
                            multiGx = lastGx;
                            multiGy = lastGy;
                        }
                        if (pcount == 2 && maxPointers == 2) {
                            float curAvgY = sy / 2.0f;
                            float dyPx = curAvgY - multiLastY;
                            multiLastY = curAvgY;
                            if (multiDragged && dyPx != 0.0f) {
                                float wheelPerPx = 120.0f / Math.max(16.0f, dp(ZumaRunnerActivity.this, 24));
                                multiScrollAccum += dyPx * wheelPerPx;
                                int wheelDelta = (int) multiScrollAccum;
                                if (Math.abs(wheelDelta) >= 8) {
                                    multiScrollAccum -= wheelDelta;
                                    ZumaNativeBridge.nativeMouseWheel(multiGx, multiGy, wheelDelta);
                                }
                                return true;
                            }
                        }
                        ZumaNativeBridge.nativePointerEvent(ACT_MOVE, lastGx, lastGy);
                        return true;
                    }

                    case MotionEvent.ACTION_POINTER_UP: {
                        if (!gestureActive) return true;
                        cancelLongPressTimer();
                        return true;
                    }

                    case MotionEvent.ACTION_UP: {
                        cancelLongPressTimer();
                        if (!gestureActive) return true;

                        if (touchDragging) {
                            mapToGame(ev.getX(0), ev.getY(0), tmpXY);
                            lastGx = tmpXY[0];
                            lastGy = tmpXY[1];
                            ZumaNativeBridge.nativePointerEventEx(ACT_L_UP, lastGx, lastGy, 0);
                            touchDragging = false;
                            lastSingleTapUpMs = 0L;
                        } else if (!longPressFired) {
                            if (maxPointers == 1) {
                                mapToGame(ev.getX(0), ev.getY(0), tmpXY);
                                lastGx = tmpXY[0];
                                lastGy = tmpXY[1];
                                fireMouseClick(ACT_L_DOWN, ACT_L_UP, lastGx, lastGy);
                                if (!singleMoved && (now - gestureStartMs <= TAP_MAX_DURATION_MS)) {
                                    lastSingleTapUpMs = now;
                                    lastSingleTapRawX = ev.getX(0);
                                    lastSingleTapRawY = ev.getY(0);
                                } else {
                                    lastSingleTapUpMs = 0L;
                                }
                            } else {
                                lastSingleTapUpMs = 0L;
                                if (maxPointers == 2) {
                                    if (!multiDragged && (now - gestureStartMs <= MULTI_TAP_MAX_MS)) {
                                        fireMouseClick(ACT_R_DOWN, ACT_R_UP, multiGx, multiGy);
                                    }
                                } else if (maxPointers >= 3) {
                                    if (!multiDragged && (now - gestureStartMs <= MULTI_TAP_MAX_MS)) {
                                        fireMouseClick(ACT_M_DOWN, ACT_M_UP, multiGx, multiGy);
                                    }
                                }
                            }
                        } else {
                            lastSingleTapUpMs = 0L;
                        }

                        gestureActive = false;
                        maxPointers = 0;
                        for (int i = 0; i < MAX_TRACKED_PTRS; i++) anchorValid[i] = false;
                        return true;
                    }

                    case MotionEvent.ACTION_CANCEL:
                        cancelLongPressTimer();
                        releaseTouchDragIfActive();
                        lastSingleTapUpMs = 0L;
                        gestureActive = false;
                        maxPointers = 0;
                        for (int i = 0; i < MAX_TRACKED_PTRS; i++) anchorValid[i] = false;
                        return true;

                    default:
                        return true;
                }
            }
        });
    }

    private void cancelSystemBarRunnables() {
        if (uiHandler != null) {
            if (rehideSystemBarsRunnable != null) {
                uiHandler.removeCallbacks(rehideSystemBarsRunnable);
                rehideSystemBarsRunnable = null;
            }
            if (stubbornBarCheckRunnable != null) {
                uiHandler.removeCallbacks(stubbornBarCheckRunnable);
                stubbornBarCheckRunnable = null;
            }
        }
    }

    private void quitAppCompletely() {
        if (quitting) return;
        quitting = true;
        cancelLongPressTimer();
        cancelSystemBarRunnables();
        cancelAotTipRotation();
        if (uiHandler != null && statusPoller != null) {
            uiHandler.removeCallbacks(statusPoller);
        }
        final boolean hadNative = nativeStarted;
        nativeStarted = false;
        ZumaNativeBridge.nativeRequestStop();

        try {
            if (Build.VERSION.SDK_INT >= 21) {
                finishAndRemoveTask();
            } else {
                finishAffinity();
            }
        } catch (Throwable ignored) {
            finish();
        }

        Thread watchdog = new Thread(new Runnable() {
            @Override
            public void run() {
                try {
                    Thread.sleep(1200L);
                } catch (InterruptedException ignored) {
                }
                android.os.Process.killProcess(android.os.Process.myPid());
                System.exit(0);
            }
        }, "ZuQuitWatchdog");
        watchdog.setDaemon(true);
        watchdog.start();

        Thread shutdownThread = new Thread(new Runnable() {
            @Override
            public void run() {
                try {
                    if (hadNative) {
                        ZumaNativeBridge.nativeShutdown();
                    } else {
                        ZumaNativeBridge.nativeSurfaceDestroyed();
                    }
                } catch (Throwable ignored) {
                }
                android.os.Process.killProcess(android.os.Process.myPid());
                System.exit(0);
            }
        }, "ZuShutdown");
        shutdownThread.start();
    }

    private void startStatusPolling() {
        statusPoller = new Runnable() {
            @Override
            public void run() {
                if (quitting) return;
                if (nativeStarted) {
                    if (ZumaNativeBridge.nativeHasExited()) {
                        if (ZumaNativeBridge.nativeHasCrashReport()) {
                            hideLoadingStatus();
                            showErrorReportDialog(
                                    ZumaNativeBridge.nativeGetCrashTitle(),
                                    ZumaNativeBridge.nativeGetCrashPath(),
                                    ZumaNativeBridge.nativeGetCrashText());
                            return;
                        }
                        if (ZumaNativeBridge.nativeIsCleanExit()) {
                            quitAppCompletely();
                            return;
                        }
                        String st = ZumaNativeBridge.nativeGetStatus();
                        setLoadingStatus("Error: " + st, false);
                        return;
                    }
                    String openUrl = ZumaNativeBridge.nativePollOpenUrl();
                    if (openUrl != null && !openUrl.isEmpty()) {
                        openExternalUrl(openUrl);
                    }
                    if (hwPointerActive) {
                        syncAndroidPointerIcon(false);
                    }
                    boolean inGameplay = ZumaNativeBridge.nativeIsInGameplay();
                    boolean textActive = !inGameplay && !hwPointerActive && ZumaNativeBridge.nativeIsTextInputActive();
                    if (textActive && !lastTextInputActive) {
                        showSoftKeyboard();
                    } else if (!textActive && (lastTextInputActive || softKeyboardVisible)) {
                        hideSoftKeyboard();
                    }
                    lastTextInputActive = textActive;

                    long frames = ZumaNativeBridge.nativeGetFramesPresented();
                    if (frames > 0) {
                        if (statusContainer.getVisibility() != View.GONE) {
                            hideLoadingStatus();
                        }
                    } else {
                        String st = ZumaNativeBridge.nativeGetStatus();
                        if (st != null && !st.isEmpty()) {
                            statusOverlay.setText(st);
                        }
                    }
                }
                uiHandler.postDelayed(this, 100);
            }
        };
        uiHandler.postDelayed(statusPoller, 200);
    }

    private void initAotTipsDeck(boolean isZuluxer) {
        String tip6Title = isZuluxer ? "LUXOR PYRAMID & 7 COLORS" : "ACHIEVEMENTS & REWARDS";
        String tip6Body  = isZuluxer
                ? "ZuLuxer features a 7-color Luxor sphere set, dynamic Pyramid danger cover, and Spiral Edition progression."
                : "Open the Trophies statue on Main Menu to track 85 achievements, unlock 22 rewards, and export your card.";
        aotTipsDeck = new String[][] {
            { "ANDROID & IOS CONTROLS",    "Long-press (0.4s) or tap with 2 fingers to swap ball. Swipe with 2 fingers to scroll Achievements." },
            { "TOUCH DRAG & MIDDLE CLICK", "Quick double-tap and hold to drag. Long-press with 2 fingers (or 3-finger tap) for Middle-Click." },
            { "BACK BUTTON & PAUSE",       "Press Android Back in-game to pause. Outside gameplay, Back sends ESC to close menus and dialogs." },
            { "SCREEN RECORD & STREAMING", "Android & iOS Game Mode keep audio capture enabled. Avoid swiping the app away during first AOT load." },
            { "MULTIPLATFORM ZULAUNCHER",  "Play Zuma Deluxe on Windows, Linux, macOS, Android & iOS with mods, patches, and cloud updates via ZuLauncher." },
            { tip6Title, tip6Body },
            { "EXTRA ADVENTURE MODES",     "Mods with multiple <StageProgression> entries unlock an Extra Adventure selector automatically." },
            { "COLORBLIND & 3D VISUALS",   "Enable Colorblind symbols and Adaptive 3-D Visual Acceleration in Options for clearer visibility." },
            { "WIDESCREEN & LAYOUT.XML",   "Customize resolutions, HUD positions, and popup coordinates anytime inside properties/layout.xml." },
            { "ZUPATHER MAP MAKER",        "Create custom curves, paths, and stages visually with ZuPather on Windows, Linux, or macOS." },
            { "ISOLATED MOD OVERLAYS",     "ZuLauncher keeps your vanilla Zuma folder clean by loading mods and patches from extras/ overlays." },
            { "DESKTOP SHORTCUTS",         "Space pauses gameplay or swaps in menus. Press F11 to toggle fullscreen with zumadisplay.dll." }
        };
        int n = aotTipsDeck.length;
        aotTipOrder = new int[n];
        for (int i = 0; i < n; i++) aotTipOrder[i] = i;
        java.util.Random rng = new java.util.Random(System.nanoTime());
        /* Shuffle mobile tips (0..3) into front slots so Android users see touch guidance immediately */
        for (int i = 3; i > 0; i--) {
            int j = rng.nextInt(i + 1);
            int tmp = aotTipOrder[i]; aotTipOrder[i] = aotTipOrder[j]; aotTipOrder[j] = tmp;
        }
        for (int i = n - 1; i > 4; i--) {
            int j = 4 + rng.nextInt(i - 3);
            int tmp = aotTipOrder[i]; aotTipOrder[i] = aotTipOrder[j]; aotTipOrder[j] = tmp;
        }
        aotTipPos = 0;
    }

    private void renderAotTip() {
        if (aotTipsDeck == null || aotTipOrder == null || aotTipsDeck.length == 0) return;
        int idx = aotTipOrder[aotTipPos];
        if (aotTipTitleView != null) aotTipTitleView.setText(aotTipsDeck[idx][0]);
        if (aotTipBodyView != null)  aotTipBodyView.setText(aotTipsDeck[idx][1]);
        if (aotTipIdxView != null)   aotTipIdxView.setText((aotTipPos + 1) + "/" + aotTipsDeck.length);
    }

    private void stepAotTip(int delta) {
        if (aotTipsDeck == null || aotTipsDeck.length == 0) return;
        aotTipPos = (aotTipPos + delta) % aotTipsDeck.length;
        if (aotTipPos < 0) aotTipPos += aotTipsDeck.length;
        renderAotTip();
        scheduleAotTipRotation();
    }

    private void cancelAotTipRotation() {
        if (uiHandler != null && aotTipRotator != null) {
            uiHandler.removeCallbacks(aotTipRotator);
        }
    }

    private void scheduleAotTipRotation() {
        cancelAotTipRotation();
        if (uiHandler == null || aotTipCard == null || aotTipCard.getVisibility() != View.VISIBLE) return;
        if (aotTipRotator == null) {
            aotTipRotator = new Runnable() {
                @Override
                public void run() {
                    if (quitting || aotTipCard == null || aotTipCard.getVisibility() != View.VISIBLE) return;
                    aotTipPos = (aotTipPos + 1) % aotTipsDeck.length;
                    renderAotTip();
                    if (uiHandler != null) uiHandler.postDelayed(this, 7000L);
                }
            };
        }
        uiHandler.postDelayed(aotTipRotator, 7000L);
    }

    private void setLoadingStatus(String msg, boolean showTips) {
        if (statusOverlay != null && msg != null) statusOverlay.setText(msg);
        if (statusContainer != null) statusContainer.setVisibility(View.VISIBLE);
        if (statusOverlay != null) statusOverlay.setVisibility(View.VISIBLE);
        if (aotTipCard != null) {
            if (showTips) {
                renderAotTip();
                aotTipCard.setVisibility(View.VISIBLE);
                scheduleAotTipRotation();
            } else {
                cancelAotTipRotation();
                aotTipCard.setVisibility(View.GONE);
            }
        }
    }

    private void hideLoadingStatus() {
        cancelAotTipRotation();
        if (aotTipCard != null) aotTipCard.setVisibility(View.GONE);
        if (statusOverlay != null) statusOverlay.setVisibility(View.GONE);
        if (statusContainer != null) statusContainer.setVisibility(View.GONE);
    }

    private LinearLayout buildStatusOverlayContainer(boolean isZuluxer) {
        initAotTipsDeck(isZuluxer);
        float dens = getResources().getDisplayMetrics().density;
        int dp = (int) (dens + 0.5f);
        if (dp < 1) dp = 1;

        statusContainer = new LinearLayout(this);
        statusContainer.setOrientation(LinearLayout.VERTICAL);
        statusContainer.setGravity(Gravity.CENTER_HORIZONTAL);

        statusOverlay = new TextView(this);
        statusOverlay.setText("Loading Zuma Deluxe...");
        statusOverlay.setTextColor(0xFFE8EAED);
        android.graphics.drawable.GradientDrawable stBg = new android.graphics.drawable.GradientDrawable();
        stBg.setColor(0xD8161C14);
        stBg.setCornerRadius(6 * dens);
        stBg.setStroke(Math.max(1, (int)(1.2f * dens)), 0xFF7D7440);
        statusOverlay.setBackground(stBg);
        statusOverlay.setPadding(18 * dp, 10 * dp, 18 * dp, 10 * dp);
        statusOverlay.setTextSize(15.0f);
        statusOverlay.setGravity(Gravity.CENTER);
        statusContainer.addView(statusOverlay, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT));

        aotTipCard = new LinearLayout(this);
        aotTipCard.setOrientation(LinearLayout.VERTICAL);
        android.graphics.drawable.GradientDrawable cardBg = new android.graphics.drawable.GradientDrawable();
        cardBg.setColor(0xE81E2B19);
        cardBg.setCornerRadius(8 * dens);
        cardBg.setStroke(Math.max(1, (int)(1.5f * dens)), 0xFFC8AD55);
        aotTipCard.setBackground(cardBg);
        aotTipCard.setPadding(14 * dp, 10 * dp, 14 * dp, 10 * dp);
        aotTipCard.setVisibility(View.GONE);

        LinearLayout hdr = new LinearLayout(this);
        hdr.setOrientation(LinearLayout.HORIZONTAL);
        hdr.setGravity(Gravity.CENTER_VERTICAL);
        aotTipTitleView = new TextView(this);
        aotTipTitleView.setTextColor(0xFFFFE14D);
        aotTipTitleView.setTextSize(12.5f);
        aotTipTitleView.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        hdr.addView(aotTipTitleView, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.0f));

        aotTipIdxView = new TextView(this);
        aotTipIdxView.setTextColor(0xFFD8E2B8);
        aotTipIdxView.setTextSize(11.0f);
        aotTipIdxView.setPadding(6 * dp, 0, 8 * dp, 0);
        hdr.addView(aotTipIdxView);

        TextView prevBtn = new TextView(this);
        prevBtn.setText("<");
        prevBtn.setTextColor(0xFFD5E520);
        prevBtn.setTextSize(13.0f);
        prevBtn.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        prevBtn.setGravity(Gravity.CENTER);
        android.graphics.drawable.GradientDrawable btnBg = new android.graphics.drawable.GradientDrawable();
        btnBg.setColor(0xFF396127);
        btnBg.setCornerRadius(4 * dens);
        btnBg.setStroke(Math.max(1, dp), 0xFF9EB37E);
        prevBtn.setBackground(btnBg);
        prevBtn.setPadding(10 * dp, 2 * dp, 10 * dp, 2 * dp);
        prevBtn.setOnClickListener(v -> stepAotTip(-1));
        LinearLayout.LayoutParams pLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        pLp.rightMargin = 6 * dp;
        hdr.addView(prevBtn, pLp);

        TextView nextBtn = new TextView(this);
        nextBtn.setText(">");
        nextBtn.setTextColor(0xFFD5E520);
        nextBtn.setTextSize(13.0f);
        nextBtn.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        nextBtn.setGravity(Gravity.CENTER);
        android.graphics.drawable.GradientDrawable btnBg2 = new android.graphics.drawable.GradientDrawable();
        btnBg2.setColor(0xFF396127);
        btnBg2.setCornerRadius(4 * dens);
        btnBg2.setStroke(Math.max(1, dp), 0xFF9EB37E);
        nextBtn.setBackground(btnBg2);
        nextBtn.setPadding(10 * dp, 2 * dp, 10 * dp, 2 * dp);
        nextBtn.setOnClickListener(v -> stepAotTip(1));
        hdr.addView(nextBtn);
        aotTipCard.addView(hdr);

        View div = new View(this);
        div.setBackgroundColor(0x88C8AD55);
        LinearLayout.LayoutParams dLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, Math.max(1, dp));
        dLp.topMargin = 5 * dp;
        dLp.bottomMargin = 6 * dp;
        aotTipCard.addView(div, dLp);

        aotTipBodyView = new TextView(this);
        aotTipBodyView.setTextColor(0xFFF4F6E8);
        aotTipBodyView.setTextSize(12.5f);
        aotTipBodyView.setLineSpacing(2 * dens, 1.0f);
        aotTipCard.addView(aotTipBodyView);

        int cardW = Math.min((int)(420 * dens), Math.max((int)(280 * dens), getResources().getDisplayMetrics().widthPixels - 48 * dp));
        LinearLayout.LayoutParams cLp = new LinearLayout.LayoutParams(cardW, LinearLayout.LayoutParams.WRAP_CONTENT);
        cLp.topMargin = 12 * dp;
        statusContainer.addView(aotTipCard, cLp);
        renderAotTip();
        return statusContainer;
    }

    @Override
    protected void onDestroy() {
        cancelLongPressTimer();
        cancelSystemBarRunnables();
        if (uiHandler != null && statusPoller != null) {
            uiHandler.removeCallbacks(statusPoller);
        }
        ZumaNativeBridge.nativeCompleteSaveFileDialog("");
        ZumaNativeBridge.nativeSetActivityHost(null);
        if (isFinishing() && !quitting) {
            quitAppCompletely();
        }
        super.onDestroy();
    }

    private String getAppDisplayLabel() {
        try {
            CharSequence lbl = getApplicationInfo().loadLabel(getPackageManager());
            if (lbl != null) {
                String s = lbl.toString().trim();
                if (!s.isEmpty()) return s;
            }
        } catch (Exception ignored) {
        }
        return "Zuma Deluxe";
    }

    private boolean hasStoragePermission() {
        if (Build.VERSION.SDK_INT >= 30) {
            return Environment.isExternalStorageManager();
        }
        return checkSelfPermission(android.Manifest.permission.READ_EXTERNAL_STORAGE)
                    == android.content.pm.PackageManager.PERMISSION_GRANTED
            && checkSelfPermission(android.Manifest.permission.WRITE_EXTERNAL_STORAGE)
                    == android.content.pm.PackageManager.PERMISSION_GRANTED;
    }

    private boolean hasValidZumaFolder() {
        if (!hasStoragePermission()) return false;
        File dir = new File(gameDir);
        File exe = resolveChildCaseInsensitive(dir, "Zuma.exe");
        return (exe != null && exe.isFile());
    }

    private void requestMaxDisplayRefreshRate() {
        try {
            Display d = getWindowManager().getDefaultDisplay();
            if (d == null) return;
            float curHz = d.getRefreshRate();
            if (curHz >= 30.0f) {
                ZumaNativeBridge.nativeSetDisplayRefreshRate(curHz);
            }
        } catch (Throwable ignored) {
        }
    }

    private void scheduleRehideSystemBars() {
        if (uiHandler == null || !checkerCompleted || softKeyboardVisible) return;
        if (rehideSystemBarsRunnable != null) {
            uiHandler.removeCallbacks(rehideSystemBarsRunnable);
        }
        rehideSystemBarsRunnable = new Runnable() {
            @Override
            public void run() {
                rehideSystemBarsRunnable = null;
                if (!quitting && checkerCompleted && !softKeyboardVisible) {
                    applyImmersiveSystemUi();
                }
            }
        };
        uiHandler.postDelayed(rehideSystemBarsRunnable, 1200L);
    }

    private void scheduleStubbornBarCheck() {
        if (uiHandler == null || !checkerCompleted || softKeyboardVisible) return;
        if (stubbornBarCheckRunnable != null) {
            uiHandler.removeCallbacks(stubbornBarCheckRunnable);
        }
        stubbornBarCheckRunnable = new Runnable() {
            @Override
            public void run() {
                stubbornBarCheckRunnable = null;
                updateStubbornBarPadding();
            }
        };
        uiHandler.postDelayed(stubbornBarCheckRunnable, 1600L);
    }

    private void updateStubbornBarPadding() {
        if (Build.VERSION.SDK_INT < 30 || !checkerCompleted || softKeyboardVisible || rootLayout == null) {
            return;
        }
        try {
            WindowInsets wi = rootLayout.getRootWindowInsets();
            if (wi == null) return;
            boolean stuck = wi.isVisible(WindowInsets.Type.statusBars())
                    || wi.isVisible(WindowInsets.Type.navigationBars());
            Insets target = stuck
                    ? wi.getInsets(WindowInsets.Type.statusBars()
                            | WindowInsets.Type.navigationBars()
                            | WindowInsets.Type.captionBar())
                    : wi.getInsets(WindowInsets.Type.captionBar());
            if (rootLayout.getPaddingLeft() != target.left
                    || rootLayout.getPaddingTop() != target.top
                    || rootLayout.getPaddingRight() != target.right
                    || rootLayout.getPaddingBottom() != target.bottom) {
                rootLayout.setPadding(target.left, target.top, target.right, target.bottom);
            }
        } catch (Throwable ignored) {
        }
    }

    private void installSystemBarInsetProtection() {
        if (rootLayout == null) return;
        rootLayout.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
            @Override
            public WindowInsets onApplyWindowInsets(View v, WindowInsets insets) {
                if (!checkerCompleted) {
                    if (v.getPaddingLeft() != 0 || v.getPaddingTop() != 0
                            || v.getPaddingRight() != 0 || v.getPaddingBottom() != 0) {
                        v.setPadding(0, 0, 0, 0);
                    }
                    return insets;
                }
                if (Build.VERSION.SDK_INT >= 30) {
                    Insets cap = insets.getInsets(WindowInsets.Type.captionBar());
                    boolean inMultiWin = isInMultiWindowMode();
                    boolean barsVisible = insets.isVisible(WindowInsets.Type.statusBars())
                            || insets.isVisible(WindowInsets.Type.navigationBars());
                    if (inMultiWin) {
                        cancelSystemBarRunnables();
                        Insets sys = insets.getInsets(
                                WindowInsets.Type.systemBars() | WindowInsets.Type.captionBar());
                        v.setPadding(sys.left, sys.top, sys.right, sys.bottom);
                    } else if (!barsVisible) {
                        cancelSystemBarRunnables();
                        v.setPadding(cap.left, cap.top, cap.right, cap.bottom);
                    } else if (!softKeyboardVisible) {
                        scheduleRehideSystemBars();
                        scheduleStubbornBarCheck();
                    }
                }
                return insets;
            }
        });
        if (Build.VERSION.SDK_INT < 30) {
            try {
                View decor = getWindow().getDecorView();
                if (decor != null) {
                    decor.setOnSystemUiVisibilityChangeListener(new View.OnSystemUiVisibilityChangeListener() {
                        @Override
                        public void onSystemUiVisibilityChange(int visibility) {
                            if ((visibility & View.SYSTEM_UI_FLAG_FULLSCREEN) == 0
                                    && checkerCompleted && !softKeyboardVisible) {
                                scheduleRehideSystemBars();
                            }
                        }
                    });
                }
            } catch (Throwable ignored) {
            }
        }
    }

    private void applyImmersiveSystemUi() {
        try {
            if (Build.VERSION.SDK_INT >= 28) {
                WindowManager.LayoutParams wlp = getWindow().getAttributes();
                if (wlp != null && wlp.layoutInDisplayCutoutMode
                        != WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES) {
                    wlp.layoutInDisplayCutoutMode =
                            WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
                    getWindow().setAttributes(wlp);
                }
            }
            if (Build.VERSION.SDK_INT >= 30) {
                getWindow().setDecorFitsSystemWindows(false);
                WindowInsetsController ctrl = getWindow().getInsetsController();
                if (ctrl != null) {
                    ctrl.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
                    ctrl.setSystemBarsBehavior(
                            WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                }
            } else {
                View decor = getWindow().getDecorView();
                if (decor != null) {
                    decor.setSystemUiVisibility(
                            View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                            | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                            | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                            | View.SYSTEM_UI_FLAG_FULLSCREEN
                            | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
                }
            }
            if (checkerCompleted && !softKeyboardVisible) {
                scheduleStubbornBarCheck();
            }
        } catch (Throwable ignored) {
        }
    }

    private void enterGameplayFullscreen() {
        requestMaxDisplayRefreshRate();
        applyImmersiveSystemUi();
    }

    private void loadLaunchConfig() {
        Map<String, String> cfg = new HashMap<>();
        try (BufferedReader br = new BufferedReader(new InputStreamReader(
                getAssets().open("zc_launch_config.txt"), StandardCharsets.UTF_8))) {
            String line;
            while ((line = br.readLine()) != null) {
                int eq = line.indexOf('=');
                if (eq > 0) {
                    cfg.put(line.substring(0, eq).trim(), line.substring(eq + 1).trim());
                }
            }
        } catch (Exception ignored) {
        }
        File dynamicCfg = new File(getFilesDir(), "zc_launch_config.txt");
        if (dynamicCfg.isFile()) {
            try (BufferedReader br = new BufferedReader(new InputStreamReader(
                    new FileInputStream(dynamicCfg), StandardCharsets.UTF_8))) {
                String line;
                while ((line = br.readLine()) != null) {
                    int eq = line.indexOf('=');
                    if (eq > 0) {
                        cfg.put(line.substring(0, eq).trim(), line.substring(eq + 1).trim());
                    }
                }
            } catch (Exception ignored) {
            }
        }
        Intent launchIntent = getIntent();
        if (launchIntent != null) {
            String igd = launchIntent.getStringExtra(EXTRA_GAME_DIR);
            if (igd != null && !igd.trim().isEmpty()) cfg.put("game_dir", igd.trim());
            String imd = launchIntent.getStringExtra(EXTRA_MODE);
            if (imd != null && !imd.trim().isEmpty()) cfg.put("mode", imd.trim());
            String ied = launchIntent.getStringExtra(EXTRA_EDITION);
            if (ied != null && !ied.trim().isEmpty()) cfg.put("edition", ied.trim());
        }
        if (cfg.containsKey("game_dir") && !cfg.get("game_dir").isEmpty()) {
            defaultGameDir = cfg.get("game_dir");
        }
        if (defaultGameDir == null || defaultGameDir.isEmpty()) {
            File ext = getExternalFilesDir(null);
            if (ext == null) ext = getFilesDir();
            if (ext != null) ext.mkdirs();
            defaultGameDir = (ext != null) ? ext.getAbsolutePath() : "";
        }
        if ("lite".equalsIgnoreCase(cfg.get("edition")) || getPackageName().endsWith(".lite")) {
            editionLite = 1;
        }
        if ("patch_only".equalsIgnoreCase(cfg.get("mode"))) {
            fullGameMode = 0;
        }
        try {
            if (cfg.containsKey("width")) defaultCfgWidth = Math.max(320, Integer.parseInt(cfg.get("width")));
            if (cfg.containsKey("height")) defaultCfgHeight = Math.max(240, Integer.parseInt(cfg.get("height")));
        } catch (Exception ignored) {
        }
        cfgWidth = defaultCfgWidth;
        cfgHeight = defaultCfgHeight;

        SharedPreferences prefs = getSharedPreferences(PREFS_NAME, MODE_PRIVATE);
        String lastDef = prefs.getString(KEY_LAST_DEF_DIR, "");
        if (!defaultGameDir.equals(lastDef)) {
            prefs.edit()
                    .putString(KEY_LAST_DEF_DIR, defaultGameDir)
                    .remove(KEY_CUSTOM_DIR)
                    .apply();
            gameDir = defaultGameDir;
        } else {
            String custom = prefs.getString(KEY_CUSTOM_DIR, "");
            gameDir = (!custom.isEmpty()) ? custom : defaultGameDir;
        }
        detectedAspect = describeAspectRatio(cfgWidth, cfgHeight);
    }

    private void setCustomGameDir(String newDir) {
        if (newDir == null) return;
        String clean = newDir.trim();
        while (clean.length() > 1 && clean.endsWith("/")) {
            clean = clean.substring(0, clean.length() - 1);
        }
        if (clean.isEmpty()) return;
        gameDir = clean;
        currentModules = null;
        currentModulesDir = "";
        SharedPreferences.Editor ed = getSharedPreferences(PREFS_NAME, MODE_PRIVATE).edit();
        ed.putString(KEY_LAST_DEF_DIR, defaultGameDir);
        if (clean.equals(defaultGameDir)) {
            ed.remove(KEY_CUSTOM_DIR);
        } else {
            ed.putString(KEY_CUSTOM_DIR, clean);
        }
        ed.apply();
        if (!checkerCompleted) {
            showOrRefreshModuleChecker();
        }
    }

    private void resetGameDirToDefault() {
        setCustomGameDir(defaultGameDir);
    }

    private static String describeAspectRatio(int w, int h) {
        if (w * 3 == h * 4) {
            if (w == 640 && h == 480) return "4:3 (VGA Standard)";
            if (w == 800 && h == 600) return "4:3 (SVGA Standard)";
            return "4:3 Standard";
        }
        if (w * 9 == h * 16) return "16:9 (Widescreen)";
        if (w * 10 == h * 16) return "16:10 (Wide)";
        if (w * 4 == h * 5) return "5:4 (Standard)";
        if (w * 9 == h * 21) return "21:9 (Ultrawide)";
        float r = (float) w / (float) Math.max(1, h);
        return String.format(Locale.US, "%.2f:1 (Custom)", r);
    }

    private static File resolveChildCaseInsensitive(File dir, String childName) {
        if (dir == null || !dir.isDirectory()) return null;
        File direct = new File(dir, childName);
        if (direct.exists()) return direct;
        File[] list = dir.listFiles();
        if (list != null) {
            for (File f : list) {
                if (f.getName().equalsIgnoreCase(childName)) return f;
            }
        }
        return null;
    }

    private static String readSmallFileUtf8(File f) {
        if (f == null || !f.isFile() || f.length() <= 0 || f.length() > 131072) return "";
        try (FileInputStream fis = new FileInputStream(f)) {
            byte[] data = new byte[(int) f.length()];
            int total = 0;
            while (total < data.length) {
                int n = fis.read(data, total, data.length - total);
                if (n <= 0) break;
                total += n;
            }
            return new String(data, 0, total, StandardCharsets.UTF_8);
        } catch (Exception e) {
            return "";
        }
    }

    private static String extractUtf16KeyVal(byte[] blob, String key) {
        try {
            byte[] keyBytes = key.getBytes(StandardCharsets.UTF_16LE);
            outer:
            for (int i = 0; i + keyBytes.length + 6 < blob.length; i += 2) {
                for (int j = 0; j < keyBytes.length; j++) {
                    if (blob[i + j] != keyBytes[j]) continue outer;
                }
                if (blob[i + keyBytes.length] != 0 || blob[i + keyBytes.length + 1] != 0) continue;
                int valStart = (i + keyBytes.length + 2 + 3) & ~3;
                while (valStart + 2 < blob.length &&
                       blob[valStart] == 0 && blob[valStart + 1] == 0) {
                    valStart += 2;
                }
                int end = valStart;
                while (end + 1 < blob.length) {
                    int ch = (blob[end] & 0xFF) | ((blob[end + 1] & 0xFF) << 8);
                    if (ch == 0) break;
                    end += 2;
                }
                if (end > valStart && (end - valStart) < 256) {
                    String v = new String(blob, valStart, end - valStart, StandardCharsets.UTF_16LE).trim();
                    if (!v.isEmpty()) return v;
                }
            }
        } catch (Exception ignored) {
        }
        return "";
    }

    private static long findPopCapInnerPeOffset(RandomAccessFile raf) {
        try {
            long fileLen = raf.length();
            if (fileLen < 0x1000L) return 0L;
            raf.seek(0L);
            byte[] dos = new byte[64];
            if (raf.read(dos) != 64 || dos[0] != 'M' || dos[1] != 'Z') return 0L;
            int lfanew = ByteBuffer.wrap(dos).order(ByteOrder.LITTLE_ENDIAN).getInt(0x3C);
            if (lfanew <= 0 || lfanew + 24L >= fileLen) return 0L;
            raf.seek(lfanew);
            byte[] ntHdr = new byte[24];
            if (raf.read(ntHdr) != 24) return 0L;
            ByteBuffer ntBb = ByteBuffer.wrap(ntHdr).order(ByteOrder.LITTLE_ENDIAN);
            if (ntBb.getInt(0) != 0x00004550) return 0L;
            int numSec = ntBb.getShort(6) & 0xFFFF;
            int optSize = ntBb.getShort(20) & 0xFFFF;
            long secStart = (long) lfanew + 24L + optSize;
            long maxRawEnd = 0L;
            byte[] secBuf = new byte[40];
            for (int i = 0; i < numSec; i++) {
                if (secStart + (long) i * 40L + 40L > fileLen) break;
                raf.seek(secStart + (long) i * 40L);
                if (raf.read(secBuf) < 40) break;
                ByteBuffer sb = ByteBuffer.wrap(secBuf).order(ByteOrder.LITTLE_ENDIAN);
                long rawSz = sb.getInt(16) & 0xFFFFFFFFL;
                long rawPtr = sb.getInt(20) & 0xFFFFFFFFL;
                if (rawPtr > 0L && rawSz > 0L && rawPtr + rawSz > maxRawEnd) {
                    maxRawEnd = rawPtr + rawSz;
                }
            }
            if (maxRawEnd == 0L || maxRawEnd + 0x200L >= fileLen) return 0L;
            int winLen = (int) Math.min(0x4600L, fileLen - maxRawEnd);
            if (winLen < 0x40) return 0L;
            byte[] win = new byte[winLen];
            raf.seek(maxRawEnd);
            int got = raf.read(win);
            if (got < 0x40) return 0L;
            byte[] magic = "!popcapdrmprotect!".getBytes(StandardCharsets.US_ASCII);
            int markerOff = -1;
            int lim = Math.min(0x4000, got - magic.length);
            for (int i = 0; i <= lim; i++) {
                if (win[i] == magic[0]) {
                    boolean match = true;
                    for (int j = 1; j < magic.length; j++) {
                        if (win[i + j] != magic[j]) { match = false; break; }
                    }
                    if (match) { markerOff = i; break; }
                }
            }
            if (markerOff < 0) return 0L;
            int scanLo = markerOff + magic.length;
            int scanHi = Math.min(markerOff + 0x600, got - 0x40);
            for (int cand = scanLo; cand <= scanHi; cand++) {
                if (win[cand] != 'M' || win[cand + 1] != 'Z') continue;
                int ilfa = ByteBuffer.wrap(win, cand + 0x3C, 4).order(ByteOrder.LITTLE_ENDIAN).getInt();
                if (ilfa < 0x40 || ilfa > 0x400) continue;
                long ntOff = maxRawEnd + cand + ilfa;
                if (ntOff + 28L > fileLen) continue;
                byte[] intHdr = new byte[28];
                raf.seek(ntOff);
                if (raf.read(intHdr) != 28) continue;
                ByteBuffer ib = ByteBuffer.wrap(intHdr).order(ByteOrder.LITTLE_ENDIAN);
                if (ib.getInt(0) == 0x00004550
                        && (ib.getShort(4) & 0xFFFF) == 0x014C
                        && (ib.getShort(24) & 0xFFFF) == 0x010B) {
                    return maxRawEnd + cand;
                }
            }
        } catch (Exception ignored) {
        }
        return 0L;
    }

    private void detectGameMetadataAndResolution() {
        peProduct = "Zuma Deluxe";
        pePublisher = "";
        peVersion = "1.0.0.1";
        peSpecialBuild = "";
        cfgWidth = defaultCfgWidth;
        cfgHeight = defaultCfgHeight;
        detectedHasZres = false;

        File root = new File(gameDir);
        File exeFile = hasStoragePermission() ? resolveChildCaseInsensitive(root, "Zuma.exe") : null;
        peTargetPath = (exeFile != null) ? exeFile.getName() : "Zuma.exe";

        String peCompany = "";
        if (exeFile != null && exeFile.isFile()) {
            try (RandomAccessFile raf = new RandomAccessFile(exeFile, "r")) {
                long peBase = findPopCapInnerPeOffset(raf);
                byte[] dos = new byte[64];
                raf.seek(peBase);
                if (raf.read(dos) == 64 && dos[0] == 'M' && dos[1] == 'Z') {
                    ByteBuffer bb = ByteBuffer.wrap(dos).order(ByteOrder.LITTLE_ENDIAN);
                    int lfanew = bb.getInt(0x3C);
                    if (lfanew > 0 && peBase + lfanew + 24 < raf.length()) {
                        byte[] ntHdr = new byte[24];
                        raf.seek(peBase + lfanew);
                        if (raf.read(ntHdr) == 24) {
                            ByteBuffer ntBb = ByteBuffer.wrap(ntHdr).order(ByteOrder.LITTLE_ENDIAN);
                            if (ntBb.getInt(0) == 0x00004550) {
                                int numSec = ntBb.getShort(6) & 0xFFFF;
                                int optSize = ntBb.getShort(20) & 0xFFFF;
                                long secStart = peBase + (long) lfanew + 24L + optSize;

                                int rsrcVa = 0, rsrcRaw = 0, rsrcSz = 0;
                                byte[] secBuf = new byte[40];
                                for (int i = 0; i < numSec; i++) {
                                    if (secStart + (long) i * 40L + 40L > raf.length()) break;
                                    raf.seek(secStart + (long) i * 40L);
                                    if (raf.read(secBuf) < 40) break;
                                    ByteBuffer sb = ByteBuffer.wrap(secBuf).order(ByteOrder.LITTLE_ENDIAN);
                                    int vsz = sb.getInt(8);
                                    int va  = sb.getInt(12);
                                    int rawSz = sb.getInt(16);
                                    int rawPtr = sb.getInt(20);
                                    String name = new String(secBuf, 0, 8, StandardCharsets.US_ASCII);
                                    int nul = name.indexOf('\0');
                                    if (nul >= 0) name = name.substring(0, nul);

                                    if (".zdata".equals(name) && rawSz >= 0x1850 && rawPtr > 0) {
                                        byte[] zblk = new byte[0x50];
                                        raf.seek(peBase + (long) rawPtr + 0x1800L);
                                        if (raf.read(zblk) == 0x50) {
                                            ByteBuffer zb = ByteBuffer.wrap(zblk).order(ByteOrder.LITTLE_ENDIAN);
                                            if (zb.getInt(0) == ZRES_MAGIC) {
                                                detectedHasZres = true;
                                                int w = zb.getInt(0x48);
                                                int h = zb.getInt(0x4C);
                                                if (w >= 480 && h >= 320) {
                                                    cfgWidth = w;
                                                    cfgHeight = h;
                                                }
                                            }
                                        }
                                    } else if (".zres".equals(name) && rawSz >= 0x50 && rawPtr > 0) {
                                        detectedHasZres = true;
                                        byte[] zblk = new byte[0x50];
                                        raf.seek(peBase + rawPtr);
                                        if (raf.read(zblk) == 0x50) {
                                            ByteBuffer zb = ByteBuffer.wrap(zblk).order(ByteOrder.LITTLE_ENDIAN);
                                            if (zb.getInt(0) == ZRES_MAGIC) {
                                                int w = zb.getInt(0x48);
                                                int h = zb.getInt(0x4C);
                                                if (w >= 480 && h >= 320) {
                                                    cfgWidth = w;
                                                    cfgHeight = h;
                                                }
                                            }
                                        }
                                    } else if (".rsrc".equals(name) && rawPtr > 0 && rawSz > 0) {
                                        rsrcVa = va;
                                        rsrcRaw = rawPtr;
                                        rsrcSz = rawSz;
                                    }
                                }

                                if (rsrcRaw > 0 && rsrcSz >= 64) {
                                    int readLen = Math.min(rsrcSz, 256 * 1024);
                                    byte[] rsrc = new byte[readLen];
                                    raf.seek(peBase + rsrcRaw);
                                    int got = raf.read(rsrc);
                                    if (got > 64) {
                                        ByteBuffer rb = ByteBuffer.wrap(rsrc, 0, got).order(ByteOrder.LITTLE_ENDIAN);
                                        int verOff = findRsrcVersionOffset(rb, got, rsrcVa);
                                        if (verOff > 0 && verOff + 64 < got) {
                                            int sliceLen = Math.min(got - verOff, 4096);
                                            byte[] verSlice = new byte[sliceLen];
                                            System.arraycopy(rsrc, verOff, verSlice, 0, sliceLen);

                                            /* Parse VS_FIXEDFILEINFO signature 0xFEEF04BD */
                                            for (int k = 0; k + 20 < sliceLen; k += 2) {
                                                int sig = ByteBuffer.wrap(verSlice, k, 4).order(ByteOrder.LITTLE_ENDIAN).getInt();
                                                if (sig == 0xFEEF04BD && k + 20 <= sliceLen) {
                                                    ByteBuffer fb = ByteBuffer.wrap(verSlice, k, 20).order(ByteOrder.LITTLE_ENDIAN);
                                                    int ms = fb.getInt(8);
                                                    int ls = fb.getInt(12);
                                                    peVersion = String.format(Locale.US, "%d.%d.%d.%d",
                                                            (ms >>> 16) & 0xFFFF, ms & 0xFFFF,
                                                            (ls >>> 16) & 0xFFFF, ls & 0xFFFF);
                                                    break;
                                                }
                                            }
                                            String pn = extractUtf16KeyVal(verSlice, "ProductName");
                                            String fv = extractUtf16KeyVal(verSlice, "FileVersion");
                                            String cn = extractUtf16KeyVal(verSlice, "CompanyName");
                                            String sbStr = extractUtf16KeyVal(verSlice, "SpecialBuild");
                                            if (!pn.isEmpty()) peProduct = pn;
                                            if (!fv.isEmpty()) peVersion = fv;
                                            if (!cn.isEmpty()) peCompany = cn;
                                            if (!sbStr.isEmpty()) peSpecialBuild = sbStr;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            } catch (Exception ignored) {
            }
        }
        detectedAspect = describeAspectRatio(cfgWidth, cfgHeight);

        /* Normalize Version string matching Windows LoadZumaMetadata() */
        peVersion = peVersion.replace(',', '.').replace(" ", "");
        if (peVersion.isEmpty()) peVersion = "1.0.0.1";

        /* 1. Publisher resolution: strictly from PE CompanyName with honest fallback */
        if (!peCompany.isEmpty() && !"N/A".equals(peCompany)) {
            pePublisher = peCompany;
        } else {
            pePublisher = "PopCap Games, Inc. (detected)";
        }

        /* 2. Special Build / Distributor resolution (strict PE first, then launch.ini / partner.xml fallback) */
        if (peSpecialBuild.isEmpty() || "None".equals(peSpecialBuild)) {
            String sbDetected = "";
            if (hasStoragePermission()) {
                String launchIni = readSmallFileUtf8(resolveChildCaseInsensitive(root, "launch.ini"));
                if (launchIni.contains("RealArcade=Yes") || launchIni.toLowerCase(Locale.US).contains("realarcade=yes")) {
                    sbDetected = "Presented by RealArcade (launch.ini)";
                }
                if (sbDetected.isEmpty()) {
                    File props = resolveChildCaseInsensitive(root, "properties");
                    String partner = readSmallFileUtf8(resolveChildCaseInsensitive(props, "partner.xml")).toLowerCase(Locale.US);
                    if (partner.contains("real.com")) {
                        sbDetected = "Presented by RealArcade (partner.xml)";
                    } else if (partner.contains("gamehouse.com")) {
                        sbDetected = "Presented by GameHouse (partner.xml)";
                    } else if (partner.contains("zone.msn.com") || partner.contains("msn.com")) {
                        sbDetected = "Presented by MSN Games (partner.xml)";
                    } else if (partner.contains("shockwave.com")) {
                        sbDetected = "Presented by Shockwave (partner.xml)";
                    } else if (partner.contains("bigfish")) {
                        sbDetected = "Presented by Big Fish Games (partner.xml)";
                    }
                }
            }
            peSpecialBuild = !sbDetected.isEmpty() ? sbDetected : "None detected";
        }
    }

    private static int findRsrcVersionOffset(ByteBuffer rb, int len, int rsrcVa) {
        if (len < 16) return -1;
        int nNamed = rb.getShort(12) & 0xFFFF;
        int nId    = rb.getShort(14) & 0xFFFF;
        int off = 16 + nNamed * 8;
        for (int i = 0; i < nId && off + 8 <= len; i++, off += 8) {
            int id = rb.getInt(off);
            int child = rb.getInt(off + 4);
            if (id == 16 && (child & 0x80000000) != 0) { /* RT_VERSION = 16 */
                int d1 = child & 0x7FFFFFFF;
                if (d1 + 24 > len) return -1;
                int c2 = rb.getInt(d1 + 20);
                if ((c2 & 0x80000000) == 0) return -1;
                int d2 = c2 & 0x7FFFFFFF;
                if (d2 + 24 > len) return -1;
                int c3 = rb.getInt(d2 + 20);
                if ((c3 & 0x80000000) != 0) return -1;
                if (c3 + 16 > len) return -1;
                int dataRva = rb.getInt(c3);
                int rsrcOff = dataRva - rsrcVa;
                return (rsrcOff >= 0 && rsrcOff < len) ? rsrcOff : -1;
            }
        }
        return -1;
    }

    private File resolveConfInfFile(boolean ensureParent) {
        File root = new File(gameDir);
        File props = resolveChildCaseInsensitive(root, "properties");
        if (props == null) {
            props = new File(root, "properties");
            if (ensureParent && !props.exists()) props.mkdirs();
        }
        File ini = resolveChildCaseInsensitive(props, "zucomplexconf.ini");
        if (ini != null) return ini;
        File targetIni = new File(props, "zucomplexconf.ini");
        File legacyInf = resolveChildCaseInsensitive(props, "zucomplexconf.inf");
        if (legacyInf != null && legacyInf.isFile()) {
            if (legacyInf.renameTo(targetIni)) {
                return targetIni;
            }
            return legacyInf;
        }
        return targetIni;
    }

    private void loadSidecarStates(ModuleDep[] modules) {
        File modDir = resolveChildCaseInsensitive(new File(gameDir), "modules");
        for (ModuleDep m : modules) {
            if (editionLite == 1 && m.liteExcluded) {
                m.exists = false;
                m.enabled = false;
                continue;
            }
            File f = resolveChildCaseInsensitive(modDir, m.filename);
            m.exists = (f != null && f.isFile());
            m.enabled = m.mandatory || m.exists;
        }

        File inf = resolveConfInfFile(false);
        if (!inf.isFile()) return;

        Map<String, Integer> sidecarCfg = new HashMap<>();
        String curSection = "";
        try (BufferedReader br = new BufferedReader(new InputStreamReader(
                new FileInputStream(inf), StandardCharsets.UTF_8))) {
            String line;
            while ((line = br.readLine()) != null) {
                String tr = line.trim();
                if (tr.isEmpty() || tr.startsWith(";") || tr.startsWith("#")) continue;
                if (tr.startsWith("[") && tr.endsWith("]")) {
                    curSection = tr.substring(1, tr.length() - 1).trim().toLowerCase(Locale.US);
                } else if ("sidecars".equals(curSection)) {
                    int eq = tr.indexOf('=');
                    if (eq > 0) {
                        String k = tr.substring(0, eq).trim().toLowerCase(Locale.US);
                        String v = tr.substring(eq + 1).trim();
                        try {
                            sidecarCfg.put(k, Integer.parseInt(v));
                        } catch (Exception ignored) {
                        }
                    }
                }
            }
        } catch (Exception ignored) {
        }

        for (ModuleDep m : modules) {
            if (m.mandatory || !m.exists) continue;
            if (editionLite == 1 && m.liteExcluded) continue;
            Integer val = sidecarCfg.get(m.filename.toLowerCase(Locale.US));
            if (val == null && "zumacolorblind.dll".equalsIgnoreCase(m.filename)) {
                val = sidecarCfg.get("zumablindcolor.dll");
            } else if (val == null && "zumaextracurve.dll".equalsIgnoreCase(m.filename)) {
                val = sidecarCfg.get("zumaextrapath.dll");
            }
            if (val != null) {
                m.enabled = (val != 0);
            }
        }
    }

    private static int compMaskIdxForDll(String filename) {
        if (filename == null) return -1;
        if ("zumadllchecker.dll".equalsIgnoreCase(filename)) return 0;
        if ("zumaextracolor.dll".equalsIgnoreCase(filename)) return 1;
        if ("zumaextracurve.dll".equalsIgnoreCase(filename)) return 2;
        if ("zumapriority.dll".equalsIgnoreCase(filename)) return 3;
        if ("zumacustommap.dll".equalsIgnoreCase(filename)) return 4;
        if ("zumacplxcredit.dll".equalsIgnoreCase(filename)) return 5;
        if ("zumatestingkit.dll".equalsIgnoreCase(filename)) return 6;
        if ("zumadisplay.dll".equalsIgnoreCase(filename)) return 7;
        if ("zumareshandler.dll".equalsIgnoreCase(filename)) return 8;
        if ("zumapathattr.dll".equalsIgnoreCase(filename)) return 9;
        if ("zumawebploader.dll".equalsIgnoreCase(filename)) return 10;
        if ("zumawebpplayer.dll".equalsIgnoreCase(filename)) return 11;
        if ("zumaoverlay.dll".equalsIgnoreCase(filename)) return 130;
        if ("zumablends.dll".equalsIgnoreCase(filename)) return 131;
        if ("zumatransition.dll".equalsIgnoreCase(filename)) return 133;
        if ("zumaextraoption.dll".equalsIgnoreCase(filename)) return 135;
        if ("zumacolorblind.dll".equalsIgnoreCase(filename)) return 136;
        if ("zumaerrorreport.dll".equalsIgnoreCase(filename)) return 140;
        if ("zumaextraskin.dll".equalsIgnoreCase(filename)) return 141;
        if ("zumacustompath.dll".equalsIgnoreCase(filename)) return 142;
        if ("zumacolorramp.dll".equalsIgnoreCase(filename)) return 143;
        if ("zumaachievement.dll".equalsIgnoreCase(filename)) return 144;
        if ("zumaextraadv.dll".equalsIgnoreCase(filename)) return 145;
        if ("zumapopup.dll".equalsIgnoreCase(filename)) return 146;
        return -1;
    }

    private String updateCompMaskValue(String oldMask, ModuleDep[] modules) {
        if (oldMask == null || oldMask.length() < 124) return oldMask;
        StringBuilder sb = new StringBuilder(oldMask.trim());
        while (sb.length() < 147) sb.append('1');
        for (ModuleDep m : modules) {
            int idx = compMaskIdxForDll(m.filename);
            if (idx >= 0 && idx < sb.length()) {
                boolean en = (editionLite == 1 && m.liteExcluded) ? false : m.enabled;
                sb.setCharAt(idx, en ? '1' : '0');
            }
        }
        return sb.toString();
    }

    private void saveSidecarStates(ModuleDep[] modules) {
        File inf = resolveConfInfFile(true);
        List<String> outLines = new ArrayList<>();
        LinkedHashMap<String, String> sidecarEntries = new LinkedHashMap<>();
        for (ModuleDep m : modules) {
            if (m.mandatory) continue;
            if (editionLite == 1 && m.liteExcluded) {
                sidecarEntries.put(m.filename, "0");
            } else if (m.exists) {
                sidecarEntries.put(m.filename, m.enabled ? "1" : "0");
            }
        }

        if (inf.isFile()) {
            boolean inSidecars = false;
            boolean inPatchMaskSec = false;
            boolean wroteSidecars = false;
            try (BufferedReader br = new BufferedReader(new InputStreamReader(
                    new FileInputStream(inf), StandardCharsets.UTF_8))) {
                String line;
                while ((line = br.readLine()) != null) {
                    String tr = line.trim();
                    if (tr.startsWith("[") && tr.endsWith("]")) {
                        if (inSidecars && !sidecarEntries.isEmpty()) {
                            for (Map.Entry<String, String> e : sidecarEntries.entrySet()) {
                                outLines.add(e.getKey() + "=" + e.getValue());
                            }
                            sidecarEntries.clear();
                            wroteSidecars = true;
                        }
                        String sec = tr.substring(1, tr.length() - 1).trim();
                        inSidecars = "Sidecars".equalsIgnoreCase(sec);
                        inPatchMaskSec = ("Zuma".equalsIgnoreCase(sec) || "PatchOnly".equalsIgnoreCase(sec));
                        outLines.add(line);
                        if (inSidecars) wroteSidecars = true;
                    } else if (inPatchMaskSec && tr.toLowerCase(Locale.US).startsWith("compmask=")) {
                        String updated = updateCompMaskValue(tr.substring(9), modules);
                        outLines.add("CompMask=" + updated);
                    } else if (inSidecars) {
                        int eq = tr.indexOf('=');
                        if (eq > 0) {
                            String k = tr.substring(0, eq).trim();
                            if ("zumablindcolor.dll".equalsIgnoreCase(k) || "zumaextrapath.dll".equalsIgnoreCase(k)) continue;
                            String matchedKey = null;
                            for (String sk : sidecarEntries.keySet()) {
                                if (sk.equalsIgnoreCase(k)) {
                                    matchedKey = sk;
                                    break;
                                }
                            }
                            if (matchedKey != null) {
                                outLines.add(matchedKey + "=" + sidecarEntries.remove(matchedKey));
                            } else {
                                outLines.add(line);
                            }
                        } else {
                            outLines.add(line);
                        }
                    } else {
                        outLines.add(line);
                    }
                }
            } catch (Exception ignored) {
            }
            if (inSidecars && !sidecarEntries.isEmpty()) {
                for (Map.Entry<String, String> e : sidecarEntries.entrySet()) {
                    outLines.add(e.getKey() + "=" + e.getValue());
                }
                sidecarEntries.clear();
            }
            if (!wroteSidecars && !sidecarEntries.isEmpty()) {
                outLines.add("[Sidecars]");
                for (Map.Entry<String, String> e : sidecarEntries.entrySet()) {
                    outLines.add(e.getKey() + "=" + e.getValue());
                }
            }
        } else {
            outLines.add("[Sidecars]");
            for (Map.Entry<String, String> e : sidecarEntries.entrySet()) {
                outLines.add(e.getKey() + "=" + e.getValue());
            }
        }

        StringBuilder sb = new StringBuilder();
        for (String l : outLines) {
            sb.append(l).append('\n');
        }
        try (FileOutputStream fos = new FileOutputStream(inf, false)) {
            fos.write(sb.toString().getBytes(StandardCharsets.UTF_8));
        } catch (Exception ignored) {
        }
    }

    private static int dp(android.content.Context ctx, int val) {
        return Math.round(val * ctx.getResources().getDisplayMetrics().density);
    }

    private boolean isSystemDarkMode() {
        int mode = getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK;
        return mode == Configuration.UI_MODE_NIGHT_YES;
    }

    private LinearLayout makeGroupCard(String headerText, boolean dark,
                                       int cardBgCol, int borderCol, int headerCol) {
        GradientDrawable gd = new GradientDrawable();
        gd.setColor(cardBgCol);
        gd.setCornerRadius(dp(this, 6));
        gd.setStroke(dp(this, 1), borderCol);

        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setBackground(gd);
        box.setPadding(dp(this, 12), dp(this, 9), dp(this, 12), dp(this, 9));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = dp(this, 8);
        box.setLayoutParams(lp);

        TextView hdr = new TextView(this);
        hdr.setText(headerText);
        hdr.setTextColor(headerCol);
        hdr.setTextSize(12.0f);
        hdr.setTypeface(Typeface.DEFAULT_BOLD);
        hdr.setPadding(0, 0, 0, dp(this, 5));
        box.addView(hdr);

        View sep = new View(this);
        sep.setBackgroundColor(borderCol);
        LinearLayout.LayoutParams sepLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, Math.max(1, dp(this, 1)));
        sepLp.bottomMargin = dp(this, 6);
        box.addView(sep, sepLp);

        return box;
    }

    private void addInfoRow(LinearLayout parent, String label, String value,
                            int labelCol, int valCol, Runnable onClick) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setPadding(0, dp(this, 2), 0, dp(this, 2));

        TextView k = new TextView(this);
        k.setText(label);
        k.setTextColor(labelCol);
        k.setTextSize(12.0f);
        k.setTypeface(Typeface.DEFAULT);
        LinearLayout.LayoutParams klp = new LinearLayout.LayoutParams(
                dp(this, 108), LinearLayout.LayoutParams.WRAP_CONTENT);
        row.addView(k, klp);

        TextView v = new TextView(this);
        v.setText(value);
        v.setTextColor(valCol);
        v.setTextSize(12.0f);
        v.setTypeface(onClick != null ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
        if (onClick != null) {
            v.setPaintFlags(v.getPaintFlags() | Paint.UNDERLINE_TEXT_FLAG);
            v.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View view) {
                    onClick.run();
                }
            });
        }
        row.addView(v, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.0f));
        parent.addView(row);
    }

    private static final class BrandIconView extends View {
        private final boolean isGitLab;
        private final boolean darkTheme;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path pOuter = new Path();
        private final Path pCut = new Path();
        private final Path pTri = new Path();

        BrandIconView(Activity ctx, boolean isGitLab, boolean darkTheme) {
            super(ctx);
            this.isGitLab = isGitLab;
            this.darkTheme = darkTheme;
            setClickable(true);
            setFocusable(true);
        }

        private static void addTri(Path p, float s,
                                   float x1, float y1, float x2, float y2, float x3, float y3) {
            p.reset();
            p.moveTo(x1 * s, y1 * s);
            p.lineTo(x2 * s, y2 * s);
            p.lineTo(x3 * s, y3 * s);
            p.close();
        }

        @Override
        protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            float w = getWidth();
            float h = getHeight();
            if (w <= 0 || h <= 0) return;
            float iconPx = Math.min(w, h) * 0.80f;
            float ox = (w - iconPx) * 0.5f;
            float oy = (h - iconPx) * 0.5f;
            float s = iconPx / 24.0f;

            canvas.save();
            canvas.translate(ox, oy);
            paint.setStyle(Paint.Style.FILL);
            if (!isGitLab) {
                pOuter.reset();
                pOuter.addCircle(12.0f * s, 12.0f * s, 10.6f * s, Path.Direction.CW);

                pCut.reset();
                pCut.addOval(5.7f * s, 6.55f * s, 18.3f * s, 16.25f * s, Path.Direction.CW);
                pTri.reset();
                addTri(pTri, s, 6.25f, 9.2f, 6.65f, 4.7f, 9.75f, 7.1f);
                pCut.op(pTri, Path.Op.UNION);
                addTri(pTri, s, 17.75f, 9.2f, 17.35f, 4.7f, 14.25f, 7.1f);
                pCut.op(pTri, Path.Op.UNION);
                pTri.reset();
                pTri.moveTo(9.85f * s, 15.2f * s);
                pTri.lineTo(14.15f * s, 15.2f * s);
                pTri.lineTo(14.70f * s, 23.0f * s);
                pTri.lineTo(9.30f * s, 23.0f * s);
                pTri.close();
                pCut.op(pTri, Path.Op.UNION);

                /* Tail sweep */
                pTri.reset();
                pTri.moveTo(5.6f * s, 15.8f * s);
                pTri.cubicTo(7.4f * s, 15.8f * s, 7.9f * s, 18.1f * s, 10.1f * s, 18.2f * s);
                pTri.lineTo(10.1f * s, 19.7f * s);
                pTri.cubicTo(7.2f * s, 19.6f * s, 6.7f * s, 17.2f * s, 5.5f * s, 17.1f * s);
                pTri.close();
                pCut.op(pTri, Path.Op.UNION);

                pOuter.op(pCut, Path.Op.DIFFERENCE);
                paint.setColor(darkTheme ? Color.rgb(240, 244, 250) : Color.rgb(36, 41, 47));
                canvas.drawPath(pOuter, paint);
            } else {
                paint.setColor(Color.rgb(226, 67, 41)); /* #E24329 */
                addTri(pTri, s, 8.3f, 9.6f, 15.7f, 9.6f, 12.0f, 21.8f);
                canvas.drawPath(pTri, paint);
                addTri(pTri, s, 3.3f, 9.6f, 5.75f, 2.3f, 8.3f, 9.6f);
                canvas.drawPath(pTri, paint);
                addTri(pTri, s, 15.7f, 9.6f, 18.25f, 2.3f, 20.7f, 9.6f);
                canvas.drawPath(pTri, paint);

                paint.setColor(Color.rgb(252, 109, 38)); /* #FC6D26 */
                addTri(pTri, s, 3.3f, 9.6f, 8.3f, 9.6f, 12.0f, 21.8f);
                canvas.drawPath(pTri, paint);
                addTri(pTri, s, 15.7f, 9.6f, 20.7f, 9.6f, 12.0f, 21.8f);
                canvas.drawPath(pTri, paint);

                paint.setColor(Color.rgb(252, 163, 38)); /* #FCA326 */
                addTri(pTri, s, 1.45f, 14.35f, 3.3f, 9.6f, 12.0f, 21.8f);
                canvas.drawPath(pTri, paint);
                addTri(pTri, s, 20.7f, 9.6f, 22.55f, 14.35f, 12.0f, 21.8f);
                canvas.drawPath(pTri, paint);
            }
            canvas.restore();
        }
    }

    private void addDeveloperRow(LinearLayout parent, boolean dark, int labelCol, int valCol,
                                 Runnable onGithub, Runnable onGitlab) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(0, dp(this, 2), 0, dp(this, 2));

        TextView k = new TextView(this);
        k.setText("Developer:");
        k.setTextColor(labelCol);
        k.setTextSize(12.0f);
        k.setTypeface(Typeface.DEFAULT);
        row.addView(k, new LinearLayout.LayoutParams(
                dp(this, 108), LinearLayout.LayoutParams.WRAP_CONTENT));

        LinearLayout valWrap = new LinearLayout(this);
        valWrap.setOrientation(LinearLayout.HORIZONTAL);
        valWrap.setGravity(Gravity.CENTER_VERTICAL);

        TextView v = new TextView(this);
        v.setText("Rizky Bayuu");
        v.setTextColor(valCol);
        v.setTextSize(12.0f);
        v.setTypeface(Typeface.DEFAULT);
        valWrap.addView(v, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT));

        int pillBg = dark ? Color.rgb(46, 52, 64) : Color.rgb(225, 233, 244);
        int pillStroke = dark ? Color.rgb(74, 86, 106) : Color.rgb(180, 194, 214);
        int btnSz = dp(this, 22);

        BrandIconView ghBtn = new BrandIconView(this, false, dark);
        ghBtn.setContentDescription("GitHub");
        GradientDrawable ghBg = new GradientDrawable();
        ghBg.setCornerRadius(dp(this, 5));
        ghBg.setColor(pillBg);
        ghBg.setStroke(Math.max(1, dp(this, 1)), pillStroke);
        ghBtn.setBackground(ghBg);
        ghBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View view) {
                if (onGithub != null) onGithub.run();
            }
        });
        LinearLayout.LayoutParams ghLp = new LinearLayout.LayoutParams(btnSz, btnSz);
        ghLp.leftMargin = dp(this, 8);
        valWrap.addView(ghBtn, ghLp);

        BrandIconView glBtn = new BrandIconView(this, true, dark);
        glBtn.setContentDescription("GitLab");
        GradientDrawable glBg = new GradientDrawable();
        glBg.setCornerRadius(dp(this, 5));
        glBg.setColor(pillBg);
        glBg.setStroke(Math.max(1, dp(this, 1)), pillStroke);
        glBtn.setBackground(glBg);
        glBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View view) {
                if (onGitlab != null) onGitlab.run();
            }
        });
        LinearLayout.LayoutParams glLp = new LinearLayout.LayoutParams(btnSz, btnSz);
        glLp.leftMargin = dp(this, 6);
        valWrap.addView(glBtn, glLp);

        row.addView(valWrap, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.0f));
        parent.addView(row);
    }

    private void updateStatusBadge(TextView badge, ModuleDep m, boolean dark,
                                   int colOk, int colMiss, int colDim) {
        if (m.mandatory && m.exists) {
            badge.setText("[OK] Required");
            int pillBg = dark ? 0xFF0C2D48 : 0xFFE0F2FE;
            int pillCol = dark ? 0xFF38BDF8 : 0xFF0284C7;
            GradientDrawable gd = new GradientDrawable();
            gd.setShape(GradientDrawable.RECTANGLE);
            gd.setCornerRadius(dp(this, 4));
            gd.setColor(pillBg);
            gd.setStroke(dp(this, 1), pillCol);
            badge.setBackground(gd);
            badge.setPadding(dp(this, 6), dp(this, 2), dp(this, 6), dp(this, 2));
            badge.setTextColor(pillCol);
            return;
        }
        badge.setBackground(null);
        badge.setPadding(0, 0, 0, 0);
        if (m.mandatory) {
            badge.setText("[MISSING]");
            badge.setTextColor(colMiss);
        } else if (editionLite == 1 && m.liteExcluded) {
            badge.setText("[OMITTED]");
            badge.setTextColor(colDim);
        } else if (m.exists) {
            if (m.enabled) {
                badge.setText("[OK] Present");
                badge.setTextColor(colOk);
            } else {
                badge.setText("[OFF] Disabled");
                badge.setTextColor(dark ? 0xFFFB923C : 0xFFC2410C);
            }
        } else {
            badge.setText("[MISSING]");
            badge.setTextColor(colMiss);
        }
    }

    private void addModuleTableRows(LinearLayout targetGroup, ModuleDep[] modules,
                                    int startIdx, int endIdx, boolean dark,
                                    int cardBgCol, int rowAltCol, int txtMainCol, int txtSubCol,
                                    int colOk, int colMiss, int colDim) {
        LinearLayout hdrRow = new LinearLayout(this);
        hdrRow.setOrientation(LinearLayout.HORIZONTAL);
        hdrRow.setPadding(dp(this, 4), dp(this, 2), dp(this, 4), dp(this, 4));
        TextView hEn = new TextView(this);
        hEn.setText("Enable");
        hEn.setTextColor(txtSubCol);
        hEn.setTextSize(11.0f);
        hEn.setTypeface(Typeface.DEFAULT_BOLD);
        hEn.setGravity(Gravity.CENTER_HORIZONTAL);
        TextView hMod = new TextView(this);
        hMod.setText("Module & Description");
        hMod.setTextColor(txtSubCol);
        hMod.setTextSize(11.0f);
        hMod.setTypeface(Typeface.DEFAULT_BOLD);
        TextView hSt = new TextView(this);
        hSt.setText("Status");
        hSt.setTextColor(txtSubCol);
        hSt.setTextSize(11.0f);
        hSt.setTypeface(Typeface.DEFAULT_BOLD);
        hdrRow.addView(hEn, new LinearLayout.LayoutParams(dp(this, 44), LinearLayout.LayoutParams.WRAP_CONTENT));
        hdrRow.addView(hMod, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.0f));
        hdrRow.addView(hSt, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        targetGroup.addView(hdrRow);

        for (int i = startIdx; i < endIdx; i++) {
            final ModuleDep m = modules[i];
            int relIdx = i - startIdx;
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(dp(this, 4), dp(this, 4), dp(this, 6), dp(this, 4));
            row.setBackgroundColor((relIdx % 2 == 0) ? rowAltCol : cardBgCol);

            LinearLayout cbWrap = new LinearLayout(this);
            cbWrap.setGravity(Gravity.CENTER);
            CheckBox cb = new CheckBox(this);
            cb.setChecked(m.enabled);
            boolean editable = !m.mandatory && m.exists && !(editionLite == 1 && m.liteExcluded);
            cb.setEnabled(editable);
            cb.setMinHeight(0);
            cb.setMinimumHeight(0);
            cb.setMinWidth(0);
            cb.setMinimumWidth(0);
            cb.setPadding(0, 0, 0, 0);
            cbWrap.addView(cb, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT));
            row.addView(cbWrap, new LinearLayout.LayoutParams(dp(this, 44), LinearLayout.LayoutParams.WRAP_CONTENT));

            LinearLayout textCol = new LinearLayout(this);
            textCol.setOrientation(LinearLayout.VERTICAL);
            textCol.setPadding(dp(this, 4), 0, dp(this, 8), 0);

            TextView nameTv = new TextView(this);
            nameTv.setText(m.filename);
            nameTv.setTextColor((editable || m.mandatory) ? txtMainCol : colDim);
            nameTv.setTextSize(12.5f);
            nameTv.setTypeface(Typeface.DEFAULT_BOLD);
            textCol.addView(nameTv);

            TextView descTv = new TextView(this);
            descTv.setText(m.desc);
            descTv.setTextColor(txtSubCol);
            descTv.setTextSize(11.0f);
            textCol.addView(descTv);

            row.addView(textCol, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.0f));

            final TextView badge = new TextView(this);
            badge.setTextSize(11.0f);
            badge.setTypeface(Typeface.DEFAULT_BOLD);
            updateStatusBadge(badge, m, dark, colOk, colMiss, colDim);
            row.addView(badge);

            if (editable) {
                cb.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
                    @Override
                    public void onCheckedChanged(CompoundButton buttonView, boolean isChecked) {
                        m.enabled = isChecked;
                        updateStatusBadge(badge, m, dark, colOk, colMiss, colDim);
                    }
                });
            }

            targetGroup.addView(row);
        }
    }

    private void openStoragePermissionSettings() {
        if (Build.VERSION.SDK_INT < 30) {
            try {
                requestPermissions(new String[] {
                        android.Manifest.permission.READ_EXTERNAL_STORAGE,
                        android.Manifest.permission.WRITE_EXTERNAL_STORAGE
                }, REQ_STORAGE_PERM);
                return;
            } catch (Exception ignored) {}
            try {
                startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                        Uri.parse("package:" + getPackageName())));
            } catch (Exception e2) {
                Toast.makeText(ZumaRunnerActivity.this,
                        "Please grant Storage Permission in App Settings", Toast.LENGTH_LONG).show();
            }
            return;
        }
        try {
            startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    Uri.parse("package:" + getPackageName())));
        } catch (Exception e) {
            try {
                startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            } catch (Exception e2) {
                Toast.makeText(ZumaRunnerActivity.this,
                        "Please enable All Files Access in App Settings", Toast.LENGTH_LONG).show();
            }
        }
    }

    private void openFolderPicker() {
        try {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            startActivityForResult(i, REQ_PICK_GAME_DIR);
        } catch (Exception e) {
            Toast.makeText(this, "Folder picker unavailable: " + e.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    private void openManualFolderDialog() {
        final EditText et = new EditText(this);
        et.setText(gameDir);
        et.setSingleLine(true);
        et.setSelection(et.getText().length());
        new AlertDialog.Builder(this)
                .setTitle("Target Zuma Deluxe Folder")
                .setView(et)
                .setPositiveButton("Apply", new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface dialog, int which) {
                        setCustomGameDir(et.getText().toString());
                    }
                })
                .setNegativeButton("Cancel", null)
                .show();
    }

    private static String sanitizeExportFilename(String suggestedName, String defExt) {
        String name = (suggestedName != null) ? suggestedName.trim() : "";
        int sl = Math.max(name.lastIndexOf('/'), name.lastIndexOf('\\'));
        if (sl >= 0) name = name.substring(sl + 1);
        name = name.replaceAll("[^A-Za-z0-9._-]", "_");
        while (name.startsWith(".")) name = name.substring(1);
        if (name.isEmpty()) name = "trophy_card.jpg";
        if ("jpg".equalsIgnoreCase(defExt) || "jpeg".equalsIgnoreCase(defExt)) {
            String low = name.toLowerCase(Locale.US);
            if (!low.endsWith(".jpg") && !low.endsWith(".jpeg")) name = name + ".jpg";
        }
        return name;
    }

    @SuppressWarnings("unused")
    public void onNativeRequestSaveFile(final String suggestedName, final String title, final String defExt) {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                String safeName = sanitizeExportFilename(suggestedName, defExt);
                File expDir = new File(getCacheDir(), "export");
                if (!expDir.exists()) expDir.mkdirs();
                File stageFile = new File(expDir, safeName);
                pendingSaveStagePath = stageFile.getAbsolutePath();
                pendingSaveExportUri = null;
                try {
                    Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT);
                    intent.addCategory(Intent.CATEGORY_OPENABLE);
                    String low = safeName.toLowerCase(Locale.US);
                    String mime = ("jpg".equalsIgnoreCase(defExt) || "jpeg".equalsIgnoreCase(defExt)
                            || low.endsWith(".jpg") || low.endsWith(".jpeg")) ? "image/jpeg" : "*/*";
                    intent.setType(mime);
                    intent.putExtra(Intent.EXTRA_TITLE, safeName);
                    startActivityForResult(intent, REQ_SAVE_EXPORT_DOC);
                } catch (Exception e) {
                    File fbDir = new File(gameDir, "userdata");
                    if (!fbDir.exists()) fbDir.mkdirs();
                    String fbPath = new File(fbDir, safeName).getAbsolutePath();
                    pendingSaveStagePath = null;
                    pendingSaveExportUri = null;
                    ZumaNativeBridge.nativeCompleteSaveFileDialog(fbPath);
                }
            }
        });
    }

    @SuppressWarnings("unused")
    public void onNativeCommitSaveFile(final String stagedPath) {
        final Uri targetUri = pendingSaveExportUri;
        pendingSaveExportUri = null;
        pendingSaveStagePath = null;
        if (targetUri == null || stagedPath == null || stagedPath.isEmpty()) return;
        File src = new File(stagedPath);
        if (!src.isFile()) return;
        long totalBytes = 0L;
        String errMsg = null;
        try {
            try (FileInputStream in = new FileInputStream(src);
                 java.io.OutputStream out = getContentResolver().openOutputStream(targetUri, "wt")) {
                if (out == null) {
                    errMsg = "Could not open destination URI stream";
                } else {
                    byte[] buf = new byte[16384];
                    int n;
                    while ((n = in.read(buf)) > 0) {
                        out.write(buf, 0, n);
                        totalBytes += n;
                    }
                    out.flush();
                }
            }
            if (errMsg == null) {
                android.util.Log.i("ZuRunner", "Exported SAF document: " + targetUri + " (" + totalBytes + " bytes)");
            }
        } catch (Exception e) {
            errMsg = e.getMessage();
            android.util.Log.e("ZuRunner", "Failed to write SAF export: " + errMsg);
        } finally {
            try { src.delete(); } catch (Throwable ignored) {}
        }
        final long fBytes = totalBytes;
        final String fErr = errMsg;
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (fErr != null) {
                    Toast.makeText(ZumaRunnerActivity.this, "Export failed: " + fErr, Toast.LENGTH_LONG).show();
                } else {
                    Toast.makeText(ZumaRunnerActivity.this, "Exported file saved (" + fBytes + " bytes)", Toast.LENGTH_SHORT).show();
                }
            }
        });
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

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_SAVE_EXPORT_DOC) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                pendingSaveExportUri = data.getData();
                String sp = pendingSaveStagePath;
                if (sp == null || sp.isEmpty()) {
                    File expDir = new File(getCacheDir(), "export");
                    if (!expDir.exists()) expDir.mkdirs();
                    sp = new File(expDir, "trophy_card.jpg").getAbsolutePath();
                    pendingSaveStagePath = sp;
                }
                ZumaNativeBridge.nativeCompleteSaveFileDialog(sp);
            } else {
                pendingSaveExportUri = null;
                pendingSaveStagePath = null;
                ZumaNativeBridge.nativeCompleteSaveFileDialog("");
            }
            return;
        }
        if (requestCode == REQ_PICK_GAME_DIR && resultCode == RESULT_OK && data != null) {
            Uri uri = data.getData();
            if (uri != null) {
                String docId = DocumentsContract.getTreeDocumentId(uri);
                String resolved = resolveTreeDocPath(docId);
                if (resolved != null) {
                    setCustomGameDir(resolved);
                } else {
                    Toast.makeText(this,
                            "Unsupported volume (" + docId + "). Use Edit Path for /storage/emulated/0/...",
                            Toast.LENGTH_LONG).show();
                }
            }
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == REQ_STORAGE_PERM && !checkerCompleted) {
            showOrRefreshModuleChecker();
        }
    }

    private void showOrRefreshModuleChecker() {
        if (checkerCompleted) {
            startRunnerIfNeeded();
            return;
        }

        if (checkerOverlay != null) {
            rootLayout.removeView(checkerOverlay);
            checkerOverlay = null;
        }

        final boolean hasStoragePerm = hasStoragePermission();
        final boolean hasValidExe = hasValidZumaFolder();
        final boolean readyToRun = hasStoragePerm && hasValidExe;
        final Configuration resCfg = getResources().getConfiguration();
        final boolean isLandscape = (resCfg.orientation == Configuration.ORIENTATION_LANDSCAPE)
                && (resCfg.screenWidthDp >= 560);

        detectGameMetadataAndResolution();
        final ModuleDep[] modules;
        if (hasStoragePerm && currentModules != null && gameDir.equals(currentModulesDir)) {
            modules = currentModules;
            File modDir = resolveChildCaseInsensitive(new File(gameDir), "modules");
            for (ModuleDep m : modules) {
                if (editionLite == 1 && m.liteExcluded) {
                    m.exists = false;
                    m.enabled = false;
                } else {
                    File f = resolveChildCaseInsensitive(modDir, m.filename);
                    m.exists = (f != null && f.isFile());
                    if (m.mandatory) {
                        m.enabled = true;
                    } else if (!m.exists) {
                        m.enabled = false;
                    }
                }
            }
        } else {
            modules = createModuleList();
            if (hasStoragePerm) {
                loadSidecarStates(modules);
                currentModules = modules;
                currentModulesDir = gameDir;
            } else {
                for (ModuleDep m : modules) {
                    m.exists = false;
                    m.enabled = m.mandatory;
                }
                currentModules = null;
                currentModulesDir = "";
            }
        }

        hideLoadingStatus();

        final boolean dark = isSystemDarkMode();
        final int dlgBgCol    = dark ? 0xFF181A1F : 0xFFF3F3F3;
        final int cardBgCol   = dark ? 0xFF23262D : 0xFFFFFFFF;
        final int pathBgCol   = dark ? 0xFF15171B : 0xFFECEFF4;
        final int rowAltCol   = dark ? 0xFF2B2F37 : 0xFFF8F9FB;
        final int borderCol   = dark ? 0xFF3E4450 : 0xFFD0D4DA;
        final int txtMainCol  = dark ? 0xFFF2F2F2 : 0xFF1A1A1A;
        final int txtSubCol   = dark ? 0xFFB0B6BE : 0xFF555B64;
        final int hdrCol      = dark ? 0xFF8AB4F8 : 0xFF005A9E;
        final int linkCol     = dark ? 0xFF60CDFF : 0xFF0067C0;
        final int colOk       = dark ? 0xFF6CCB5F : 0xFF107C10;
        final int colMiss     = dark ? 0xFFFF8A80 : 0xFFC42B1C;
        final int colWarn     = dark ? 0xFFFFB74D : 0xFFB25E00;
        final int colDim      = dark ? 0xFF9E9E9E : 0xFF767676;

        final int secFill     = dark ? 0xFF2E323B : 0xFFE5E7EB;
        final int secStroke   = dark ? 0xFF555B68 : 0xFFB8BEC8;
        final int secText     = dark ? 0xFFEAEAF0 : 0xFF1A1A1A;

        FrameLayout backdrop = new FrameLayout(this);
        backdrop.setBackgroundColor(dlgBgCol);
        backdrop.setClickable(true);
        backdrop.setFocusable(true);
        backdrop.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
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

        LinearLayout windowBox = new LinearLayout(this);
        windowBox.setOrientation(LinearLayout.VERTICAL);
        windowBox.setBackgroundColor(dlgBgCol);
        windowBox.setPadding(dp(this, 12), dp(this, 10), dp(this, 12), dp(this, 10));

        String editionTag = (editionLite == 1)
                ? "Lite " + ZUCOMPLELUXE_VERSION
                : ZUCOMPLELUXE_VERSION;
        TextView title = new TextView(this);
        title.setText(String.format(Locale.US, "ZuCompleluxe %s - Module & Dependency Checker", editionTag));
        title.setTextColor(txtMainCol);
        title.setTextSize(15.0f);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setPadding(0, dp(this, 2), 0, dp(this, 8));
        windowBox.addView(title);

        ScrollView mainScroll = new ScrollView(this);
        mainScroll.setFillViewport(true);
        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);

        /* Group 0 (TOP): Android Storage Permission & Target Zuma Folder Selector */
        LinearLayout setupGroup = makeGroupCard("Storage Permission & Target Folder", dark, cardBgCol, borderCol, hdrCol);

        LinearLayout permRow = new LinearLayout(this);
        permRow.setOrientation(LinearLayout.HORIZONTAL);
        permRow.setGravity(Gravity.CENTER_VERTICAL);
        permRow.setPadding(0, dp(this, 2), 0, dp(this, 8));

        LinearLayout permTextCol = new LinearLayout(this);
        permTextCol.setOrientation(LinearLayout.VERTICAL);
        TextView permLbl = new TextView(this);
        permLbl.setText("All Files Access (Android):");
        permLbl.setTextColor(txtSubCol);
        permLbl.setTextSize(11.5f);
        permTextCol.addView(permLbl);

        TextView permBadge = new TextView(this);
        permBadge.setText(hasStoragePerm
                ? "[GRANTED] Storage access enabled"
                : "[REQUIRED] All Files Access missing");
        permBadge.setTextColor(hasStoragePerm ? colOk : colWarn);
        permBadge.setTextSize(12.0f);
        permBadge.setTypeface(Typeface.DEFAULT_BOLD);
        permBadge.setPadding(0, dp(this, 2), 0, 0);
        permTextCol.addView(permBadge);
        LinearLayout.LayoutParams ptLp = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.0f);
        ptLp.rightMargin = dp(this, 8);
        permRow.addView(permTextCol, ptLp);

        Button permBtn = new Button(this);
        permBtn.setText(hasStoragePerm ? "Settings" : "Grant Permission");
        if (hasStoragePerm) {
            styleRoundedButton(permBtn, secFill, secStroke, secText, false, 12.0f, 12, 76);
        } else {
            styleRoundedButton(permBtn, 0xFFE07A16, 0xFFC4640A, Color.WHITE, true, 12.0f, 12, 112);
        }
        permBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                openStoragePermissionSettings();
            }
        });
        permRow.addView(permBtn, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, dp(this, 34)));
        setupGroup.addView(permRow);

        View subSep = new View(this);
        subSep.setBackgroundColor(borderCol);
        LinearLayout.LayoutParams subSepLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, Math.max(1, dp(this, 1)));
        subSepLp.bottomMargin = dp(this, 8);
        setupGroup.addView(subSep, subSepLp);

        boolean isDefaultDir = gameDir.equals(defaultGameDir);
        TextView folderHdr = new TextView(this);
        String folderState;
        int folderStateCol;
        if (!hasStoragePerm) {
            folderState = isDefaultDir ? "Target Folder (Default - Grant permission to verify):"
                                       : "Target Folder (Custom - Grant permission to verify):";
            folderStateCol = colWarn;
        } else if (hasValidExe) {
            folderState = isDefaultDir ? "Target Folder (Default - Zuma.exe ready):"
                                       : "Target Folder (Custom - Zuma.exe ready):";
            folderStateCol = colOk;
        } else {
            folderState = isDefaultDir ? "Target Folder (Default - Zuma.exe not found!):"
                                       : "Target Folder (Custom - Zuma.exe not found!):";
            folderStateCol = colMiss;
        }
        folderHdr.setText(folderState);
        folderHdr.setTextColor(folderStateCol);
        folderHdr.setTextSize(12.0f);
        folderHdr.setTypeface(Typeface.DEFAULT_BOLD);
        folderHdr.setPadding(0, 0, 0, dp(this, 4));
        setupGroup.addView(folderHdr);

        GradientDrawable pathBg = new GradientDrawable();
        pathBg.setColor(pathBgCol);
        pathBg.setCornerRadius(dp(this, 5));
        pathBg.setStroke(dp(this, 1), borderCol);

        TextView pathTv = new TextView(this);
        pathTv.setText(gameDir);
        pathTv.setTextColor(txtMainCol);
        pathTv.setTextSize(11.5f);
        pathTv.setTypeface(Typeface.MONOSPACE);
        pathTv.setGravity(Gravity.CENTER_VERTICAL);
        pathTv.setMinHeight(dp(this, 34));
        pathTv.setBackground(pathBg);
        pathTv.setPadding(dp(this, 10), dp(this, 6), dp(this, 10), dp(this, 6));
        pathTv.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                openManualFolderDialog();
            }
        });

        LinearLayout folderBtnRow = new LinearLayout(this);
        folderBtnRow.setOrientation(LinearLayout.HORIZONTAL);
        folderBtnRow.setGravity(Gravity.CENTER_VERTICAL);

        Button browseBtn = new Button(this);
        browseBtn.setText("Browse...");
        styleRoundedButton(browseBtn, secFill, secStroke, secText, false, 12.0f, 10, isLandscape ? 78 : 0);
        browseBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                openFolderPicker();
            }
        });

        Button editPathBtn = new Button(this);
        editPathBtn.setText("Edit Path");
        styleRoundedButton(editPathBtn, secFill, secStroke, secText, false, 12.0f, 10, isLandscape ? 74 : 0);
        editPathBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                openManualFolderDialog();
            }
        });

        Button resetDirBtn = null;
        if (!isDefaultDir) {
            resetDirBtn = new Button(this);
            resetDirBtn.setText("Reset Default");
            styleRoundedButton(resetDirBtn, secFill, secStroke, linkCol, false, 12.0f, 10, isLandscape ? 86 : 0);
            resetDirBtn.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    resetGameDirToDefault();
                }
            });
        }

        if (isLandscape) {
            pathTv.setSingleLine(true);
            pathTv.setEllipsize(TextUtils.TruncateAt.MIDDLE);
            LinearLayout.LayoutParams pathLp = new LinearLayout.LayoutParams(0, dp(this, 34), 1.0f);
            pathLp.rightMargin = dp(this, 6);
            folderBtnRow.addView(pathTv, pathLp);

            LinearLayout.LayoutParams brLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, dp(this, 34));
            brLp.rightMargin = dp(this, 6);
            folderBtnRow.addView(browseBtn, brLp);

            LinearLayout.LayoutParams epLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, dp(this, 34));
            if (resetDirBtn != null) epLp.rightMargin = dp(this, 6);
            folderBtnRow.addView(editPathBtn, epLp);

            if (resetDirBtn != null) {
                folderBtnRow.addView(resetDirBtn, new LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.WRAP_CONTENT, dp(this, 34)));
            }
            setupGroup.addView(folderBtnRow);
        } else {
            LinearLayout.LayoutParams pathLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            pathLp.bottomMargin = dp(this, 6);
            setupGroup.addView(pathTv, pathLp);

            LinearLayout.LayoutParams brLp = new LinearLayout.LayoutParams(0, dp(this, 34), 1.0f);
            brLp.rightMargin = dp(this, 6);
            folderBtnRow.addView(browseBtn, brLp);

            LinearLayout.LayoutParams epLp = new LinearLayout.LayoutParams(0, dp(this, 34), 1.0f);
            if (resetDirBtn != null) epLp.rightMargin = dp(this, 6);
            folderBtnRow.addView(editPathBtn, epLp);

            if (resetDirBtn != null) {
                folderBtnRow.addView(resetDirBtn, new LinearLayout.LayoutParams(0, dp(this, 34), 1.0f));
            }
            setupGroup.addView(folderBtnRow);
        }
        content.addView(setupGroup);

        /* Group 1: Game & Patch Information (100% identical fields to Windows zumadllchecker.dll) */
        LinearLayout infoGroup = makeGroupCard("Game & Patch Information", dark, cardBgCol, borderCol, hdrCol);
        String patchDesc = (editionLite == 1)
                ? ("ZuCompleluxe " + ZUCOMPLELUXE_VERSION + " Lite")
                : ("ZuCompleluxe " + ZUCOMPLELUXE_VERSION);
        Runnable openDevGithub = new Runnable() {
            @Override
            public void run() {
                try {
                    startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(GITHUB_URL)));
                } catch (Exception ignored) {
                }
            }
        };
        Runnable openDevGitlab = new Runnable() {
            @Override
            public void run() {
                try {
                    startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(GITLAB_URL)));
                } catch (Exception ignored) {
                }
            }
        };
        if (isLandscape) {
            LinearLayout cols = new LinearLayout(this);
            cols.setOrientation(LinearLayout.HORIZONTAL);

            LinearLayout leftCol = new LinearLayout(this);
            leftCol.setOrientation(LinearLayout.VERTICAL);
            addInfoRow(leftCol, "Product:", peProduct, txtSubCol, txtMainCol, null);
            addInfoRow(leftCol, "Publisher:", pePublisher, txtSubCol, txtMainCol, null);
            addInfoRow(leftCol, "Version:", peVersion, txtSubCol, txtMainCol, null);
            addInfoRow(leftCol, "Special Build:", peSpecialBuild, txtSubCol, txtMainCol, null);
            LinearLayout.LayoutParams lLp = new LinearLayout.LayoutParams(
                    0, LinearLayout.LayoutParams.WRAP_CONTENT, 0.55f);
            lLp.rightMargin = dp(this, 12);
            cols.addView(leftCol, lLp);

            LinearLayout rightCol = new LinearLayout(this);
            rightCol.setOrientation(LinearLayout.VERTICAL);
            addInfoRow(rightCol, "Patch:", patchDesc, txtSubCol, txtMainCol, null);
            addDeveloperRow(rightCol, dark, txtSubCol, txtMainCol, openDevGithub, openDevGitlab);
            addInfoRow(rightCol, "License:", "GPLv3 License", txtSubCol, txtMainCol, null);
            addInfoRow(rightCol, "Target File:", peTargetPath, txtSubCol, txtMainCol, null);
            cols.addView(rightCol, new LinearLayout.LayoutParams(
                    0, LinearLayout.LayoutParams.WRAP_CONTENT, 0.45f));

            infoGroup.addView(cols);
        } else {
            addInfoRow(infoGroup, "Product:", peProduct, txtSubCol, txtMainCol, null);
            addInfoRow(infoGroup, "Publisher:", pePublisher, txtSubCol, txtMainCol, null);
            addInfoRow(infoGroup, "Version:", peVersion, txtSubCol, txtMainCol, null);
            addInfoRow(infoGroup, "Special Build:", peSpecialBuild, txtSubCol, txtMainCol, null);
            addInfoRow(infoGroup, "Patch:", patchDesc, txtSubCol, txtMainCol, null);
            addDeveloperRow(infoGroup, dark, txtSubCol, txtMainCol, openDevGithub, openDevGitlab);
            addInfoRow(infoGroup, "License:", "GPLv3 License", txtSubCol, txtMainCol, null);
            addInfoRow(infoGroup, "Target File:", peTargetPath, txtSubCol, txtMainCol, null);
        }
        content.addView(infoGroup);

        /* Group 2: Sidecar Module Dependencies (modules\) - Gameplay & Engine Modules (0..14) */
        LinearLayout modGroup = makeGroupCard("Sidecar Module Dependencies (modules\\)", dark, cardBgCol, borderCol, hdrCol);

        if (!hasStoragePerm) {
            TextView permNote = new TextView(this);
            permNote.setText("Storage permission is required before Android can read modules\\ and properties\\zucomplexconf.ini. Tap \"Grant Permission\" at the top, then return here.");
            permNote.setTextColor(colWarn);
            permNote.setTextSize(12.0f);
            permNote.setPadding(dp(this, 4), dp(this, 4), dp(this, 4), dp(this, 6));
            modGroup.addView(permNote);
        } else {
            addModuleTableRows(modGroup, modules, 0, GAMEPLAY_MODULE_COUNT, dark,
                    cardBgCol, rowAltCol, txtMainCol, txtSubCol, colOk, colMiss, colDim);
        }
        content.addView(modGroup);

        /* Group 3: Display & Custom Resolution System (.zres) + Display/Res Modules (15..16) */
        LinearLayout resGroup = makeGroupCard("Display & Custom Resolution System (.zres)", dark, cardBgCol, borderCol, hdrCol);
        addInfoRow(resGroup, "Resolution:", String.format(Locale.US, "%d x %d", cfgWidth, cfgHeight), txtSubCol, txtMainCol, null);
        addInfoRow(resGroup, "Aspect Ratio:", detectedAspect, txtSubCol, txtMainCol, null);
        addInfoRow(resGroup, "Limit:", "480 x 320 (minimum supported)", txtSubCol, txtMainCol, null);
        boolean isCustomAssets = detectedHasZres && (cfgWidth != 640 || cfgHeight != 480);
        String assetModeText = isCustomAssets
                ? "imagescustomres/ (Auto-loads scaled UI graphics; fallback to images/)"
                : "images/ (Vanilla 640x480 standard assets)";
        addInfoRow(resGroup, "Asset Mode:", assetModeText, txtSubCol, txtMainCol, null);
        if (hasStoragePerm) {
            View resSep = new View(this);
            resSep.setBackgroundColor(borderCol);
            LinearLayout.LayoutParams resSepLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, Math.max(1, dp(this, 1)));
            resSepLp.topMargin = dp(this, 6);
            resSepLp.bottomMargin = dp(this, 6);
            resGroup.addView(resSep, resSepLp);

            addModuleTableRows(resGroup, modules, GAMEPLAY_MODULE_COUNT, modules.length, dark,
                    cardBgCol, rowAltCol, txtMainCol, txtSubCol, colOk, colMiss, colDim);
        }
        content.addView(resGroup);

        mainScroll.addView(content);
        windowBox.addView(mainScroll, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1.0f));

        /* Footer divider & balanced action row */
        View footSep = new View(this);
        footSep.setBackgroundColor(borderCol);
        LinearLayout.LayoutParams footSepLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, Math.max(1, dp(this, 1)));
        footSepLp.topMargin = dp(this, 6);
        footSepLp.bottomMargin = dp(this, 8);
        windowBox.addView(footSep, footSepLp);

        LinearLayout footerBox = new LinearLayout(this);
        footerBox.setOrientation(isLandscape ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        if (isLandscape) {
            footerBox.setGravity(Gravity.CENTER_VERTICAL);
        }

        final String appLabel = getAppDisplayLabel();
        TextView tipTv = new TextView(this);
        if (!hasStoragePerm) {
            tipTv.setText("Grant Storage Permission at the top to inspect modules and enable Run.");
            tipTv.setTextColor(colWarn);
        } else if (!hasValidExe) {
            tipTv.setText("Target folder must contain Zuma.exe. Use Browse... or Edit Path above.");
            tipTv.setTextColor(colMiss);
        } else {
            tipTv.setText("Tip: Toggle optional sidecars above. Press Run to start " + appLabel + ", or Quit to exit.");
            tipTv.setTextColor(txtSubCol);
        }
        tipTv.setTextSize(11.5f);

        Button quitBtn = new Button(this);
        quitBtn.setText("Quit");
        styleRoundedButton(quitBtn, secFill, secStroke, secText, false, 12.5f, 12, 0);
        quitBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                quitAppCompletely();
            }
        });

        Button runBtn = new Button(this);
        runBtn.setText("Run");
        runBtn.setEnabled(readyToRun);
        if (readyToRun) {
            styleRoundedButton(runBtn, 0xFF0078D4, 0xFF005A9E, Color.WHITE, true, 12.5f, 12, 0);
            runBtn.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    saveSidecarStates(modules);
                    checkerCompleted = true;
                    if (checkerOverlay != null) {
                        rootLayout.removeView(checkerOverlay);
                        checkerOverlay = null;
                    }
                    setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
                    enterGameplayFullscreen();
                    setLoadingStatus("Loading " + appLabel + "...", true);
                    startRunnerIfNeeded();
                }
            });
        } else {
            styleRoundedButton(runBtn,
                    dark ? 0xFF2B2F37 : 0xFFD5DAE2,
                    borderCol,
                    colDim,
                    false, 12.5f, 12, 0);
        }

        if (isLandscape) {
            LinearLayout.LayoutParams tipLp = new LinearLayout.LayoutParams(
                    0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.0f);
            tipLp.rightMargin = dp(this, 10);
            footerBox.addView(tipTv, tipLp);

            LinearLayout.LayoutParams quitLp = new LinearLayout.LayoutParams(dp(this, 96), dp(this, 36));
            quitLp.rightMargin = dp(this, 8);
            footerBox.addView(quitBtn, quitLp);

            footerBox.addView(runBtn, new LinearLayout.LayoutParams(dp(this, 108), dp(this, 36)));
        } else {
            LinearLayout.LayoutParams tipLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            tipLp.bottomMargin = dp(this, 8);
            footerBox.addView(tipTv, tipLp);

            LinearLayout btnPair = new LinearLayout(this);
            btnPair.setOrientation(LinearLayout.HORIZONTAL);
            LinearLayout.LayoutParams quitLp = new LinearLayout.LayoutParams(0, dp(this, 36), 1.0f);
            quitLp.rightMargin = dp(this, 8);
            btnPair.addView(quitBtn, quitLp);
            btnPair.addView(runBtn, new LinearLayout.LayoutParams(0, dp(this, 36), 1.0f));
            footerBox.addView(btnPair);
        }

        windowBox.addView(footerBox);

        backdrop.addView(windowBox, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));

        checkerOverlay = backdrop;
        rootLayout.addView(checkerOverlay, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));
        backdrop.requestApplyInsets();
    }

    private void showErrorReportDialog(final String errTitle, final String crashPath, final String reportText) {
        if (errorOverlay != null) {
            rootLayout.removeView(errorOverlay);
            errorOverlay = null;
        }
        if (checkerOverlay != null) {
            rootLayout.removeView(checkerOverlay);
            checkerOverlay = null;
        }

        try {
            setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED);
        } catch (Exception ignored) {
        }

        final String safeTitle = (errTitle != null && !errTitle.trim().isEmpty()) ? errTitle.trim() : "Fatal Error";
        final String safePath = (crashPath != null && !crashPath.trim().isEmpty()) ? crashPath.trim() : (gameDir + "/crash.txt");
        final String safeReport = (reportText != null && !reportText.isEmpty())
                ? reportText
                : ("Zuma Deluxe - Fatal Error\nError: " + safeTitle + "\nReport: " + safePath + "\n");

        final boolean dark = isSystemDarkMode();
        /* Outer Anchor: Android DLL Checker palette (matches showOrRefreshModuleChecker) */
        final int dlgBgCol    = dark ? 0xFF181A1F : 0xFFF3F3F3;
        final int cardBgCol   = dark ? 0xFF23262D : 0xFFFFFFFF;
        final int borderCol   = dark ? 0xFF3E4450 : 0xFFD0D4DA;
        final int txtMainCol  = dark ? 0xFFF2F2F2 : 0xFF1A1A1A;
        final int txtSubCol   = dark ? 0xFFB0B6BE : 0xFF555B64;
        final int hdrCol      = dark ? 0xFF8AB4F8 : 0xFF005A9E;
        final int errCol      = dark ? 0xFFFF8A80 : 0xFFC42B1C;
        final int secFill     = dark ? 0xFF2E323B : 0xFFE5E7EB;
        final int secStroke   = dark ? 0xFF555B68 : 0xFFB8BEC8;
        final int secText     = dark ? 0xFFEAEAF0 : 0xFF1A1A1A;
        final int priStroke   = dark ? 0xFF0078D7 : 0xFF0066CC;
        final int badgeBgCol  = dark ? 0xFF2D1919 : 0xFFFEF2F2;
        final int badgeBdCol  = dark ? 0xFFA02D2D : 0xFFEF4444;
        final int badgeFgCol  = dark ? 0xFFEF4444 : 0xFFDC2626;

        /* Inner Viewport: 1:1 DIAGNOSTIC CONSOLE palette */
        final int conBgCol    = dark ? 0xFF121419 : 0xFFF4F6FA;
        final int conBdCol    = dark ? 0xFF2A303C : 0xFFDADEE6;
        final int conRed      = dark ? 0xFFE06C75 : 0xFFB92D28;
        final int conGreen    = dark ? 0xFF98C379 : 0xFF167D32;
        final int conAmber    = dark ? 0xFFE5C07B : 0xFFAF6E0A;
        final int conBlue     = dark ? 0xFF61AFEF : 0xFF185AAF;
        final int conSec      = dark ? 0xFFA0A8B6 : 0xFF555C69;

        final Typeface tfSansReg  = Typeface.DEFAULT;
        final Typeface tfSansBold = Typeface.DEFAULT_BOLD;
        Typeface tfMonoRegTmp = Typeface.MONOSPACE;
        try {
            tfMonoRegTmp = Typeface.createFromAsset(getAssets(), "fonts/JetBrainsMono-Regular.ttf");
        } catch (Exception ignored) {
        }
        final Typeface tfMonoReg  = tfMonoRegTmp;

        final boolean isLandscape =
                getResources().getConfiguration().orientation == Configuration.ORIENTATION_LANDSCAPE;

        FrameLayout backdrop = new FrameLayout(this);
        backdrop.setBackgroundColor(dlgBgCol);
        backdrop.setClickable(true);
        backdrop.setFocusable(true);
        backdrop.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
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

        LinearLayout windowBox = new LinearLayout(this);
        windowBox.setOrientation(LinearLayout.VERTICAL);
        windowBox.setBackgroundColor(dlgBgCol);
        windowBox.setPadding(dp(this, 12), dp(this, 10), dp(this, 12), dp(this, 10));

        /* 1. Checker Header Banner Strip */
        GradientDrawable hdrCardBg = new GradientDrawable();
        hdrCardBg.setColor(cardBgCol);
        hdrCardBg.setCornerRadius(dp(this, 4));
        hdrCardBg.setStroke(Math.max(1, dp(this, 1)), borderCol);

        LinearLayout headerRow = new LinearLayout(this);
        headerRow.setOrientation(LinearLayout.HORIZONTAL);
        headerRow.setGravity(Gravity.CENTER_VERTICAL);
        headerRow.setBackground(hdrCardBg);
        headerRow.setPadding(dp(this, 12), dp(this, 8), dp(this, 12), dp(this, 8));
        LinearLayout.LayoutParams hdrRowLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        hdrRowLp.bottomMargin = dp(this, 8);

        GradientDrawable badgeBg = new GradientDrawable();
        badgeBg.setShape(GradientDrawable.OVAL);
        badgeBg.setColor(errCol);
        TextView errIcon = new TextView(this);
        errIcon.setText("!");
        errIcon.setTextColor(Color.WHITE);
        errIcon.setTextSize(15.0f);
        errIcon.setTypeface(tfSansBold);
        errIcon.setGravity(Gravity.CENTER);
        errIcon.setBackground(badgeBg);
        LinearLayout.LayoutParams iconLp = new LinearLayout.LayoutParams(dp(this, 26), dp(this, 26));
        iconLp.rightMargin = dp(this, 10);
        headerRow.addView(errIcon, iconLp);

        LinearLayout titleCol = new LinearLayout(this);
        titleCol.setOrientation(LinearLayout.VERTICAL);
        TextView title = new TextView(this);
        title.setText("Zuma Deluxe - Fatal Error");
        title.setTextColor(txtMainCol);
        title.setTextSize(15.0f);
        title.setTypeface(tfSansBold);
        titleCol.addView(title);

        TextView subtitle = new TextView(this);
        subtitle.setText("Crash log written to crash.txt. Copy report or file an issue below.");
        subtitle.setTextColor(txtSubCol);
        subtitle.setTextSize(11.5f);
        subtitle.setTypeface(tfSansReg);
        titleCol.addView(subtitle);
        headerRow.addView(titleCol, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.0f));

        String editionTag = (editionLite == 1)
                ? ("Lite " + ZUCOMPLELUXE_VERSION)
                : ("ZuCompleluxe " + ZUCOMPLELUXE_VERSION);
        GradientDrawable edPillBg = new GradientDrawable();
        edPillBg.setShape(GradientDrawable.RECTANGLE);
        edPillBg.setCornerRadius(dp(this, 4));
        edPillBg.setColor(badgeBgCol);
        edPillBg.setStroke(Math.max(1, dp(this, 1)), badgeBdCol);
        TextView edPill = new TextView(this);
        edPill.setText(editionTag);
        edPill.setTextColor(badgeFgCol);
        edPill.setTextSize(11.0f);
        edPill.setTypeface(tfSansBold);
        edPill.setBackground(edPillBg);
        edPill.setPadding(dp(this, 7), dp(this, 2), dp(this, 7), dp(this, 2));
        headerRow.addView(edPill);
        windowBox.addView(headerRow, hdrRowLp);

        /* 2. Checker Group Card: Crash & Fault Summary (balanced per-line rows) */
        LinearLayout sumGroup = makeGroupCard("Crash & Fault Summary", dark, cardBgCol, borderCol, hdrCol);
        final String[] sLabels = { "Error:", "Edition:", "Saved Log:" };
        final String[] sVals   = { safeTitle, editionTag + " (Android)", safePath };
        final int[]    sColors = { errCol, txtMainCol, txtSubCol };
        final Typeface[] sFonts = { tfSansBold, tfSansReg, tfSansReg };
        for (int si = 0; si < 3; si++) {
            LinearLayout kv = new LinearLayout(this);
            kv.setOrientation(LinearLayout.HORIZONTAL);
            kv.setGravity(Gravity.TOP);
            kv.setPadding(0, dp(this, 2), 0, dp(this, 2));
            TextView lk = new TextView(this);
            lk.setText(sLabels[si]);
            lk.setTextColor(txtSubCol);
            lk.setTextSize(12.0f);
            lk.setTypeface(tfSansReg);
            LinearLayout.LayoutParams lklp = new LinearLayout.LayoutParams(
                    dp(this, 68), LinearLayout.LayoutParams.WRAP_CONTENT);
            lklp.rightMargin = dp(this, 6);
            kv.addView(lk, lklp);
            TextView lv = new TextView(this);
            lv.setText(sVals[si]);
            lv.setTextColor(sColors[si]);
            lv.setTextSize(12.0f);
            lv.setTypeface(sFonts[si]);
            kv.addView(lv, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.0f));
            sumGroup.addView(kv);
        }
        windowBox.addView(sumGroup);

        /* 3. Checker Group Card wrapping 1:1 DIAGNOSTIC CONSOLE viewport */
        LinearLayout conGroup = makeGroupCard("Diagnostic Report (crash.txt)", dark, cardBgCol, borderCol, hdrCol);
        LinearLayout.LayoutParams conGroupLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1.0f);
        conGroupLp.bottomMargin = dp(this, 8);
        conGroup.setLayoutParams(conGroupLp);

        GradientDrawable logBoxBg = new GradientDrawable();
        logBoxBg.setColor(conBgCol);
        logBoxBg.setCornerRadius(dp(this, 4));
        logBoxBg.setStroke(Math.max(1, dp(this, 1)), conBdCol);

        final HorizontalScrollView logHScroll = new HorizontalScrollView(this);
        logHScroll.setFillViewport(true);
        logHScroll.setHorizontalScrollBarEnabled(true);
        logHScroll.setScrollbarFadingEnabled(false);
        logHScroll.setPadding(dp(this, 8), dp(this, 6), dp(this, 8), dp(this, 6));

        /* Simultaneous 2D vertical + horizontal touch-drag panning container */
        final ScrollView logScroll = new ScrollView(this) {
            private final int panSlop = ViewConfiguration.get(ZumaRunnerActivity.this).getScaledTouchSlop();
            private float panDownX = 0.0f, panDownY = 0.0f;
            private float panLastX = 0.0f, panLastY = 0.0f;
            private boolean panActive = false;

            @Override
            public boolean onInterceptTouchEvent(MotionEvent ev) {
                switch (ev.getActionMasked()) {
                    case MotionEvent.ACTION_DOWN:
                        panDownX = panLastX = ev.getX();
                        panDownY = panLastY = ev.getY();
                        panActive = false;
                        break;
                    case MotionEvent.ACTION_MOVE:
                        if (!panActive && (Math.abs(ev.getX() - panDownX) > panSlop
                                || Math.abs(ev.getY() - panDownY) > panSlop)) {
                            panActive = true;
                            panLastX = ev.getX();
                            panLastY = ev.getY();
                            return true;
                        }
                        break;
                    case MotionEvent.ACTION_UP:
                    case MotionEvent.ACTION_CANCEL:
                        panActive = false;
                        break;
                }
                return super.onInterceptTouchEvent(ev);
            }

            @Override
            public boolean onTouchEvent(MotionEvent ev) {
                switch (ev.getActionMasked()) {
                    case MotionEvent.ACTION_DOWN:
                        panDownX = panLastX = ev.getX();
                        panDownY = panLastY = ev.getY();
                        panActive = false;
                        return true;
                    case MotionEvent.ACTION_MOVE: {
                        float x = ev.getX();
                        float y = ev.getY();
                        if (!panActive && (Math.abs(x - panDownX) > panSlop
                                || Math.abs(y - panDownY) > panSlop)) {
                            panActive = true;
                        }
                        if (panActive) {
                            int dx = Math.round(panLastX - x);
                            int dy = Math.round(panLastY - y);
                            if (dy != 0) scrollBy(0, dy);
                            if (dx != 0) logHScroll.scrollBy(dx, 0);
                            awakenScrollBars();
                        }
                        panLastX = x;
                        panLastY = y;
                        return true;
                    }
                    case MotionEvent.ACTION_UP:
                    case MotionEvent.ACTION_CANCEL:
                        panActive = false;
                        return true;
                }
                return super.onTouchEvent(ev);
            }
        };
        logScroll.setBackground(logBoxBg);
        logScroll.setFillViewport(true);
        logScroll.setVerticalScrollBarEnabled(true);
        logScroll.setScrollbarFadingEnabled(false);

        /* Syntax-highlight each line matching zc_patcher_clay_app.c log_line_color() */
        SpannableStringBuilder coloredLog = new SpannableStringBuilder();
        String[] logLines = safeReport.split("\r?\n", -1);
        for (int li = 0; li < logLines.length; li++) {
            String ln = logLines[li];
            int st = coloredLog.length();
            coloredLog.append(ln);
            int en = coloredLog.length();
            int col = conSec;
            if (ln.contains("[ERROR]") || ln.contains("ERROR") || ln.contains("Fatal")
                    || ln.contains("Error:") || ln.contains("Exception") || ln.contains("Failed")) {
                col = conRed;
            } else if (ln.contains("[SUCCESS]") || ln.contains("[OK]") || ln.contains("[PASS]")
                    || ln.contains("[READY]") || ln.contains("Loaded DLLs")) {
                col = conGreen;
            } else if (ln.contains("[WARN]") || ln.contains("Missing APIs")) {
                col = conAmber;
            } else if (ln.contains("[PATCH]") || ln.contains("[ANALYZE]") || ln.contains("[VERIFY]")
                    || ln.contains("[INFO]") || ln.contains("Guest CPU State:")
                    || ln.contains("Runtime Stats:") || ln.contains("Edition:") || ln.contains("Platform:")) {
                col = conBlue;
            }
            if (en > st) {
                coloredLog.setSpan(new ForegroundColorSpan(col), st, en, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            }
            if (li + 1 < logLines.length) coloredLog.append('\n');
        }

        TextView logTv = new TextView(this);
        logTv.setText(coloredLog);
        logTv.setTextColor(conSec);
        logTv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f);
        logTv.setTypeface(tfMonoReg);
        logTv.setLineSpacing(dp(this, 2), 1.0f);
        logTv.setHorizontallyScrolling(true);
        logTv.setTextIsSelectable(false);
        logHScroll.addView(logTv, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT));
        logScroll.addView(logHScroll, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.WRAP_CONTENT));
        conGroup.addView(logScroll, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1.0f));
        windowBox.addView(conGroup);

        /* 4. Checker Footer Buttons */
        final Button copyBtn = new Button(this);
        copyBtn.setText("Copy Report");
        styleRoundedButton(copyBtn, secFill, secStroke, secText, true, 12.0f, 10, 0);
        copyBtn.setTypeface(tfSansBold);
        copyBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                try {
                    ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
                    if (cm != null) {
                        cm.setPrimaryClip(ClipData.newPlainText("Zuma Crash Report", safeReport));
                        copyBtn.setText("Copied!");
                        Toast.makeText(ZumaRunnerActivity.this,
                                "Crash report copied to clipboard", Toast.LENGTH_SHORT).show();
                    }
                } catch (Exception ex) {
                    Toast.makeText(ZumaRunnerActivity.this,
                            "Copy failed: " + ex.getMessage(), Toast.LENGTH_SHORT).show();
                }
            }
        });

        Button githubBtn = new Button(this);
        githubBtn.setText("Report on GitHub");
        styleRoundedButton(githubBtn, secFill, priStroke, secText, true, 12.0f, 10, 0);
        githubBtn.setTypeface(tfSansBold);
        githubBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                try {
                    boolean[] truncated = new boolean[1];
                    String url = buildCrashIssueUrl(true, editionLite, safeTitle, safeReport, truncated);
                    if (truncated[0]) {
                        ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
                        if (cm != null) {
                            cm.setPrimaryClip(ClipData.newPlainText("Zuma Crash Report", safeReport));
                            copyBtn.setText("Copied!");
                            Toast.makeText(ZumaRunnerActivity.this,
                                    "Full crash.txt copied to clipboard", Toast.LENGTH_SHORT).show();
                        }
                    }
                    openExternalUrl(url);
                } catch (Exception ex) {
                    Toast.makeText(ZumaRunnerActivity.this,
                            "Unable to open GitHub: " + ex.getMessage(), Toast.LENGTH_SHORT).show();
                }
            }
        });

        Button gitlabBtn = new Button(this);
        gitlabBtn.setText("Report on GitLab");
        styleRoundedButton(gitlabBtn, secFill, priStroke, secText, true, 12.0f, 10, 0);
        gitlabBtn.setTypeface(tfSansBold);
        gitlabBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                try {
                    boolean[] truncated = new boolean[1];
                    String url = buildCrashIssueUrl(false, editionLite, safeTitle, safeReport, truncated);
                    if (truncated[0]) {
                        ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
                        if (cm != null) {
                            cm.setPrimaryClip(ClipData.newPlainText("Zuma Crash Report", safeReport));
                            copyBtn.setText("Copied!");
                            Toast.makeText(ZumaRunnerActivity.this,
                                    "Full crash.txt copied to clipboard", Toast.LENGTH_SHORT).show();
                        }
                    }
                    openExternalUrl(url);
                } catch (Exception ex) {
                    Toast.makeText(ZumaRunnerActivity.this,
                            "Unable to open GitLab: " + ex.getMessage(), Toast.LENGTH_SHORT).show();
                }
            }
        });

        Button closeBtn = new Button(this);
        closeBtn.setText("Close");
        styleRoundedButton(closeBtn, secFill, secStroke, secText, true, 12.0f, 12, 0);
        closeBtn.setTypeface(tfSansBold);
        closeBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                quitAppCompletely();
            }
        });

        LinearLayout footerBox = new LinearLayout(this);
        footerBox.setOrientation(isLandscape ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        if (isLandscape) {
            footerBox.setGravity(Gravity.CENTER_VERTICAL);
            LinearLayout.LayoutParams cpLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, dp(this, 34));
            cpLp.rightMargin = dp(this, 6);
            footerBox.addView(copyBtn, cpLp);

            LinearLayout.LayoutParams ghLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, dp(this, 34));
            ghLp.rightMargin = dp(this, 6);
            footerBox.addView(githubBtn, ghLp);

            LinearLayout.LayoutParams glLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, dp(this, 34));
            glLp.rightMargin = dp(this, 6);
            footerBox.addView(gitlabBtn, glLp);

            footerBox.addView(new View(this), new LinearLayout.LayoutParams(0, 1, 1.0f));
            footerBox.addView(closeBtn, new LinearLayout.LayoutParams(dp(this, 84), dp(this, 34)));
        } else {
            LinearLayout row1 = new LinearLayout(this);
            row1.setOrientation(LinearLayout.HORIZONTAL);
            LinearLayout.LayoutParams ghLp = new LinearLayout.LayoutParams(0, dp(this, 36), 1.0f);
            ghLp.rightMargin = dp(this, 6);
            row1.addView(githubBtn, ghLp);
            row1.addView(gitlabBtn, new LinearLayout.LayoutParams(0, dp(this, 36), 1.0f));
            LinearLayout.LayoutParams r1Lp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            r1Lp.bottomMargin = dp(this, 6);
            footerBox.addView(row1, r1Lp);

            LinearLayout row2 = new LinearLayout(this);
            row2.setOrientation(LinearLayout.HORIZONTAL);
            LinearLayout.LayoutParams cpLp = new LinearLayout.LayoutParams(0, dp(this, 36), 1.0f);
            cpLp.rightMargin = dp(this, 6);
            row2.addView(copyBtn, cpLp);
            row2.addView(closeBtn, new LinearLayout.LayoutParams(0, dp(this, 36), 1.0f));
            footerBox.addView(row2);
        }

        windowBox.addView(footerBox);
        backdrop.addView(windowBox, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));

        errorOverlay = backdrop;
        rootLayout.addView(errorOverlay, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));
        backdrop.requestApplyInsets();
    }

    private void ensureStorageAndStart() {
        showOrRefreshModuleChecker();
    }

    private void startRunnerIfNeeded() {
        if (nativeStarted || aotPrepareRunning) return;
        final File dir = new File(gameDir);
        if (!dir.isDirectory()) {
            String msg = "Zuma folder not found: " + gameDir;
            setLoadingStatus(msg, false);
            Toast.makeText(this, msg, Toast.LENGTH_LONG).show();
            return;
        }
        final String nativeLibDir = getApplicationInfo().nativeLibraryDir;
        final File aotCacheDir = new File(getFilesDir(), "aot_cache");
        aotCacheDir.mkdirs();

        final File exeFile = resolveChildCaseInsensitive(dir, "Zuma.exe");
        String pickedAbi = "arm64-v8a";
        for (String abi : Build.SUPPORTED_ABIS) {
            if ("arm64-v8a".equals(abi) || "x86_64".equals(abi)) {
                pickedAbi = abi;
                break;
            }
        }
        final String targetAbi = pickedAbi;

        aotPrepareRunning = true;
        setLoadingStatus("Optimizing Zuma.exe (AOT)...", true);

        new Thread(new Runnable() {
            @Override
            public void run() {
                if (exeFile != null && exeFile.isFile()) {
                    try {
                        Class<?> patcherCls = Class.forName("com.rizkybayuu.zucompleluxe.PatcherNative");
                        java.lang.reflect.Method m = patcherCls.getMethod(
                                "nativeEnsureAotBundleSilent",
                                String.class, String.class, String.class);
                        m.invoke(null, exeFile.getAbsolutePath(), targetAbi, aotCacheDir.getAbsolutePath());
                    } catch (Throwable ignored) {
                    }
                }
                uiHandler.post(new Runnable() {
                    @Override
                    public void run() {
                        aotPrepareRunning = false;
                        if (quitting || isFinishing() || isDestroyed() || nativeStarted) {
                            return;
                        }
                        ZumaNativeBridge.nativeSetAotCacheDir(aotCacheDir.getAbsolutePath());
                        int rc = ZumaNativeBridge.nativeInit(gameDir, nativeLibDir, editionLite, fullGameMode);
                        if (rc != 0) {
                            String msg = "Failed to load Zuma.exe (rc=" + rc + "): " + ZumaNativeBridge.nativeGetStatus();
                            setLoadingStatus(msg, false);
                            Toast.makeText(ZumaRunnerActivity.this, msg, Toast.LENGTH_LONG).show();
                            return;
                        }
                        appFocusPaused = false;
                        nativeStarted = true;
                    }
                });
            }
        }, "ZcRunnerAotPrep").start();
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        if (!checkerCompleted) {
            showOrRefreshModuleChecker();
        } else {
            applyImmersiveSystemUi();
        }
    }

    private void notifyGameplayFocusLost() {
        if (!checkerCompleted || !nativeStarted || appFocusPaused) return;
        appFocusPaused = true;
        ZumaNativeBridge.nativeSetAppActive(false);
    }

    private void notifyGameplayFocusGained() {
        if (!checkerCompleted || !nativeStarted || !appFocusPaused) return;
        appFocusPaused = false;
        ZumaNativeBridge.nativeSetAppActive(true);
    }

    @Override
    protected void onStart() {
        super.onStart();
        if (checkerCompleted) {
            applyImmersiveSystemUi();
            notifyGameplayFocusGained();
        }
    }

    @Override
    protected void onStop() {
        notifyGameplayFocusLost();
        super.onStop();
    }

    @Override
    protected void onUserLeaveHint() {
        super.onUserLeaveHint();
    }

    @Override
    protected void onPause() {
        super.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (!checkerCompleted) {
            showOrRefreshModuleChecker();
        } else {
            applyImmersiveSystemUi();
            notifyGameplayFocusGained();
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus && checkerCompleted) {
            applyImmersiveSystemUi();
        }
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        ZumaNativeBridge.nativeSurfaceCreated(holder.getSurface());
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        viewW = width;
        viewH = height;
        ZumaNativeBridge.nativeSurfaceChanged(width, height);
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        ZumaNativeBridge.nativeSurfaceDestroyed();
    }

    private void styleRoundedButton(Button btn, int fillColor, int strokeColor, int textColor,
                                    boolean bold, float textSizeSp, int padHDp, int minWidthDp) {
        GradientDrawable bg = new GradientDrawable();
        bg.setShape(GradientDrawable.RECTANGLE);
        bg.setCornerRadius(dp(this, 5));
        bg.setColor(fillColor);
        bg.setStroke(dp(this, 1), strokeColor);
        btn.setBackground(bg);
        btn.setAllCaps(false);
        btn.setSingleLine(true);
        btn.setEllipsize(TextUtils.TruncateAt.END);
        btn.setIncludeFontPadding(false);
        btn.setGravity(Gravity.CENTER);
        btn.setTextColor(textColor);
        btn.setTextSize(TypedValue.COMPLEX_UNIT_SP, textSizeSp);
        btn.setTypeface(null, bold ? Typeface.BOLD : Typeface.NORMAL);
        btn.setMinHeight(0);
        btn.setMinimumHeight(0);
        btn.setMinWidth(minWidthDp > 0 ? dp(this, minWidthDp) : 0);
        btn.setMinimumWidth(minWidthDp > 0 ? dp(this, minWidthDp) : 0);
        btn.setPadding(dp(this, padHDp), 0, dp(this, padHDp), 0);
        btn.setStateListAnimator(null);
    }

    private void firePauseToggleKey() {
        ZumaNativeBridge.nativeKeyEvent(KeyEvent.KEYCODE_SPACE, true);
        uiHandler.postDelayed(new Runnable() {
            @Override
            public void run() {
                ZumaNativeBridge.nativeKeyEvent(KeyEvent.KEYCODE_SPACE, false);
            }
        }, CLICK_HOLD_MS);
    }

    private void fireEscapeKey() {
        ZumaNativeBridge.nativeKeyEvent(KeyEvent.KEYCODE_ESCAPE, true);
        uiHandler.postDelayed(new Runnable() {
            @Override
            public void run() {
                ZumaNativeBridge.nativeKeyEvent(KeyEvent.KEYCODE_ESCAPE, false);
            }
        }, 40L);
    }

    private static boolean isForwardedGameKey(int keyCode) {
        return keyCode == KeyEvent.KEYCODE_SPACE
                || keyCode == KeyEvent.KEYCODE_ESCAPE
                || keyCode == KeyEvent.KEYCODE_ENTER
                || keyCode == KeyEvent.KEYCODE_NUMPAD_ENTER
                || keyCode == KeyEvent.KEYCODE_DEL
                || keyCode == KeyEvent.KEYCODE_FORWARD_DEL
                || keyCode == KeyEvent.KEYCODE_TAB
                || keyCode == KeyEvent.KEYCODE_SHIFT_LEFT
                || keyCode == KeyEvent.KEYCODE_SHIFT_RIGHT
                || keyCode == KeyEvent.KEYCODE_CTRL_LEFT
                || keyCode == KeyEvent.KEYCODE_CTRL_RIGHT
                || keyCode == KeyEvent.KEYCODE_DPAD_UP
                || keyCode == KeyEvent.KEYCODE_DPAD_DOWN
                || keyCode == KeyEvent.KEYCODE_DPAD_LEFT
                || keyCode == KeyEvent.KEYCODE_DPAD_RIGHT
                || keyCode == KeyEvent.KEYCODE_PAGE_UP
                || keyCode == KeyEvent.KEYCODE_PAGE_DOWN
                || keyCode == KeyEvent.KEYCODE_MOVE_HOME
                || keyCode == KeyEvent.KEYCODE_MOVE_END
                || (keyCode >= KeyEvent.KEYCODE_0 && keyCode <= KeyEvent.KEYCODE_9)
                || (keyCode >= KeyEvent.KEYCODE_A && keyCode <= KeyEvent.KEYCODE_Z);
    }

    private static boolean isRepeatableGameKey(int keyCode) {
        return keyCode == KeyEvent.KEYCODE_DPAD_UP
                || keyCode == KeyEvent.KEYCODE_DPAD_DOWN
                || keyCode == KeyEvent.KEYCODE_DPAD_LEFT
                || keyCode == KeyEvent.KEYCODE_DPAD_RIGHT
                || keyCode == KeyEvent.KEYCODE_PAGE_UP
                || keyCode == KeyEvent.KEYCODE_PAGE_DOWN
                || keyCode == KeyEvent.KEYCODE_DEL
                || keyCode == KeyEvent.KEYCODE_FORWARD_DEL;
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        boolean fromMouse = (event != null &&
                (event.isFromSource(InputDevice.SOURCE_MOUSE) ||
                 event.isFromSource(InputDevice.SOURCE_MOUSE_RELATIVE)));
        if (keyCode == KeyEvent.KEYCODE_BACK && (fromMouse || activeMouseButtons != 0)) {
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_BACK) {
            if (errorOverlay != null || !checkerCompleted || !nativeStarted) {
                quitAppCompletely();
                return true;
            }
            if (event != null && event.getRepeatCount() > 0) {
                return true;
            }
            if (softKeyboardVisible) {
                hideSoftKeyboard();
                return true;
            }
            if (ZumaNativeBridge.nativeIsInGameplay()) {
                firePauseToggleKey();
                backPressCount = 0;
                lastBackExitPromptMs = 0L;
            } else {
                fireEscapeKey();
                long now = SystemClock.uptimeMillis();
                if (lastBackExitPromptMs != 0L && (now - lastBackExitPromptMs <= BACK_EXIT_WINDOW_MS)) {
                    backPressCount++;
                } else {
                    backPressCount = 1;
                }
                lastBackExitPromptMs = now;
                if (backPressCount == 2) {
                    Toast.makeText(this, "Press Back again to exit", Toast.LENGTH_SHORT).show();
                } else if (backPressCount >= 3) {
                    quitAppCompletely();
                }
            }
            return true;
        }
        if (checkerCompleted && isForwardedGameKey(keyCode)) {
            if (event == null || event.getRepeatCount() == 0 || isRepeatableGameKey(keyCode)) {
                ZumaNativeBridge.nativeKeyEvent(keyCode, true);
            }
            return true;
        }
        if (checkerCompleted && event != null && !event.isCtrlPressed() && !event.isAltPressed()) {
            int uc = event.getUnicodeChar();
            if (uc >= 0x20 && uc <= 0x7E) {
                ZumaNativeBridge.nativeCharEvent(uc);
                return true;
            }
        }
        return super.onKeyDown(keyCode, event);
    }

    @Override
    public boolean onKeyUp(int keyCode, KeyEvent event) {
        boolean fromMouse = (event != null &&
                (event.isFromSource(InputDevice.SOURCE_MOUSE) ||
                 event.isFromSource(InputDevice.SOURCE_MOUSE_RELATIVE)));
        if (keyCode == KeyEvent.KEYCODE_BACK) {
            return true;
        }
        if (fromMouse && activeMouseButtons != 0) {
            return super.onKeyUp(keyCode, event);
        }
        if (checkerCompleted && isForwardedGameKey(keyCode)) {
            ZumaNativeBridge.nativeKeyEvent(keyCode, false);
            return true;
        }
        return super.onKeyUp(keyCode, event);
    }

    private static String buildCrashIssueUrl(boolean isGitHub, int editionLite,
                                             String safeTitle, String safeReport,
                                             boolean[] outTruncated) throws java.io.UnsupportedEncodingException {
        final int maxUrlBytes = 7600;
        String repo = (editionLite == 1) ? "ZuCompleluxe-lite" : "ZuCompleluxe";
        String issueTitle = "[Crash][" + ((editionLite == 1) ? "Lite " : "Full ")
                + ZUCOMPLELUXE_VERSION + " Android] " + safeTitle;
        String baseUrl = isGitHub
                ? ("https://github.com/rizkybayuu/" + repo + "/issues/new")
                : ("https://gitlab.com/rizkybayuu/" + repo + "/-/issues/new");
        String qPrefix = isGitHub ? "?title=" : "?issue[title]=";
        String qMid    = isGitHub ? "&body="  : "&issue[description]=";
        String encTitle = URLEncoder.encode(issueTitle, "UTF-8");

        String mdHead = "### Crash Report (Android)\n\n```\n";
        String mdTail = "\n```\n";
        String encHead = URLEncoder.encode(mdHead, "UTF-8");
        String encTail = URLEncoder.encode(mdTail, "UTF-8");

        int fixedLen = baseUrl.length() + qPrefix.length() + encTitle.length()
                + qMid.length() + encHead.length() + encTail.length();
        int availEnc = (maxUrlBytes > fixedLen) ? (maxUrlBytes - fixedLen) : 0;

        String bodySrc = (safeReport != null) ? safeReport : "";
        String encFullReport = URLEncoder.encode(bodySrc, "UTF-8");
        String truncNote = "";
        boolean truncated = false;

        if (encFullReport.length() > availEnc) {
            truncated = true;
            truncNote = "\n... (truncated due to URL limit - full crash.txt copied to clipboard)";
            int noticeLen = URLEncoder.encode(truncNote, "UTF-8").length();
            int reportBudget = (availEnc > noticeLen) ? (availEnc - noticeLen) : 0;
            int enc = 0;
            int cut = 0;
            int len = bodySrc.length();
            while (cut < len) {
                int cp = bodySrc.codePointAt(cut);
                int cc = Character.charCount(cp);
                int cl = URLEncoder.encode(bodySrc.substring(cut, cut + cc), "UTF-8").length();
                if (enc + cl > reportBudget) break;
                enc += cl;
                cut += cc;
            }
            int searchStart = (cut > 120) ? (cut - 120) : 0;
            int nl = bodySrc.lastIndexOf('\n', cut - 1);
            if (nl >= searchStart) {
                cut = nl;
            }
            bodySrc = bodySrc.substring(0, cut);
        }

        if (outTruncated != null && outTruncated.length > 0) {
            outTruncated[0] = truncated;
        }
        String issueDesc = mdHead + bodySrc + truncNote + mdTail;
        return baseUrl + qPrefix + encTitle + qMid + URLEncoder.encode(issueDesc, "UTF-8");
    }
}
