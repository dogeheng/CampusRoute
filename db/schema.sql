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
