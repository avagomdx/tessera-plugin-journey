#!/usr/bin/env python3
"""Writes components/journey_planner/words.h from the screen part of translations/*.json.

The screen takes a plugin's words in the language it is built in (plugin->text). The tile's option Language picks
another one on the screen itself, so the plugin carries the words of its languages in a table: run this after a change
to a translation, and commit words.h with it.
"""
import json
import pathlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
LANGS = ["en", "nl", "de", "fr", "es", "it"]


def c_string(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    tables = {lang: json.loads((ROOT / "translations" / f"{lang}.json").read_text())["screen"] for lang in LANGS}
    keys = sorted(tables["en"])
    lines = [
        "#pragma once",
        "// Written by tools/build_words.py from translations/*.json: do not edit by hand.",
        "// The screen's words of every language the tile's option Language offers, in the order of LANGUAGES.",
        "",
        "namespace esphome::journey_planner {",
        "",
        f"static constexpr int LANGUAGE_COUNT = {len(LANGS)};",
        "static const char *const LANGUAGES[LANGUAGE_COUNT] = {" + ", ".join(c_string(l) for l in LANGS) + "};",
        "",
        "struct Word {",
        "  const char *key;",
        "  const char *text[LANGUAGE_COUNT];",
        "};",
        "",
        "// Sorted by key.",
        "static const Word WORDS[] = {",
    ]
    for key in keys:
        texts = ", ".join(c_string(tables[lang].get(key, tables["en"][key])) for lang in LANGS)
        lines.append(f"    {{{c_string(key)}, {{{texts}}}}},")
    lines += ["};", "", "}  // namespace esphome::journey_planner", ""]
    (ROOT / "components" / "journey_planner" / "words.h").write_text("\n".join(lines))


if __name__ == "__main__":
    main()
