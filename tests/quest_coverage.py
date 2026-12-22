"""Compare passed quest scenario logs against both installations' journal stages."""
import argparse
from collections import defaultdict
import csv
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
from module import fields
from resources import Resources
from story import localized


VERIFIED = re.compile(r'Verified (\S+) (-?\d+)')
JOURNAL = re.compile(r'[^:]+: journal (\S+) (-?\d+)')
PASSED = re.compile(r'(\d+) objective assertions passed')


def quests(res):
    journal = res.get('global', 2056)
    for index in fields(journal)['categories']:
        quest = fields(journal, index)
        title = localized(journal, quest['name'], res.tlk)
        stages, ends = set(), set()
        for child in quest['entrylist']:
            entry = fields(journal, child)
            stages.add(entry['id'])
            if entry['end']:
                ends.add(entry['id'])
        yield quest['tag'], title, stages, ends


def read_run(path):
    # Keep evidence local until the final line accounts for every assertion,
    # including repeated checks of the same stage.
    verified, traced = defaultdict(set), defaultdict(set)
    count = 0
    passed = None
    with path.open(encoding='utf-8-sig', errors='replace') as log:
        for line in log:
            line = line.rstrip()
            if not line:
                continue
            if passed is not None:
                return None
            passed = PASSED.fullmatch(line)
            if match := VERIFIED.fullmatch(line):
                verified[match[1].lower()].add(int(match[2]))
                count += 1
            elif match := JOURNAL.fullmatch(line):
                traced[match[1].lower()].add(int(match[2]))
    if passed and int(passed[1]) == count:
        return verified, traced
    return None


def numbers(stages):
    return ' '.join(map(str, sorted(stages)))


def report(edition, res, logs, writer):
    runs = {}
    for path in sorted(logs.glob(f'{edition}-?*.log')):
        run = read_run(path)
        if run is None:
            print(f'Ignoring {path.name}: missing or inconsistent final pass count', file=sys.stderr)
        else:
            runs[path.stem.removeprefix(edition + '-')] = run

    missing, no_end = [], []
    total = asserted = touched = completed = 0
    for tag, title, stages, ends in sorted(quests(res), key=lambda q: q[0].lower()):
        key = tag.lower()
        verified, traced, end_cases = set(), set(), []
        for case, (checks, events) in runs.items():
            if key in checks:
                verified.update(stages & checks[key])
                if ends & checks[key]:
                    end_cases.append(case)
            if key in events:
                traced.update(stages & events[key])

        total += 1
        if verified or traced:
            touched += 1
        if verified:
            asserted += 1
        if end_cases:
            completed += 1
        elif not ends:
            no_end.append(tag)
        else:
            missing.append(tag)
        status = 'verified_end' if end_cases else 'verified' if verified else 'traced' if traced else 'missing'
        writer.writerow((edition, tag, title, numbers(stages), numbers(ends), numbers(traced),
                         numbers(verified), numbers(verified & ends), ' '.join(end_cases), status))

    print(f'{edition}: {len(runs)} passed logs; {touched}/{total} exercised, {asserted}/{total} asserted, '
          f'{completed}/{total - len(no_end)} with a verified End stage')
    print(f'  Missing verified End ({len(missing)}):', ', '.join(missing) or 'none')
    print(f'  No End flag ({len(no_end)}):', ', '.join(no_end) or 'none')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, required=True)
    parser.add_argument('--mod', type=Path, required=True)
    parser.add_argument('--logs', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    if not args.logs.is_dir():
        parser.error('--logs must be a directory')
    with args.output.open('w', encoding='utf-8', newline='') as out:
        writer = csv.writer(out)
        writer.writerow(('edition', 'tag', 'title', 'stages', 'end_stages', 'traced_stages',
                         'verified_stages', 'verified_end_stages', 'verified_end_cases', 'status'))
        for edition, mod in (('vanilla', None), ('restored', args.mod)):
            report(edition, Resources(args.game, mod), args.logs, writer)


if __name__ == '__main__':
    main()
