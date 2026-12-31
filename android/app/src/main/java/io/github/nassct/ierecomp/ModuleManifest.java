package io.github.nassct.ierecomp;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * Parsed representation of a game module's {@code module.json} manifest (roadmap 2.7.e,
 * decision 0010). Pure Java 8 (API 24+ compatible) so it runs both inside the Android host app
 * and in standalone JVM unit tests.
 */
public final class ModuleManifest {
    public static final int FORMAT_VERSION = 1;
    public static final int ABI_VERSION = 1;
    public static final int ABI_VERSION_3DS = 3;
    public static final String HOST_APP_ID = "io.github.nassct.ierecomp";
    public static final int MAX_MANIFEST_BYTES = 256 * 1024;

    public final int formatVersion;
    public final int abiVersion;
    public final boolean hostOnly;
    public final String engineVersion;
    public final String sdlVersion;
    public final String abi;
    public final String moduleId;
    public final String gameId;
    public final String gameCode;
    public final String region;
    public final List<String> languages;
    public final String title;
    public final String subtitle;
    public final String library;
    public final String librarySha256;
    public final String pak;
    public final String pakSha256;
    public final String achievements;
    public final String signerFingerprint;
    public final String signature;
    public final String engine;
    public final String cartridgeSha256;

    public ModuleManifest(
            int formatVersion,
            int abiVersion,
            boolean hostOnly,
            String engineVersion,
            String sdlVersion,
            String abi,
            String moduleId,
            String gameId,
            String gameCode,
            String region,
            List<String> languages,
            String title,
            String subtitle,
            String library,
            String librarySha256,
            String pak,
            String pakSha256,
            String achievements,
            String signerFingerprint,
            String signature) {
        this(formatVersion, abiVersion, hostOnly, engineVersion, sdlVersion, abi, moduleId, gameId,
                gameCode, region, languages, title, subtitle, library, librarySha256, pak, pakSha256,
                achievements, signerFingerprint, signature, "ds", "");
    }

    private ModuleManifest(int formatVersion, int abiVersion, boolean hostOnly, String engineVersion,
            String sdlVersion, String abi, String moduleId, String gameId, String gameCode,
            String region, List<String> languages, String title, String subtitle, String library,
            String librarySha256, String pak, String pakSha256, String achievements,
            String signerFingerprint, String signature, String engine, String cartridgeSha256) {
        this.formatVersion = formatVersion;
        this.abiVersion = abiVersion;
        this.hostOnly = hostOnly;
        this.engineVersion = nonNull(engineVersion);
        this.sdlVersion = nonNull(sdlVersion);
        this.abi = nonNull(abi);
        this.moduleId = nonNull(moduleId);
        this.gameId = nonNull(gameId);
        this.gameCode = nonNull(gameCode);
        this.region = nonNull(region);
        this.languages = Collections.unmodifiableList(new ArrayList<String>(languages));
        this.title = nonNull(title);
        this.subtitle = nonNull(subtitle);
        this.library = nonNull(library);
        this.librarySha256 = nonNull(librarySha256).toLowerCase(Locale.ROOT);
        this.pak = nonNull(pak);
        this.pakSha256 = nonNull(pakSha256).toLowerCase(Locale.ROOT);
        this.achievements = nonNull(achievements);
        this.signerFingerprint = nonNull(signerFingerprint).toLowerCase(Locale.ROOT);
        this.signature = nonNull(signature);
        this.engine = engine == null || engine.isEmpty() ? "ds" : engine;
        this.cartridgeSha256 = nonNull(cartridgeSha256).toLowerCase(Locale.ROOT);
    }

    public boolean is3ds() { return "3ds".equals(engine); }
    public static boolean is3dsGameCode(String code) {
        return code != null && code.matches("AX[GBS][PZ]");
    }

    /** Always displays region AND languages together for the game library picker. */
    public String formatRegionAndLanguages() {
        StringBuilder sb = new StringBuilder();
        sb.append(region);
        if (!languages.isEmpty()) {
            sb.append(" · ");
            for (int i = 0; i < languages.size(); i++) {
                if (i > 0) sb.append(", ");
                sb.append(languages.get(i).toUpperCase(Locale.ROOT));
            }
        }
        return sb.toString();
    }

    public String displayName() {
        if (subtitle.isEmpty() || title.contains(subtitle)) {
            return title;
        }
        return title + " — " + subtitle;
    }

    public static boolean isSafeModuleId(String id) {
        if (id == null || id.isEmpty() || id.length() > 64) return false;
        for (int i = 0; i < id.length(); i++) {
            char c = id.charAt(i);
            boolean ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                    || (c >= '0' && c <= '9') || c == '_' || c == '-';
            if (!ok) return false;
        }
        return true;
    }

    public static boolean isSafeRelativePath(String rel) {
        if (rel == null || rel.isEmpty() || rel.charAt(0) == '/' || rel.charAt(rel.length() - 1) == '/') {
            return false;
        }
        int start = 0;
        while (start <= rel.length()) {
            int slash = rel.indexOf('/', start);
            int end = (slash < 0) ? rel.length() : slash;
            if (end == start) return false;
            String seg = rel.substring(start, end);
            if (".".equals(seg) || "..".equals(seg)) return false;
            for (int i = 0; i < seg.length(); i++) {
                char c = seg.charAt(i);
                if (c == '\\' || c == ':' || c == '\0') return false;
            }
            if (slash < 0) break;
            start = slash + 1;
        }
        return true;
    }

    /** Renames a finished file over the one it replaces: whole or not at all on Android. Windows, where
     * only the tests run, does not rename over a file. */
    static boolean replaceFile(File from, File to) {
        return from.renameTo(to) || (File.separatorChar == '\\' && to.delete() && from.renameTo(to));
    }

    public static boolean isValidSha256Hex(String hex) {
        if (hex == null || hex.length() != 64) return false;
        for (int i = 0; i < 64; i++) {
            char c = hex.charAt(i);
            boolean ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
            if (!ok) return false;
        }
        return true;
    }

    public static boolean isValidLibraryPath(String rel) {
        if (!isSafeRelativePath(rel)) return false;
        int slash = rel.lastIndexOf('/');
        String name = (slash < 0) ? rel : rel.substring(slash + 1);
        return name.startsWith("lib") && name.endsWith(".so") && name.length() >= 7;
    }

    /**
     * Validates manifest schema, host-only flag, engine version, ABI version and CPU ABI.
     * Throws {@link IllegalArgumentException} with a clear player-facing message on mismatch.
     */
    public void validate(String expectedEngineVersion, String expectedCpuAbi) {
        validate(expectedEngineVersion, expectedCpuAbi, "");
    }

    /** The optional 3DS host has a separate engine version and its own native ABI.
     * An older/DS-only app refuses those modules rather than loading them as DS code.
     */
    public void validate(String expectedEngineVersion, String expectedCpuAbi, String expected3dsVersion) {
        if (!"ds".equals(engine) && !is3ds()) {
            throw new IllegalArgumentException("Unknown module engine: " + engine);
        }
        if (is3ds() && (expected3dsVersion == null || expected3dsVersion.isEmpty())) {
            throw new IllegalArgumentException("This host has no 3DS engine");
        }
        if (is3ds()) expectedEngineVersion = expected3dsVersion;
        int expectedAbiVersion = is3ds() ? ABI_VERSION_3DS : ABI_VERSION;
        if (formatVersion != FORMAT_VERSION) {
            throw new IllegalArgumentException("Unsupported module format_version: " + formatVersion);
        }
        if (abiVersion != expectedAbiVersion) {
            throw new IllegalArgumentException(
                    "Incompatible module ABI version " + abiVersion + " (host expects " + expectedAbiVersion + ")");
        }
        if (!hostOnly) {
            throw new IllegalArgumentException("Module must declare host_only=true (decision 0010)");
        }
        if (engineVersion.isEmpty()) {
            throw new IllegalArgumentException("module.json: engine_version is empty");
        }
        if (expectedEngineVersion != null && !expectedEngineVersion.isEmpty()
                && !expectedEngineVersion.equals(engineVersion)) {
            throw new IllegalArgumentException("Module built for engine " + engineVersion
                    + ", host requires " + expectedEngineVersion + " (rebuild module on PC)");
        }
        if (abi.isEmpty()) {
            throw new IllegalArgumentException("module.json: abi is empty");
        }
        if (expectedCpuAbi != null && !expectedCpuAbi.isEmpty() && !expectedCpuAbi.equals(abi)) {
            throw new IllegalArgumentException("Module CPU ABI " + abi + " does not match " + expectedCpuAbi);
        }
        if (!isSafeModuleId(moduleId)) {
            throw new IllegalArgumentException("module.json: invalid module_id");
        }
        if (!isSafeModuleId(gameId)) {
            throw new IllegalArgumentException("module.json: invalid game_id");
        }
        if (gameCode.length() != 4) {
            throw new IllegalArgumentException("module.json: game_code must be 4 characters");
        }
        for (int i = 0; i < 4; i++) {
            char c = gameCode.charAt(i);
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
                throw new IllegalArgumentException("module.json: game_code must be uppercase alphanumeric");
            }
        }
        if (region.isEmpty() || languages.isEmpty() || title.isEmpty()) {
            throw new IllegalArgumentException("module.json: region, languages and title are required");
        }
        if (!isValidLibraryPath(library)) {
            throw new IllegalArgumentException("module.json: invalid library path: " + library);
        }
        if (!isValidSha256Hex(librarySha256)) {
            throw new IllegalArgumentException("module.json: invalid library_sha256");
        }
        if (is3ds()) {
            // The game module carries code only. The player supplies the same cartridge
            // on the phone; raw 3DS images are not embedded in module bundles.
            String expectedId = gameCode.startsWith("AXG") ? "ie3ogre"
                    : gameCode.startsWith("AXB") ? "ie3bomb" : "ie3spark";
            if (gameCode.endsWith("Z")) expectedId += "-esit";
            if (!"ie3_eur".equals(gameId) || !is3dsGameCode(gameCode)
                    || !expectedId.equals(moduleId) || !"libie3_eur.so".equals(library)) {
                throw new IllegalArgumentException("module.json: unknown 3DS game or module library");
            }
            if (!achievements.isEmpty() && !"achievements/achievements.json".equals(achievements)) {
                throw new IllegalArgumentException("module.json: invalid 3DS achievements path");
            }
            if (!pak.isEmpty() || !pakSha256.isEmpty() || !isValidSha256Hex(cartridgeSha256)) {
                throw new IllegalArgumentException("module.json: 3DS requires cartridge_sha256, not a package");
            }
        } else if (!cartridgeSha256.isEmpty()) {
            throw new IllegalArgumentException("module.json: cartridge_sha256 is for 3DS modules");
        }
        if (!pak.isEmpty()) {
            if (!isSafeRelativePath(pak)) {
                throw new IllegalArgumentException("module.json: invalid pak path");
            }
            if (!isValidSha256Hex(pakSha256)) {
                throw new IllegalArgumentException("module.json: invalid pak_sha256");
            }
        }
        if (!achievements.isEmpty() && !isSafeRelativePath(achievements)) {
            throw new IllegalArgumentException("module.json: invalid achievements path");
        }
        if (!signerFingerprint.isEmpty() && !isValidSha256Hex(signerFingerprint)) {
            throw new IllegalArgumentException("module.json: invalid signer_fingerprint");
        }
    }

    public static ModuleManifest readFile(File file) throws IOException {
        if (file.length() > MAX_MANIFEST_BYTES) {
            throw new IOException("module.json exceeds size limit");
        }
        byte[] buf = new byte[(int) file.length()];
        try (FileInputStream in = new FileInputStream(file)) {
            int offset = 0;
            while (offset < buf.length) {
                int n = in.read(buf, offset, buf.length - offset);
                if (n < 0) break;
                offset += n;
            }
            return parse(new String(buf, 0, offset, StandardCharsets.UTF_8));
        }
    }

    public static ModuleManifest parse(String jsonText) {
        if (jsonText == null) {
            throw new IllegalArgumentException("module.json text is null");
        }
        Object parsed = new JsonReader(jsonText).parseDocument();
        if (!(parsed instanceof Map)) {
            throw new IllegalArgumentException("module.json must be a JSON object");
        }
        @SuppressWarnings("unchecked")
        Map<String, Object> obj = (Map<String, Object>) parsed;

        int formatVersion = requireInt(obj, "format_version");
        int abiVersion = requireInt(obj, "abi_version");
        boolean hostOnly = requireBool(obj, "host_only");
        String engineVersion = optString(obj, "engine_version");
        String sdlVersion = optString(obj, "sdl_version");
        String abi = optString(obj, "abi");
        String moduleId = optString(obj, "module_id");
        String gameId = optString(obj, "game_id");
        String gameCode = optString(obj, "game_code");
        String region = optString(obj, "region");
        List<String> languages = requireStringList(obj, "languages");
        String title = optString(obj, "title");
        String subtitle = optString(obj, "subtitle");
        String library = optString(obj, "library");
        String librarySha256 = optString(obj, "library_sha256");
        String pak = optString(obj, "pak");
        String pakSha256 = optString(obj, "pak_sha256");
        String achievements = optString(obj, "achievements");
        String signerFingerprint = optString(obj, "signer_fingerprint");
        String signature = optString(obj, "signature");
        String engine = optString(obj, "engine");
        String cartridgeSha256 = optString(obj, "cartridge_sha256");

        return new ModuleManifest(
                formatVersion, abiVersion, hostOnly, engineVersion, sdlVersion, abi,
                moduleId, gameId, gameCode, region, languages, title, subtitle,
                library, librarySha256, pak, pakSha256, achievements, signerFingerprint, signature,
                engine, cartridgeSha256);
    }

    public String toJson() {
        StringBuilder sb = new StringBuilder();
        sb.append("{\n");
        appendField(sb, "format_version", Integer.toString(formatVersion), false, true);
        appendField(sb, "abi_version", Integer.toString(abiVersion), false, true);
        appendField(sb, "host_only", Boolean.toString(hostOnly), false, true);
        appendField(sb, "engine_version", engineVersion, true, true);
        if (!"ds".equals(engine)) appendField(sb, "engine", engine, true, true);
        if (!cartridgeSha256.isEmpty()) appendField(sb, "cartridge_sha256", cartridgeSha256, true, true);
        appendField(sb, "sdl_version", sdlVersion, true, true);
        appendField(sb, "abi", abi, true, true);
        appendField(sb, "module_id", moduleId, true, true);
        appendField(sb, "game_id", gameId, true, true);
        appendField(sb, "game_code", gameCode, true, true);
        appendField(sb, "region", region, true, true);
        sb.append("  \"languages\": [");
        for (int i = 0; i < languages.size(); i++) {
            if (i > 0) sb.append(", ");
            sb.append('"').append(escapeJson(languages.get(i))).append('"');
        }
        sb.append("],\n");
        appendField(sb, "title", title, true, true);
        if (!subtitle.isEmpty()) appendField(sb, "subtitle", subtitle, true, true);
        appendField(sb, "library", library, true, true);
        boolean moreAfterLib = !pak.isEmpty() || !achievements.isEmpty()
                || !signerFingerprint.isEmpty() || !signature.isEmpty();
        appendField(sb, "library_sha256", librarySha256, true, moreAfterLib);
        if (!pak.isEmpty()) {
            boolean moreAfterPak = !achievements.isEmpty() || !signerFingerprint.isEmpty() || !signature.isEmpty();
            appendField(sb, "pak", pak, true, true);
            appendField(sb, "pak_sha256", pakSha256, true, moreAfterPak);
        }
        if (!achievements.isEmpty()) {
            boolean more = !signerFingerprint.isEmpty() || !signature.isEmpty();
            appendField(sb, "achievements", achievements, true, more);
        }
        if (!signerFingerprint.isEmpty()) {
            appendField(sb, "signer_fingerprint", signerFingerprint, true, !signature.isEmpty());
        }
        if (!signature.isEmpty()) {
            appendField(sb, "signature", signature, true, false);
        }
        sb.append("}\n");
        return sb.toString();
    }

    private static void appendField(StringBuilder sb, String key, String value, boolean quote, boolean comma) {
        sb.append("  \"").append(key).append("\": ");
        if (quote) {
            sb.append('"').append(escapeJson(value)).append('"');
        } else {
            sb.append(value);
        }
        if (comma) sb.append(',');
        sb.append('\n');
    }

    private static String escapeJson(String s) {
        StringBuilder out = new StringBuilder(s.length());
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            switch (c) {
                case '"': out.append("\\\""); break;
                case '\\': out.append("\\\\"); break;
                case '\b': out.append("\\b"); break;
                case '\f': out.append("\\f"); break;
                case '\n': out.append("\\n"); break;
                case '\r': out.append("\\r"); break;
                case '\t': out.append("\\t"); break;
                default:
                    if (c < 0x20) {
                        out.append(String.format(Locale.ROOT, "\\u%04x", (int) c));
                    } else {
                        out.append(c);
                    }
                    break;
            }
        }
        return out.toString();
    }

    private static String nonNull(String s) {
        return s == null ? "" : s;
    }

    private static int requireInt(Map<String, Object> obj, String key) {
        Object v = obj.get(key);
        if (!(v instanceof Number)) {
            throw new IllegalArgumentException("module.json: " + key + " must be an integer");
        }
        double d = ((Number) v).doubleValue();
        if (Double.isNaN(d) || Double.isInfinite(d) || Math.floor(d) != d || d < 0 || d > Integer.MAX_VALUE) {
            throw new IllegalArgumentException("module.json: " + key + " must be a non-negative integer");
        }
        return (int) d;
    }

    private static boolean requireBool(Map<String, Object> obj, String key) {
        Object v = obj.get(key);
        if (v == null) return false;
        if (!(v instanceof Boolean)) {
            throw new IllegalArgumentException("module.json: " + key + " must be a boolean");
        }
        return (Boolean) v;
    }

    private static String optString(Map<String, Object> obj, String key) {
        Object v = obj.get(key);
        if (v == null) return "";
        if (!(v instanceof String)) {
            throw new IllegalArgumentException("module.json: " + key + " must be a string");
        }
        return (String) v;
    }

    private static List<String> requireStringList(Map<String, Object> obj, String key) {
        Object v = obj.get(key);
        if (!(v instanceof List)) {
            throw new IllegalArgumentException("module.json: " + key + " must be an array");
        }
        List<?> raw = (List<?>) v;
        List<String> out = new ArrayList<String>(raw.size());
        for (Object item : raw) {
            if (!(item instanceof String) || ((String) item).isEmpty()) {
                throw new IllegalArgumentException("module.json: " + key + " items must be non-empty strings");
            }
            out.add((String) item);
        }
        return out;
    }

    /** Reads another small JSON document (the PC's list, {@link PcLink}). */
    @SuppressWarnings("unchecked")
    static Map<String, Object> parseJsonObject(String text) {
        Object parsed = new JsonReader(text).parseDocument();
        if (!(parsed instanceof Map)) throw new IllegalArgumentException("Not a JSON object");
        return (Map<String, Object>) parsed;
    }

    /** Strict JSON document parsing shared with the preparation notice index.
     * Keep the legacy module reader's behavior unchanged. */
    static Object parseStrictJson(String text) {
        return new JsonReader(text, true).parseDocument();
    }

    /** Minimal RFC 8259 JSON parser without external library dependencies. */
    private static final class JsonReader {
        private final String src;
        private int pos;
        private final boolean strict;

        JsonReader(String src) {
            this(src, false);
        }

        JsonReader(String src, boolean strict) {
            this.src = src;
            this.strict = strict;
            if (!src.isEmpty() && src.charAt(0) == '\uFEFF') this.pos = 1;
        }

        Object parseDocument() {
            skipWhitespace();
            Object v = parseValue(0);
            skipWhitespace();
            if (pos != src.length()) {
                throw new IllegalArgumentException("Unexpected trailing text in module.json");
            }
            return v;
        }

        private Object parseValue(int depth) {
            if (depth > 32) throw new IllegalArgumentException("JSON nesting depth exceeded");
            skipWhitespace();
            if (pos >= src.length()) throw new IllegalArgumentException("Unexpected end of module.json");
            char c = src.charAt(pos);
            switch (c) {
                case '{': return parseObject(depth + 1);
                case '[': return parseArray(depth + 1);
                case '"': return parseString();
                case 't': return parseLiteral("true", Boolean.TRUE);
                case 'f': return parseLiteral("false", Boolean.FALSE);
                case 'n': return parseLiteral("null", null);
                default:
                    if (c == '-' || (c >= '0' && c <= '9')) return parseNumber();
                    throw new IllegalArgumentException("Unexpected token in module.json at offset " + pos);
            }
        }

        private Map<String, Object> parseObject(int depth) {
            pos++; // '{'
            Map<String, Object> map = new LinkedHashMap<String, Object>();
            skipWhitespace();
            if (pos < src.length() && src.charAt(pos) == '}') {
                pos++;
                return map;
            }
            while (true) {
                skipWhitespace();
                if (pos >= src.length() || src.charAt(pos) != '"') {
                    throw new IllegalArgumentException("Expected object key in module.json");
                }
                String key = parseString();
                skipWhitespace();
                if (pos >= src.length() || src.charAt(pos) != ':') {
                    throw new IllegalArgumentException("Expected ':' after key " + key);
                }
                pos++;
                Object val = parseValue(depth);
                if (strict && map.containsKey(key)) throw new IllegalArgumentException("Duplicate JSON key");
                map.put(key, val);
                skipWhitespace();
                if (pos >= src.length()) throw new IllegalArgumentException("Unterminated object in module.json");
                char sep = src.charAt(pos++);
                if (sep == '}') return map;
                if (sep != ',') throw new IllegalArgumentException("Expected ',' or '}' in module.json");
            }
        }

        private List<Object> parseArray(int depth) {
            pos++; // '['
            List<Object> list = new ArrayList<Object>();
            skipWhitespace();
            if (pos < src.length() && src.charAt(pos) == ']') {
                pos++;
                return list;
            }
            while (true) {
                list.add(parseValue(depth));
                skipWhitespace();
                if (pos >= src.length()) throw new IllegalArgumentException("Unterminated array in module.json");
                char sep = src.charAt(pos++);
                if (sep == ']') return list;
                if (sep != ',') throw new IllegalArgumentException("Expected ',' or ']' in module.json");
            }
        }

        private String parseString() {
            pos++; // '"'
            StringBuilder sb = new StringBuilder();
            while (pos < src.length()) {
                char c = src.charAt(pos++);
                if (c == '"') return sb.toString();
                if (c == '\\') {
                    if (pos >= src.length()) throw new IllegalArgumentException("Unterminated escape");
                    char esc = src.charAt(pos++);
                    switch (esc) {
                        case '"': sb.append('"'); break;
                        case '\\': sb.append('\\'); break;
                        case '/': sb.append('/'); break;
                        case 'b': sb.append('\b'); break;
                        case 'f': sb.append('\f'); break;
                        case 'n': sb.append('\n'); break;
                        case 'r': sb.append('\r'); break;
                        case 't': sb.append('\t'); break;
                        case 'u':
                            if (pos + 4 > src.length()) throw new IllegalArgumentException("Invalid unicode escape");
                            String hex = src.substring(pos, pos + 4);
                            pos += 4;
                            sb.append((char) Integer.parseInt(hex, 16));
                            break;
                        default:
                            throw new IllegalArgumentException("Unsupported escape \\" + esc);
                    }
                } else if (c < 0x20) {
                    throw new IllegalArgumentException("Unescaped control character in string");
                } else {
                    sb.append(c);
                }
            }
            throw new IllegalArgumentException("Unterminated string in module.json");
        }

        private Object parseLiteral(String literal, Object value) {
            if (!src.startsWith(literal, pos)) {
                throw new IllegalArgumentException("Invalid literal in module.json");
            }
            pos += literal.length();
            return value;
        }

        private Number parseNumber() {
            int start = pos;
            if (src.charAt(pos) == '-') pos++;
            while (pos < src.length() && Character.isDigit(src.charAt(pos))) pos++;
            if (pos < src.length() && src.charAt(pos) == '.') {
                pos++;
                while (pos < src.length() && Character.isDigit(src.charAt(pos))) pos++;
            }
            if (pos < src.length() && (src.charAt(pos) == 'e' || src.charAt(pos) == 'E')) {
                pos++;
                if (pos < src.length() && (src.charAt(pos) == '+' || src.charAt(pos) == '-')) pos++;
                while (pos < src.length() && Character.isDigit(src.charAt(pos))) pos++;
            }
            String number = src.substring(start, pos);
            if (strict) {
                if (!number.matches("-?(0|[1-9][0-9]*)(\\.[0-9]+)?([eE][+-]?[0-9]+)?")) {
                    throw new IllegalArgumentException("Invalid JSON number");
                }
                if (!number.contains(".") && !number.contains("e") && !number.contains("E")) {
                    return Long.valueOf(number);
                }
            }
            return Double.valueOf(number);
        }

        private void skipWhitespace() {
            while (pos < src.length()) {
                char c = src.charAt(pos);
                if (c == ' ' || c == '\t' || c == '\n' || c == '\r') pos++;
                else break;
            }
        }
    }
}
