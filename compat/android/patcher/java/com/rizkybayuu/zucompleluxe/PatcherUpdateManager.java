package com.rizkybayuu.zucompleluxe;

import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.content.pm.SigningInfo;
import android.media.MediaScannerConnection;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.MediaStore;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Enumeration;
import java.util.List;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;
import java.util.zip.ZipInputStream;

public final class PatcherUpdateManager {
    public static final String APP_VERSION = "v0.8.0.3";
    public static final String USER_AGENT = "ZuCompleluxe-Android/v0.8.0.3";
    public static final String KOFI_URL = "https://ko-fi.com/rizkybayuu_/tip";

    public static final String GITHUB_REPO_FULL = "https://github.com/rizkybayuu/ZuCompleluxe";
    public static final String GITHUB_REPO_LITE = "https://github.com/rizkybayuu/ZuCompleluxe-lite";
    public static final String GITLAB_REPO_FULL = "https://gitlab.com/rizkybayuu/ZuCompleluxe";
    public static final String GITLAB_REPO_LITE = "https://gitlab.com/rizkybayuu/ZuCompleluxe-lite";

    public static final String GITHUB_API_FULL = "https://api.github.com/repos/rizkybayuu/ZuCompleluxe/releases/latest";
    public static final String GITHUB_API_LITE = "https://api.github.com/repos/rizkybayuu/ZuCompleluxe-lite/releases/latest";
    public static final String GITLAB_API_FULL = "https://gitlab.com/api/v4/projects/rizkybayuu%2FZuCompleluxe/releases?per_page=1";
    public static final String GITLAB_API_LITE = "https://gitlab.com/api/v4/projects/rizkybayuu%2FZuCompleluxe-lite/releases?per_page=1";

    public static final String GITHUB_PROJ_FULL = "https://api.github.com/repos/rizkybayuu/ZuCompleluxe";
    public static final String GITLAB_PROJ_FULL = "https://gitlab.com/api/v4/projects/rizkybayuu%2FZuCompleluxe";

    public static final int PROVIDER_GITHUB = 0;
    public static final int PROVIDER_GITLAB = 1;

    private static final String PREFS_SESSIONS = "zc_repo_sessions";
    private static final int CONNECT_TIMEOUT_MS = 15000;
    private static final int READ_TIMEOUT_MS = 15000;
    private static final int DOWNLOAD_READ_TIMEOUT_MS = 60000;
    private static final long MIN_APK_BYTES = 1024L * 1024L;
    private static final long MAX_APK_BYTES = 512L * 1024L * 1024L;

    public interface AuthCallback {
        void onComplete(int provider, boolean connected, String username,
                        boolean repoChecked, boolean repoOk, int httpStatus, String detailMsg);
    }

    public interface DeviceFlowCallback {
        void onMissingClientId(int provider, String statusLine, String detailLine);
        void onDeviceCode(int provider, String userCode, String verificationUri, String statusLine, String detailLine);
        void onPollingStatus(int provider, String detailLine);
        void onFinished(int provider, boolean connected, String username,
                        boolean repoChecked, boolean repoOk, int httpStatus, String detailMsg);
    }

    private static volatile int sActiveFlowSeq0 = 0;
    private static volatile int sActiveFlowSeq1 = 0;
    private static volatile String sActiveGameDirHint = "";

    public static void setActiveGameDirHint(String dirPath) {
        sActiveGameDirHint = (dirPath != null) ? dirPath.trim() : "";
    }

    public static final class UpdateResult {
        public boolean networkOk;
        public boolean hasRelease;
        public boolean updateAvailable;
        public boolean authRequired;
        public int httpStatus;
        public int provider;
        public String latestTag = "";
        public String releaseTitle = "";
        public String releaseNotes = "";
        public String htmlUrl = "";
        public String downloadUrl = "";
        public String assetName = "";
        public String message = "";
    }

    public interface UpdateCheckCallback {
        void onResult(UpdateResult res);
    }

    public interface DownloadProgressCallback {
        void onProgress(int pct, String statusMsg);
    }

    public interface DownloadDoneCallback {
        void onDone(boolean ok, File apkFile, String errorMsg);
    }

    private PatcherUpdateManager() {}

    public static String getRepoUrl(int provider, boolean isLite) {
        if (provider == PROVIDER_GITLAB) {
            return isLite ? GITLAB_REPO_LITE : GITLAB_REPO_FULL;
        }
        return isLite ? GITHUB_REPO_LITE : GITHUB_REPO_FULL;
    }

    public static String getTokenCreateUrl(int provider) {
        return (provider == PROVIDER_GITLAB)
                ? "https://gitlab.com/-/user_settings/personal_access_tokens"
                : "https://github.com/settings/tokens";
    }

    private static String userKey(int provider) {
        return (provider == PROVIDER_GITLAB) ? "gl_user" : "gh_user";
    }

    private static String tokenKey(int provider) {
        return (provider == PROVIDER_GITLAB) ? "gl_token" : "gh_token";
    }

    private static String refreshTokenKey(int provider) {
        return (provider == PROVIDER_GITLAB) ? "gl_refresh_token" : "gh_refresh_token";
    }

    public static String getSavedUser(Context ctx, int provider) {
        if (ctx == null) return "";
        SharedPreferences sp = ctx.getSharedPreferences(PREFS_SESSIONS, Context.MODE_PRIVATE);
        String v = sp.getString(userKey(provider), "");
        return v != null ? v : "";
    }

    public static String getSavedToken(Context ctx, int provider) {
        if (ctx == null) return "";
        SharedPreferences sp = ctx.getSharedPreferences(PREFS_SESSIONS, Context.MODE_PRIVATE);
        String v = sp.getString(tokenKey(provider), "");
        return v != null ? v : "";
    }

    public static String getSavedRefreshToken(Context ctx, int provider) {
        if (ctx == null) return "";
        SharedPreferences sp = ctx.getSharedPreferences(PREFS_SESSIONS, Context.MODE_PRIVATE);
        String v = sp.getString(refreshTokenKey(provider), "");
        return v != null ? v : "";
    }

    public static void saveSession(Context ctx, int provider, String user, String token) {
        saveSession(ctx, provider, user, token, null);
    }

    public static void saveSession(Context ctx, int provider, String user, String token, String refreshToken) {
        if (ctx == null) return;
        SharedPreferences sp = ctx.getSharedPreferences(PREFS_SESSIONS, Context.MODE_PRIVATE);
        SharedPreferences.Editor ed = sp.edit()
                .putString(userKey(provider), user != null ? user.trim() : "")
                .putString(tokenKey(provider), token != null ? token.trim() : "");
        if (refreshToken != null && !refreshToken.trim().isEmpty()) {
            ed.putString(refreshTokenKey(provider), refreshToken.trim());
        } else if (provider != PROVIDER_GITLAB) {
            ed.remove(refreshTokenKey(provider));
        }
        ed.apply();
    }

    public static void clearSession(Context ctx, int provider) {
        if (ctx == null) return;
        SharedPreferences sp = ctx.getSharedPreferences(PREFS_SESSIONS, Context.MODE_PRIVATE);
        sp.edit()
                .remove(userKey(provider))
                .remove(tokenKey(provider))
                .remove(refreshTokenKey(provider))
                .apply();
    }

    private static File resolveChildCaseInsensitive(File dir, String target) {
        if (dir == null || !dir.isDirectory()) return null;
        File direct = new File(dir, target);
        if (direct.exists()) return direct;
        String[] list = dir.list();
        if (list == null) return null;
        for (String name : list) {
            if (name.equalsIgnoreCase(target)) {
                return new File(dir, name);
            }
        }
        return null;
    }

    private static String readOAuthClientIdFromDir(File rootDir, String sectionName) {
        if (rootDir == null || !rootDir.isDirectory()) return "";
        File props = resolveChildCaseInsensitive(rootDir, "properties");
        if (props == null || !props.isDirectory()) return "";
        File ini = resolveChildCaseInsensitive(props, "zucomplexconf.ini");
        if (ini == null || !ini.isFile()) ini = resolveChildCaseInsensitive(props, "zucomplexconf.inf");
        if (ini == null || !ini.isFile()) return "";
        try (BufferedReader br = new BufferedReader(new InputStreamReader(new FileInputStream(ini), StandardCharsets.UTF_8))) {
            boolean inSec = false;
            String line;
            while ((line = br.readLine()) != null) {
                String tr = line.trim();
                if (tr.isEmpty() || tr.startsWith("#") || tr.startsWith(";")) continue;
                if (tr.startsWith("[") && tr.endsWith("]")) {
                    String sec = tr.substring(1, tr.length() - 1).trim();
                    inSec = sec.equalsIgnoreCase(sectionName);
                    continue;
                }
                if (inSec) {
                    int eq = tr.indexOf('=');
                    if (eq > 0) {
                        String k = tr.substring(0, eq).trim();
                        String v = tr.substring(eq + 1).trim();
                        if ("OAuthClientId".equalsIgnoreCase(k) && !v.isEmpty()) {
                            return v;
                        }
                    }
                }
            }
        } catch (Exception ignored) {}
        return "";
    }

    public static String loadOAuthClientId(Context ctx, int provider, String activeGameDir) {
        String section = (provider == PROVIDER_GITLAB) ? "GitLabAuth" : "GitHubAuth";
        String dir = (activeGameDir != null && !activeGameDir.trim().isEmpty()) ? activeGameDir.trim() : sActiveGameDirHint;
        if (!dir.isEmpty()) {
            String v = readOAuthClientIdFromDir(new File(dir), section);
            if (!v.isEmpty()) return v;
        }
        if (ctx != null) {
            File ext = ctx.getExternalFilesDir(null);
            if (ext != null) {
                String v = readOAuthClientIdFromDir(ext, section);
                if (!v.isEmpty()) return v;
            }
            File filesDir = ctx.getFilesDir();
            if (filesDir != null) {
                String v = readOAuthClientIdFromDir(filesDir, section);
                if (!v.isEmpty()) return v;
            }
        }
        return "";
    }

    private static HttpResponseData httpPostForm(String urlStr, String accept, String formBody, int readTimeoutMs) {
        HttpResponseData res = new HttpResponseData();
        HttpURLConnection conn = null;
        try {
            URL url = new URL(urlStr);
            conn = (HttpURLConnection) url.openConnection();
            conn.setRequestMethod("POST");
            conn.setConnectTimeout(CONNECT_TIMEOUT_MS);
            conn.setReadTimeout(readTimeoutMs);
            conn.setDoOutput(true);
            conn.setRequestProperty("User-Agent", USER_AGENT);
            conn.setRequestProperty("Content-Type", "application/x-www-form-urlencoded");
            if (accept != null && !accept.isEmpty()) {
                conn.setRequestProperty("Accept", accept);
            }
            byte[] payload = (formBody != null ? formBody : "").getBytes(StandardCharsets.UTF_8);
            try (OutputStream os = conn.getOutputStream()) {
                os.write(payload);
            }
            res.status = conn.getResponseCode();
            InputStream is = (res.status >= 200 && res.status < 400)
                    ? conn.getInputStream()
                    : conn.getErrorStream();
            if (is != null) {
                ByteArrayOutputStream baos = new ByteArrayOutputStream();
                byte[] buf = new byte[8192];
                int n;
                int total = 0;
                while ((n = is.read(buf)) > 0 && total < 1024 * 1024) {
                    baos.write(buf, 0, n);
                    total += n;
                }
                res.body = new String(baos.toByteArray(), StandardCharsets.UTF_8);
            }
            res.ok = true;
        } catch (Exception e) {
            res.ok = false;
            res.body = e.getMessage() != null ? e.getMessage() : "Network error";
        } finally {
            if (conn != null) conn.disconnect();
        }
        return res;
    }

    public static void cancelOAuthFlow(int provider) {
        if (provider == PROVIDER_GITLAB) sActiveFlowSeq1++;
        else sActiveFlowSeq0++;
    }

    private static boolean isFlowCancelled(int provider, int mySeq) {
        return (provider == PROVIDER_GITLAB) ? (sActiveFlowSeq1 != mySeq) : (sActiveFlowSeq0 != mySeq);
    }

    private static String refreshGitLabTokenIfPossible(Context ctx, String activeGameDir) {
        if (ctx == null) return "";
        String rtok = getSavedRefreshToken(ctx, PROVIDER_GITLAB);
        String cid = loadOAuthClientId(ctx, PROVIDER_GITLAB, activeGameDir);
        if (rtok.isEmpty() || cid.isEmpty()) return "";
        try {
            String body = "client_id=" + URLEncoder.encode(cid, "UTF-8")
                    + "&grant_type=refresh_token&refresh_token=" + URLEncoder.encode(rtok, "UTF-8");
            HttpResponseData resp = httpPostForm("https://gitlab.com/oauth/token", "application/json", body, READ_TIMEOUT_MS);
            if (resp.ok && resp.status == 200 && resp.body != null && !resp.body.isEmpty()) {
                JSONObject obj = new JSONObject(resp.body);
                String newAcc = obj.optString("access_token", "").trim();
                String newRef = obj.optString("refresh_token", "").trim();
                if (!newAcc.isEmpty()) {
                    saveSession(ctx, PROVIDER_GITLAB, getSavedUser(ctx, PROVIDER_GITLAB),
                            newAcc, newRef.isEmpty() ? rtok : newRef);
                    return newAcc;
                }
            }
        } catch (Exception ignored) {}
        return "";
    }

    private static final class SyncAuthResult {
        boolean connected;
        String username = "";
        boolean repoChecked;
        boolean repoOk;
        int httpStatus;
        String detail = "";
    }

    private static SyncAuthResult verifyTokenSync(Context ctx, int provider, String token, boolean saveOnSuccess, String refreshTok) {
        SyncAuthResult r = new SyncAuthResult();
        if (token == null || token.trim().isEmpty()) {
            r.detail = "Please enter a valid Personal Access Token.";
            return r;
        }
        String tok = token.trim();
        if (provider == PROVIDER_GITLAB) {
            String hdrName = "Authorization";
            String hdrVal = "Bearer " + tok;
            HttpResponseData u = httpGet("https://gitlab.com/api/v4/user", "application/json", hdrName, hdrVal, READ_TIMEOUT_MS);
            if (u.ok && u.status == 401) {
                String refreshed = refreshGitLabTokenIfPossible(ctx, sActiveGameDirHint);
                if (!refreshed.isEmpty()) {
                    tok = refreshed;
                    hdrVal = "Bearer " + tok;
                    u = httpGet("https://gitlab.com/api/v4/user", "application/json", hdrName, hdrVal, READ_TIMEOUT_MS);
                }
                if (u.ok && u.status == 401) {
                    hdrName = "PRIVATE-TOKEN";
                    hdrVal = tok;
                    u = httpGet("https://gitlab.com/api/v4/user", "application/json", hdrName, hdrVal, READ_TIMEOUT_MS);
                }
            }
            if (!u.ok) {
                r.detail = "Network error contacting GitLab: " + u.body;
                return r;
            }
            if (u.status != 200) {
                r.httpStatus = u.status;
                r.detail = "GitLab token rejected (HTTP " + u.status + "). Check read_api scope or expiry.";
                return r;
            }
            String username = "";
            try {
                username = new JSONObject(u.body).optString("username", "");
            } catch (Exception ignored) {}
            if (username.isEmpty()) {
                r.httpStatus = u.status;
                r.detail = "Could not parse GitLab username response.";
                return r;
            }
            HttpResponseData pr = httpGet(GITLAB_PROJ_FULL, "application/json", hdrName, hdrVal, READ_TIMEOUT_MS);
            r.connected = true;
            r.username = username;
            r.repoChecked = true;
            r.repoOk = (pr.ok && pr.status == 200);
            r.httpStatus = pr.status;
            if (saveOnSuccess) {
                saveSession(ctx, provider, username, tok, refreshTok);
            }
            r.detail = r.repoOk
                    ? "Beta-tester private repository access verified. Auto-update is enabled."
                    : "Signed in as @" + username + ", but private ZuCompleluxe access returned HTTP "
                      + pr.status + ". Non-beta-testers can use ZuCompleluxe Lite.";
            return r;
        } else {
            String hdrVal = "Bearer " + tok;
            HttpResponseData u = httpGet("https://api.github.com/user", "application/vnd.github.v3+json",
                    "Authorization", hdrVal, READ_TIMEOUT_MS);
            if (!u.ok) {
                r.detail = "Network error contacting GitHub: " + u.body;
                return r;
            }
            if (u.status != 200) {
                r.httpStatus = u.status;
                r.detail = "GitHub token rejected (HTTP " + u.status + "). Check repo scope or expiry.";
                return r;
            }
            String username = "";
            try {
                username = new JSONObject(u.body).optString("login", "");
            } catch (Exception ignored) {}
            if (username.isEmpty()) {
                r.httpStatus = u.status;
                r.detail = "Could not parse GitHub login response.";
                return r;
            }
            HttpResponseData pr = httpGet(GITHUB_PROJ_FULL, "application/vnd.github.v3+json",
                    "Authorization", hdrVal, READ_TIMEOUT_MS);
            r.connected = true;
            r.username = username;
            r.repoChecked = true;
            r.repoOk = (pr.ok && pr.status == 200);
            r.httpStatus = pr.status;
            if (saveOnSuccess) {
                saveSession(ctx, provider, username, tok, refreshTok);
            }
            r.detail = r.repoOk
                    ? "Beta-tester private repository access verified. Auto-update is enabled."
                    : "Signed in as @" + username + ", but private ZuCompleluxe access returned HTTP "
                      + pr.status + ". Non-beta-testers can use ZuCompleluxe Lite.";
            return r;
        }
    }

    public static void startOAuthDeviceFlowAsync(final Context ctx, final int provider,
                                                 final String activeGameDir, final DeviceFlowCallback cb) {
        final int seq = (provider == PROVIDER_GITLAB) ? ++sActiveFlowSeq1 : ++sActiveFlowSeq0;
        final String pname = (provider == PROVIDER_GITLAB) ? "GitLab" : "GitHub";
        final String pscope = (provider == PROVIDER_GITLAB) ? "read_api" : "repo";
        final String secName = (provider == PROVIDER_GITLAB) ? "GitLabAuth" : "GitHubAuth";

        new Thread(new Runnable() {
            @Override
            public void run() {
                if (activeGameDir != null && !activeGameDir.trim().isEmpty()) {
                    setActiveGameDirHint(activeGameDir);
                }
                String cid = loadOAuthClientId(ctx, provider, activeGameDir);
                if (cid.isEmpty()) {
                    if (cb != null && !isFlowCancelled(provider, seq)) {
                        cb.onMissingClientId(provider,
                                "Browser OAuth Client ID Not Configured",
                                "Enter a " + pname + " Personal Access Token (" + pscope
                                        + " scope) below, or tap 'Open Token Page'. (Tip: Set [" + secName
                                        + "] OAuthClientId in properties/zucomplexconf.ini for 1-click browser login.)");
                    }
                    return;
                }

                try {
                    String devUrl = (provider == PROVIDER_GITLAB)
                            ? "https://gitlab.com/oauth/authorize_device"
                            : "https://github.com/login/device/code";
                    String tokUrl = (provider == PROVIDER_GITLAB)
                            ? "https://gitlab.com/oauth/token"
                            : "https://github.com/login/oauth/access_token";
                    String body = "client_id=" + URLEncoder.encode(cid, "UTF-8")
                            + "&scope=" + URLEncoder.encode(pscope, "UTF-8");
                    HttpResponseData devResp = httpPostForm(devUrl, "application/json", body, READ_TIMEOUT_MS);
                    if (isFlowCancelled(provider, seq)) return;
                    if (!devResp.ok || devResp.status != 200) {
                        if (cb != null) {
                            cb.onFinished(provider, false, "", false, false, devResp.status,
                                    "Could not start " + pname + " Browser Login ("
                                            + (devResp.ok ? ("HTTP " + devResp.status) : devResp.body)
                                            + "). You can still sign in using a Personal Access Token.");
                        }
                        return;
                    }

                    JSONObject dobj = new JSONObject(devResp.body);
                    String deviceCode = dobj.optString("device_code", "");
                    String userCode = dobj.optString("user_code", "");
                    String verUri = dobj.optString("verification_uri_complete", "");
                    if (verUri.isEmpty()) verUri = dobj.optString("verification_uri", "");
                    if (verUri.isEmpty()) {
                        verUri = (provider == PROVIDER_GITLAB)
                                ? "https://gitlab.com/oauth/device"
                                : "https://github.com/login/device";
                    }
                    int expiresIn = dobj.optInt("expires_in", 600);
                    int intervalSec = Math.max(5, dobj.optInt("interval", 5));
                    if (deviceCode.isEmpty() || userCode.isEmpty()) {
                        if (cb != null && !isFlowCancelled(provider, seq)) {
                            cb.onFinished(provider, false, "", false, false, devResp.status,
                                    pname + " device authorization response did not include a device code.");
                        }
                        return;
                    }

                    if (cb != null && !isFlowCancelled(provider, seq)) {
                        cb.onDeviceCode(provider, userCode, verUri,
                                "Waiting for Browser Login...",
                                "Your browser is opening " + verUri + ". Enter code " + userCode
                                        + " and approve access to connect automatically.");
                    }

                    long deadlineMs = System.currentTimeMillis() + Math.min(Math.max(expiresIn, 60), 900) * 1000L;
                    while (System.currentTimeMillis() < deadlineMs && !isFlowCancelled(provider, seq)) {
                        try {
                            Thread.sleep(intervalSec * 1000L);
                        } catch (InterruptedException ignored) {
                            break;
                        }
                        if (isFlowCancelled(provider, seq)) return;

                        String pollBody = "client_id=" + URLEncoder.encode(cid, "UTF-8")
                                + "&device_code=" + URLEncoder.encode(deviceCode, "UTF-8")
                                + "&grant_type=" + URLEncoder.encode("urn:ietf:params:oauth:grant-type:device_code", "UTF-8");
                        HttpResponseData pr = httpPostForm(tokUrl, "application/json", pollBody, READ_TIMEOUT_MS);
                        if (isFlowCancelled(provider, seq)) return;
                        if (!pr.ok || pr.body == null || pr.body.isEmpty()) continue;

                        JSONObject pobj = new JSONObject(pr.body);
                        String accTok = pobj.optString("access_token", "").trim();
                        String refTok = pobj.optString("refresh_token", "").trim();
                        if (!accTok.isEmpty()) {
                            if (cb != null) {
                                cb.onPollingStatus(provider, "Browser login approved! Verifying repository access...");
                            }
                            SyncAuthResult sr = verifyTokenSync(ctx, provider, accTok, true, refTok);
                            if (cb != null && !isFlowCancelled(provider, seq)) {
                                cb.onFinished(provider, sr.connected, sr.username, sr.repoChecked,
                                        sr.repoOk, sr.httpStatus, sr.detail);
                            }
                            return;
                        }
                        String errCode = pobj.optString("error", "");
                        if ("authorization_pending".equals(errCode)) continue;
                        if ("slow_down".equals(errCode)) {
                            intervalSec += 5;
                            continue;
                        }
                        if (!errCode.isEmpty()) {
                            String errDesc = pobj.optString("error_description", errCode);
                            if (cb != null && !isFlowCancelled(provider, seq)) {
                                cb.onFinished(provider, false, "", false, false, pr.status,
                                        pname + " authorization ended (" + errDesc + ").");
                            }
                            return;
                        }
                    }
                    if (!isFlowCancelled(provider, seq) && cb != null) {
                        cb.onFinished(provider, false, "", false, false, 0,
                                pname + " browser login timed out. Please try again.");
                    }
                } catch (Exception e) {
                    if (!isFlowCancelled(provider, seq) && cb != null) {
                        cb.onFinished(provider, false, "", false, false, 0,
                                pname + " OAuth error: " + e.getMessage());
                    }
                }
            }
        }, "ZcOAuthDeviceFlow").start();
    }

    private static final class HttpResponseData {
        boolean ok;
        int status;
        String body = "";
    }

    private static HttpResponseData httpGet(String urlStr, String accept, String authHeader, String authValue, int readTimeoutMs) {
        HttpResponseData res = new HttpResponseData();
        HttpURLConnection conn = null;
        try {
            URL url = new URL(urlStr);
            conn = (HttpURLConnection) url.openConnection();
            conn.setRequestMethod("GET");
            conn.setConnectTimeout(CONNECT_TIMEOUT_MS);
            conn.setReadTimeout(readTimeoutMs);
            conn.setInstanceFollowRedirects(true);
            conn.setRequestProperty("User-Agent", USER_AGENT);
            if (accept != null && !accept.isEmpty()) {
                conn.setRequestProperty("Accept", accept);
            }
            if (authHeader != null && authValue != null && !authValue.isEmpty()) {
                conn.setRequestProperty(authHeader, authValue);
            }
            res.status = conn.getResponseCode();
            InputStream is = (res.status >= 200 && res.status < 400)
                    ? conn.getInputStream()
                    : conn.getErrorStream();
            if (is != null) {
                ByteArrayOutputStream baos = new ByteArrayOutputStream();
                byte[] buf = new byte[8192];
                int n;
                int total = 0;
                while ((n = is.read(buf)) > 0 && total < 1024 * 1024) {
                    baos.write(buf, 0, n);
                    total += n;
                }
                res.body = new String(baos.toByteArray(), StandardCharsets.UTF_8);
            }
            res.ok = true;
        } catch (Exception e) {
            res.ok = false;
            res.body = e.getMessage() != null ? e.getMessage() : "Network error";
        } finally {
            if (conn != null) conn.disconnect();
        }
        return res;
    }

    public static void verifyTokenAsync(final Context ctx, final int provider, final String rawToken,
                                        final boolean saveOnSuccess, final AuthCallback cb) {
        final String token = rawToken != null ? rawToken.trim() : "";
        new Thread(new Runnable() {
            @Override
            public void run() {
                SyncAuthResult sr = verifyTokenSync(ctx, provider, token, saveOnSuccess, null);
                if (cb != null) {
                    cb.onComplete(provider, sr.connected, sr.username, sr.repoChecked,
                            sr.repoOk, sr.httpStatus, sr.detail);
                }
            }
        }, "ZcRepoAuth").start();
    }

    private static int[] parseSemver(String raw) {
        int[] parts = new int[] { 0, 0, 0, 0 };
        if (raw == null) return parts;
        String s = raw.trim();
        if (s.startsWith("v") || s.startsWith("V")) {
            s = s.substring(1);
        }
        int idx = 0;
        int cur = 0;
        boolean inNum = false;
        for (int i = 0; i < s.length() && idx < 4; i++) {
            char c = s.charAt(i);
            if (c >= '0' && c <= '9') {
                cur = cur * 10 + (c - '0');
                inNum = true;
            } else {
                if (inNum) {
                    parts[idx++] = cur;
                    cur = 0;
                    inNum = false;
                }
                if (c == '-') break;
            }
        }
        if (inNum && idx < 4) parts[idx] = cur;
        return parts;
    }

    public static int compareSemver(String a, String b) {
        int[] va = parseSemver(a);
        int[] vb = parseSemver(b);
        for (int i = 0; i < 4; i++) {
            if (va[i] != vb[i]) return (va[i] > vb[i]) ? 1 : -1;
        }
        return 0;
    }

    public static int scoreAndroidAsset(String rawName, boolean isLite) {
        if (rawName == null || rawName.isEmpty()) return -1;
        String low = rawName.toLowerCase(Locale.US);
        boolean isApk = low.endsWith(".apk");
        boolean isZip = low.endsWith(".zip");
        if (!isApk && !isZip) return -1;
        if (low.contains("windows") || low.contains("macos") || low.contains("linux")) return -1;
        if (isLite) {
            if (!low.contains("lite")) return -1;
        } else {
            if (low.contains("lite")) return -1;
        }
        String canonicalApk = isLite ? "zucompleluxe-lite.apk" : "zucompleluxe.apk";
        int score = 0;
        if (low.equals(canonicalApk)) {
            score += 200;
        } else {
            if (low.contains("zucompleluxe")) score += 40;
            if (isApk) score += 120;
            else if (low.contains("android")) score += 60;
            else score += 15;
        }
        return score;
    }

    private static UpdateResult fetchRelease(Context ctx, int provider, boolean isLite) {
        UpdateResult r = new UpdateResult();
        r.provider = provider;
        r.htmlUrl = getRepoUrl(provider, isLite) + "/releases";

        String token = isLite ? "" : getSavedToken(ctx, provider);
        String apiUrl = (provider == PROVIDER_GITLAB)
                ? (isLite ? GITLAB_API_LITE : GITLAB_API_FULL)
                : (isLite ? GITHUB_API_LITE : GITHUB_API_FULL);
        String accept = (provider == PROVIDER_GITLAB) ? "application/json" : "application/vnd.github.v3+json";

        HttpResponseData resp;
        if (provider == PROVIDER_GITLAB) {
            String hName = token.isEmpty() ? null : "Authorization";
            String hVal = token.isEmpty() ? null : ("Bearer " + token);
            resp = httpGet(apiUrl, accept, hName, hVal, READ_TIMEOUT_MS);
            if (resp.ok && resp.status == 401 && !token.isEmpty()) {
                String refreshed = refreshGitLabTokenIfPossible(ctx, sActiveGameDirHint);
                if (!refreshed.isEmpty()) {
                    token = refreshed;
                    resp = httpGet(apiUrl, accept, "Authorization", "Bearer " + token, READ_TIMEOUT_MS);
                }
                if (resp.ok && resp.status == 401) {
                    resp = httpGet(apiUrl, accept, "PRIVATE-TOKEN", token, READ_TIMEOUT_MS);
                }
            }
        } else {
            String hName = token.isEmpty() ? null : "Authorization";
            String hVal = token.isEmpty() ? null : ("Bearer " + token);
            resp = httpGet(apiUrl, accept, hName, hVal, READ_TIMEOUT_MS);
        }

        r.networkOk = resp.ok;
        r.httpStatus = resp.status;
        if (!resp.ok) {
            r.message = resp.body;
            return r;
        }
        if (resp.status == 401 || resp.status == 403 || (resp.status == 404 && !isLite)) {
            r.authRequired = !isLite;
            r.message = "HTTP " + resp.status;
            return r;
        }
        if (resp.status != 200) {
            r.message = "HTTP " + resp.status;
            return r;
        }

        try {
            JSONObject rel = null;
            String trimmed = resp.body != null ? resp.body.trim() : "";
            if (trimmed.startsWith("[")) {
                JSONArray arr = new JSONArray(trimmed);
                if (arr.length() > 0) rel = arr.getJSONObject(0);
            } else if (trimmed.startsWith("{")) {
                rel = new JSONObject(trimmed);
            }
            if (rel == null) {
                r.message = "No published release found.";
                return r;
            }
            r.latestTag = rel.optString("tag_name", "");
            r.releaseTitle = rel.optString("name", r.latestTag);
            r.releaseNotes = rel.optString(provider == PROVIDER_GITLAB ? "description" : "body", "");
            if (provider == PROVIDER_GITLAB) {
                JSONObject links = rel.optJSONObject("_links");
                if (links != null) {
                    String self = links.optString("self", "");
                    if (!self.isEmpty()) r.htmlUrl = self;
                }
                JSONObject assets = rel.optJSONObject("assets");
                if (assets != null) {
                    JSONArray linkArr = assets.optJSONArray("links");
                    int bestScore = -1;
                    if (linkArr != null) {
                        for (int i = 0; i < linkArr.length(); i++) {
                            JSONObject it = linkArr.optJSONObject(i);
                            if (it == null) continue;
                            String u = it.optString("direct_asset_url", "");
                            if (u.isEmpty()) u = it.optString("url", "");
                            if (u.isEmpty() || u.contains("/-/archive/")) continue;
                            String fname = it.optString("name", "");
                            if (fname.isEmpty()) {
                                int sl = u.lastIndexOf('/');
                                fname = (sl >= 0) ? u.substring(sl + 1) : u;
                            }
                            int sc = scoreAndroidAsset(fname, isLite);
                            if (sc > bestScore) {
                                bestScore = sc;
                                r.downloadUrl = u;
                                r.assetName = fname;
                            }
                        }
                    }
                }
            } else {
                String hu = rel.optString("html_url", "");
                if (!hu.isEmpty()) r.htmlUrl = hu;
                JSONArray assets = rel.optJSONArray("assets");
                int bestScore = -1;
                if (assets != null) {
                    for (int i = 0; i < assets.length(); i++) {
                        JSONObject it = assets.optJSONObject(i);
                        if (it == null) continue;
                        String apiAssetUrl = it.optString("url", "");
                        String browserUrl = it.optString("browser_download_url", "");
                        String u = (!isLite && !token.isEmpty() && !apiAssetUrl.isEmpty())
                                ? apiAssetUrl
                                : (!browserUrl.isEmpty() ? browserUrl : apiAssetUrl);
                        if (u.isEmpty()) continue;
                        String fname = it.optString("name", "");
                        if (fname.isEmpty()) {
                            int sl = (!browserUrl.isEmpty() ? browserUrl : u).lastIndexOf('/');
                            String base = (!browserUrl.isEmpty() ? browserUrl : u);
                            fname = (sl >= 0) ? base.substring(sl + 1) : base;
                        }
                        int sc = scoreAndroidAsset(fname, isLite);
                        if (sc > bestScore) {
                            bestScore = sc;
                            r.downloadUrl = u;
                            r.assetName = fname;
                        }
                    }
                }
            }
            if (!r.latestTag.isEmpty()) {
                r.hasRelease = true;
                r.updateAvailable = compareSemver(r.latestTag, APP_VERSION) > 0;
                r.message = r.updateAvailable
                        ? ("Update available: " + r.latestTag)
                        : ("Up to date (" + APP_VERSION + ")");
            } else {
                r.message = "Release metadata missing tag_name.";
            }
        } catch (Exception e) {
            r.message = "Failed to parse release JSON: " + e.getMessage();
        }
        return r;
    }

    private static UpdateResult pickBetter(UpdateResult primary, UpdateResult backup) {
        if (primary.updateAvailable) return primary;
        if (backup.updateAvailable) return backup;
        if (primary.hasRelease) return primary;
        if (backup.hasRelease) return backup;
        if (backup.networkOk && !primary.networkOk) return backup;
        return primary;
    }

    public static void checkForUpdatesAsync(final Context ctx, final boolean isLite,
                                            final boolean isManual, final UpdateCheckCallback cb) {
        new Thread(new Runnable() {
            @Override
            public void run() {
                UpdateResult chosen;
                if (isLite) {
                    UpdateResult gh = fetchRelease(ctx, PROVIDER_GITHUB, true);
                    if (!gh.networkOk || !gh.hasRelease || !gh.updateAvailable) {
                        UpdateResult gl = fetchRelease(ctx, PROVIDER_GITLAB, true);
                        chosen = pickBetter(gh, gl);
                    } else {
                        chosen = gh;
                    }
                } else {
                    boolean hasGh = !getSavedToken(ctx, PROVIDER_GITHUB).isEmpty();
                    boolean hasGl = !getSavedToken(ctx, PROVIDER_GITLAB).isEmpty();
                    if (hasGh && !hasGl) {
                        UpdateResult gh = fetchRelease(ctx, PROVIDER_GITHUB, false);
                        if (!gh.hasRelease) {
                            UpdateResult gl = fetchRelease(ctx, PROVIDER_GITLAB, false);
                            chosen = pickBetter(gh, gl);
                        } else {
                            chosen = gh;
                        }
                    } else if (!hasGh && hasGl) {
                        UpdateResult gl = fetchRelease(ctx, PROVIDER_GITLAB, false);
                        if (!gl.hasRelease) {
                            UpdateResult gh = fetchRelease(ctx, PROVIDER_GITHUB, false);
                            chosen = pickBetter(gl, gh);
                        } else {
                            chosen = gl;
                        }
                    } else if (hasGh && hasGl) {
                        UpdateResult gh = fetchRelease(ctx, PROVIDER_GITHUB, false);
                        if (!gh.networkOk || !gh.hasRelease || !gh.updateAvailable) {
                            UpdateResult gl = fetchRelease(ctx, PROVIDER_GITLAB, false);
                            chosen = pickBetter(gh, gl);
                        } else {
                            chosen = gh;
                        }
                    } else {
                        UpdateResult gl = fetchRelease(ctx, PROVIDER_GITLAB, false);
                        if (!gl.hasRelease) {
                            UpdateResult gh = fetchRelease(ctx, PROVIDER_GITHUB, false);
                            chosen = pickBetter(gl, gh);
                        } else {
                            chosen = gl;
                        }
                        if (!chosen.hasRelease && chosen.networkOk) {
                            chosen.authRequired = true;
                        }
                    }
                }
                if (cb != null) cb.onResult(chosen);
            }
        }, "ZcUpdateCheck").start();
    }

    private static boolean verifyZipMagic(File f) {
        if (f == null || !f.isFile() || f.length() < MIN_APK_BYTES || f.length() > MAX_APK_BYTES) return false;
        byte[] hdr = new byte[4];
        try (FileInputStream fis = new FileInputStream(f)) {
            int n = fis.read(hdr);
            return n == 4 && hdr[0] == 0x50 && hdr[1] == 0x4B && hdr[2] == 0x03 && hdr[3] == 0x04;
        } catch (Exception e) {
            return false;
        }
    }

    public static boolean verifyApkStructure(File f) {
        if (!verifyZipMagic(f)) return false;
        ZipFile zf = null;
        try {
            zf = new ZipFile(f);
            Enumeration<? extends ZipEntry> entries = zf.entries();
            boolean hasManifest = false;
            boolean hasDex = false;
            long totalUncomp = 0L;
            final long maxUncompTotal = 1024L * 1024L * 1024L;
            while (entries.hasMoreElements()) {
                ZipEntry e = entries.nextElement();
                String name = e.getName();
                if (name == null) return false;
                if (!e.isDirectory() && name.toLowerCase(Locale.US).endsWith(".apk")) {
                    return false; /* anti-dropper: disallow nested APKs */
                }
                long sz = e.getSize();
                if (sz > 0) {
                    totalUncomp += sz;
                    if (totalUncomp > maxUncompTotal) return false;
                }
                if ("AndroidManifest.xml".equals(name) && !e.isDirectory() && sz > 0) {
                    hasManifest = true;
                } else if ("classes.dex".equals(name) && !e.isDirectory() && sz > 0) {
                    hasDex = true;
                }
            }
            return hasManifest && hasDex;
        } catch (Exception e) {
            return false;
        } finally {
            if (zf != null) {
                try { zf.close(); } catch (Exception ignored) {}
            }
        }
    }

    private static String hostOf(String urlStr) {
        try {
            String h = new URL(urlStr).getHost();
            return h != null ? h.toLowerCase(Locale.US) : "";
        } catch (Exception e) {
            return "";
        }
    }

    public static boolean isHttpsUrl(String urlStr) {
        if (urlStr == null || urlStr.isEmpty()) return false;
        try {
            URL u = new URL(urlStr);
            String proto = u.getProtocol();
            String host = u.getHost();
            return "https".equalsIgnoreCase(proto) && host != null && !host.isEmpty();
        } catch (Exception e) {
            return false;
        }
    }

    public static boolean isTrustedReleaseHost(String urlStr) {
        if (!isHttpsUrl(urlStr)) return false;
        String h = hostOf(urlStr);
        if (h.isEmpty()) return false;
        return "github.com".equals(h)
                || "api.github.com".equals(h)
                || "codeload.github.com".equals(h)
                || "objects.githubusercontent.com".equals(h)
                || "release-assets.githubusercontent.com".equals(h)
                || h.endsWith(".githubusercontent.com")
                || "gitlab.com".equals(h)
                || "cdn.gitlab-static.net".equals(h)
                || h.endsWith(".gitlab.com")
                || h.endsWith(".gitlab.io");
    }

    private static String sha256Hex(byte[] data) {
        if (data == null || data.length == 0) return "";
        try {
            MessageDigest md = MessageDigest.getInstance("SHA-256");
            byte[] dig = md.digest(data);
            StringBuilder sb = new StringBuilder(dig.length * 2);
            for (byte b : dig) {
                int v = b & 0xFF;
                if (v < 16) sb.append('0');
                sb.append(Integer.toHexString(v));
            }
            return sb.toString();
        } catch (Exception e) {
            return "";
        }
    }

    @SuppressWarnings("deprecation")
    private static List<String> extractSigningCertSha256(PackageInfo pi) {
        List<String> out = new ArrayList<>();
        if (pi == null) return out;
        Signature[] sigs = null;
        if (Build.VERSION.SDK_INT >= 28 && pi.signingInfo != null) {
            SigningInfo si = pi.signingInfo;
            sigs = si.hasMultipleSigners() ? si.getApkContentsSigners() : si.getSigningCertificateHistory();
            if (sigs == null || sigs.length == 0) {
                sigs = si.getApkContentsSigners();
            }
        }
        if ((sigs == null || sigs.length == 0) && pi.signatures != null) {
            sigs = pi.signatures;
        }
        if (sigs == null) return out;
        for (Signature s : sigs) {
            if (s == null) continue;
            String hex = sha256Hex(s.toByteArray());
            if (!hex.isEmpty() && !out.contains(hex)) {
                out.add(hex);
            }
        }
        return out;
    }

    public static boolean digestsMatchAny(List<String> installedSha256, List<String> archiveSha256) {
        if (installedSha256 == null || installedSha256.isEmpty()
                || archiveSha256 == null || archiveSha256.isEmpty()) {
            return false;
        }
        for (String a : archiveSha256) {
            if (a == null || a.isEmpty()) continue;
            for (String b : installedSha256) {
                if (a.equalsIgnoreCase(b)) return true;
            }
        }
        return false;
    }

    @SuppressWarnings("deprecation")
    public static String verifyUpdateApkForSelfInstall(Context ctx, File apkFile) {
        if (ctx == null || !verifyApkStructure(apkFile)) {
            return "Downloaded APK failed ZIP/DEX/anti-nested-APK integrity check.";
        }
        try {
            PackageManager pm = ctx.getPackageManager();
            int flags = (Build.VERSION.SDK_INT >= 28)
                    ? PackageManager.GET_SIGNING_CERTIFICATES
                    : PackageManager.GET_SIGNATURES;
            PackageInfo archPi = pm.getPackageArchiveInfo(apkFile.getAbsolutePath(), flags);
            if (archPi == null || archPi.packageName == null || archPi.packageName.isEmpty()) {
                return "Could not parse update APK manifest/signature.";
            }
            if (!ctx.getPackageName().equals(archPi.packageName)) {
                return "Update APK package mismatch (" + archPi.packageName + ").";
            }
            PackageInfo instPi = pm.getPackageInfo(ctx.getPackageName(), flags);
            if (instPi == null) {
                return "Could not inspect installed application signature.";
            }
            long instVer = (Build.VERSION.SDK_INT >= 28) ? instPi.getLongVersionCode() : (long) instPi.versionCode;
            long archVer = (Build.VERSION.SDK_INT >= 28) ? archPi.getLongVersionCode() : (long) archPi.versionCode;
            if (archVer < instVer) {
                return "Update APK version downgrade rejected (" + archVer + " < " + instVer + ").";
            }
            List<String> instDigests = extractSigningCertSha256(instPi);
            List<String> archDigests = extractSigningCertSha256(archPi);
            if (!digestsMatchAny(instDigests, archDigests)) {
                return "Update APK signing certificate SHA-256 mismatch (rejected for security).";
            }
            return "";
        } catch (Exception e) {
            return "Update APK verification error: " + e.getMessage();
        }
    }

    public static void downloadUpdateApkAsync(final Context ctx, final boolean isLite, final int provider,
                                              final String downloadUrl, final String assetName,
                                              final DownloadProgressCallback progressCb,
                                              final DownloadDoneCallback doneCb) {
        new Thread(new Runnable() {
            @Override
            public void run() {
                if (downloadUrl == null || downloadUrl.isEmpty()) {
                    if (doneCb != null) doneCb.onDone(false, null, "No Android APK/ZIP asset URL in release.");
                    return;
                }
                if (!isTrustedReleaseHost(downloadUrl)) {
                    if (doneCb != null) doneCb.onDone(false, null, "Refused untrusted or non-HTTPS update URL.");
                    return;
                }
                File tmpDl = new File(ctx.getCacheDir(), "zc_update_download.tmp");
                File outApk = new File(ctx.getCacheDir(), "zucompleluxe_update.apk");
                if (tmpDl.exists()) tmpDl.delete();
                if (outApk.exists()) outApk.delete();

                HttpURLConnection conn = null;
                try {
                    String origHost = hostOf(downloadUrl);
                    String token = isLite ? "" : getSavedToken(ctx, provider);
                    int code = 0;
                    boolean refreshedOnce = false;

                    for (int attempt = 0; attempt < 3; attempt++) {
                        String curUrl = downloadUrl;
                        if (conn != null) {
                            conn.disconnect();
                            conn = null;
                        }
                        for (int redir = 0; redir < 6; redir++) {
                            if (!isHttpsUrl(curUrl)) {
                                if (doneCb != null) doneCb.onDone(false, null, "Refused non-HTTPS redirect during update download.");
                                return;
                            }
                            URL u = new URL(curUrl);
                            conn = (HttpURLConnection) u.openConnection();
                            conn.setRequestMethod("GET");
                            conn.setConnectTimeout(CONNECT_TIMEOUT_MS);
                            conn.setReadTimeout(DOWNLOAD_READ_TIMEOUT_MS);
                            conn.setInstanceFollowRedirects(false);
                            conn.setRequestProperty("User-Agent", USER_AGENT);
                            String curHost = hostOf(curUrl);
                            if (!token.isEmpty() && curHost.equals(origHost)) {
                                if (provider == PROVIDER_GITLAB) {
                                    if (attempt == 1) {
                                        conn.setRequestProperty("PRIVATE-TOKEN", token);
                                    } else {
                                        conn.setRequestProperty("Authorization", "Bearer " + token);
                                    }
                                } else {
                                    conn.setRequestProperty("Authorization", "Bearer " + token);
                                    conn.setRequestProperty("Accept", "application/octet-stream");
                                }
                            }
                            code = conn.getResponseCode();
                            if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
                                String loc = conn.getHeaderField("Location");
                                conn.disconnect();
                                conn = null;
                                if (loc == null || loc.isEmpty()) break;
                                curUrl = new URL(u, loc).toString();
                                if (!isHttpsUrl(curUrl)) {
                                    if (doneCb != null) doneCb.onDone(false, null, "Refused non-HTTPS redirect during update download.");
                                    return;
                                }
                                continue;
                            }
                            break;
                        }
                        if (code == 401 && provider == PROVIDER_GITLAB && !token.isEmpty()) {
                            if (attempt == 0) continue; /* retry with PRIVATE-TOKEN */
                            if (!refreshedOnce) {
                                refreshedOnce = true;
                                String refreshed = refreshGitLabTokenIfPossible(ctx, sActiveGameDirHint);
                                if (!refreshed.isEmpty()) {
                                    token = refreshed;
                                    continue;
                                }
                            }
                        }
                        break;
                    }

                    if (conn == null || code != 200) {
                        if (doneCb != null) doneCb.onDone(false, null, "Download failed (HTTP " + code + ").");
                        return;
                    }

                    long totalLen = conn.getContentLengthLong();
                    if (totalLen > MAX_APK_BYTES) {
                        if (doneCb != null) doneCb.onDone(false, null, "Download aborted: asset exceeds maximum size limit.");
                        return;
                    }
                    long readSum = 0L;
                    int lastPct = -1;
                    try (InputStream is = conn.getInputStream();
                         FileOutputStream fos = new FileOutputStream(tmpDl)) {
                        byte[] buf = new byte[32768];
                        int n;
                        while ((n = is.read(buf)) > 0) {
                            readSum += n;
                            if (readSum > MAX_APK_BYTES) {
                                throw new IllegalStateException("Download exceeded 512 MB safety limit.");
                            }
                            fos.write(buf, 0, n);
                            if (totalLen > 0 && progressCb != null) {
                                int pct = (int) Math.min(95L, (readSum * 95L) / totalLen);
                                if (pct != lastPct) {
                                    lastPct = pct;
                                    progressCb.onProgress(pct, "Downloading update (" + pct + "%)...");
                                }
                            }
                        }
                    }

                    if (!verifyZipMagic(tmpDl)) {
                        tmpDl.delete();
                        if (doneCb != null) doneCb.onDone(false, null, "Downloaded archive failed integrity check.");
                        return;
                    }

                    String lowName = (assetName != null && !assetName.isEmpty())
                            ? assetName.toLowerCase(Locale.US)
                            : downloadUrl.toLowerCase(Locale.US);
                    if (lowName.endsWith(".apk")) {
                        if (!tmpDl.renameTo(outApk)) {
                            try (FileInputStream fis = new FileInputStream(tmpDl);
                                 FileOutputStream fos = new FileOutputStream(outApk)) {
                                byte[] buf = new byte[32768];
                                int n;
                                while ((n = fis.read(buf)) > 0) fos.write(buf, 0, n);
                            }
                            tmpDl.delete();
                        }
                    } else {
                        if (progressCb != null) progressCb.onProgress(96, "Extracting APK from release ZIP...");
                        String preferred = isLite ? "zucompleluxe-lite.apk" : "zucompleluxe.apk";
                        File stageFallback = new File(ctx.getCacheDir(), "zucompleluxe_update_any.apk");
                        if (stageFallback.exists()) stageFallback.delete();
                        boolean extractedExact = false;
                        boolean extractedAny = false;
                        try (ZipInputStream zis = new ZipInputStream(new FileInputStream(tmpDl))) {
                            ZipEntry ze;
                            while ((ze = zis.getNextEntry()) != null) {
                                if (ze.isDirectory()) continue;
                                String base = new File(ze.getName()).getName().toLowerCase(Locale.US);
                                if (!base.endsWith(".apk")) continue;
                                File dst = base.equals(preferred) ? outApk : (!extractedExact ? stageFallback : null);
                                if (dst == null) continue;
                                long exBytes = 0L;
                                try (FileOutputStream fos = new FileOutputStream(dst)) {
                                    byte[] buf = new byte[32768];
                                    int n;
                                    while ((n = zis.read(buf)) > 0) {
                                        exBytes += n;
                                        if (exBytes > MAX_APK_BYTES) {
                                            throw new IllegalStateException("Extracted APK exceeded 512 MB safety limit.");
                                        }
                                        fos.write(buf, 0, n);
                                    }
                                }
                                if (dst == outApk) {
                                    extractedExact = true;
                                    break;
                                } else {
                                    extractedAny = true;
                                }
                            }
                        }
                        tmpDl.delete();
                        if (!extractedExact && extractedAny) {
                            stageFallback.renameTo(outApk);
                        } else if (stageFallback.exists()) {
                            stageFallback.delete();
                        }
                    }

                    if (!verifyApkStructure(outApk)) {
                        outApk.delete();
                        if (doneCb != null) doneCb.onDone(false, null, "Update APK failed ZIP/DEX structure check.");
                        return;
                    }
                    if (progressCb != null) progressCb.onProgress(100, "Verifying update signature...");
                    if (doneCb != null) doneCb.onDone(true, outApk, "");
                } catch (Exception e) {
                    if (tmpDl.exists()) tmpDl.delete();
                    if (outApk.exists()) outApk.delete();
                    if (doneCb != null) doneCb.onDone(false, null, "Update download error: " + e.getMessage());
                } finally {
                    if (conn != null) conn.disconnect();
                }
            }
        }, "ZcUpdateDownload").start();
    }

    public static String exportVerifiedApkToDownloads(Context ctx, File verifiedApk, boolean isLite, String versionTag) {
        if (ctx == null || verifiedApk == null || !verifiedApk.isFile()) return null;
        String safeTag = (versionTag != null) ? versionTag.replaceAll("[^A-Za-z0-9._-]", "") : "";
        if (safeTag.isEmpty()) safeTag = "update";
        String fileName = (isLite ? "ZuCompleluxe-lite-" : "ZuCompleluxe-") + safeTag + ".apk";
        String relDir = Environment.DIRECTORY_DOWNLOADS + "/ZuCompleluxe";
        String displayPath = "Download/ZuCompleluxe/" + fileName;

        if (Build.VERSION.SDK_INT >= 29) {
            ContentResolver cr = ctx.getContentResolver();
            Uri itemUri = null;
            try {
                try {
                    cr.delete(MediaStore.Downloads.EXTERNAL_CONTENT_URI,
                            MediaStore.MediaColumns.DISPLAY_NAME + "=? AND " + MediaStore.MediaColumns.RELATIVE_PATH + "=?",
                            new String[] { fileName, relDir + "/" });
                } catch (Exception ignored) {}

                ContentValues cv = new ContentValues();
                cv.put(MediaStore.MediaColumns.DISPLAY_NAME, fileName);
                cv.put(MediaStore.MediaColumns.MIME_TYPE, "application/vnd.android.package-archive");
                cv.put(MediaStore.MediaColumns.RELATIVE_PATH, relDir);
                cv.put(MediaStore.MediaColumns.IS_PENDING, 1);

                itemUri = cr.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, cv);
                if (itemUri != null) {
                    try (FileInputStream fis = new FileInputStream(verifiedApk);
                         OutputStream os = cr.openOutputStream(itemUri, "w")) {
                        if (os == null) throw new IllegalStateException("MediaStore output stream null");
                        byte[] buf = new byte[32768];
                        int n;
                        while ((n = fis.read(buf)) > 0) {
                            os.write(buf, 0, n);
                        }
                        os.flush();
                    }
                    ContentValues doneCv = new ContentValues();
                    doneCv.put(MediaStore.MediaColumns.IS_PENDING, 0);
                    cr.update(itemUri, doneCv, null, null);
                    return displayPath;
                }
            } catch (Exception e) {
                if (itemUri != null) {
                    try { cr.delete(itemUri, null, null); } catch (Exception ignored) {}
                }
            }
        }

        try {
            File dlRoot = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS);
            File subDir = new File(dlRoot, "ZuCompleluxe");
            if (!subDir.exists() && !subDir.mkdirs() && !subDir.isDirectory()) {
                return null;
            }
            File dst = new File(subDir, fileName);
            File tmp = new File(subDir, fileName + ".tmp");
            if (tmp.exists()) tmp.delete();
            try (FileInputStream fis = new FileInputStream(verifiedApk);
                 FileOutputStream fos = new FileOutputStream(tmp)) {
                byte[] buf = new byte[32768];
                int n;
                while ((n = fis.read(buf)) > 0) {
                    fos.write(buf, 0, n);
                }
                fos.getFD().sync();
            }
            if (dst.exists()) dst.delete();
            if (!tmp.renameTo(dst)) {
                tmp.delete();
                return null;
            }
            MediaScannerConnection.scanFile(ctx, new String[] { dst.getAbsolutePath() },
                    new String[] { "application/vnd.android.package-archive" }, null);
            return displayPath;
        } catch (Exception e) {
            return null;
        }
    }
}
