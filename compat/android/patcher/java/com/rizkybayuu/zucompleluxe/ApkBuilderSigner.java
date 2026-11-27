package com.rizkybayuu.zucompleluxe;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.math.BigInteger;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.security.KeyFactory;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.MessageDigest;
import java.security.PrivateKey;
import java.security.PublicKey;
import java.security.Signature;
import java.security.cert.CertificateFactory;
import java.security.spec.PKCS8EncodedKeySpec;
import java.security.spec.X509EncodedKeySpec;
import java.util.ArrayList;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.zip.CRC32;
import java.util.zip.Deflater;
import java.util.zip.Inflater;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

public final class ApkBuilderSigner {
    public static final String DEFAULT_APP_NAME = "Zuma Deluxe";
    public static final String BASE_PACKAGE_NAME = "com.rizkybayuu.zumadeluxe";

    private static final int APK_SIG_V2_BLOCK_ID = 0x7109871a;
    private static final int SIG_ALG_RSA_PKCS1_SHA256 = 0x0103;
    private static final int CHUNK_SIZE = 1024 * 1024;
    private static final byte[] APK_SIG_MAGIC =
            "APK Sig Block 42".getBytes(StandardCharsets.US_ASCII);

    private ApkBuilderSigner() {}

    public static String normalizeAppName(String raw) {
        if (raw == null) return DEFAULT_APP_NAME;
        StringBuilder sb = new StringBuilder();
        boolean prevSpace = true;
        for (int i = 0; i < raw.length(); i++) {
            char ch = raw.charAt(i);
            if (ch < ' ' || ch == 0x7F) continue;
            if (Character.isWhitespace(ch)) {
                if (!prevSpace) {
                    sb.append(' ');
                    prevSpace = true;
                }
            } else {
                sb.append(ch);
                prevSpace = false;
            }
        }
        String out = sb.toString().trim();
        if (out.isEmpty()) return DEFAULT_APP_NAME;
        if (out.length() > 48) out = out.substring(0, 48).trim();
        return out.isEmpty() ? DEFAULT_APP_NAME : out;
    }

    public static String derivePackageName(String rawAppName) {
        String name = normalizeAppName(rawAppName);
        if (DEFAULT_APP_NAME.equalsIgnoreCase(name)) {
            return BASE_PACKAGE_NAME;
        }
        String lower = name.toLowerCase(Locale.US);
        StringBuilder slug = new StringBuilder();
        boolean lastUnder = false;
        boolean hasExtraChars = false;
        for (int i = 0; i < lower.length(); i++) {
            char c = lower.charAt(i);
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
                slug.append(c);
                lastUnder = false;
            } else {
                if (c != ' ' && c != '_' && c != '-') {
                    hasExtraChars = true;
                }
                if (!lastUnder && slug.length() > 0) {
                    slug.append('_');
                    lastUnder = true;
                }
            }
        }
        while (slug.length() > 0 && slug.charAt(slug.length() - 1) == '_') {
            slug.setLength(slug.length() - 1);
        }
        if (slug.length() == 0 || (slug.charAt(0) >= '0' && slug.charAt(0) <= '9')) {
            slug.insert(0, "app_");
        }
        if (slug.length() > 28) {
            slug.setLength(28);
            while (slug.length() > 0 && slug.charAt(slug.length() - 1) == '_') {
                slug.setLength(slug.length() - 1);
            }
        }
        String s = slug.toString();
        if (hasExtraChars || "app".equals(s) || "app_".equals(s)) {
            String hash = shortSha256Hex(lower, 6);
            if (s.length() > 21) s = s.substring(0, 21);
            while (s.endsWith("_")) s = s.substring(0, s.length() - 1);
            s = (s.isEmpty() ? "app" : s) + "_" + hash;
        }
        return BASE_PACKAGE_NAME + "." + s;
    }

    private static String shortSha256Hex(String text, int hexChars) {
        try {
            MessageDigest md = MessageDigest.getInstance("SHA-256");
            byte[] dig = md.digest(text.getBytes(StandardCharsets.UTF_8));
            StringBuilder hex = new StringBuilder();
            for (int i = 0; i < dig.length && hex.length() < hexChars; i++) {
                hex.append(String.format(Locale.US, "%02x", dig[i] & 0xFF));
            }
            return hex.substring(0, Math.min(hexChars, hex.length()));
        } catch (Exception e) {
            return String.format(Locale.US, "%06x", Math.abs(text.hashCode()) & 0xFFFFFF);
        }
    }

    public static void buildAndSign(InputStream templateApkIn, File iconPngFile,
                                    String launchConfigText, File keyDir,
                                    File outApkFile) throws Exception {
        buildAndSign(templateApkIn, iconPngFile, launchConfigText,
                DEFAULT_APP_NAME, BASE_PACKAGE_NAME, keyDir, outApkFile);
    }

    public static void buildAndSign(InputStream templateApkIn, File iconPngFile,
                                    String launchConfigText, String appLabel,
                                    String packageName, File keyDir,
                                    File outApkFile) throws Exception {
        buildAndSign(templateApkIn, iconPngFile, launchConfigText,
                appLabel, packageName, null, null, keyDir, outApkFile);
    }

    public static void buildAndSign(InputStream templateApkIn, File iconPngFile,
                                    String launchConfigText, String appLabel,
                                    String packageName, String targetAbi,
                                    File aotElfFile, File keyDir,
                                    File outApkFile) throws Exception {
        String cleanLabel = normalizeAppName(appLabel);
        String cleanPkg = (packageName != null && !packageName.trim().isEmpty())
                ? packageName.trim()
                : derivePackageName(cleanLabel);
        String cleanAbi = (targetAbi != null && !targetAbi.trim().isEmpty())
                ? targetAbi.trim()
                : null;
        byte[] iconBytes = readFileBytes(iconPngFile);
        byte[] fgIconBytes = padPngForAdaptiveForeground(iconBytes);
        byte[] cfgBytes = launchConfigText.getBytes(StandardCharsets.UTF_8);

        List<ZipRecord> records = new ArrayList<>();
        boolean replacedIcon = false;
        boolean replacedFgIcon = false;
        boolean replacedConfig = false;
        String aotEntryName = (cleanAbi != null) ? ("lib/" + cleanAbi + "/libzuma_aot.so") : null;

        try (ZipInputStream zis = new ZipInputStream(templateApkIn)) {
            ZipEntry ze;
            while ((ze = zis.getNextEntry()) != null) {
                if (ze.isDirectory()) continue;
                String name = ze.getName();
                if (name.startsWith("META-INF/")) continue;
                if (cleanAbi != null && name.startsWith("lib/") && !name.startsWith("lib/" + cleanAbi + "/")) {
                    continue;
                }
                if (aotEntryName != null && aotEntryName.equals(name)) {
                    continue;
                }

                byte[] data;
                boolean storeAligned = false;
                if (name.endsWith("ic_launcher_foreground.png")) {
                    data = fgIconBytes;
                    replacedFgIcon = true;
                    storeAligned = true;
                } else if (name.endsWith("ic_launcher.png")) {
                    data = iconBytes;
                    replacedIcon = true;
                    storeAligned = true;
                } else if ("assets/zc_launch_config.txt".equals(name)) {
                    data = cfgBytes;
                    replacedConfig = true;
                } else if ("AndroidManifest.xml".equals(name)) {
                    data = patchAndroidManifestAxml(readAll(zis), cleanLabel, cleanPkg);
                } else if ("resources.arsc".equals(name)) {
                    data = patchResourcesArscPackage(readAll(zis), cleanPkg);
                    storeAligned = true;
                } else {
                    data = readAll(zis);
                    if (name.endsWith(".png")) {
                        storeAligned = true;
                    }
                }
                records.add(new ZipRecord(name, data, storeAligned));
            }
        }

        if (!replacedIcon) {
            records.add(new ZipRecord("res/mipmap-xxxhdpi-v4/ic_launcher.png", iconBytes, true));
        }
        if (!replacedFgIcon) {
            records.add(new ZipRecord("res/mipmap-xxxhdpi-v4/ic_launcher_foreground.png", fgIconBytes, true));
        }
        if (!replacedConfig) {
            records.add(new ZipRecord("assets/zc_launch_config.txt", cfgBytes, false));
        }
        if (aotEntryName != null && aotElfFile != null && aotElfFile.isFile()) {
            records.add(new ZipRecord(aotEntryName, readFileBytes(aotElfFile), false));
        }

        BuiltZip zip = buildCleanZip(records);

        SignerMaterial mat = loadOrCreateSigner(keyDir);
        byte[] signingBlock = buildApkV2SigningBlock(
                zip.section1Contents, zip.section3CentralDir, zip.eocdBytes,
                zip.section1Contents.length, mat);

        int finalCdOffset = zip.section1Contents.length + signingBlock.length;
        byte[] finalEocd = zip.eocdBytes.clone();
        putLe32(finalEocd, 16, finalCdOffset);

        try (FileOutputStream fos = new FileOutputStream(outApkFile)) {
            fos.write(zip.section1Contents);
            fos.write(signingBlock);
            fos.write(zip.section3CentralDir);
            fos.write(finalEocd);
        }
    }

    private static int readBe32(byte[] b, int off) {
        return ((b[off] & 0xff) << 24) | ((b[off + 1] & 0xff) << 16)
                | ((b[off + 2] & 0xff) << 8) | (b[off + 3] & 0xff);
    }

    private static void writeBe32(byte[] b, int off, int v) {
        b[off] = (byte) ((v >>> 24) & 0xff);
        b[off + 1] = (byte) ((v >>> 16) & 0xff);
        b[off + 2] = (byte) ((v >>> 8) & 0xff);
        b[off + 3] = (byte) (v & 0xff);
    }

    private static void writePngChunk(ByteArrayOutputStream out, String tag, byte[] data) throws Exception {
        byte[] hdr = new byte[8];
        int len = (data != null) ? data.length : 0;
        writeBe32(hdr, 0, len);
        byte[] tagBytes = tag.getBytes(StandardCharsets.US_ASCII);
        System.arraycopy(tagBytes, 0, hdr, 4, 4);
        out.write(hdr);
        if (len > 0) out.write(data);
        CRC32 crc = new CRC32();
        crc.update(tagBytes);
        if (len > 0) crc.update(data);
        byte[] cbuf = new byte[4];
        writeBe32(cbuf, 0, (int) crc.getValue());
        out.write(cbuf);
    }

    /**
     * Pads an 8-bit RGBA PNG onto a centered 1.5x (min 108x108) transparent canvas
     * so Android <adaptive-icon> safe-zone masking never crops edges or adds a solid backing.
     */
    public static byte[] padPngForAdaptiveForeground(byte[] srcPng) {
        try {
            if (srcPng == null || srcPng.length < 33) return srcPng;
            if ((srcPng[0] & 0xff) != 0x89 || srcPng[1] != 'P' || srcPng[2] != 'N' || srcPng[3] != 'G') {
                return srcPng;
            }
            int w = 0, h = 0, bitDepth = 0, colorType = 0;
            ByteArrayOutputStream idat = new ByteArrayOutputStream();
            int pos = 8;
            while (pos + 12 <= srcPng.length) {
                int clen = readBe32(srcPng, pos);
                if (clen < 0 || pos + 12 + clen > srcPng.length) break;
                String tag = new String(srcPng, pos + 4, 4, StandardCharsets.US_ASCII);
                if ("IHDR".equals(tag) && clen >= 13) {
                    w = readBe32(srcPng, pos + 8);
                    h = readBe32(srcPng, pos + 12);
                    bitDepth = srcPng[pos + 16] & 0xff;
                    colorType = srcPng[pos + 17] & 0xff;
                } else if ("IDAT".equals(tag)) {
                    idat.write(srcPng, pos + 8, clen);
                } else if ("IEND".equals(tag)) {
                    break;
                }
                pos += 12 + clen;
            }
            if (w <= 0 || h <= 0 || bitDepth != 8 || colorType != 6) {
                return srcPng;
            }

            byte[] comp = idat.toByteArray();
            int stride = w * 4;
            int rawLen = h * (1 + stride);
            byte[] raw = new byte[rawLen];
            Inflater inf = new Inflater();
            try {
                inf.setInput(comp);
                int got = 0;
                while (got < rawLen && !inf.finished()) {
                    int n = inf.inflate(raw, got, rawLen - got);
                    if (n == 0) {
                        if (inf.needsInput()) break;
                    }
                    got += n;
                }
            } finally {
                inf.end();
            }

            /* Unfilter RGBA scanlines cleanly */
            for (int y = 0; y < h; y++) {
                int rowOff = y * (1 + stride);
                int f = raw[rowOff] & 0xff;
                int prevOff = (y - 1) * (1 + stride);
                for (int x = 0; x < stride; x++) {
                    int val = raw[rowOff + 1 + x] & 0xff;
                    int a = (x >= 4) ? (raw[rowOff + 1 + x - 4] & 0xff) : 0;
                    int b = (y > 0) ? (raw[prevOff + 1 + x] & 0xff) : 0;
                    int c = (y > 0 && x >= 4) ? (raw[prevOff + 1 + x - 4] & 0xff) : 0;
                    int outV = val;
                    switch (f) {
                        case 1: outV = (val + a) & 0xff; break;
                        case 2: outV = (val + b) & 0xff; break;
                        case 3: outV = (val + ((a + b) >> 1)) & 0xff; break;
                        case 4: {
                            int p = a + b - c;
                            int pa = Math.abs(p - a), pb = Math.abs(p - b), pc = Math.abs(p - c);
                            int pr = (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
                            outV = (val + pr) & 0xff;
                            break;
                        }
                        default: break;
                    }
                    raw[rowOff + 1 + x] = (byte) outV;
                }
                raw[rowOff] = 0;
            }

            int nw = Math.max(108, (w * 3 + 1) / 2);
            int nh = Math.max(108, (h * 3 + 1) / 2);
            int ox = (nw - w) / 2;
            int oy = (nh - h) / 2;
            byte[] outRaw = new byte[nh * (1 + nw * 4)];
            for (int y = 0; y < h; y++) {
                System.arraycopy(raw, y * (1 + stride) + 1,
                        outRaw, (oy + y) * (1 + nw * 4) + 1 + ox * 4, stride);
            }

            Deflater def = new Deflater(6, false);
            ByteArrayOutputStream compOut = new ByteArrayOutputStream();
            try {
                def.setInput(outRaw);
                def.finish();
                byte[] tmp = new byte[8192];
                while (!def.finished()) {
                    int n = def.deflate(tmp);
                    if (n > 0) compOut.write(tmp, 0, n);
                }
            } finally {
                def.end();
            }

            ByteArrayOutputStream png = new ByteArrayOutputStream();
            png.write(new byte[]{(byte)0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a});
            byte[] ihdr = new byte[13];
            writeBe32(ihdr, 0, nw);
            writeBe32(ihdr, 4, nh);
            ihdr[8] = 8;
            ihdr[9] = 6;
            writePngChunk(png, "IHDR", ihdr);
            writePngChunk(png, "IDAT", compOut.toByteArray());
            writePngChunk(png, "IEND", null);
            return png.toByteArray();
        } catch (Exception e) {
            return srcPng;
        }
    }

    private static final class ZipRecord {
        final String name;
        final byte[] raw;
        final boolean storeAligned;
        ZipRecord(String name, byte[] raw, boolean storeAligned) {
            this.name = name;
            this.raw = raw;
            this.storeAligned = storeAligned;
        }
    }

    private static final class BuiltZip {
        final byte[] section1Contents;
        final byte[] section3CentralDir;
        final byte[] eocdBytes;
        BuiltZip(byte[] s1, byte[] s3, byte[] eocd) {
            this.section1Contents = s1;
            this.section3CentralDir = s3;
            this.eocdBytes = eocd;
        }
    }

    private static BuiltZip buildCleanZip(List<ZipRecord> records) throws Exception {
        ByteArrayOutputStream s1 = new ByteArrayOutputStream(8 * 1024 * 1024);
        ByteArrayOutputStream cd = new ByteArrayOutputStream(64 * 1024);

        for (ZipRecord rec : records) {
            byte[] nameBytes = rec.name.getBytes(StandardCharsets.UTF_8);
            CRC32 crc = new CRC32();
            crc.update(rec.raw);
            long crcVal = crc.getValue();

            int method;
            byte[] payload;
            if (rec.storeAligned) {
                method = 0;
                payload = rec.raw;
            } else {
                byte[] comp = deflateRaw(rec.raw);
                if (comp.length < rec.raw.length) {
                    method = 8;
                    payload = comp;
                } else {
                    method = 0;
                    payload = rec.raw;
                }
            }

            int localOff = s1.size();
            int extraLen = 0;
            if (method == 0) {
                int payloadPos = localOff + 30 + nameBytes.length;
                extraLen = (4 - (payloadPos % 4)) % 4;
            }

            ByteBuffer lfh = ByteBuffer.allocate(30).order(ByteOrder.LITTLE_ENDIAN);
            lfh.putInt(0x04034b50);
            lfh.putShort((short) 20);
            lfh.putShort((short) 0);
            lfh.putShort((short) method);
            lfh.putShort((short) 0);
            lfh.putShort((short) 0);
            lfh.putInt((int) crcVal);
            lfh.putInt(payload.length);
            lfh.putInt(rec.raw.length);
            lfh.putShort((short) nameBytes.length);
            lfh.putShort((short) extraLen);
            s1.write(lfh.array());
            s1.write(nameBytes);
            for (int i = 0; i < extraLen; i++) s1.write(0);
            s1.write(payload);

            ByteBuffer cdh = ByteBuffer.allocate(46).order(ByteOrder.LITTLE_ENDIAN);
            cdh.putInt(0x02014b50);
            cdh.putShort((short) 20);
            cdh.putShort((short) 20);
            cdh.putShort((short) 0);
            cdh.putShort((short) method);
            cdh.putShort((short) 0);
            cdh.putShort((short) 0);
            cdh.putInt((int) crcVal);
            cdh.putInt(payload.length);
            cdh.putInt(rec.raw.length);
            cdh.putShort((short) nameBytes.length);
            cdh.putShort((short) 0);
            cdh.putShort((short) 0);
            cdh.putShort((short) 0);
            cdh.putShort((short) 0);
            cdh.putInt(0);
            cdh.putInt(localOff);
            cd.write(cdh.array());
            cd.write(nameBytes);
        }

        byte[] s1Bytes = s1.toByteArray();
        byte[] cdBytes = cd.toByteArray();

        ByteBuffer eocd = ByteBuffer.allocate(22).order(ByteOrder.LITTLE_ENDIAN);
        eocd.putInt(0x06054b50);
        eocd.putShort((short) 0);
        eocd.putShort((short) 0);
        eocd.putShort((short) records.size());
        eocd.putShort((short) records.size());
        eocd.putInt(cdBytes.length);
        eocd.putInt(s1Bytes.length);
        eocd.putShort((short) 0);

        return new BuiltZip(s1Bytes, cdBytes, eocd.array());
    }

    private static byte[] deflateRaw(byte[] raw) {
        Deflater def = new Deflater(Deflater.DEFAULT_COMPRESSION, true);
        ByteArrayOutputStream bos = new ByteArrayOutputStream(raw.length / 2 + 64);
        try {
            def.setInput(raw);
            def.finish();
            byte[] buf = new byte[8192];
            while (!def.finished()) {
                int n = def.deflate(buf);
                if (n > 0) bos.write(buf, 0, n);
            }
        } finally {
            def.end();
        }
        return bos.toByteArray();
    }

    private static byte[] buildApkV2SigningBlock(
            byte[] s1, byte[] s3, byte[] eocdOrig, int cdOffsetOrig, SignerMaterial mat) throws Exception {
        byte[] eocdZeroed = eocdOrig.clone();
        putLe32(eocdZeroed, 16, cdOffsetOrig);

        byte[] digest = computeApkV2ContentDigest(s1, s3, eocdZeroed);

        byte[] digestEntry = concat(le32(SIG_ALG_RSA_PKCS1_SHA256), lenPrefixed(digest));
        byte[] digests = lenPrefixed(lenPrefixed(digestEntry));
        byte[] certificates = lenPrefixed(lenPrefixed(mat.certDer));
        byte[] signedData = concat(digests, certificates, le32(0));

        Signature sig = Signature.getInstance("SHA256withRSA");
        sig.initSign(mat.privateKey);
        sig.update(signedData);
        byte[] sigBytes = sig.sign();

        byte[] sigEntry = concat(le32(SIG_ALG_RSA_PKCS1_SHA256), lenPrefixed(sigBytes));
        byte[] signatures = lenPrefixed(sigEntry);
        byte[] pubKey = lenPrefixed(mat.publicKey.getEncoded());

        byte[] signer = concat(lenPrefixed(signedData), lenPrefixed(signatures), pubKey);
        byte[] v2Value = lenPrefixed(lenPrefixed(signer));

        byte[] pairValue = concat(le32(APK_SIG_V2_BLOCK_ID), v2Value);
        int rawBlockSize = 8 + 8 + pairValue.length + 8 + 16;
        int padZeroLen = (4096 - (rawBlockSize % 4096)) % 4096;
        int paddingPairBytes = (padZeroLen > 0) ? (8 + 4 + padZeroLen) : 0;

        int blockBodySize = (8 + pairValue.length) + paddingPairBytes + 8 + 16;
        ByteArrayOutputStream blk = new ByteArrayOutputStream(8 + blockBodySize);
        blk.write(le64(blockBodySize));
        blk.write(le64(pairValue.length));
        blk.write(pairValue);
        if (paddingPairBytes > 0) {
            blk.write(le64(4L + padZeroLen));
            blk.write(le32(0x42726577));
            blk.write(new byte[padZeroLen]);
        }
        blk.write(le64(blockBodySize));
        blk.write(APK_SIG_MAGIC);
        return blk.toByteArray();
    }

    private static byte[] computeApkV2ContentDigest(byte[] s1, byte[] s3, byte[] s4) throws Exception {
        byte[][] sections = { s1, s3, s4 };
        int totalChunks = 0;
        for (byte[] sec : sections) {
            totalChunks += Math.max(0, (sec.length + CHUNK_SIZE - 1) / CHUNK_SIZE);
        }

        ByteArrayOutputStream top = new ByteArrayOutputStream(5 + totalChunks * 32);
        top.write(0x5a);
        top.write(le32(totalChunks));

        MessageDigest md = MessageDigest.getInstance("SHA-256");
        for (byte[] sec : sections) {
            int off = 0;
            while (off < sec.length) {
                int len = Math.min(CHUNK_SIZE, sec.length - off);
                md.reset();
                md.update((byte) 0xa5);
                md.update(le32(len));
                md.update(sec, off, len);
                top.write(md.digest());
                off += len;
            }
        }
        md.reset();
        return md.digest(top.toByteArray());
    }

    private static final class SignerMaterial {
        final PrivateKey privateKey;
        final PublicKey publicKey;
        final byte[] certDer;
        SignerMaterial(PrivateKey priv, PublicKey pub, byte[] certDer) {
            this.privateKey = priv;
            this.publicKey = pub;
            this.certDer = certDer;
        }
    }

    private static SignerMaterial loadOrCreateSigner(File keyDir) throws Exception {
        File privFile = new File(keyDir, "zuma_local_rsa.pk8");
        File pubFile = new File(keyDir, "zuma_local_rsa.pub");
        File certFile = new File(keyDir, "zuma_local_cert.der");

        KeyFactory kf = KeyFactory.getInstance("RSA");
        if (privFile.isFile() && pubFile.isFile() && certFile.isFile()) {
            PrivateKey priv = kf.generatePrivate(new PKCS8EncodedKeySpec(readFileBytes(privFile)));
            PublicKey pub = kf.generatePublic(new X509EncodedKeySpec(readFileBytes(pubFile)));
            byte[] cert = readFileBytes(certFile);
            return new SignerMaterial(priv, pub, cert);
        }

        KeyPairGenerator kpg = KeyPairGenerator.getInstance("RSA");
        kpg.initialize(2048);
        KeyPair kp = kpg.generateKeyPair();
        byte[] certDer = generateSelfSignedX509(kp);
        CertificateFactory.getInstance("X.509").generateCertificate(new ByteArrayInputStream(certDer));

        writeFileBytes(privFile, kp.getPrivate().getEncoded());
        writeFileBytes(pubFile, kp.getPublic().getEncoded());
        writeFileBytes(certFile, certDer);
        return new SignerMaterial(kp.getPrivate(), kp.getPublic(), certDer);
    }

    private static byte[] generateSelfSignedX509(KeyPair kp) throws Exception {
        byte[] version = derTag(0xa0, derInt(new byte[]{0x02}));
        long serialNum = Math.abs(new Date().getTime()) | 1L;
        byte[] serial = derInt(BigInteger.valueOf(serialNum).toByteArray());

        byte[] rsaSha256Oid = {
            0x06, 0x09, 0x2a, (byte) 0x86, 0x48, (byte) 0x86, (byte) 0xf7,
            0x0d, 0x01, 0x01, 0x0b, 0x05, 0x00
        };
        byte[] algId = derSeq(rsaSha256Oid);

        byte[] cnOid = { 0x06, 0x03, 0x55, 0x04, 0x03 };
        byte[] rdn = derSet(derSeq(concat(cnOid, derUtf8("ZuCompleluxe Local App Signer"))));
        byte[] name = derSeq(rdn);

        byte[] notBefore = derTaggedTime((byte) 0x17, "250101000000Z");
        byte[] notAfter = derTaggedTime((byte) 0x18, "20550101000000Z");
        byte[] validity = derSeq(concat(notBefore, notAfter));

        byte[] spki = kp.getPublic().getEncoded();
        byte[] tbs = derSeq(concat(version, serial, algId, name, validity, name, spki));

        Signature sig = Signature.getInstance("SHA256withRSA");
        sig.initSign(kp.getPrivate());
        sig.update(tbs);
        byte[] sigBytes = sig.sign();

        byte[] bitStr = derTag(0x03, concat(new byte[]{0x00}, sigBytes));
        return derSeq(concat(tbs, algId, bitStr));
    }

    private static byte[] derSeq(byte[] content) { return derTag(0x30, content); }
    private static byte[] derSet(byte[] content) { return derTag(0x31, content); }
    private static byte[] derInt(byte[] val) { return derTag(0x02, val); }
    private static byte[] derUtf8(String s) {
        return derTag(0x0c, s.getBytes(StandardCharsets.UTF_8));
    }
    private static byte[] derTaggedTime(byte tag, String ascii) {
        return derTag(tag & 0xff, ascii.getBytes(StandardCharsets.US_ASCII));
    }

    private static byte[] derTag(int tag, byte[] content) {
        int len = content.length;
        ByteArrayOutputStream bos = new ByteArrayOutputStream(len + 6);
        bos.write(tag);
        if (len < 128) {
            bos.write(len);
        } else if (len < 256) {
            bos.write(0x81);
            bos.write(len);
        } else if (len < 65536) {
            bos.write(0x82);
            bos.write((len >> 8) & 0xff);
            bos.write(len & 0xff);
        } else {
            bos.write(0x83);
            bos.write((len >> 16) & 0xff);
            bos.write((len >> 8) & 0xff);
            bos.write(len & 0xff);
        }
        bos.write(content, 0, len);
        return bos.toByteArray();
    }

    private static byte[] le32(int v) {
        return ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN).putInt(v).array();
    }

    private static byte[] le64(long v) {
        return ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).putLong(v).array();
    }

    private static void putLe32(byte[] buf, int off, int v) {
        ByteBuffer.wrap(buf, off, 4).order(ByteOrder.LITTLE_ENDIAN).putInt(v);
    }

    private static byte[] lenPrefixed(byte[] data) {
        return concat(le32(data.length), data);
    }

    private static byte[] concat(byte[]... parts) {
        int total = 0;
        for (byte[] p : parts) total += p.length;
        byte[] out = new byte[total];
        int pos = 0;
        for (byte[] p : parts) {
            System.arraycopy(p, 0, out, pos, p.length);
            pos += p.length;
        }
        return out;
    }

    private static byte[] readFileBytes(File f) throws Exception {
        try (FileInputStream fis = new FileInputStream(f)) {
            return readAll(fis);
        }
    }

    private static void writeFileBytes(File f, byte[] b) throws Exception {
        try (FileOutputStream fos = new FileOutputStream(f)) {
            fos.write(b);
        }
    }

    private static byte[] readAll(InputStream in) throws Exception {
        ByteArrayOutputStream bos = new ByteArrayOutputStream();
        byte[] buf = new byte[16384];
        int n;
        while ((n = in.read(buf)) > 0) {
            bos.write(buf, 0, n);
        }
        return bos.toByteArray();
    }

    private static int readLe16(byte[] b, int off) {
        return (b[off] & 0xFF) | ((b[off + 1] & 0xFF) << 8);
    }

    private static int readLe32(byte[] b, int off) {
        return (b[off] & 0xFF) | ((b[off + 1] & 0xFF) << 8)
                | ((b[off + 2] & 0xFF) << 16) | ((b[off + 3] & 0xFF) << 24);
    }

    private static void putLe16(byte[] b, int off, int v) {
        b[off] = (byte) (v & 0xFF);
        b[off + 1] = (byte) ((v >>> 8) & 0xFF);
    }

    private static byte[] patchAndroidManifestAxml(byte[] axml, String newAppLabel, String newPkgName)
            throws Exception {
        if (axml == null || axml.length < 44) {
            throw new IllegalArgumentException("Invalid AndroidManifest.xml AXML size");
        }
        int resType = readLe16(axml, 0);
        int hdrSize = readLe16(axml, 2);
        int spType = readLe16(axml, 8);
        int spHdrSize = readLe16(axml, 10);
        int spChunkSize = readLe32(axml, 12);
        int strCount = readLe32(axml, 16);
        int styleCount = readLe32(axml, 20);
        int flags = readLe32(axml, 24);
        int stringsStart = readLe32(axml, 28);
        int stylesStart = readLe32(axml, 32);

        if (resType != 0x0003 || hdrSize != 8 || spType != 0x0001 ||
                8 + spChunkSize > axml.length || spHdrSize < 28) {
            throw new IllegalArgumentException("Unexpected AndroidManifest.xml AXML header");
        }

        boolean isUtf8 = (flags & 0x100) != 0;
        String[] strings = new String[strCount];
        int offsetsBase = 8 + spHdrSize;
        int stringsAbsBase = 8 + stringsStart;

        for (int i = 0; i < strCount; i++) {
            int relOff = readLe32(axml, offsetsBase + i * 4);
            int p = stringsAbsBase + relOff;
            String decoded;
            if (isUtf8) {
                int cLen = axml[p++] & 0xFF;
                if ((cLen & 0x80) != 0) p++;
                int bLen = axml[p++] & 0xFF;
                if ((bLen & 0x80) != 0) {
                    bLen = ((bLen & 0x7F) << 8) | (axml[p++] & 0xFF);
                }
                decoded = new String(axml, p, bLen, StandardCharsets.UTF_8);
            } else {
                int cLen = readLe16(axml, p);
                p += 2;
                if ((cLen & 0x8000) != 0) {
                    cLen = ((cLen & 0x7FFF) << 16) | readLe16(axml, p);
                    p += 2;
                }
                decoded = new String(axml, p, cLen * 2, StandardCharsets.UTF_16LE);
            }
            if (DEFAULT_APP_NAME.equals(decoded)) {
                strings[i] = newAppLabel;
            } else if (BASE_PACKAGE_NAME.equals(decoded)) {
                strings[i] = newPkgName;
            } else {
                strings[i] = decoded;
            }
        }

        ByteArrayOutputStream strPoolData = new ByteArrayOutputStream(spChunkSize);
        int[] newOffsets = new int[strCount];
        for (int i = 0; i < strCount; i++) {
            newOffsets[i] = strPoolData.size();
            String s = strings[i];
            int len = s.length();
            if (len >= 0x8000) {
                int hi = ((len >>> 16) & 0x7FFF) | 0x8000;
                int lo = len & 0xFFFF;
                strPoolData.write(hi & 0xFF);
                strPoolData.write((hi >>> 8) & 0xFF);
                strPoolData.write(lo & 0xFF);
                strPoolData.write((lo >>> 8) & 0xFF);
            } else {
                strPoolData.write(len & 0xFF);
                strPoolData.write((len >>> 8) & 0xFF);
            }
            byte[] utf16 = s.getBytes(StandardCharsets.UTF_16LE);
            strPoolData.write(utf16, 0, utf16.length);
            strPoolData.write(0);
            strPoolData.write(0);
        }
        while ((strPoolData.size() & 3) != 0) {
            strPoolData.write(0);
        }

        byte[] stylesBytes = new byte[0];
        if (styleCount > 0 && stylesStart > stringsStart && 8 + stylesStart < 8 + spChunkSize) {
            int sLen = (8 + spChunkSize) - (8 + stylesStart);
            stylesBytes = new byte[sLen];
            System.arraycopy(axml, 8 + stylesStart, stylesBytes, 0, sLen);
        }

        byte[] newStrBytes = strPoolData.toByteArray();
        int newStringsStart = spHdrSize + (strCount + styleCount) * 4;
        int newStylesStart = (styleCount > 0) ? (newStringsStart + newStrBytes.length) : 0;
        int newSpChunkSize = newStringsStart + newStrBytes.length + stylesBytes.length;

        int tailStart = 8 + spChunkSize;
        int tailLen = axml.length - tailStart;
        byte[] out = new byte[8 + newSpChunkSize + tailLen];

        System.arraycopy(axml, 0, out, 0, 8 + spHdrSize);
        putLe32(out, 4, out.length);
        putLe32(out, 12, newSpChunkSize);
        putLe32(out, 24, flags & ~0x101);
        putLe32(out, 28, newStringsStart);
        putLe32(out, 32, newStylesStart);
        for (int i = 0; i < strCount; i++) {
            putLe32(out, offsetsBase + i * 4, newOffsets[i]);
        }
        if (styleCount > 0) {
            System.arraycopy(axml, offsetsBase + strCount * 4, out, offsetsBase + strCount * 4, styleCount * 4);
        }
        System.arraycopy(newStrBytes, 0, out, 8 + newStringsStart, newStrBytes.length);
        if (stylesBytes.length > 0) {
            System.arraycopy(stylesBytes, 0, out, 8 + newStylesStart, stylesBytes.length);
        }
        System.arraycopy(axml, tailStart, out, 8 + newSpChunkSize, tailLen);
        return out;
    }

    private static byte[] patchResourcesArscPackage(byte[] arsc, String newPkgName) {
        if (arsc == null || arsc.length < 12) return arsc;
        int topType = readLe16(arsc, 0);
        int pos = readLe16(arsc, 2);
        if (topType != 0x0002) return arsc;

        byte[] out = arsc.clone();
        while (pos + 8 <= out.length) {
            int cType = readLe16(out, pos);
            int cSize = readLe32(out, pos + 4);
            if (cType == 0x0200 && pos + 268 <= out.length) {
                for (int i = pos + 12; i < pos + 268; i++) {
                    out[i] = 0;
                }
                int maxChars = Math.min(127, newPkgName.length());
                for (int i = 0; i < maxChars; i++) {
                    putLe16(out, pos + 12 + i * 2, newPkgName.charAt(i));
                }
                break;
            }
            if (cSize <= 0) break;
            pos += cSize;
        }
        return out;
    }

    public static void main(String[] args) throws Exception {
        if (args.length < 5) {
            System.err.println("Usage: ApkBuilderSigner <runner_template.apk> <icon.png> <game_dir> <mode> <out.apk> [key_dir] [app_name]");
            System.exit(1);
        }
        File tpl = new File(args[0]);
        File icon = new File(args[1]);
        String cfg = "game_dir=" + args[2] + "\nmode=" + args[3] + "\nedition=full\n";
        File out = new File(args[4]);
        File kdir = new File(args.length >= 6 ? args[5] : new File(out.getParentFile(), "local_signer").getAbsolutePath());
        String label = (args.length >= 7) ? normalizeAppName(args[6]) : DEFAULT_APP_NAME;
        String pkg = derivePackageName(label);
        kdir.mkdirs();
        try (InputStream is = new FileInputStream(tpl)) {
            buildAndSign(is, icon, cfg, label, pkg, kdir, out);
        }
        System.out.println("Generated & APK v2 signed: " + out.getAbsolutePath()
                + " (label=\"" + label + "\", pkg=" + pkg + ", " + out.length() + " bytes)");
    }
}
