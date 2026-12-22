"""The pause menu's six languages follow the project's glossary (docs/glossaire-i18n.md in
ie-recomp-projet), with the same words as the 3DS engine's catalogue: runtime/ui/lang/*.tsv,
and the Japanese glyphs they need are in the embedded font."""

import re
import struct
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LANG = ROOT / "runtime" / "ui" / "lang"


def catalogue(lang: str) -> dict[str, str]:
    out = {}
    for line in (LANG / f"{lang}.tsv").read_text(encoding="utf-8").splitlines():
        if line.startswith("#") or "\t" not in line:
            continue
        en, tr = line.split("\t", 1)
        out[en] = tr.replace("’", "'")
    return out


def font_codepoints(path: Path) -> set[int]:
    data = path.read_bytes()
    tables = struct.unpack(">H", data[4:6])[0]
    cmap = next(off for i in range(tables)
                for tag, _, off, _ in [struct.unpack(">4sIII", data[12 + i * 16:28 + i * 16])]
                if tag == b"cmap")
    cps: set[int] = set()
    for i in range(struct.unpack(">H", data[cmap + 2:cmap + 4])[0]):
        _, _, off = struct.unpack(">HHI", data[cmap + 4 + i * 8:cmap + 12 + i * 8])
        sub = cmap + off
        fmt = struct.unpack(">H", data[sub:sub + 2])[0]
        if fmt == 4:
            n = struct.unpack(">H", data[sub + 6:sub + 8])[0] // 2
            ends = struct.unpack(f">{n}H", data[sub + 14:sub + 14 + 2 * n])
            starts = struct.unpack(f">{n}H", data[sub + 16 + 2 * n:sub + 16 + 4 * n])
            for start, end in zip(starts, ends):
                if start != 0xFFFF:
                    cps.update(range(start, end + 1))
        elif fmt == 12:
            for g in range(struct.unpack(">I", data[sub + 12:sub + 16])[0]):
                start, end, _ = struct.unpack(">III", data[sub + 16 + g * 12:sub + 28 + g * 12])
                cps.update(range(start, end + 1))
    return cps


# English key, then fr, it, ja, es, de (docs/glossaire-i18n.md, section 2).
CANONICAL = [
    ("Fullscreen", "Plein écran", "Schermo intero", "フルスクリーン", "Pantalla completa", "Vollbild"),
    ("Widescreen", "Écran large", "Schermo panoramico", "ワイドスクリーン", "Pantalla panorámica", "Breitbild"),
    ("Auto", "Auto", "Auto", "自動", "Auto", "Auto"),
    ("On", "Activé", "Attivo", "オン", "Activado", "Ein"),
    ("Off", "Désactivé", "Disattivo", "オフ", "Desactivado", "Aus"),
    ("3D resolution", "Résolution 3D", "Risoluzione 3D", "3D解像度", "Resolución 3D", "3D-Auflösung"),
    ("DS original", "DS d'origine", "DS originale", "DSオリジナル", "DS original", "Original-DS"),
    ("Screen filter", "Filtre d'écran", "Filtro schermo", "画面フィルター", "Filtro de pantalla", "Bildschirmfilter"),
    ("Renderer", "Moteur de rendu", "Motore di rendering", "レンダラー", "Motor de renderizado", "Renderer"),
    ("Screen layout", "Disposition des écrans", "Disposizione degli schermi", "画面レイアウト", "Disposición de pantallas", "Bildschirmanordnung"),
    ("Hybrid", "Hybride", "Ibrido", "ハイブリッド", "Híbrido", "Hybrid"),
    ("Cubic", "Cubique", "Cubico", "キュービック", "Cúbico", "Kubisch"),
    ("Quick save", "Sauvegarde rapide", "Salvataggio rapido", "クイックセーブ", "Guardado rápido", "Schnellspeicherung"),
    ("Quick saves", "Sauvegardes rapides", "Salvataggi rapidi", "クイックセーブ", "Guardados rápidos", "Schnellspeicherungen"),
    ("Restart", "Redémarrer", "Riavvia", "再起動", "Reiniciar", "Neu starten"),
    ("Pause menu", "Menu pause", "Menu pausa", "ポーズメニュー", "Menú de pausa", "Pausenmenü"),
    ("Controller", "Manette", "Controller", "コントローラー", "Mando", "Controller"),
    ("Button icons", "Icônes des boutons", "Icone dei pulsanti", "ボタンアイコン", "Iconos de botones", "Tastensymbole"),
    ("Cursor speed", "Vitesse du curseur", "Velocità del cursore", "カーソル速度", "Velocidad del cursor", "Zeigergeschwindigkeit"),
    ("Achievement notifications", "Notifications de succès", "Notifiche obiettivi", "実績通知", "Notificaciones de logros", "Erfolgsbenachrichtigungen"),
    ("Press a key", "Appuie sur une touche", "Premi un tasto", "キーを押してください", "Pulsa una tecla", "Taste drücken"),
    ("Stylus cursor", "Curseur du stylet", "Cursore dello stilo", "タッチペンのカーソル", "Cursor del lápiz táctil", "Touchpen-Zeiger"),
    ("Rewind", "Retour en arrière", "Riavvolgimento", "巻き戻し", "Rebobinado", "Zurückspulen"),
]

# The owner's reference text for the small screen (2026-12-21), the same as in the 3DS engine.
SMALL_SCREEN = ("In widescreen mode, hold the right click to place the small screen where you want, use the "
                "wheel over it to change its size, and double right-click to put it back at its default place "
                "and size.")
SMALL_SCREEN_FR = ("En mode écran large, maintiens le clic droit pour placer le petit écran où tu veux, utilise "
                   "la molette dessus pour changer sa taille et fais un double-clic droit pour le remettre à sa "
                   "place et sa taille de base.")

FORBIDDEN = {
    "fr": [r"(?i)\b(vous|votre|vos)\b", r"(?i)savestate", r"anticrénelage", r"Accélérer \("],
    "it": [r"(?i)savestate", r"(?i)\b(il|questo|i|ai|dei|altri|nessun|un)\s+mod\b", r"(?i)\bavanti veloce\b",
           r"(?i)\bmenu di pausa\b", r"(?i)\bsincronia verticale\b", r"(?i)\bla\s+3d\b", r"\b(Ibrida|Cubica)\b",
           r"\b(Attivato|Disattivato)\b"],
    "ja": [r"セーブステート", r"オート", r"ワイド画面", r"ゲームパッド", r"まだ未対応", r"DS 本来"],
    "es": [r"(?i)savestate", r"(?i)\busted(?:es)?\b"],
    "de": [r"(?i)savestate", r"\b(Ihr|Ihre|Ihrem|Ihren|Ihrer|Ihres|Ihnen)\b"],
}


class GlossaryTest(unittest.TestCase):
    def setUp(self):
        self.cat = {lang: catalogue(lang) for lang in ("fr", "it", "ja", "es", "de")}

    def test_canonical_terms(self):
        for en, *words in CANONICAL:
            for lang, word in zip(("fr", "it", "ja", "es", "de"), words):
                self.assertEqual(self.cat[lang].get(en), word, f"{lang}: {en!r}")

    def test_fast_forward_words(self):
        expected = {"fr": "Accélération", "it": "Avanzamento rapido", "ja": "早送り", "es": "Avance rápido",
                    "de": "Vorspulen"}
        for lang, word in expected.items():
            self.assertTrue(self.cat[lang]["Fast-forward (hold)"].startswith(word), lang)

    def test_forbidden_words(self):
        for lang, patterns in FORBIDDEN.items():
            for en, tr in self.cat[lang].items():
                for pattern in patterns:
                    self.assertNotRegex(tr, pattern, f"{lang}: {en!r}")

    def test_small_screen_reference_text(self):
        self.assertEqual(self.cat["fr"][SMALL_SCREEN], SMALL_SCREEN_FR)
        for lang in ("it", "ja", "es", "de"):
            self.assertTrue(self.cat[lang][SMALL_SCREEN], lang)
        self.assertIn(f'L("{SMALL_SCREEN}")', (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8"))

    def test_spanish_questions_open(self):
        for en, tr in self.cat["es"].items():
            if "?" in tr:
                self.assertIn("¿", tr, en)

    def test_japanese_glyphs_in_the_embedded_font(self):
        cps = font_codepoints(ROOT / "runtime" / "ui" / "fonts" / "NotoSansJP-Subset.ttf")
        missing = sorted({ch for tr in self.cat["ja"].values() for ch in tr if ord(ch) >= 0x3000 and ord(ch) not in cps})
        self.assertEqual(missing, [])


if __name__ == "__main__":
    unittest.main()
