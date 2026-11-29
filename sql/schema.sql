-- =============================================================================
-- Sub2API Desktop (大模型 API 网关与用量计费管理台) SQLite 3 建表脚本
-- 说明：严格启用外键约束与 WAL 模式；支持独立重建数据库
-- =============================================================================

PRAGMA foreign_keys = ON;
PRAGMA journal_mode = WAL;

-- 1. 渠道表 (channel)
CREATE TABLE IF NOT EXISTS channel (
    id                  INTEGER PRIMARY KEY AUTOINCREMENT,
    name                TEXT    NOT NULL UNIQUE,
    base_url            TEXT    NOT NULL,
    api_key_cipher      TEXT    NOT NULL,          -- v1:<salt>:<iv>:<ciphertext>:<hmac> 加密存储
    api_key_mask        TEXT    NOT NULL,          -- 仅前4位+****+后4位掩码预览
    models              TEXT    NOT NULL DEFAULT '', -- 逗号分隔的模型列表
    priority            INTEGER NOT NULL DEFAULT 10,
    rate_limit_rps      REAL    NOT NULL DEFAULT 5.0,
    rate_limit_burst    INTEGER NOT NULL DEFAULT 10,
    enabled             INTEGER NOT NULL DEFAULT 1 CHECK (enabled IN (0, 1)),
    health_status       TEXT    NOT NULL DEFAULT 'healthy' CHECK (health_status IN ('healthy', 'degraded', 'cooldown')),
    cooldown_until      TEXT    NOT NULL DEFAULT '',
    created_at          TEXT    NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime')),
    updated_at          TEXT    NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime'))
);

CREATE INDEX IF NOT EXISTS idx_channel_enabled_priority
    ON channel (enabled, priority DESC, id ASC);

-- 2. 模型单价表 (model_price) —— 与 channel 表构成一对多外键关系
CREATE TABLE IF NOT EXISTS model_price (
    id                      INTEGER PRIMARY KEY AUTOINCREMENT,
    channel_id              INTEGER NOT NULL,
    model_name              TEXT    NOT NULL,
    input_price_per_1m      REAL    NOT NULL DEFAULT 0.0 CHECK (input_price_per_1m >= 0.0),
    output_price_per_1m     REAL    NOT NULL DEFAULT 0.0 CHECK (output_price_per_1m >= 0.0),
    currency                TEXT    NOT NULL DEFAULT 'USD',
    updated_at              TEXT    NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime')),
    UNIQUE (channel_id, model_name),
    FOREIGN KEY (channel_id) REFERENCES channel (id) ON DELETE CASCADE ON UPDATE CASCADE
);

CREATE INDEX IF NOT EXISTS idx_model_price_channel_model
    ON model_price (channel_id, model_name);

-- 3. 请求流水表 (request_log) —— 记录每次调用（含失败与重试），可追溯可复核
CREATE TABLE IF NOT EXISTS request_log (
    id                  INTEGER PRIMARY KEY AUTOINCREMENT,
    request_uid         TEXT    NOT NULL UNIQUE,
    created_at          TEXT    NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime')),
    channel_id          INTEGER,                   -- 允许为空（如全局限流直接拒绝、无可用渠道时）
    channel_name        TEXT    NOT NULL DEFAULT '',
    model_name          TEXT    NOT NULL DEFAULT '',
    route_strategy      TEXT    NOT NULL DEFAULT 'round_robin',
    is_stream           INTEGER NOT NULL DEFAULT 0 CHECK (is_stream IN (0, 1)),
    is_degraded         INTEGER NOT NULL DEFAULT 0 CHECK (is_degraded IN (0, 1)),
    status_code         INTEGER NOT NULL DEFAULT 0,
    success             INTEGER NOT NULL DEFAULT 0 CHECK (success IN (0, 1)),
    retry_count         INTEGER NOT NULL DEFAULT 0 CHECK (retry_count >= 0),
    latency_ms          INTEGER NOT NULL DEFAULT 0 CHECK (latency_ms >= 0),
    prompt_tokens       INTEGER NOT NULL DEFAULT 0 CHECK (prompt_tokens >= 0),
    completion_tokens   INTEGER NOT NULL DEFAULT 0 CHECK (completion_tokens >= 0),
    total_tokens        INTEGER NOT NULL DEFAULT 0 CHECK (total_tokens >= 0),
    token_source        TEXT    NOT NULL DEFAULT 'estimated' CHECK (token_source IN ('usage', 'estimated', 'none')),
    cost_usd            REAL    NOT NULL DEFAULT 0.0 CHECK (cost_usd >= 0.0),
    input_summary       TEXT    NOT NULL DEFAULT '',
    output_summary      TEXT    NOT NULL DEFAULT '',
    error_message       TEXT    NOT NULL DEFAULT '',
    FOREIGN KEY (channel_id) REFERENCES channel (id) ON DELETE SET NULL ON UPDATE CASCADE
);

-- 核心复合索引：按时间与渠道加速流水检索、区间聚合与分批清理
CREATE INDEX IF NOT EXISTS idx_request_log_created_channel
    ON request_log (created_at DESC, channel_id);

CREATE INDEX IF NOT EXISTS idx_request_log_status_created
    ON request_log (success, created_at DESC);

-- 4. 日用量聚合表 (usage_daily) —— 长期保留，不随原始日志分批清理而丢失
CREATE TABLE IF NOT EXISTS usage_daily (
    id                      INTEGER PRIMARY KEY AUTOINCREMENT,
    stat_date               TEXT    NOT NULL,       -- YYYY-MM-DD
    channel_id              INTEGER NOT NULL DEFAULT 0,
    channel_name            TEXT    NOT NULL DEFAULT '',
    model_name              TEXT    NOT NULL DEFAULT '',
    request_count           INTEGER NOT NULL DEFAULT 0 CHECK (request_count >= 0),
    success_count           INTEGER NOT NULL DEFAULT 0 CHECK (success_count >= 0),
    failure_count           INTEGER NOT NULL DEFAULT 0 CHECK (failure_count >= 0),
    prompt_tokens           INTEGER NOT NULL DEFAULT 0 CHECK (prompt_tokens >= 0),
    completion_tokens       INTEGER NOT NULL DEFAULT 0 CHECK (completion_tokens >= 0),
    total_tokens            INTEGER NOT NULL DEFAULT 0 CHECK (total_tokens >= 0),
    total_cost_usd          REAL    NOT NULL DEFAULT 0.0 CHECK (total_cost_usd >= 0.0),
    total_latency_ms        INTEGER NOT NULL DEFAULT 0 CHECK (total_latency_ms >= 0),
    updated_at              TEXT    NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime')),
    UNIQUE (stat_date, channel_id, model_name)
);

CREATE INDEX IF NOT EXISTS idx_usage_daily_date_channel
    ON usage_daily (stat_date, channel_id);

-- 5. 系统配置与安全元数据表 (app_setting) —— 存储主口令校验哈希、限流/路由/降级配置
CREATE TABLE IF NOT EXISTS app_setting (
    key         TEXT PRIMARY KEY,
    value       TEXT NOT NULL,
    updated_at  TEXT NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%S', 'now', 'localtime'))
);
