#!/usr/bin/env python3
# Makes TryonOS's spelling word list from a Hunspell dictionary (SCOWL's en_US, from make fetch):
# every word the .dic lists, with every prefix and suffix its flags allow (the .aff's PFX/SFX
# rules), one per line. Words Hunspell is told never to suggest (NOSUGGEST, swear words) start
# with '!': they're still spelt right, but tvim and diary won't offer them. Numbers (1st, 22nd)
# are left out: the checker skips anything with a digit in it.
#
#   python3 -I tools/words.py en_US.aff en_US.dic > words.txt
import re
import sys


def load_aff(path):
    rules, nosuggest, pending = {}, None, {}
    for line in open(path, encoding="utf-8"):
        f = line.split()
        if not f or f[0].startswith("#"):
            continue
        if f[0] == "NOSUGGEST":
            nosuggest = f[1]
        elif f[0] in ("PFX", "SFX"):
            kind, flag = f[0], f[1]
            if flag not in pending:                  # the header: PFX flag cross count
                pending[flag] = int(f[3])
                rules[flag] = (kind, f[2] == "Y", [])
                continue
            strip = "" if f[2] == "0" else f[2]
            add = f[3].split("/")[0]
            add = "" if add == "0" else add
            cond = f[4] if len(f) > 4 else "."
            pat = ("^" + cond) if kind == "PFX" else (cond + "$")
            rules[flag][2].append((strip, add, re.compile(pat)))
    return rules, nosuggest


def apply(word, rule):
    kind, _, lines = rule
    out = []
    for strip, add, cond in lines:
        if not cond.search(word):
            continue
        if kind == "SFX":
            if strip and not word.endswith(strip):
                continue
            out.append(word[: len(word) - len(strip)] + add)
        else:
            if strip and not word.startswith(strip):
                continue
            out.append(add + word[len(strip):])
    return out


def main():
    rules, nosuggest = load_aff(sys.argv[1])
    words = {}
    lines = open(sys.argv[2], encoding="utf-8").read().split("\n")[1:]   # the first line is a count
    for line in lines:
        line = line.strip()
        if not line:
            continue
        word, _, flags = line.partition("/")
        if any(ch.isdigit() for ch in word):
            continue
        bad = nosuggest is not None and nosuggest in flags
        if "c" in flags:                                 # ONLYINCOMPOUND: only inside numbers
            continue
        forms = {word}
        sfx = [rules[f] for f in flags if f in rules and rules[f][0] == "SFX"]
        pfx = [rules[f] for f in flags if f in rules and rules[f][0] == "PFX"]
        for r in sfx:
            forms.update(apply(word, r))
        for p in pfx:
            forms.update(apply(word, p))
            if p[1]:                                     # cross product: prefix and suffix
                for r in sfx:
                    if r[1]:
                        for w in apply(word, r):
                            forms.update(apply(w, p))
        for w in forms:
            w = w.replace("’", "'")
            if w.isascii():
                words[w] = (words[w] and bad) if w in words else bad
    out = sys.stdout
    for w in sorted(words):
        out.write(("!" if words[w] else "") + w + "\n")


main()
