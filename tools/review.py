#!/usr/bin/env python3
"""Index AntiTabani suspect events from local logs. Read-only towards Core."""
import argparse, hashlib, os, re, sqlite3
from pathlib import Path

EVENT = re.compile(r'AntiTabani suspect=(\d+) target=(\d+) zone=([012]) map=(\d+) match=(\d+) kills=(\d+) window=(\d+) strikes=(\d+) planned=([1234])\b')

def ingest(db, path):
    source = str(path.resolve())
    with db, path.open(encoding='utf-8', errors='replace') as stream:
        for line_no, line in enumerate(stream, 1):
            event = EVENT.search(line)
            if not event:
                continue
            digest = hashlib.sha256(line.rstrip().encode()).hexdigest()
            db.execute('INSERT OR IGNORE INTO events VALUES (?,?,?,?,?,?,?,?,?,?,?,?)',
                       (source, line_no, digest, *map(int, event.groups())))

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', nargs='*', type=Path)
    parser.add_argument('--db', default='review.sqlite3')
    parser.add_argument('--account', type=int)
    args = parser.parse_args()
    os.umask(0o077)
    db = sqlite3.connect(args.db)
    db.execute('''CREATE TABLE IF NOT EXISTS events(
        source TEXT, line_no INTEGER, digest TEXT, suspect INTEGER, target INTEGER,
        zone INTEGER, map_id INTEGER, instance INTEGER, kills INTEGER,
        window_sec INTEGER, strikes INTEGER, planned INTEGER,
        PRIMARY KEY(source,line_no,digest))''')
    for path in args.logs:
        ingest(db, path)
    print('suspect target zone reports observed_kills highest_planned')
    for row in db.execute('''SELECT suspect,target,zone,count(*),sum(kills),max(planned)
        FROM events WHERE ? IS NULL OR suspect=? GROUP BY suspect,target,zone
        ORDER BY count(*) DESC,suspect,target,zone''', (args.account, args.account)):
        print(*row)
    db.close()

if __name__ == '__main__':
    main()
