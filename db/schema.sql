PRAGMA foreign_keys = ON;

CREATE TABLE IF NOT EXISTS sources (
    id TEXT PRIMARY KEY,
    title TEXT NOT NULL,
    url TEXT NOT NULL,
    source_date TEXT,
    notes TEXT
);

CREATE TABLE IF NOT EXISTS locations (
    id TEXT PRIMARY KEY,
    building TEXT NOT NULL,
    floor_label TEXT NOT NULL,
    x_m REAL,
    y_m REAL,
    elevation_m REAL,
    source_id TEXT REFERENCES sources(id),
    verification_status TEXT NOT NULL DEFAULT 'unverified'
        CHECK (verification_status IN ('unverified', 'verified')),
    verified_at TEXT
);

CREATE TABLE IF NOT EXISTS connections (
    id TEXT PRIMARY KEY,
    from_id TEXT NOT NULL REFERENCES locations(id),
    to_id TEXT NOT NULL REFERENCES locations(id),
    kind TEXT NOT NULL CHECK (kind IN
        ('corridor', 'outdoor_path', 'ramp', 'stairs', 'elevator', 'passage')),
    distance_m REAL CHECK (distance_m >= 0),
    travel_time_s REAL CHECK (travel_time_s >= 0),
    step_free INTEGER CHECK (step_free IN (0, 1)),
    sheltered_fraction REAL CHECK (sheltered_fraction BETWEEN 0 AND 1),
    is_sheltered INTEGER GENERATED ALWAYS AS (
        CASE sheltered_fraction WHEN 0 THEN 0 WHEN 1 THEN 1 END
    ) VIRTUAL,
    availability TEXT NOT NULL DEFAULT 'unknown'
        CHECK (availability IN ('unknown', 'open', 'closed')),
    access_requirement TEXT,
    source_id TEXT REFERENCES sources(id),
    verification_status TEXT NOT NULL DEFAULT 'unverified'
        CHECK (verification_status IN ('unverified', 'verified')),
    verified_at TEXT
);

CREATE INDEX IF NOT EXISTS connections_from_idx ON connections(from_id);
CREATE INDEX IF NOT EXISTS locations_building_floor_idx
    ON locations(building, floor_label);

CREATE TABLE floor_index (
    id TEXT PRIMARY KEY,
    building TEXT NOT NULL,
    floor_label TEXT NOT NULL,
    map_mode TEXT NOT NULL CHECK (map_mode IN ('floor_only', 'image_reference', 'schematic')),
    level_role TEXT,
    label_status TEXT,
    reference_page INTEGER CHECK (reference_page > 0),
    notes TEXT,
    UNIQUE (building, floor_label)
);

CREATE TABLE floor_sources (
    floor_id TEXT NOT NULL REFERENCES floor_index(id),
    source_id TEXT NOT NULL REFERENCES sources(id),
    PRIMARY KEY (floor_id, source_id)
);

CREATE TABLE floor_maps (
    floor_id TEXT PRIMARY KEY REFERENCES floor_index(id),
    source_id TEXT NOT NULL REFERENCES sources(id),
    view_width INTEGER NOT NULL CHECK (view_width > 0),
    view_height INTEGER NOT NULL CHECK (view_height > 0),
    geometry_json TEXT NOT NULL
);

CREATE TABLE map_points (
    floor_id TEXT NOT NULL REFERENCES floor_maps(floor_id),
    id TEXT NOT NULL,
    kind TEXT NOT NULL,
    label TEXT NOT NULL,
    map_x REAL NOT NULL,
    map_y REAL NOT NULL,
    PRIMARY KEY (floor_id, id)
);

CREATE TABLE schematic_vertices (
    floor_id TEXT NOT NULL REFERENCES floor_maps(floor_id),
    id INTEGER NOT NULL,
    map_x REAL NOT NULL,
    map_y REAL NOT NULL,
    PRIMARY KEY (floor_id, id),
    UNIQUE (floor_id, map_x, map_y)
);

CREATE TABLE schematic_segments (
    floor_id TEXT NOT NULL,
    vertex_a INTEGER NOT NULL,
    vertex_b INTEGER NOT NULL,
    PRIMARY KEY (floor_id, vertex_a, vertex_b),
    CHECK (vertex_a < vertex_b),
    FOREIGN KEY (floor_id, vertex_a) REFERENCES schematic_vertices(floor_id, id),
    FOREIGN KEY (floor_id, vertex_b) REFERENCES schematic_vertices(floor_id, id)
);

CREATE TABLE location_details (
    location_id TEXT PRIMARY KEY REFERENCES locations(id),
    floor_id TEXT REFERENCES floor_index(id),
    kind TEXT NOT NULL CHECK (kind IN ('floor', 'outdoor', 'building_endpoint', 'room')),
    label TEXT NOT NULL,
    map_point_id TEXT,
    CHECK (map_point_id IS NULL OR floor_id IS NOT NULL),
    FOREIGN KEY (floor_id, map_point_id) REFERENCES map_points(floor_id, id)
);

CREATE TABLE connection_notes (
    connection_id TEXT PRIMARY KEY REFERENCES connections(id),
    evidence TEXT NOT NULL,
    direction_status TEXT NOT NULL,
    notes TEXT
);

CREATE TABLE connection_sources (
    connection_id TEXT NOT NULL REFERENCES connections(id),
    source_id TEXT NOT NULL REFERENCES sources(id),
    PRIMARY KEY (connection_id, source_id)
);

CREATE TABLE directory_entries (
    floor_id TEXT NOT NULL REFERENCES floor_index(id),
    label TEXT NOT NULL,
    room_on_sign TEXT,
    target_building TEXT,
    access_note TEXT,
    source_id TEXT NOT NULL REFERENCES sources(id),
    PRIMARY KEY (floor_id, label, source_id)
);

CREATE TABLE layout_references (
    building TEXT NOT NULL,
    example_floor TEXT NOT NULL,
    excluded_floor TEXT,
    bridge_floor TEXT,
    source_id TEXT NOT NULL REFERENCES sources(id),
    notes TEXT,
    PRIMARY KEY (building, example_floor, source_id)
);

CREATE VIEW verified_open_connections AS
SELECT * FROM connections WHERE availability = 'open' AND verification_status = 'verified';
