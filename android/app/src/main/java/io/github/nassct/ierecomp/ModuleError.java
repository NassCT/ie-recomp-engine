package io.github.nassct.ierecomp;

import java.io.EOFException;
import java.io.FileNotFoundException;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.ZipException;

/**
 * Classifies module import and launch exceptions into stable, player-facing error codes so the
 * Android host app always displays localized, actionable guidance in all 6 languages rather than
 * raw technical exception strings (roadmap 2.7.e).
 *
 * Pure Java 8 (no Android dependencies) for direct JVM unit testing.
 */
public final class ModuleError {
    public enum Code {
        CANNOT_OPEN_FILE,
        INVALID_ARCHIVE,
        MISSING_MANIFEST,
        INVALID_MANIFEST,
        UNSUPPORTED_FORMAT,
        NOT_HOST_ONLY,
        ENGINE_MISMATCH,
        ABI_MISMATCH,
        UNSAFE_ARCHIVE,
        ARCHIVE_TOO_LARGE,
        INTEGRITY_MISMATCH,
        INVALID_BINARY,
        STORAGE_IO
    }

    public static final class Detail {
        public final Code code;
        public final String arg1;
        public final String arg2;

        public Detail(Code code, String arg1, String arg2) {
            this.code = code;
            this.arg1 = arg1 == null ? "" : arg1;
            this.arg2 = arg2 == null ? "" : arg2;
        }

        public Detail(Code code) {
            this(code, "", "");
        }
    }

    private static final Pattern ENGINE_MISMATCH_RE = Pattern.compile(
            "Module built for engine\\s+([^,\\s]+),\\s+host requires\\s+([^\\s(]+)");
    private static final Pattern ABI_MISMATCH_RE = Pattern.compile(
            "Module CPU ABI\\s+([^\\s]+)\\s+does not match\\s+([^\\s]+)");

    private ModuleError() {}

    public static Detail classify(Throwable error) {
        if (error == null) {
            return new Detail(Code.STORAGE_IO);
        }
        if (error instanceof FileNotFoundException) {
            return new Detail(Code.CANNOT_OPEN_FILE);
        }
        if (error instanceof ZipException || error instanceof EOFException) {
            return new Detail(Code.INVALID_ARCHIVE);
        }
        String msg = error.getMessage();
        if (msg == null || msg.trim().isEmpty()) {
            return new Detail(Code.STORAGE_IO);
        }

        Matcher eng = ENGINE_MISMATCH_RE.matcher(msg);
        if (eng.find()) {
            return new Detail(Code.ENGINE_MISMATCH, eng.group(1), eng.group(2));
        }
        Matcher abi = ABI_MISMATCH_RE.matcher(msg);
        if (abi.find()) {
            return new Detail(Code.ABI_MISMATCH, abi.group(1), abi.group(2));
        }

        String lower = msg.toLowerCase(Locale.ROOT);
        if (lower.contains("cannot open selected document")) {
            return new Detail(Code.CANNOT_OPEN_FILE);
        }
        if (lower.contains("empty or not a valid zip")) {
            return new Detail(Code.INVALID_ARCHIVE);
        }
        if (lower.contains("module.json is absent") || lower.contains("manifest file is absent")) {
            return new Detail(Code.MISSING_MANIFEST);
        }
        if (lower.contains("host_only=true")) {
            return new Detail(Code.NOT_HOST_ONLY);
        }
        if (lower.contains("format_version") || lower.contains("abi version")) {
            return new Detail(Code.UNSUPPORTED_FORMAT);
        }
        if (lower.contains("unsafe path")
                || lower.contains("escapes module directory")
                || lower.contains("duplicate entry")
                || lower.contains("outside module directory")) {
            return new Detail(Code.UNSAFE_ARCHIVE);
        }
        if (lower.contains("exceeds entry count limit")
                || lower.contains("exceeds uncompressed size limit")
                || lower.contains("exceeds size limit")
                || lower.contains("exceeds maximum allowed size")) {
            return new Detail(Code.ARCHIVE_TOO_LARGE);
        }
        if (lower.contains("sha-256")) {
            return new Detail(Code.INTEGRITY_MISMATCH);
        }
        if (lower.contains("not a valid elf")) {
            return new Detail(Code.INVALID_BINARY);
        }
        if (lower.contains("module.json")
                || lower.contains("json nesting")
                || lower.contains("declared module library is absent")
                || lower.contains("declared data package is absent")
                || lower.contains("declared achievements file is absent")) {
            return new Detail(Code.INVALID_MANIFEST);
        }
        return new Detail(Code.STORAGE_IO);
    }
}
