package io.github.nassct.ierecomp;

import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * Cartridge display catalog for the IE Recomp Android host app (roadmap 2.7.e, decision 0010).
 *
 * Enforces the cartridge title display rules:
 * <ul>
 *   <li>Always display the cartridge's authentic original title regardless of the interface
 *       language (e.g. {@code Inazuma Eleven 2 : Tempête de Feu}, {@code Inazuma Eleven 2: Firestorm},
 *       {@code イナズマイレブン}).</li>
 *   <li>Show the matching edition name translated into the active interface language underneath as
 *       a muted subtitle, hiding it whenever it would duplicate the cartridge title.</li>
 *   <li>Never mix Firestorm and Blizzard editions, and always display both Region and Language.</li>
 *   <li>Keep Japanese IE1 ({@code YEEJ}) marked as Preview until owner verification.</li>
 * </ul>
 *
 * Pure Java 8 (API 24+ compatible, no Android dependencies) so every rule is JVM unit-tested.
 */
public final class GameCatalog {
    public enum Edition {
        IE1,
        IE2_FIRE,
        IE2_ICE,
        UNKNOWN
    }

    public enum Accent {
        BLUE,
        FIRE,
        ICE
    }

    public static final class Entry {
        public final String gameCode;
        public final String originalTitle;
        public final Edition edition;
        public final Accent accent;
        public final boolean preview;
        public final String canonicalRegion;

        public Entry(
                String gameCode,
                String originalTitle,
                Edition edition,
                Accent accent,
                boolean preview,
                String canonicalRegion) {
            this.gameCode = gameCode;
            this.originalTitle = originalTitle;
            this.edition = edition;
            this.accent = accent;
            this.preview = preview;
            this.canonicalRegion = canonicalRegion;
        }
    }

    private static final Map<String, Entry> ENTRIES;

    static {
        Map<String, Entry> map = new LinkedHashMap<String, Entry>();
        // Inazuma Eleven (DS) — story completed to credits; only YEEJ stays Preview (Q2=B).
        put(map, "YEEF", "Inazuma Eleven", Edition.IE1, Accent.BLUE, false, "FRA");
        put(map, "YEEP", "Inazuma Eleven", Edition.IE1, Accent.BLUE, false, "EUR");
        put(map, "YEEI", "Inazuma Eleven", Edition.IE1, Accent.BLUE, false, "ITA");
        put(map, "YEES", "Inazuma Eleven", Edition.IE1, Accent.BLUE, false, "ESP");
        put(map, "YEEJ", "\u30a4\u30ca\u30ba\u30de\u30a4\u30ec\u30d6\u30f3", Edition.IE1, Accent.BLUE, true, "JPN");

        // Inazuma Eleven 2: Firestorm (BEE*) — strictly separated from Blizzard (BEB*).
        put(map, "BEEF", "Inazuma Eleven 2 : Temp\u00eate de Feu", Edition.IE2_FIRE, Accent.FIRE, false, "FRA");
        put(map, "BEEP", "Inazuma Eleven 2: Firestorm", Edition.IE2_FIRE, Accent.FIRE, false, "EUR");
        put(map, "BEEI", "Inazuma Eleven 2: Tempesta di Fuoco", Edition.IE2_FIRE, Accent.FIRE, false, "ITA");
        put(map, "BEES", "Inazuma Eleven 2: Tormenta de Fuego", Edition.IE2_FIRE, Accent.FIRE, false, "ESP");

        // Inazuma Eleven 2: Blizzard (BEB*) — strictly separated from Firestorm (BEE*).
        put(map, "BEBF", "Inazuma Eleven 2 : Temp\u00eate de Glace", Edition.IE2_ICE, Accent.ICE, false, "FRA");
        put(map, "BEBP", "Inazuma Eleven 2: Blizzard", Edition.IE2_ICE, Accent.ICE, false, "EUR");
        put(map, "BEBI", "Inazuma Eleven 2: Bufera di Neve", Edition.IE2_ICE, Accent.ICE, false, "ITA");
        put(map, "BEBS", "Inazuma Eleven 2: Ventisca Eterna", Edition.IE2_ICE, Accent.ICE, false, "ESP");
        ENTRIES = Collections.unmodifiableMap(map);
    }

    private static void put(
            Map<String, Entry> map,
            String code,
            String title,
            Edition edition,
            Accent accent,
            boolean preview,
            String region) {
        map.put(code, new Entry(code, title, edition, accent, preview, region));
    }

    private GameCatalog() {}

    public static Map<String, Entry> knownEntries() {
        return ENTRIES;
    }

    public static Entry lookup(String gameCode) {
        if (gameCode == null) return null;
        return ENTRIES.get(gameCode.trim().toUpperCase(Locale.ROOT));
    }

    /** Returns the authentic original title of the cartridge, never replaced by a UI translation. */
    public static String originalTitle(ModuleManifest manifest) {
        if (manifest == null) return "";
        Entry known = lookup(manifest.gameCode);
        if (known != null) {
            return known.originalTitle;
        }
        return manifest.displayName();
    }

    public static Edition editionOf(String gameCode) {
        Entry known = lookup(gameCode);
        if (known != null) return known.edition;
        if (gameCode == null || gameCode.length() != 4) return Edition.UNKNOWN;
        String upper = gameCode.toUpperCase(Locale.ROOT);
        if (upper.startsWith("YEE")) return Edition.IE1;
        if (upper.startsWith("BEE")) return Edition.IE2_FIRE;
        if (upper.startsWith("BEB")) return Edition.IE2_ICE;
        return Edition.UNKNOWN;
    }

    public static Accent accentOf(String gameCode) {
        Entry known = lookup(gameCode);
        if (known != null) return known.accent;
        Edition ed = editionOf(gameCode);
        if (ed == Edition.IE2_FIRE) return Accent.FIRE;
        if (ed == Edition.IE2_ICE) return Accent.ICE;
        return Accent.BLUE;
    }

    /** Returns true only for game codes explicitly marked Preview (currently YEEJ). */
    public static boolean isPreview(String gameCode) {
        Entry known = lookup(gameCode);
        return known != null && known.preview;
    }

    /**
     * Computes the secondary muted edition subtitle in the active interface language.
     * Returns an empty string whenever the translated edition name matches the cartridge's own
     * original title (so redundant subtitles stay hidden).
     */
    public static String resolveEditionSubtitle(
            String originalTitle,
            String translatedEditionName,
            String localizedRegion,
            String formattedSubtitle) {
        if (originalTitle == null || translatedEditionName == null) return "";
        String origTrim = originalTitle.trim();
        String transTrim = translatedEditionName.trim();
        if (transTrim.isEmpty() || origTrim.equals(transTrim)) {
            return "";
        }
        if (formattedSubtitle != null && !formattedSubtitle.trim().isEmpty()) {
            return formattedSubtitle.trim();
        }
        if (localizedRegion != null && !localizedRegion.trim().isEmpty()) {
            return transTrim + " (" + localizedRegion.trim() + ")";
        }
        return transTrim;
    }

    public static String normalizeRegionKey(String region) {
        if (region == null) return "";
        String up = region.trim().toUpperCase(Locale.ROOT);
        if ("FR".equals(up) || "FRA".equals(up)) return "FRA";
        if ("EU".equals(up) || "EUR".equals(up)) return "EUR";
        if ("IT".equals(up) || "ITA".equals(up)) return "ITA";
        if ("ES".equals(up) || "ESP".equals(up)) return "ESP";
        if ("JP".equals(up) || "JPN".equals(up)) return "JPN";
        if ("DE".equals(up) || "DEU".equals(up)) return "DEU";
        return up;
    }

    public static String normalizeLanguageKey(String language) {
        if (language == null) return "";
        String low = language.trim().toLowerCase(Locale.ROOT);
        if ("jp".equals(low) || "jpn".equals(low)) return "ja";
        if ("sp".equals(low)) return "es";
        return low;
    }

    /**
     * Formats the localized "Region · Language" badge, ensuring both region and language(s)
     * always appear together.
     */
    public static String formatLocalizedRegionAndLanguages(String localizedRegion, List<String> localizedLanguages) {
        String reg = localizedRegion == null ? "" : localizedRegion.trim();
        List<String> cleanLangs = new ArrayList<String>();
        if (localizedLanguages != null) {
            for (String lang : localizedLanguages) {
                if (lang != null && !lang.trim().isEmpty()) {
                    cleanLangs.add(lang.trim());
                }
            }
        }
        if (reg.isEmpty() && cleanLangs.isEmpty()) return "";
        if (cleanLangs.isEmpty()) return reg;
        StringBuilder sb = new StringBuilder();
        if (!reg.isEmpty()) {
            sb.append(reg).append(" \u00b7 ");
        }
        for (int i = 0; i < cleanLangs.size(); i++) {
            if (i > 0) sb.append(", ");
            sb.append(cleanLangs.get(i));
        }
        return sb.toString();
    }

    /**
     * Formats a 64-char SHA-256 hex fingerprint into grouped 4-character blocks across two lines
     * so players can compare it easily with their PC launcher.
     */
    public static String formatFingerprintReadable(String sha256Hex) {
        if (sha256Hex == null) return "";
        String clean = sha256Hex.trim().toUpperCase(Locale.ROOT);
        if (clean.length() != 64) return clean;
        StringBuilder sb = new StringBuilder(82);
        for (int i = 0; i < 64; i += 4) {
            if (i > 0) {
                sb.append(i == 32 ? '\n' : ' ');
            }
            sb.append(clean, i, i + 4);
        }
        return sb.toString();
    }
}
