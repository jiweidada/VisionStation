-- 打开 visionstation-demo.db，选中一段查询运行。以下语句只读。
-- 1. 哪几批完成了？哪些盘已经收到放盘回执？
SELECT batch_no AS 批次号, product AS 产品, status AS 批次状态,
       planned_count AS 计划, processed AS 已处理, ok_count AS 合格, ng_count AS 不合格,
       error_count AS 异常, skipped_count AS 跳过, confirmed_count AS 已确认放盘
FROM v_batch_summary
ORDER BY created_at DESC;

-- 2. LQFP-48 这一批，哪一盘去了哪个位置？
SELECT batch_no AS 批次号, plc_batch AS PLC批号, sequence AS 批内盘序,
       carrier AS 实物盘号, verdict AS 检测结果, placement AS 分拣反馈
FROM v_tray_history
WHERE batch_no='20261223_105235'
ORDER BY sequence;

-- 3. 选中 D 盘，找出发生问题的槽位、原因和图片。
SELECT t.carrier AS 实物盘号, s.slot_no AS 槽号, s.verdict AS 判定, s.summary AS 说明,
       s.source_path AS 原图, s.marked_path AS 标注图
FROM v_tray_history t JOIN slots s ON s.tray_id=t.tray_id
WHERE t.batch_no='20261223_105235' AND t.sequence=4 AND s.verdict <> 'OK'
ORDER BY s.slot_no;

-- 4. 第 4 盘什么时候就绪？什么时候观察到判定回显？什么时候确认进给？
SELECT e.elapsed_ms AS 相对毫秒, e.event_type AS 事件, e.payload_json AS 寄存器快照
FROM station_events e JOIN batches b ON b.id=e.batch_id
WHERE b.batch_no='20261223_105235' AND e.tray_sequence=4
ORDER BY e.id;

-- 5. 有哪些盘读图失败？跳过的盘不能混入异常数。
SELECT batch_no AS 批次号, product AS 产品, sequence AS 盘序, error AS 原因, destination AS 已确认去向
FROM v_tray_history
WHERE verdict='ERROR';

-- 6. 哪些项目无法测量？NULL 要保留，不能替换成数值 0。
SELECT t.product AS 产品, t.batch_no AS 批次号, t.sequence AS 盘序, s.slot_no AS 槽号,
       m.item AS 项目, m.value_mm AS 实测毫米, m.verdict AS 判定
FROM measurements m JOIN slots s ON s.id=m.slot_id
JOIN v_tray_history t ON t.tray_id=s.tray_id
WHERE m.verdict='NA'
ORDER BY t.batch_no, t.sequence, s.slot_no, m.ordinal;

-- 7. 重启后先找上次没有正常结束的运行。仅展示候选，不能据此补发设备动作。
SELECT batch_no AS 批次号, plc_batch AS PLC批号, station AS 工位, status AS 状态, created_at AS 创建时间
FROM batches
WHERE status IN ('RUNNING','INTERRUPTED')
ORDER BY created_at DESC;
