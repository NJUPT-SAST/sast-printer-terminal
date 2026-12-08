# GoPrint API 审计与 STM32 串口接入

## 审计基准

下表记录 STM32 桥接代码接入时的 GoPrint 基线 `536b21a2f2565efaa9319e0448e9b5b5fae5d1c0`。双打印机设备 API 和后续 UART 扩展见下一节。[基线 OpenAPI](https://github.com/NJUPT-SAST/sast-printer/blob/536b21a2f2565efaa9319e0448e9b5b5fae5d1c0/openapi.yaml) · [基线 Gin 路由](https://github.com/NJUPT-SAST/sast-printer/blob/536b21a2f2565efaa9319e0448e9b5b5fae5d1c0/api/router.go)

| 能力 | 核对结果 | 本阶段 STM32 行为 |
| --- | --- | --- |
| 服务在线 | `GET /health` 公开，响应 `200` 和 `status=healthy`。只检查 GoPrint 进程 | 展示 Wi-Fi、GoPrint、打印机三层状态 |
| 打印机状态 | `GET /api/printers/{id}` 提供名称、状态、型号、位置。实际路由由 `SessionAuthRequired()` 保护，启用鉴权时读取飞书会话；OpenAPI 写的是 Bearer | 提供读状态请求并显示鉴权失败。ESP32 后续负责经过授权的 HTTP 访问；等待设备鉴权 API 时，启用会话鉴权的部署只能验证健康检查 |
| 接单状态、原因 | IPP 请求已取 `printer-is-accepting-jobs` 和 `printer-state-reasons`，返回模型没有输出这两项。详情查询对找不到打印机与 CUPS 访问失败都可能返回 404 | 接单状态显示未知，404 统一为「打印机或 CUPS 不可用」，避免误判 |
| 实时队列 | `GET /api/jobs` 调用 `ListJobsByUser` 读取当前用户的飞书多维表历史；`GET /api/jobs/{id}` 也不提供全队列。后端有 CUPS `GetPrintJobs` 方法，无设备 HTTP 路由 | 显示「队列接口待接入」。等设备队列接口能过滤活跃状态并按规则排序后再启用 |
| 待翻面发现 | 详情和实际存在但规格未列出的 `GET /api/printers/{id}/active-job-warning` 只提供依赖历史存储及用户上下文的预警，可包含 `user_name`，缺少面向公共设备的待翻面记录和授权操作材料 | 查询状态时关闭预警字段。设备端等受限设备快照后再启用自动跳转和操作 |
| 继续、延长、取消 | 实际 POST 路由是 `/api/manual-duplex-hooks/{token}/continue`、`extend`、`cancel`。提交响应里的旧 `hook_url` 缺 `/api`。令牌本身授权操作。继续成功返回 201；延长和取消成功返回 200，过早延长返回 409。过期时间是服务端本地分钟字符串 | 等可信任务发现、设备绑定和可靠截止时间数据。公开终端不接收或展示旧 hook 令牌 |
| 问题上报 | OpenAPI 和 Gin 路由没有设备故障上报 API | 真机入口置灰并说明原因；保留桌面演示 |

路由与功能依据。[打印机与任务处理器](https://github.com/NJUPT-SAST/sast-printer/blob/536b21a2f2565efaa9319e0448e9b5b5fae5d1c0/api/handlers.go) · [会话鉴权](https://github.com/NJUPT-SAST/sast-printer/blob/536b21a2f2565efaa9319e0448e9b5b5fae5d1c0/api/session_middleware.go) · [CUPS 客户端](https://github.com/NJUPT-SAST/sast-printer/blob/536b21a2f2565efaa9319e0448e9b5b5fae5d1c0/cups/client.go)

## 双打印机终端 API

后端接口在 `/api/device/v1` 下。当前 ESP32 使用 `X-Printer-Device-Key` 查询选中打印机的快照，回传状态和接单能力。终端提供两台打印机的切换，并使用本地显示名。列表、待翻面摘要、队列分页和写操作仍需扩展串口协议，接口字段参见 GoPrint 的 OpenAPI 和设备 API 文档。

后续可在 HELLO 协商扩展操作码，沿用 COBS、CRC、96 B 载荷上限和单请求顺序处理。建议按下列上限回传。每台用配置顺序产生的索引标识，ESP32 本地保存索引到完整 HTTP ID 的映射。断线后重新读取列表和默认选项。

| 扩展响应 | 建议的单帧载荷 |
| --- | --- |
| 列表条目 | 结果码 1 B、索引 1 B、名称长度 1 B、UTF-8 名称最多 64 B，共最多 67 B |
| 两台待翻面摘要 | 结果码 1 B、两组各 23 B 的索引、状态、标志、截止时间及 16 B 任务 ID，共 47 B |
| 当前打印机状态 | 结果码、索引、状态、接单状态、队列可用性、IPP 原因长度各 1 B，附最多 80 B 的原因文本，共最多 86 B。状态与接单状态可复用 v1 的值域 |
| 队列条目 | 结果码 1 B、索引 1 B、CUPS 任务 ID 4 B、状态 1 B、名称长度 1 B、文件名最多 80 B，共最多 88 B。ESP32 保存 HTTP 分页游标 |
| 续打／报障回执 | 结果码、索引、操作及状态各 1 B，回显 16 B 的任务或报告 ID，共 20 B。HTTP 十六进制 ID 解码后通过 UART 传输 |

UTF-8 截断保留完整字符。STM32 以索引和事务编号关联请求，再用列表版本判断索引是否仍然有效。切换时保留前一次请求的目标，等它完成再发下一次查询，迟到结果只写原打印机的数据。续打、取消与报障还要绑定触发时的打印机，ESP32 对同一用户操作重试时复用 `Idempotency-Key`。联调时为写请求单独定义事务超时，考虑报障的 CUPS 和飞书等待以及 CUPS 送印返回时间。超时先查询原打印机的状态，或以原键查询报障结果。

## STM32 与 ESP32 串口约定 v1

使用 STM32 的软件串口。PB13（TX）接 ESP32 GPIO25（RX），PB14（RX）接 ESP32 GPIO26（TX）。两端逻辑电平 3.3 V，共地，38400 baud，8N1，关闭流控。STM32 通过 TIM2 比较事件和 EXTI14 处理位时序。PB10/PB11 的 USART3 用于调试，平时为 115200 baud。[ESP32 首烧接线](../esp32_bridge/README.md)

帧采用 COBS 编码，后缀 `00` 为分隔符。解码结构如下，所有多字节整数使用小端序。

| 字段 | 大小 | 定义 |
| --- | ---: | --- |
| version | 1 B | 固定 `01` |
| opcode | 1 B | 请求 `01–03`，对应应答为请求值 OR `80` |
| seq | 2 B | 非零事务编号，应答原样回显 |
| payload_len | 2 B | 载荷长度，最大 96 B |
| payload | 0–96 B | 见下表 |
| CRC16 | 2 B | CRC-16/CCITT-FALSE，初值 `FFFF`，多项式 `1021`，不反转，异或输出 `0000`，覆盖前面所有解码字节 |

| 请求 / 应答 | 请求载荷 | 应答载荷 | ESP32 的后续映射 |
| --- | --- | --- | --- |
| `01/81` HELLO | 空 | 单字节 flags，bit 0 表示 Wi-Fi 已连接，其余位填零 | 本地链路检查，无 HTTP |
| `02/82` HEALTH | 空 | 单字节 result | `GET /health`，响应为 200 且 `status=healthy` 时返回 0 |
| `03/83` PRINTER_GET | 1–32 B 的 printer ID，允许 ASCII 字母、数字、`-`、`_`、`.`，排除单独的 `.` 或 `..`，无 NUL | 失败时只有 result。成功使用 `[00, state, accepting, name_len, UTF-8 name]`，名称 0–64 B，无 NUL | ESP32 执行 `GET /api/device/v1/printers/{id}/snapshot`，映射状态和接单能力，当前名称字段为空 |

`result` 为 0 成功、1 Wi-Fi 离线、2 连不上服务器、3 鉴权失败、4 打印机或 CUPS 不可用、5 响应格式错误、6 功能不支持、7 服务端错误。`state` 为 0 未知、1 空闲、2 正在打印、3 已停止。`accepting` 为 0 未知、1 不接单、2 可接单。显示名必须是合法 UTF-8，若截断须保留完整字符。

STM32 同时只保留一个请求，匹配版本、CRC、长度、应答类型和事务编号。HELLO 超时 1 秒，HTTP 类应答超时 8 秒，正常每 5 秒开始一次查询周期，脱离串口时每 2 秒重试 HELLO。串口中断只搬运字节，前台使用有界缓存解析。链路、网络或请求超时会清除数据有效性，页面区分 ESP32 未连接、Wi-Fi 离线、GoPrint 离线、设备鉴权失败和打印机不可用。无业务状态变化时避免重建界面。

终端默认选择黑白打印机，可在首页切换彩色打印机，也可在设置中输入自定义 ID。绑定保存在当前运行会话，可通过构建宏 `PRINTER_DEFAULT_ID` 提供固定启动值。服务器 URL、Wi-Fi 凭据和设备密钥由 ESP32 本地配置管理。

联调样例（含末尾分隔字节，事务编号为 1）。

```text
STM32 发送 HELLO          04 01 01 01 01 01 03 55 97 00
ESP32 应答 Wi-Fi 已连接   04 01 81 01 02 01 04 01 6F 55 00
```

Windows 原生预览的 `--bridge-smoke` 用这些字节驱动与固件共用的链路状态机，验证分包、CRC、超长帧、UTF-8、鉴权、Wi-Fi 和服务器离线及超时。该测试不访问网络。接线与 ESP32 实机联调单独验收。
