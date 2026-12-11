#!/usr/bin/env python3
# Turns a Bible from github.com/scrollmapper/bible_databases (formats/txt/NAME.txt) into the
# plain file the bible program reads:
#
#   #Genesis
#   1:1 In the beginning God created the heaven and the earth.
#   1:2 And the earth was without form ...
#
# Plain ASCII, so the firmware's font shows every character: curly quotes become ', ae is
# spelled out, Hebrew letters (on Psalm 119's headings) are dropped since the names follow.
#
#   python3 tools/bible_convert.py KJVPCE.txt bible/kjv.txt
import re, sys

SWAP = {'’': "'", '‘': "'", '“': '"', '”': '"', '—': '--', '–': '-',
        'æ': 'ae', 'Æ': 'Ae', 'ï': 'i', 'ü': 'u', 'é': 'e', '¶': ''}
KEEP_CAPS = {'LORD', 'GOD', 'JEHOVAH', 'I', 'O'}

def clean(text):
    out = []
    for ch in text:
        if ch in SWAP: out.append(SWAP[ch])
        elif '֐' <= ch <= '׿': pass                  # a Hebrew letter
        elif ord(ch) < 127: out.append(ch)
        else: sys.exit(f'no plain spelling for {ch!r} (U+{ord(ch):04X}): add it to SWAP')
    text = re.sub(r'\s+', ' ', ''.join(out)).strip()
    # Some printings set the first word of a book or a psalm in capitals ("IN the beginning",
    # "A Psalm of David. THE Lord is my shepherd"): make it "In", "The". Only at the start or
    # after a full stop, and only when the next word isn't capitals too, so inscriptions like
    # "HOLINESS TO THE LORD" stay as they are.
    def fix(m):
        word, nxt = m.group(2), m.group(3)
        if word in KEEP_CAPS or nxt.isupper(): return m.group(0)
        changed.append(word + ' ' + nxt)
        return m.group(1) + word.capitalize() + ' ' + nxt
    text = re.sub(r'(^|\. )([A-Z]{2,}) ([A-Za-z]+)', fix, text)
    return text

changed = []

src, dst = sys.argv[1], sys.argv[2]
books = verses = 0
with open(src, encoding='utf-8') as f, open(dst, 'w', encoding='ascii', newline='\n') as out:
    for line in f:
        line = line.strip()
        if line.startswith('### '):
            out.write('#' + line[4:].strip() + '\n'); books += 1
        elif m := re.match(r'\[(\d+):(\d+)\]\s*(.*)', line):
            out.write(f'{m.group(1)}:{m.group(2)} {clean(m.group(3))}\n'); verses += 1
        elif line:
            sys.exit(f'unexpected line: {line[:60]}')
print(f'{dst}: {books} books, {verses} verses, {len(changed)} capitalized words fixed')
if changed: print('   e.g.', ', '.join(sorted(set(changed))[:12]))
