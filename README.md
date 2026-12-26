# Sub2API Desktop — 大模型 API 网关与用量计费管理台

> **《C++ 图形用户界面软件开发综合实训》题目 5 桌面重构实现**  
> 严格遵循统一技术栈：**C++17 + Qt 6 (Qt Widgets) + SQLite 3 (Qt SQL) + QThreadPool + Qt Charts + CMake**，界面视觉参考 Sub2API 现代管理台风格（左侧深色导航栏、圆角卡片、状态徽章、浅色/深色主题切换）。

## 核心特性对照（题目 5 验收标准全覆盖）

1. **图形界面（Qt 6 Widgets + QSS + Qt Charts）**
   - 左侧现代导航栏 + 顶部全局状态条（网关启停、监听地址、**在线代理 / 降级模拟模式醒目标识**、密钥库加锁/解锁、明暗主题切换）。
   - **主界面（实时监控与流水）**：顶部 4 项 KPI 卡片、一键测试/50 并发压测工具栏、左侧可筛选实时请求流水表（双击查看完整可追溯详情）、右侧渠道实时健康与令牌桶进度卡片。
   - **渠道与单价配置页**：多渠道维护、模型单价表（外键关联 `channel`）、密钥仅显前 4 位与后 4 位掩码、异步连通性探测。
   - **限流与路由策略页**：指定渠道 / 轮询 / 故障转移、全局与单渠道两级惰性令牌桶（排队/拒绝）、超时与指数退避重试（4xx 绝不重试）、降级模拟后端参数与故障注入率。
   - **用量与费用报表页**：日期区间筛选、`Qt Charts` 趋势折线图与分组柱状图、可排序明细表、UTF-8 BOM CSV 导出（Excel 中文无乱码）、原始日志分批清理（保留日聚合表）。

2. **操作系统原理落地**
   - **套接字与线程池并发**：`QTcpServer::incomingConnection` 将客户端描述符派发至 `QThreadPool` 工作线程，主线程永不阻塞；手工解析 HTTP/1.1 请求行、头部、`Content-Length` 与 `Transfer-Encoding: chunked`，支持 SSE 流式透传。
   - **两级惰性令牌桶**：采用“上次补充时刻 + 速率”在 `QMutex` + `QWaitCondition` 内惰性计算，避免为每个桶创建定时器。
   - **敏感密钥内存安全**：PBKDF2-HMAC-SHA256 派生主密钥 + AES-256-CTR + HMAC-SHA256 完整性校验；明文仅存在于窄作用域 `SecureString`（RAII 析构调用 `SecureZeroMemory` 清零）。
   - **进程单实例与端口占用检测**：基于 `QLocalServer` / `QLocalSocket` 防止多开并唤起已有窗口；监听失败时明确提示端口占用原因。

3. **数据库原理落地（SQLite 3）**
   - `sql/schema.sql` 定义 4 张核心关联表：`channel`、`model_price`（外键 `ON DELETE CASCADE`）、`request_log`（复合索引 `(created_at DESC, channel_id)`）、`usage_daily`（长期日聚合表），以及 `app_setting` 配置表。
   - 每次调用在**显式事务**中原子写入 `request_log` 并增量更新 `usage_daily`；历史原始日志支持按批次在独立事务中清理，保留 `usage_daily` 长期报表。

4. **工程化与降级方案**
   - 无真实密钥或断网时自动启用内置 `MockBackend`（支持非流式 JSON 与 SSE 流式分块输出、按字数估算 token 并标注 `token_source=estimated`）。
   - 可将本地已部署的 Docker 版 Sub2API（`http://localhost:8080/v1`）填入渠道配置作为真实 OpenAI 兼容上游进行联调。

---

## 一键构建与运行（Windows + Qt 6.11.2 MinGW）

```powershell
# 1. 清理并一键编译 + 运行全部 Qt Test 单元测试
powershell -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Clean

# 2. 生成免 Qt 开发环境的独立绿色运行包 (dist/)
powershell -ExecutionPolicy Bypass -File .\scripts\package.ps1
```

编译完成后直接运行 `build\Sub2APIDesktop.exe` 或 `dist\Sub2APIDesktop.exe`。

> **Qt Creator 构建提示**：由于 Qt 6 MinGW 的 `moc.exe` 在向含中文目录写入自动生成文件时存在路径编码限制，若直接在 Qt Creator 中打开 `CMakeLists.txt`，请在项目配置中将 **Build directory** 设为纯英文路径（例如 `E:\build-Sub2API-Desktop`）即可一键正常构建；使用 `scripts\build.ps1` 时脚本会自动处理该路径。

## 本地 OpenAI 兼容接口调用示例

网关默认监听 `http://127.0.0.1:18080`：

```powershell
curl.exe -sS http://127.0.0.1:18080/v1/chat/completions `
  -H "Content-Type: application/json" `
  -d '{"model":"gpt-4o-mini","stream":false,"messages":[{"role":"user","content":"你好，测试本地网关"}]}'
```
