-- =============================================================================
-- Sub2API Desktop 演示示例数据（可选导入，用于验证建表脚本与报表可视化）
-- 注意：示例渠道密钥占位为未配置状态，首次运行时由程序按主口令加密写入真实示例渠道
-- =============================================================================

PRAGMA foreign_keys = ON;

INSERT OR IGNORE INTO usage_daily
    (stat_date, channel_id, channel_name, model_name, request_count, success_count, failure_count,
     prompt_tokens, completion_tokens, total_tokens, total_cost_usd, total_latency_ms)
VALUES
    (date('now', 'localtime', '-4 day'), 1, '本地 Sub2API 上游', 'gpt-4o-mini', 32, 31, 1, 12800, 19200, 32000, 0.01344, 18400),
    (date('now', 'localtime', '-3 day'), 1, '本地 Sub2API 上游', 'gpt-4o-mini', 45, 44, 1, 18900, 27400, 46300, 0.01928, 25100),
    (date('now', 'localtime', '-3 day'), 2, '内置模拟后端 (Mock)', 'mock-gpt-4o', 18, 17, 1, 5400, 9600, 15000, 0.00657, 2900),
    (date('now', 'localtime', '-2 day'), 1, '本地 Sub2API 上游', 'gpt-5.5', 28, 26, 2, 16200, 21500, 37700, 0.25550, 31200),
    (date('now', 'localtime', '-2 day'), 2, '内置模拟后端 (Mock)', 'mock-gpt-4o', 24, 24, 0, 7200, 11800, 19000, 0.00816, 3600),
    (date('now', 'localtime', '-1 day'), 1, '本地 Sub2API 上游', 'gpt-4o-mini', 52, 50, 2, 21400, 33100, 54500, 0.02307, 29400),
    (date('now', 'localtime', '-1 day'), 1, '本地 Sub2API 上游', 'claude-3.7-sonnet', 19, 18, 1, 14500, 19800, 34300, 0.34050, 22600),
    (date('now', 'localtime'),           2, '内置模拟后端 (Mock)', 'mock-gpt-4o', 12, 12, 0, 3800, 6200, 10000, 0.00429, 1920);
