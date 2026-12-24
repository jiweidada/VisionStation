-- VisionStation V2.0 · SQLite 初始结构。仅在全新数据库上执行一次。
-- 每个连接都要重新启用外键检查。时间使用含时区的 ISO 8601 文本。
PRAGMA foreign_keys = ON;
BEGIN IMMEDIATE;

-- 先建配方，插入首个版本后再设置 current_version，保证该版本属于本配方。
CREATE TABLE recipes (
    id               INTEGER PRIMARY KEY,
    product          TEXT NOT NULL,
    name             TEXT NOT NULL,
    current_version  INTEGER,
    UNIQUE(product, name),
    FOREIGN KEY(id, current_version) REFERENCES recipe_versions(recipe_id, version_no)
);

CREATE TABLE recipe_versions (
    id             INTEGER PRIMARY KEY,
    recipe_id      INTEGER NOT NULL REFERENCES recipes(id),
    version_no     INTEGER NOT NULL CHECK(version_no > 0),
    params_json    TEXT NOT NULL CHECK(json_valid(params_json)),
    reference_path TEXT,
    change_reason  TEXT,
    published_at   TEXT,
    UNIQUE(recipe_id, version_no)
);

CREATE TRIGGER protect_recipe_version
BEFORE UPDATE ON recipe_versions
BEGIN
    SELECT RAISE(ABORT, 'Create a new recipe version instead of editing history');
END;

-- 批次号用于显示，run_key 标识一次运行。PLC 批号不能单独用来关联历史数据。
CREATE TABLE batches (
    id                INTEGER PRIMARY KEY,
    run_key           TEXT NOT NULL UNIQUE,
    batch_no          TEXT NOT NULL,
    station           TEXT NOT NULL,
    plc_batch         INTEGER CHECK(plc_batch BETWEEN 1 AND 4294967295),
    run_type          TEXT NOT NULL CHECK(run_type IN ('ONLINE','OFFLINE','RECHECK')),
    source_batch_id   INTEGER REFERENCES batches(id),
    recipe_version_id INTEGER NOT NULL REFERENCES recipe_versions(id),
    mode              TEXT NOT NULL CHECK(mode IN ('defect','measure','both')),
    recipe_snapshot   TEXT NOT NULL CHECK(json_valid(recipe_snapshot)),
    planned_count     INTEGER NOT NULL CHECK(planned_count > 0),
    status            TEXT NOT NULL CHECK(status IN ('RUNNING','COMPLETED','STOPPED','FAILED','INTERRUPTED')),
    created_at        TEXT NOT NULL,
    ended_at          TEXT,
    result_dir        TEXT,
    export_status     TEXT NOT NULL DEFAULT 'PENDING' CHECK(export_status IN ('PENDING','SAVED','FAILED')),
    error             TEXT,
    origin            TEXT NOT NULL DEFAULT 'LIVE' CHECK(origin IN ('LIVE','ARCHIVE')),
    CHECK(run_type = 'ONLINE' OR plc_batch IS NULL),
    CHECK((run_type = 'RECHECK') = (source_batch_id IS NOT NULL))
);

-- 批内盘序与实物盘号分开。第 1 盘未必是 A 盘。
CREATE TABLE trays (
    id               INTEGER PRIMARY KEY,
    batch_id         INTEGER NOT NULL REFERENCES batches(id),
    sequence         INTEGER NOT NULL CHECK(sequence > 0),
    carrier          TEXT,
    input_path       TEXT,
    marked_path      TEXT,
    part_count       INTEGER CHECK(part_count >= 0),
    verdict          TEXT NOT NULL DEFAULT 'PENDING'
                     CHECK(verdict IN ('PENDING','OK','NG','ERROR','SKIPPED')),
    read_state       TEXT NOT NULL DEFAULT 'pending',
    inspect_state    TEXT NOT NULL DEFAULT 'pending',
    save_state       TEXT NOT NULL DEFAULT 'pending',
    remaining_before INTEGER CHECK(remaining_before >= 0),
    stored_before    INTEGER CHECK(stored_before >= 0),
    inspected_at     TEXT,
    error            TEXT,
    UNIQUE(batch_id, sequence)
);

CREATE TABLE slots (
    id          INTEGER PRIMARY KEY,
    tray_id     INTEGER NOT NULL REFERENCES trays(id),
    slot_no     INTEGER NOT NULL CHECK(slot_no > 0),
    verdict     TEXT NOT NULL CHECK(verdict IN ('OK','NG','ERROR','SKIPPED')),
    summary     TEXT,
    source_path TEXT,
    marked_path TEXT,
    error       TEXT,
    UNIQUE(tray_id, slot_no)
);

CREATE TABLE defects (
    id          INTEGER PRIMARY KEY,
    slot_id     INTEGER NOT NULL REFERENCES slots(id),
    ordinal     INTEGER NOT NULL CHECK(ordinal > 0),
    code        TEXT NOT NULL,
    description TEXT,
    pin         INTEGER CHECK(pin > 0),
    x_px        REAL,
    y_px        REAL,
    UNIQUE(slot_id, ordinal)
);

CREATE TABLE measurements (
    id          INTEGER PRIMARY KEY,
    slot_id     INTEGER NOT NULL REFERENCES slots(id),
    ordinal     INTEGER NOT NULL CHECK(ordinal > 0),
    item        TEXT NOT NULL,
    nominal_mm  REAL NOT NULL,
    lower_mm    REAL NOT NULL,
    upper_mm    REAL NOT NULL,
    value_mm    REAL,
    verdict     TEXT NOT NULL CHECK(verdict IN ('OK','NG','NA')),
    CHECK(lower_mm <= upper_mm),
    CHECK((verdict = 'NA') = (value_mm IS NULL)),
    UNIQUE(slot_id, ordinal)
);

-- 这里只保存已确认回执。未收到、待核对和离线复检都不插入记录。
CREATE TABLE placements (
    tray_id       INTEGER PRIMARY KEY REFERENCES trays(id),
    destination   TEXT NOT NULL CHECK(destination IN ('BELT','NG')),
    ng_slot       INTEGER,
    confirmed_at  TEXT,
    evidence      TEXT NOT NULL,
    CHECK((destination = 'BELT' AND ng_slot IS NULL)
       OR (destination = 'NG' AND ng_slot IS NOT NULL AND ng_slot > 0))
);

CREATE TRIGGER check_placement
BEFORE INSERT ON placements
WHEN NOT EXISTS (
    SELECT 1 FROM trays t JOIN batches b ON b.id = t.batch_id
    WHERE t.id = NEW.tray_id AND b.run_type = 'ONLINE' AND t.carrier IS NOT NULL
      AND ((t.verdict = 'OK' AND NEW.destination = 'BELT')
        OR (t.verdict = 'NG' AND NEW.destination = 'NG'))
      AND (NEW.confirmed_at IS NOT NULL OR b.origin = 'ARCHIVE')
)
BEGIN
    SELECT RAISE(ABORT, 'No matching online tray for the confirmed placement');
END;

-- 已经引用的回执不能被改成另一盘的去向。核对差异时追加工位事件。
CREATE TRIGGER protect_placement
BEFORE UPDATE ON placements
BEGIN
    SELECT RAISE(ABORT, 'Confirmed placement is immutable');
END;

CREATE TRIGGER protect_placed_tray
BEFORE UPDATE OF id, batch_id, sequence, carrier, verdict ON trays
WHEN EXISTS (SELECT 1 FROM placements WHERE tray_id = OLD.id)
 AND (NEW.id IS NOT OLD.id OR NEW.batch_id IS NOT OLD.batch_id
      OR NEW.sequence IS NOT OLD.sequence OR NEW.carrier IS NOT OLD.carrier
      OR NEW.verdict IS NOT OLD.verdict)
BEGIN
    SELECT RAISE(ABORT, 'Cannot change the identity or verdict of a placed tray');
END;

CREATE TRIGGER protect_placed_run_type
BEFORE UPDATE OF run_type ON batches
WHEN NEW.run_type <> OLD.run_type
 AND EXISTS (SELECT 1 FROM trays t JOIN placements p ON p.tray_id=t.id WHERE t.batch_id=OLD.id)
BEGIN
    SELECT RAISE(ABORT, 'Cannot change the run type of a batch with receipts');
END;

CREATE TABLE alarms (
    id              INTEGER PRIMARY KEY,
    batch_id        INTEGER REFERENCES batches(id),
    tray_sequence   INTEGER,
    source          TEXT NOT NULL,
    code            TEXT NOT NULL,
    message         TEXT NOT NULL,
    raised_at       TEXT NOT NULL,
    acknowledged_at TEXT,
    cleared_at      TEXT,
    CHECK(tray_sequence IS NULL OR batch_id IS NOT NULL),
    FOREIGN KEY(batch_id, tray_sequence) REFERENCES trays(batch_id, sequence)
);

CREATE TABLE operation_logs (
    id            INTEGER PRIMARY KEY,
    batch_id      INTEGER REFERENCES batches(id),
    occurred_at   TEXT NOT NULL,
    actor         TEXT NOT NULL,
    action        TEXT NOT NULL,
    target        TEXT,
    details_json  TEXT CHECK(details_json IS NULL OR json_valid(details_json)),
    result        TEXT NOT NULL
);

-- 事件 id 表示入库顺序。相同任务的同一事件重复投递时，用 event_key 识别。
CREATE TABLE station_events (
    id            INTEGER PRIMARY KEY,
    batch_id      INTEGER NOT NULL REFERENCES batches(id),
    tray_sequence INTEGER,
    event_key     TEXT NOT NULL,
    event_type    TEXT NOT NULL,
    occurred_at   TEXT,
    elapsed_ms    INTEGER CHECK(elapsed_ms >= 0),
    payload_json  TEXT CHECK(payload_json IS NULL OR json_valid(payload_json)),
    UNIQUE(batch_id, event_key),
    FOREIGN KEY(batch_id, tray_sequence) REFERENCES trays(batch_id, sequence)
);

CREATE INDEX batch_time ON batches(created_at DESC);
CREATE INDEX batch_number ON batches(batch_no);
CREATE INDEX batch_plc ON batches(station, plc_batch);
CREATE INDEX batch_status ON batches(status, created_at DESC);
CREATE INDEX batch_recipe ON batches(recipe_version_id, created_at DESC);
CREATE INDEX tray_verdict ON trays(verdict, batch_id);
CREATE INDEX defect_code ON defects(code, slot_id);
CREATE INDEX alarm_time ON alarms(raised_at DESC);
CREATE INDEX operation_time ON operation_logs(occurred_at DESC);
CREATE INDEX event_timeline ON station_events(batch_id, tray_sequence, id);

-- 先按盘汇总，再关联批次，避免每个槽位有多项量测时重复计盘。
CREATE VIEW v_batch_summary AS
SELECT b.id AS batch_id, b.batch_no, b.station, b.run_type, b.plc_batch,
       r.product, r.name AS recipe, v.version_no, b.mode, b.status, b.created_at,
       b.planned_count,
       COUNT(CASE WHEN t.verdict IN ('OK','NG','ERROR') THEN 1 END) AS processed,
       COUNT(CASE WHEN t.verdict = 'OK' THEN 1 END) AS ok_count,
       COUNT(CASE WHEN t.verdict = 'NG' THEN 1 END) AS ng_count,
       COUNT(CASE WHEN t.verdict = 'ERROR' THEN 1 END) AS error_count,
       COUNT(CASE WHEN t.verdict = 'SKIPPED' THEN 1 END) AS skipped_count,
       COUNT(p.tray_id) AS confirmed_count
FROM batches b
JOIN recipe_versions v ON v.id = b.recipe_version_id
JOIN recipes r ON r.id = v.recipe_id
LEFT JOIN trays t ON t.batch_id = b.id
LEFT JOIN placements p ON p.tray_id = t.id
GROUP BY b.id;

CREATE VIEW v_tray_history AS
SELECT b.id AS batch_id, b.batch_no, b.plc_batch, r.product, b.run_type, b.status,
       t.id AS tray_id, t.sequence, t.carrier, t.verdict, t.part_count,
       t.read_state, t.inspect_state, t.save_state, t.error,
       p.destination, p.ng_slot, p.confirmed_at,
       CASE WHEN b.run_type <> 'ONLINE' THEN '离线'
            WHEN t.verdict = 'PENDING' THEN '待检测'
            WHEN t.verdict = 'SKIPPED' THEN '未执行'
            WHEN t.verdict = 'ERROR' THEN '检测异常'
            WHEN p.destination = 'BELT' THEN '已回线'
            WHEN p.destination = 'NG' THEN printf('NG 台 %02d',p.ng_slot)
            ELSE '未确认' END AS placement
FROM batches b
JOIN recipe_versions v ON v.id = b.recipe_version_id
JOIN recipes r ON r.id = v.recipe_id
JOIN trays t ON t.batch_id = b.id
LEFT JOIN placements p ON p.tray_id = t.id;

PRAGMA user_version = 1;
COMMIT;
