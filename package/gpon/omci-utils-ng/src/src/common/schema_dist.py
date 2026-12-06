#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""schema_dist.py — the status schema AS THE UNIT GETS IT (W1441 part FL, TASKS #867): src/common/status_schema_v1.json written
compact — the same document, no whitespace between its tokens (28 KB less on the image; the repository keeps the readable one).
Its one reader on the unit is the logger's stripper (libomng_strip, compiled into pon_watch, parses it at start); gate 463 G
reads it as JSON.

    schema_dist.py SRC OUT    write OUT (`make release` -> build/status_schema_v1.json, which the package installs)
rc 0 written · 2 usage / unreadable input
"""
import json, sys


def main(argv):
    if len(argv) != 2:
        print('usage: schema_dist.py SRC OUT', file=sys.stderr)
        return 2
    try:
        with open(argv[0], encoding='utf-8') as f:
            src = json.load(f)
    except (OSError, ValueError) as e:
        print('schema_dist: %s: %s' % (argv[0], e), file=sys.stderr)
        return 2
    with open(argv[1] + '.tmp', 'w', encoding='utf-8') as f:
        f.write(json.dumps(src, ensure_ascii=False, separators=(',', ':')) + '\n')
    import os
    os.replace(argv[1] + '.tmp', argv[1])
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
