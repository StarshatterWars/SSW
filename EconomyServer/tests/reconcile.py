"""Independent checkpoint audit. Compare every field except proven empty freight holds."""
import hashlib
import json
import re
import sys
from pathlib import Path

def check(condition, message):
    if not condition:
        raise ValueError(message)

def audit(source, target):
    before, after = (json.loads(Path(f).read_bytes())['payload'] for f in (source, target))
    old, new = (p.pop('inventories') for p in (before, after))
    check(before == after, 'Non-inventory state changed: ' + str([
        k for k in before.keys() | after.keys() if before.get(k) != after.get(k)]))
    check(new.keys() <= old.keys(), 'Unexpected new inventory')
    check(all(old[k] == v for k,v in new.items()), 'Retained inventory changed')
    removed = old.keys() - new.keys()
    for k in removed:
        r = old[k]
        check(re.fullmatch(r'Traffic/Freight/[0-9]+', k) and
              set(r) == {'owner','system','capacity','active','reservedOutput','reservedPickup','stock'}
              and r['reservedOutput'] == 0 and not any(r['stock'].values())
              and not any(r['reservedPickup'].values()), 'Unsafe inventory removal')
    for group in [new, *[v for k,v in before.items() if k != 'npcReportQueue']]:
        refs = re.findall(r'"(?:Traffic/)?(Freight/[0-9]+)"',json.dumps(group))
        check(not any('Traffic/'+i in removed for i in refs), 'Referenced hold removed')
    outstanding = [r for r in before['journeys'] if r['status'] not in
                   ('Cancelled','Returned','Delivered','Lost')]
    print('revision',before['revision'],'wallets',len(before['wallets']),
          'outstanding',len(outstanding),'unchanged inventories',len(new),
          'removed',len(removed),'bytes',Path(target).stat().st_size,
          'sha256',hashlib.file_digest(open(target,'rb'),'sha256').hexdigest())

if __name__ == '__main__':
    audit(*sys.argv[1:])
