"""Offline FractalVerse story intake check. Reads SSW source catalogs only."""
import argparse
from collections import Counter, deque
import json
from pathlib import Path

DATA = Path(__file__).resolve().parents[2] / 'Content' / 'GameData'


def read(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def bodies(parent):
    for key in ('stellar', 'planet', 'moon'):
        for child in parent.get(key, []):
            yield child
            yield from bodies(child)


def routes(graph, origin):
    if origin not in graph:
        raise ValueError('Unknown origin ' + origin)
    paths = {origin: [origin]}
    queue = deque([origin])
    while queue:
        src = queue.popleft()
        for dst in graph[src]:
            if dst in graph and dst not in paths:
                paths[dst] = paths[src] + [dst]
                queue.append(dst)
    return paths


def inspect(origin='Janus', detail=3001):
    systems = read(DATA / 'Galaxy/galaxy.json')['systems']
    graph = {s['name']: s['link'] for s in systems}
    paths = routes(graph, origin)
    regions = Counter((s['name'], r['name']) for s in systems for b in bodies(s)
                      for r in b.get('region', []))
    designs = {x[k].casefold() for x in read(DATA / 'Ships/ships.json') for k in ('ShipName','Row')}
    print('Catalog',len(graph),'systems',sum(1 for s in systems for _ in bodies(s)),
          'bodies',sum(regions.values()),'nested regions')
    errors = []
    # Sim::CreateShip still resolves by region name alone. Never silently select
    # the first match when an author adds a same-named region to a second system.
    seen = {}
    for system, name in regions:
        key = name.casefold()
        if not name or key in seen or regions[system, name] != 1:
            errors.append(('ambiguous region', name, seen.get(key), system))
        seen[key] = system
    for system in graph:
        if not (DATA.parent / 'Maps' / (system + '.umap')).is_file():
            errors.append(('missing system map', system))
        if system not in paths:
            errors.append(('unreachable system from', origin, system))
    ids = set()
    hops = Counter()
    destinations = set()
    for file in sorted((DATA / 'Campaigns').glob('[0-9][0-9]/Story/*.json')):
        row = read(file)
        mid = row['id']
        system, region = row['missionSystem'], row['missionRegion']
        destinations.add(system)
        if mid <= 0 or mid in ids or row.get('scene') or not row['missionName']:
            errors.append((file.name, 'invalid story identity', mid))
        ids.add(mid)
        if system not in paths:
            errors.append((mid, 'no catalog route', system))
        else:
            hops[len(paths[system])-1] += 1
        if regions[system,region] != 1:
            errors.append((mid,'region matches',system,region,regions[system,region]))
        elements = row['element']
        names = Counter(e['name'] for e in elements)
        if not any(0 < e.get('player',0) <= e['count'] for e in elements):
            errors.append((mid, 'no assigned player slot'))
        if mid == detail:
            print(mid, row['missionName'], paths.get(system), region, row['objective'])
        for e in elements:
            if e['design'].casefold() not in designs or e['count'] < 1:
                errors.append((mid, 'check design/count',e['design']))
            orders = [(i['orderName'], i.get('objectiveName')) for i in e.get('instruction', [])]
            for target in [e.get('carrier')] + [t for _,t in orders]:
                if target and names[target] != 1:
                    errors.append((mid, 'unresolved element', target))
            if mid == detail:
                print(e['name'],e['count'],e['design'],'player',e.get('player',0),orders)
    if detail not in ids:
        errors.append(('missing requested mission',detail))
    print(len(ids),'story missions',len(destinations),'systems, hops from',origin,dict(sorted(hops.items())))
    for issue in errors:
        print('REVIEW', *issue)
    return errors


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--origin', default='Janus')
    parser.add_argument('--mission', type=int, default=3001)
    args = parser.parse_args()
    raise SystemExit(int(bool(inspect(args.origin, args.mission))))
