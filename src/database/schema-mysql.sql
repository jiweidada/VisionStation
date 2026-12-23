-- MySQL 8.4 / InnoDB. Only install in a new schema. Keep UTC ISO-8601 milliseconds
-- and the original JSON text so that archived batch snapshots round-trip exactly.
SET NAMES utf8mb4;
SET default_storage_engine=InnoDB;

CREATE TABLE station_schema (
    id TINYINT PRIMARY KEY,
    version_no INT NOT NULL,
    installed_at TIMESTAMP(3) DEFAULT CURRENT_TIMESTAMP(3)
);
CREATE TABLE recipes (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    product VARCHAR(32) NOT NULL,
    name VARCHAR(160) NOT NULL,
    current_version INT,
    managed TINYINT NOT NULL DEFAULT 0 CHECK (managed IN (0,1)),
    UNIQUE(product,name)
);
CREATE TABLE recipe_versions (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    recipe_id BIGINT NOT NULL,
    version_no INT NOT NULL CHECK (version_no>0),
    params_json LONGTEXT NOT NULL CHECK (JSON_VALID(params_json)),
    reference_path TEXT,
    change_reason TEXT,
    published_at VARCHAR(35),
    UNIQUE(recipe_id,version_no),
    FOREIGN KEY(recipe_id) REFERENCES recipes(id)
);
ALTER TABLE recipes ADD FOREIGN KEY(id,current_version) REFERENCES recipe_versions(recipe_id,version_no);
CREATE TABLE batches (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    run_key VARCHAR(128) NOT NULL UNIQUE,
    batch_no VARCHAR(128) NOT NULL,
    station VARCHAR(128) NOT NULL,
    plc_batch BIGINT CHECK (plc_batch BETWEEN 1 AND 4294967295),
    run_type VARCHAR(12) NOT NULL CHECK (run_type IN ('ONLINE','OFFLINE','RECHECK')),
    source_batch_id BIGINT,
    recipe_version_id BIGINT NOT NULL,
    mode VARCHAR(10) NOT NULL CHECK (mode IN ('defect','measure','both')),
    recipe_snapshot LONGTEXT NOT NULL CHECK (JSON_VALID(recipe_snapshot)),
    planned_count INT NOT NULL CHECK (planned_count>0),
    status VARCHAR(20) NOT NULL CHECK (status IN ('RUNNING','COMPLETED','STOPPED','FAILED','INTERRUPTED')),
    created_at VARCHAR(35) NOT NULL,
    ended_at VARCHAR(35),
    result_dir TEXT,
    export_status VARCHAR(12) NOT NULL DEFAULT 'PENDING' CHECK (export_status IN ('PENDING','SAVED','FAILED')),
    error TEXT,
    origin VARCHAR(12) NOT NULL DEFAULT 'LIVE' CHECK (origin IN ('LIVE','ARCHIVE')),
    CHECK (run_type='ONLINE' OR plc_batch IS NULL),
    CHECK ((run_type='RECHECK')=(source_batch_id IS NOT NULL)),
    FOREIGN KEY(source_batch_id) REFERENCES batches(id),
    FOREIGN KEY(recipe_version_id) REFERENCES recipe_versions(id),
    INDEX batch_time(created_at DESC,id DESC),
    INDEX batch_number(batch_no),
    INDEX batch_stats(planned_count,batch_no,plc_batch),
    INDEX batch_plc(station,plc_batch),
    INDEX batch_status(status,created_at DESC),
    INDEX batch_recipe(recipe_version_id,created_at DESC),
    INDEX pending_station(station,run_type,origin,status)
);
CREATE TABLE trays (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    batch_id BIGINT NOT NULL,
    sequence INT NOT NULL CHECK (sequence>0),
    carrier VARCHAR(20),
    input_path TEXT,
    marked_path TEXT,
    part_count INT CHECK (part_count>=0),
    verdict VARCHAR(12) NOT NULL DEFAULT 'PENDING' CHECK (verdict IN ('PENDING','OK','NG','ERROR','SKIPPED')),
    read_state VARCHAR(20) NOT NULL DEFAULT 'pending',
    inspect_state VARCHAR(20) NOT NULL DEFAULT 'pending',
    save_state VARCHAR(20) NOT NULL DEFAULT 'pending',
    remaining_before INT CHECK (remaining_before>=0),
    stored_before INT CHECK (stored_before>=0),
    inspected_at VARCHAR(35),
    error TEXT,
    UNIQUE(batch_id,sequence),
    FOREIGN KEY(batch_id) REFERENCES batches(id),
    INDEX tray_verdict(verdict,batch_id)
);
CREATE TABLE slots (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    tray_id BIGINT NOT NULL,
    slot_no INT NOT NULL CHECK (slot_no>0),
    verdict VARCHAR(12) NOT NULL CHECK (verdict IN ('OK','NG','ERROR','SKIPPED')),
    summary TEXT, source_path TEXT, marked_path TEXT, error TEXT,
    UNIQUE(tray_id,slot_no),
    FOREIGN KEY(tray_id) REFERENCES trays(id)
);
CREATE TABLE defects (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    slot_id BIGINT NOT NULL,
    ordinal INT NOT NULL CHECK (ordinal>0),
    code VARCHAR(96) NOT NULL,
    description TEXT,
    pin INT CHECK (pin>0), x_px DOUBLE, y_px DOUBLE,
    UNIQUE(slot_id,ordinal),
    FOREIGN KEY(slot_id) REFERENCES slots(id),
    INDEX defect_code(code,slot_id)
);
CREATE TABLE measurements (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    slot_id BIGINT NOT NULL,
    ordinal INT NOT NULL CHECK (ordinal>0),
    item VARCHAR(255) NOT NULL,
    nominal_mm DOUBLE NOT NULL, lower_mm DOUBLE NOT NULL, upper_mm DOUBLE NOT NULL, value_mm DOUBLE,
    verdict VARCHAR(12) NOT NULL CHECK (verdict IN ('OK','NG','NA')),
    UNIQUE(slot_id,ordinal),
    FOREIGN KEY(slot_id) REFERENCES slots(id),
    CHECK (lower_mm<=upper_mm),
    CHECK ((verdict='NA')=(value_mm IS NULL))
);
CREATE TABLE placements (
    tray_id BIGINT PRIMARY KEY,
    destination VARCHAR(8) NOT NULL CHECK (destination IN ('BELT','NG')),
    ng_slot INT, confirmed_at VARCHAR(35), evidence VARCHAR(120) NOT NULL,
    FOREIGN KEY(tray_id) REFERENCES trays(id),
    CHECK ((destination='BELT' AND ng_slot IS NULL) OR
           (destination='NG' AND ng_slot IS NOT NULL AND ng_slot>0))
);
CREATE TABLE alarms (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    batch_id BIGINT, tray_sequence INT,
    source VARCHAR(160) NOT NULL, code VARCHAR(96) NOT NULL, message TEXT NOT NULL,
    raised_at VARCHAR(35) NOT NULL, acknowledged_at VARCHAR(35), cleared_at VARCHAR(35),
    CHECK (tray_sequence IS NULL OR batch_id IS NOT NULL),
    FOREIGN KEY(batch_id) REFERENCES batches(id),
    FOREIGN KEY(batch_id,tray_sequence) REFERENCES trays(batch_id,sequence),
    INDEX alarm_time(raised_at DESC),
    INDEX alarm_active(batch_id,code,cleared_at),
    UNIQUE INDEX active_alarm ((COALESCE(batch_id,0)),(COALESCE(tray_sequence,0)),source,code,
                                (IF(cleared_at IS NULL,1,NULL)))
);
CREATE TABLE operation_logs (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    batch_id BIGINT, occurred_at VARCHAR(35) NOT NULL,
    actor VARCHAR(160) NOT NULL, action VARCHAR(96) NOT NULL,
    target TEXT, details_json LONGTEXT CHECK (details_json IS NULL OR JSON_VALID(details_json)),
    result VARCHAR(96) NOT NULL,
    FOREIGN KEY(batch_id) REFERENCES batches(id),
    INDEX operation_time(occurred_at DESC),
    INDEX alarm_actions(action,target(32))
);
CREATE TABLE system_logs (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    batch_id BIGINT, tray_sequence INT, occurred_at VARCHAR(35) NOT NULL,
    code VARCHAR(96) NOT NULL, message TEXT NOT NULL,
    FOREIGN KEY(batch_id) REFERENCES batches(id),
    FOREIGN KEY(batch_id,tray_sequence) REFERENCES trays(batch_id,sequence),
    INDEX system_time(occurred_at DESC)
);
CREATE TABLE station_events (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    batch_id BIGINT NOT NULL, tray_sequence INT,
    event_key VARCHAR(180) NOT NULL, event_type VARCHAR(96) NOT NULL,
    occurred_at VARCHAR(35), elapsed_ms BIGINT CHECK (elapsed_ms>=0),
    payload_json LONGTEXT CHECK (payload_json IS NULL OR JSON_VALID(payload_json)),
    UNIQUE(batch_id,event_key),
    FOREIGN KEY(batch_id) REFERENCES batches(id),
    FOREIGN KEY(batch_id,tray_sequence) REFERENCES trays(batch_id,sequence),
    INDEX event_timeline(batch_id,tray_sequence,id)
);

CREATE TRIGGER protect_recipe_version BEFORE UPDATE ON recipe_versions FOR EACH ROW
    SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Create a new recipe version instead of editing history';
CREATE TRIGGER protect_placement BEFORE UPDATE ON placements FOR EACH ROW
    SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Confirmed placement is immutable';
DELIMITER //
CREATE TRIGGER check_placement BEFORE INSERT ON placements FOR EACH ROW
BEGIN
    IF NOT EXISTS (SELECT 1 FROM trays t JOIN batches b ON b.id=t.batch_id
        WHERE t.id=NEW.tray_id AND b.run_type='ONLINE' AND t.carrier IS NOT NULL
          AND ((t.verdict='OK' AND NEW.destination='BELT') OR (t.verdict='NG' AND NEW.destination='NG'))
          AND (NEW.confirmed_at IS NOT NULL OR b.origin='ARCHIVE')) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='No matching online tray for the confirmed placement';
    END IF;
END//
CREATE TRIGGER protect_placed_tray BEFORE UPDATE ON trays FOR EACH ROW
BEGIN
    IF (NEW.id<>OLD.id OR NEW.batch_id<>OLD.batch_id OR NEW.sequence<>OLD.sequence
       OR NOT (NEW.carrier <=> OLD.carrier) OR NEW.verdict<>OLD.verdict)
       AND EXISTS(SELECT 1 FROM placements WHERE tray_id=OLD.id) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Cannot change a placed tray';
    END IF;
END//
CREATE TRIGGER protect_placed_run_type BEFORE UPDATE ON batches FOR EACH ROW
BEGIN
    IF NEW.run_type<>OLD.run_type AND EXISTS
        (SELECT 1 FROM trays t JOIN placements p ON p.tray_id=t.id WHERE t.batch_id=OLD.id) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Cannot change run type after placement';
    END IF;
END//
DELIMITER ;

CREATE SQL SECURITY INVOKER VIEW v_batch_summary AS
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

CREATE SQL SECURITY INVOKER VIEW v_tray_history AS
SELECT b.id AS batch_id, b.batch_no, b.plc_batch, r.product, b.run_type, b.status,
       t.id AS tray_id, t.sequence, t.carrier, t.verdict, t.part_count,
       t.read_state, t.inspect_state, t.save_state, t.error,
       p.destination, p.ng_slot, p.confirmed_at,
       CASE WHEN b.run_type <> 'ONLINE' THEN '离线'
            WHEN t.verdict = 'PENDING' THEN '待检测'
            WHEN t.verdict = 'SKIPPED' THEN '未执行'
            WHEN t.verdict = 'ERROR' THEN '检测异常'
            WHEN p.destination = 'BELT' THEN '已回线'
            WHEN p.destination = 'NG' THEN CONCAT('NG 台 ',LPAD(p.ng_slot,2,'0'))
            ELSE '未确认' END AS placement
FROM batches b
JOIN recipe_versions v ON v.id = b.recipe_version_id
JOIN recipes r ON r.id = v.recipe_id
JOIN trays t ON t.batch_id = b.id
LEFT JOIN placements p ON p.tray_id = t.id;

INSERT INTO station_schema(id,version_no) VALUES(1,1);
