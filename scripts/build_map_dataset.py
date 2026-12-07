#!/usr/bin/env python3
"""Build the SQLite and schematic exports from the editable map dataset."""

import argparse
from html import escape
import json
import os
from pathlib import Path
import sqlite3
from tempfile import TemporaryDirectory
from urllib.parse import quote


ROOT = Path(__file__).resolve().parents[1]
DATASET = ROOT / 'data/annotations/morningside-v1/dataset.json'
OUTPUT = ROOT / 'data/processed/morningside-v1'


def write_database(path, dataset):
    db = sqlite3.connect(path)
    try:
        db.executescript((ROOT / 'db/schema.sql').read_text(encoding='utf-8'))
        with db:
            db.executemany('INSERT INTO sources (id,title,url,notes) VALUES (?,?,?,?)', [
                (s['id'], s['title'], s['uri'], s.get('notes')) for s in dataset['sources']
            ])
            for floor in dataset['floors']:
                write_floor(db, floor)
            for loc in dataset['locations']:
                db.execute('''INSERT INTO locations
                    (id,building,floor_label,source_id,x_m,y_m,elevation_m) VALUES (?,?,?,?,?,?,?)''',
                    (loc['id'], loc['building'] or 'Outdoors', loc['floor_label'] or 'unknown', loc['source_id'],
                     loc.get('x_m'), loc.get('y_m'), loc.get('elevation_m')))
                floor_id = loc['id'] if loc['kind'] == 'floor' else loc.get('floor_id')
                db.execute('''INSERT INTO location_details (location_id,floor_id,kind,label,map_point_id)
                    VALUES (?,?,?,?,?)''',
                           (loc['id'], floor_id, loc['kind'], loc['label'], loc.get('map_point_id')))
            for edge in dataset['connections']:
                write_connection(db, edge)
            db.executemany('INSERT INTO directory_entries VALUES (?,?,?,?,?,?)', [
                (d['floor_id'], d['label'], d.get('room_on_sign'), d.get('target_building'),
                 d.get('access_note'), d['source_id']) for d in dataset['directory_entries']
            ])
            db.executemany('INSERT INTO layout_references VALUES (?,?,?,?,?,?)', [
                (r['building'], r['example_floor'], r.get('excluded_floor'), r.get('bridge_floor'),
                 r['source_id'], r.get('note')) for r in dataset['layout_references']
            ])
        if db.execute('PRAGMA foreign_key_check').fetchall() or db.execute('PRAGMA integrity_check').fetchone() != ('ok',):
            raise ValueError('SQLite dataset failed integrity checks')
        return tuple(db.execute(f'SELECT COUNT(*) FROM {table}').fetchone()[0]
                     for table in ('floor_index', 'floor_maps', 'map_points', 'schematic_segments', 'connections'))
    finally:
        db.close()


def write_floor(db, floor):
    floor_id = floor['id']
    db.execute('INSERT INTO floor_index VALUES (?,?,?,?,?,?,?,?)',
               (floor_id, floor['building'], floor['label'], floor['map_mode'], floor.get('level_role'),
                floor.get('label_status'), floor.get('reference_page'), floor.get('notes')))
    db.executemany('INSERT INTO floor_sources VALUES (?,?)', [(floor_id, s) for s in floor['source_ids']])
    drawing = floor.get('map')
    if (floor['map_mode'] == 'schematic') != (drawing is not None):
        raise ValueError(f'Map mode and geometry disagree: {floor_id}')
    if not drawing:
        return

    width, height = drawing['width'], drawing['height']
    coordinates = [(p['x'], p['y']) for p in drawing['points']]
    coordinates += [tuple(xy) for feature in drawing['geometry'] for xy in feature['points']]
    if any(not (0 <= x <= width and 0 <= y <= height) for x, y in coordinates):
        raise ValueError(f'Invalid schematic coordinate in {floor_id}')
    db.execute('INSERT INTO floor_maps VALUES (?,?,?,?,?)',
               (floor_id, drawing['source_id'], width, height, json.dumps(drawing['geometry'])))
    db.executemany('INSERT INTO map_points VALUES (?,?,?,?,?,?)', [
        (floor_id, p['id'], p['kind'], p['label'], p['x'], p['y']) for p in drawing['points']
    ])
    write_schematic_segments(db, floor_id, drawing['geometry'])


def write_schematic_segments(db, floor_id, geometry):
    """Index drawn alignment segments without treating them as navigable edges."""
    vertices = {}
    segments = {}
    for feature in geometry:
        if feature['kind'] != 'corridor_alignment':
            continue
        ids = []
        for xy in feature['points']:
            ids.append(vertices.setdefault(tuple(xy), len(vertices) + 1))
        for start, end in zip(ids, ids[1:]):
            if start != end:
                segments[tuple(sorted((start, end)))] = None
    db.executemany('INSERT INTO schematic_vertices VALUES (?,?,?,?)', [
        (floor_id, id_, x, y) for (x, y), id_ in vertices.items()
    ])
    db.executemany('INSERT INTO schematic_segments VALUES (?,?,?)', [
        (floor_id, start, end) for start, end in segments
    ])


def write_connection(db, edge):
    status = edge.get('verification_status', 'unverified')
    verified_at = edge.get('verified_at')
    if status == 'verified' and not verified_at:
        raise ValueError(f"Verified connection requires a verification date: {edge['id']}")
    sheltered_fraction = edge.get('sheltered_fraction')
    if 'is_sheltered' in edge:
        is_sheltered = edge['is_sheltered']
        if not isinstance(is_sheltered, bool):
            raise ValueError(f"is_sheltered must be a boolean: {edge['id']}")
        if sheltered_fraction is not None and sheltered_fraction != int(is_sheltered):
            raise ValueError(f"Shelter values disagree: {edge['id']}")
        sheltered_fraction = int(is_sheltered)
    db.execute('''INSERT INTO connections
        (id,from_id,to_id,kind,distance_m,travel_time_s,step_free,availability,access_requirement,
         source_id,sheltered_fraction,verification_status,verified_at)
        VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?)''',
        (edge['id'], edge['from_id'], edge['to_id'], edge['kind'], edge['distance_m'], edge['travel_time_s'],
         edge['step_free'], edge['availability'], edge['access_requirement'], edge['source_ids'][0],
         sheltered_fraction, status, verified_at))
    db.execute('INSERT INTO connection_notes VALUES (?,?,?,?)',
               (edge['id'], edge['evidence'], edge['direction_status'], edge.get('note')))
    db.executemany('INSERT INTO connection_sources VALUES (?,?)', [(edge['id'], s) for s in edge['source_ids']])


SYMBOLS = {
    'elevator': ('E', '#14636c'), 'stairs': ('S', '#9a4c2c'), 'egress_mark': ('X', '#9a4c2c'),
    'restroom': ('R', '#41679f'), 'map_anchor': ('A', '#1b2940'),
    'entrance': ('L', '#1f7355'), 'connection_hint': ('C', '#684b81'),
}


def schematic_svg(floor):
    drawing = floor['map']
    title = escape(f"{floor['building']} {floor['label']}")
    width, height = drawing['width'], drawing['height']
    svg = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width} {height + 128}" role="img" aria-label="{title}">',
           '<rect width="100%" height="100%" fill="#f7f8fa"/>',
           f'<text x="22" y="32" font-size="24" font-weight="700" fill="#1b2940">{title}</text>',
           f'<text x="22" y="55" font-size="13" fill="#44556c">{schematic_subtitle(floor)}</text>',
           '<g transform="translate(0 60)">']
    draw_order = {'outline': 0, 'space': 1, 'corridor_alignment': 2}
    for feature in sorted(drawing['geometry'], key=lambda item: draw_order[item['kind']]):
        points = ' '.join(f'{x},{y}' for x, y in feature['points'])
        if feature['kind'] == 'outline':
            svg.append(f'<polygon points="{points}" fill="white" stroke="#7e8a98" stroke-width="3"/>')
        elif feature['kind'] == 'space':
            svg.append(f'<polygon points="{points}" fill="#e9eef3" stroke="#a8b4c1" stroke-width="2"/>')
        else:
            svg.append(f'<polyline points="{points}" fill="none" stroke="#21798b" stroke-width="5" '
                       'stroke-dasharray="7 6" stroke-linejoin="round" opacity="0.75"/>')
    for point in drawing['points']:
        x, y, label = point['x'], point['y'], escape(point['label'])
        if point['kind'] in ('room_label', 'area_label'):
            svg.append(f'<text x="{x}" y="{y}" text-anchor="middle" font-size="15" fill="#293b52">{label}</text>')
        else:
            symbol, color = SYMBOLS[point['kind']]
            svg.append(f'<g><title>{label}</title><circle cx="{x}" cy="{y}" r="10" fill="{color}" stroke="white"/>'
                       f'<text x="{x}" y="{y+4}" text-anchor="middle" font-size="12" '
                       f'font-weight="700" fill="white">{symbol}</text></g>')
    svg += ['</g>',
            f'<text x="22" y="{height+83}" font-size="12" fill="#44556c">Dashed lines: approximate corridors</text>',
            f'<text x="22" y="{height+102}" font-size="12" fill="#44556c">E elevator / S stairs / X exit sign / R restroom</text>',
            f'<text x="22" y="{height+119}" font-size="12" fill="#44556c">A map anchor / L entrance / C connection hint</text>',
            '</svg>']
    return '\n'.join(svg) + '\n'


def schematic_subtitle(floor):
    if floor.get('label_status') == 'two_photos_with_same_field_label':
        return 'Provisional 11M label / not to scale'
    return 'Schematic for review / not to scale'


def map_filename(floor):
    return f"{floor['building'].lower()}-{floor['label'].lower()}.svg"


def write_index(path, dataset, output):
    sources = {source['id']: source for source in dataset['sources']}
    page = ['<!doctype html>', '<html lang="en">', '<meta charset="utf-8">',
            '<meta name="viewport" content="width=device-width, initial-scale=1">',
            '<title>CampusRoute floor maps</title>',
            '<style>body{max-width:960px;margin:36px auto;padding:0 16px;font:16px/1.55 system-ui}'
            'table{width:100%;border-collapse:collapse}td,th{padding:8px;text-align:left;border-bottom:1px solid #ddd}'
            'summary{font-weight:650;cursor:pointer;padding:10px 0}a{color:#175c80}</style>',
            '<h1>CampusRoute floor maps</h1>',
            '<p>Floor sketches and their sources. Check access and routing status in the database.</p>']
    for building in dict.fromkeys(floor['building'] for floor in dataset['floors']):
        floors = [floor for floor in dataset['floors'] if floor['building'] == building]
        page.append(f'<details open><summary>{escape(building)} ({len(floors)} floors)</summary>')
        page.append('<table><thead><tr><th>Floor</th><th>Map</th><th>Source</th></tr></thead><tbody>')
        for floor in floors:
            label = escape(floor['label'])
            if floor.get('label_status') == 'two_photos_with_same_field_label':
                label += ' (provisional)'
            map_cell = (f'<a href="{map_filename(floor)}">Sketch</a>' if 'map' in floor
                        else 'Floor only')
            links = []
            for source_id in floor['source_ids']:
                src = sources[source_id]
                uri = src['uri']
                if src.get('local_file'):
                    uri = quote(os.path.relpath(ROOT / src['local_file'], output))
                    if floor.get('reference_page'):
                        uri += f"#page={floor['reference_page']}"
                links.append(f'<a href="{escape(uri, quote=True)}">{escape(source_id)}</a>')
            page.append(f'<tr><td>{label}</td><td>{map_cell}</td><td>{" / ".join(links)}</td></tr>')
        page.append('</tbody></table></details>')
    page.append('</html>')
    path.write_text('\n'.join(page) + '\n', encoding='utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output-dir', type=Path, default=OUTPUT)
    args = parser.parse_args()
    dataset = json.loads(DATASET.read_text(encoding='utf-8'))
    if dataset['version'] != 1:
        raise ValueError('Unsupported map dataset version')

    output = args.output_dir.resolve()
    output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix='.build-', dir=output) as tmp:
        temp = Path(tmp)
        db_path = temp / 'campusroute.sqlite'
        floors, maps, points, segments, edges = write_database(db_path, dataset)
        for floor in dataset['floors']:
            if 'map' in floor:
                (temp / map_filename(floor)).write_text(schematic_svg(floor), encoding='utf-8')
        write_index(temp / 'index.html', dataset, output)
        for file in temp.iterdir():
            file.replace(output / file.name)
    print(f'Built {floors} floors, {maps} schematics, {points} map points, {segments} schematic segments, '
          f'and {edges} connection records in {output}')


if __name__ == '__main__':
    main()
