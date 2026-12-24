# Translate the pause menu

You can translate the game's pause menu into your language, or improve a translation, **without programming**. A text editor is enough (Notepad works).

This covers the pause menu, the messages on screen, the achievements and the mods' options. The launcher has [its own file](https://github.com/NassCT/ie-recomp/blob/dev/docs/adding-a-language.md), and the game's dialogue stays in the cartridge's language.

## How it works

- Each language is one file in [`runtime/ui/lang/`](../../runtime/ui/lang): `pt-BR.tsv` is Brazilian Portuguese, `fr.tsv` is French…
- **Your file does not have to be complete.** What is missing shows in English, so a new version of the game never waits for a translation. A text whose English has changed shows in English too until you update it.
- English, French, Italian, Japanese, Spanish and German are the project's own languages: we keep them complete. Corrections to them are welcome too.

## Add a language

1. Copy `pt-BR.tsv` and name the copy after your [language code](https://en.wikipedia.org/wiki/List_of_ISO_639_language_codes), the same as in the launcher: `nl.tsv`, `cs.tsv`…
2. Change the first two lines: your language in its own words, and your GitHub name.

   ```
   # language: Nederlands
   # authors: your-github-name
   ```

3. On each line, the English comes first, then a tab, then the translation. Replace what is **after the tab**, and leave nothing there when you have not translated it.

That file is all there is to add. The launcher needs no change. In the menu, your language shows by its name, with a small « i » that opens the credits, where your GitHub name is.

## Rules for the texts

- **Never change the English**: the game finds your text with it.
- **`%d`, `%s`, `%.1f`…** are replaced by a value. Keep them all, in the same order. `%%` is a percent sign. A text where one is missing shows in English.
- **The date** (`%Y-%m-%d %H:%M:%S`) is the exception: put its parts in the order of your country, such as `%d/%m/%Y %H:%M:%S`.
- **`\n`** is a line break.
- **Length**: buttons are small, so stay close to the length of the English.
- **Letters**: the menu's fonts have every European language written with Latin letters. Another alphabet needs a font first: ask before you start.

## Send it

On GitHub, open the folder [`runtime/ui/lang`](https://github.com/NassCT/ie-recomp-engine/tree/dev/runtime/ui/lang) on the `dev` branch, then **Add file › Upload files**. You can also attach the file to an issue, or send it on [Discord](https://discord.gg/wWQhqh8KJU).

With Python, `python3 tools/ui_lang.py --lang nl check` lists what is missing or wrong, and `update` instead of `check` adds the new texts to your file.

Thank you!

## For the maintainers

- **After adding or changing a file**: `python3 tools/ui_lang.py gen`, and commit the file with `runtime/src/ui_lang_<code>.h` and `runtime/src/ui_languages.h`. No code to write: the menu, the settings file and the launcher take the new language from there.
- **At each version**: nothing to do. `check` prints one line per community language. It fails only for a file it cannot read, a text that loses a `%d`, a letter the fonts do not have, or a forgotten `gen`.
- **A new text in the code**: `update` adds it to every file; translate it in the project's five languages only.
- **Making a language one of the project's own**: complete its file, then add it to `LANGUAGES` in `tools/ui_lang.py`, to `ntr::Language`, and to the achievements, the mods' options and the README.
- **IE3's menu** takes the same files: after a change, run `python3 tools/ui_lang_community.py <this repository>/runtime/ui/lang` in the 3DS engine. The texts only IE3 has are not in these files yet and show in English.
