from pathlib import Path
from tempfile import TemporaryDirectory
import json
import sqlite3
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from retention import process

with TemporaryDirectory() as directory:
    root = Path(directory)
    world = 'a'*64
    (root/'economy.json.live').write_text(world)
    (root/'economy.json').write_text('{}')
    spool = root/'npc-reports'
    spool.mkdir()
    start = 1800000000
    store = root/'retention'/world
    def write(seq):
        item = dict(seq=seq,utc=start,kind='journeys',row=dict(status='Delivered',credits=23))
        (spool/f'{seq}.json').write_text(json.dumps(dict(world=world,rows=[item])))
    write(1)
    process(root,start)
    write(1)
    process(root,start+1)
    db = sqlite3.connect(store/'reports.sqlite')
    assert db.execute('SELECT count(*) FROM detail').fetchone()==(1,)
    write(3)
    try:
        process(root,start+2)
        raise AssertionError('Skipped a batch')
    except ValueError:
        assert (spool/'3.json').exists()
    write(2)
    for day in range(1,43):
        process(root,start+day*86400)
    assert db.execute('SELECT count(*) FROM detail').fetchone()==(0,)
    assert len(list(store.glob('day-*.gz')))==7 and len(list(store.glob('week-*.gz')))==4
    process(root,start+91*86400)
    assert db.execute('SELECT length(period),records,credits FROM totals').fetchall()==[(7,3,69)]
    db.close()
    print('PASS replay, gap, expiry, totals, backup rotation')
