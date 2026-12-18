"""List missing Hyper forest references in importer or SSW. Read-only, no Fab account access."""
import re
from pathlib import Path

def required_scans(donor):
    folder = donor / 'Hyper/Environment_Building/Forest'
    graph, = folder.rglob('PCG_Forest_Advanced.uasset')
    pending = [graph]
    visited = set()
    packages = set()
    while pending:
        package = pending.pop()
        if package in visited:
            continue
        visited.add(package)
        with package.open('rb') as stream:
            header = stream.read(524288)
        for raw in re.findall(rb'/Game/([\w/-]+)', header):
            ref = raw.decode()
            if ref.startswith('Megascans/'):
                packages.add(ref)
            elif ref.startswith('Hyper/') and (donor / (ref + '.uasset')).is_file():
                pending.append(donor / (ref + '.uasset'))
    if not packages:
        raise RuntimeError('No Megascans package names found in ' + str(graph))
    return sorted(packages)

if __name__ == '__main__':
    source = Path('D:/GameDev/Unreal/importer/Content')
    target = Path(__file__).resolve().parents[1] / 'Content'
    packages = required_scans(Path('D:/ProximaIII/Content'))
    for name in packages:
        path = name + '.uasset'
        print('SSW' if (target / path).is_file() else 'importer' if (source / path).is_file()
              else 'missing', name)
    print('Exact package references:', len(packages))
