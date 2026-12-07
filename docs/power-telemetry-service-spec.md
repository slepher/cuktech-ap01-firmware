# AP01 App 平台扩展服务协议（ABI 4）与 `0055` 电源遥测服务实现文档

> **参考实现来源**：`chasedream1129/cuktech-ap01-firmware@1eb144fb3eb09aeca37a66b7b76d1265d47637ad`（Issue #2）  
> **适用基线**：`slepher/cuktech-ap01-firmware` `0.1.4`（`13004f9`）及以上

---

## 1. 设计目标与架构分层

将**平台二进制协议（ABI）**与**具体 ROM 提供的数据/能力（Service Provider）**彻底解耦为两个正交维度：

1. **ABI 协议层（稳定、与 ROM 无关）**：
   - 定义 `Ap01PlatformApi` 顶层契约、生命周期、权限门控与**通用扩展服务查询入口 `query_service`**。
   - 借本次升级至 `ABI 4`，同步将 `app_runtime.cpp` 的表长校验放宽为下限检查（`struct_bytes < sizeof(*p)`），避免今后每次新增能力都破坏二进制兼容。
2. **ROM 数据服务层（可选、按 ROM 版本独立演进）**：
   - 电源遥测与设备只读设置不再直接内联进 `Ap01PlatformApi`，而是作为首个可选服务 `AP01_SERVICE_POWER`（`version = 1`）通过 `query_service` 按需暴露，并受 `AP01_CAP_POWER (128)` 权限门控。
   - 当后续迁移到新 ROM 版本（如尚未完成电源 RAM 逆向的固件）时，核心 ABI 与其他 App 无需修改，平台只需不开放 `AP01_CAP_POWER` 或令 `query_service` 返回 `AP01_APP_UNSUPPORTED`。
   - **明确边界**：本次严格只读，不暴露任何端口开关、功率模式切换、背光或蜂鸣器写入接口。

---

## 2. ABI 4 核心协议变更

### 2.1 `tooling/firmware-modules/app_abi.h`

- 将协议版本升级为 `4`：
  ```c
  #define AP01_APP_ABI_VERSION 4u
  ```
- 定义通用服务 ID 命名空间（也可独立放在 `app_service_api.h` 中由 `app_platform_api.h` 引入）：
  ```c
  enum {
      AP01_SERVICE_POWER = 1u
  };
  ```

### 2.2 `tooling/firmware-modules/app_platform_api.h`

- 能力位定义（保持 `AP01_CODEX_CAPS = 127` 不变）：
  ```c
  #define AP01_CAP_POWER  UINT64_C(128)
  #define AP01_CODEX_CAPS UINT64_C(127)
  #define AP01_ALL_CAPS   UINT64_C(255)
  ```
- 在 `Ap01PlatformApi` 末尾追加通用服务查询接口（RV32 下 `Ap01PlatformApi` 因含 `uint64_t` 为 8 字节对齐，原大小 `288 B`，追加 4 B 函数指针 + 4 B 显式保留字段后为 **`296 B`**，零隐式 padding）：
  ```c
  struct Ap01PlatformApi {
      /* ... 原有 0..287 B 字段保持偏移完全不变 ... */
      int32_t (*write_scope)(void *, int32_t (*callback)(void *), void *, int32_t *result);

      /* Query an optional platform/ROM-provided service table by ID & version.
       * - Returns AP01_APP_INVALID on null out_ops or mismatched ops_bytes.
       * - Returns AP01_APP_UNSUPPORTED if the service/version is unavailable on
       *   this ROM target or the App lacks the required capability grant.
       * - Returns AP01_APP_OK and populates *out_ops on success.
       */
      int32_t (*query_service)(void *app_context, uint32_t service_id, uint32_t version,
                               void *out_ops, uint32_t ops_bytes);
      uint32_t reserved_tail;
  };

  AP01_ABI_ASSERT(sizeof(Ap01PlatformApi) == 296, "ABI 4 platform layout");
  ```

### 2.3 `tooling/firmware-modules/app_runtime.cpp`

将 `ap01BindRuntime()` 的版本与尺寸检查改为支持未来向后兼容扩表：

```cpp
if (api || !p || !c || p->abi_version != AP01_APP_ABI_VERSION ||
    p->struct_bytes < sizeof(*p) || !p->write_scope || !p->query_service || ...)
    return -1;
```

### 2.4 需要同步更新 ABI 版本号（`3 -> 4`）的文件清单

- `tooling/firmware-modules/app_abi.h`（`AP01_APP_ABI_VERSION`）
- `tooling/firmware-modules/app_boot.cpp`（`limits.abi_version != AP01_APP_ABI_VERSION || api.abi_version != AP01_APP_ABI_VERSION`）
- `tooling/firmware-modules/app_runtime.cpp`（同上，且 `struct_bytes < sizeof(*p)`）
- `tooling/firmware-modules/native_app_platform.cpp`（`api.abi_version = AP01_APP_ABI_VERSION`，放行 `AP01_ALL_CAPS`，实现 `api.query_service`）
- `tooling/firmware-modules/native_app_set.cpp`（`api->abi_version == AP01_APP_ABI_VERSION`）
- `tooling/firmware-modules/native_collection_platform.cpp`（`Ap01ManifestLimits` 能力掩码 `127 -> AP01_ALL_CAPS`）
- `tooling/scripts/app_package.py` 与 `tooling/scripts/app-manifest.py`（包/清单 ABI 版本默认值与校验更新为 `4`）
- 对应单测与文档：`test_native_app_platform.cpp`、`probe_app_guest.cpp`、`docs/app-platform-api.md` 等

---

## 3. 电源遥测扩展服务协议（`AP01_SERVICE_POWER` v1）

新增头文件 `tooling/firmware-modules/app_power_api.h`，整合 Issue #2 原草案与评论中核实的最新字段语义：

### 3.1 修正要点（相对原 Fork 草案）

| 字段 | 原草案 | 修正后 | 原因 |
| :--- | :--- | :--- | :--- |
| USB-C 温度 | `uint8_t temp_adc_mapped` | `int8_t usbc_temp_c` | `0x62fcba61` 已是 NTC 查表后的有符号摄氏度（`-20..+125 °C`），`uint8_t` 会导致零下温度读错 |
| 底座温度 | 未暴露（`reserved[2]`） | `int8_t pogo_temp_c`（占用 `reserved` 1 B） | `0x62fcb893` 为同格式 `int8_t` 摄氏度，温度字段占用原保留字节 |
| 分配功率档位 | `uint8_t runtime_proto_byte` | `uint8_t power_cap_tier` | `PortRuntimeEntry+7` 实为单口分配功率上限档位码（`0..23 -> 0..140 W`） |
| 分配功率上限 | `uint16_t port_switch` | `uint16_t allocated_cap_dw` | `IfaceShowItem+10` 实为解码后的单口上限（`0.1 W`），非布尔开关 |
| 数据有效标志 | `FLAG_RUNTIME / CAP / SHOW` | `FLAG_ELECTRICAL / PROTOCOL / SUMMARY` | 改为面向调用方的语义标志，避免向 App 泄露 `0055` 内部表命名 |
| 未初始化模式 | `raw_power_mode + 1`（恒 `>=1`） | `flags == 0` 时返回 `0`（`UNKNOWN`） | 区分“固件尚未收到 UART 帧”与“AI 模式” |

### 3.2 完整 C 结构体定义（`app_power_api.h`）

```c
#ifndef AP01_APP_POWER_API_H
#define AP01_APP_POWER_API_H
#include "app_abi.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AP01_POWER_SERVICE_VERSION 1u
#define AP01_POWER_MAX_PORTS       4u

/* Semantic availability flags in Ap01PowerSnapshot.flags */
#define AP01_POWER_FLAG_ELECTRICAL UINT32_C(1) /* mV / mA / tier live runtime available */
#define AP01_POWER_FLAG_PROTOCOL   UINT32_C(2) /* protocol / untruncated negotiated_cw available */
#define AP01_POWER_FLAG_SUMMARY    UINT32_C(4) /* total_power_dw / per-port summary available */

enum {
    AP01_PROTO_NONE = 0,
    AP01_PROTO_5V_1 = 1,
    AP01_PROTO_5V   = 2,
    AP01_PROTO_QC   = 3,
    AP01_PROTO_AFC  = 4,
    AP01_PROTO_FCP  = 5,
    AP01_PROTO_SCP  = 6,
    AP01_PROTO_PD   = 7,
    AP01_PROTO_PPS  = 8,
    AP01_PROTO_MI   = 9,
    AP01_PROTO_UFCS = 10,
    AP01_PROTO_MAX  = 11,
    AP01_PROTO_AVS  = 12
};

enum {
    AP01_POWER_MODE_UNKNOWN     = 0,
    AP01_POWER_MODE_AI          = 1,
    AP01_POWER_MODE_SINGLE_FAST = 2,
    AP01_POWER_MODE_BALANCED    = 3,
    AP01_POWER_MODE_CUSTOM      = 4
};

typedef struct Ap01PowerPort {
    uint16_t voltage_mv;       /* Live port voltage in 1 mV units */
    uint16_t current_ma;       /* Live port current in 1 mA units */
    uint16_t status_flags;     /* Raw runtime status flags (ROM-specific best-effort) */
    uint16_t power_dw;         /* Rounded port output power in 0.1 W units */
    uint16_t negotiated_cw;    /* Negotiated power cap in 0.01 W units (untruncated) */
    uint16_t allocated_cap_dw; /* Allocated per-port power cap in 0.1 W (0 = off/unallocated) */
    uint16_t remote_vid;       /* Connected device's USB-PD vendor ID (0 = unavailable) */
    uint16_t remote_pid;       /* Product ID, valid when remote_vid is nonzero */
    uint8_t  connected;        /* Non-zero when port is connected / active */
    uint8_t  protocol;         /* Negotiated protocol code (AP01_PROTO_*) */
    uint8_t  protocol_sub;     /* Sub-protocol / PDO info byte */
    uint8_t  anxin_mode;       /* AnXin charging mode flag */
    uint8_t  power_cap_tier;   /* Per-port allocated cap tier code (0..23 -> 0..140 W) */
    uint8_t  reserved[3];
} Ap01PowerPort;

typedef struct Ap01PowerSnapshot {
    uint32_t struct_bytes;     /* Caller sets sizeof(Ap01PowerSnapshot) */
    uint32_t flags;            /* Bitmask of AP01_POWER_FLAG_* */
    uint16_t total_power_dw;   /* Live total output power in 0.1 W units */
    uint16_t avg_power_dw;     /* 5-minute rolling average power in 0.1 W units */
    uint16_t charger_pid;      /* Charging base USB/MCU PID */
    uint8_t  port_count;       /* Valid port entries populated (<= AP01_POWER_MAX_PORTS) */
    uint8_t  power_mode;       /* AP01_POWER_MODE_* (0 = unknown, 1..4 = active mode) */
    uint8_t  charger_model;    /* Base charger model (1=TA1208, 2=TA1408, etc.) */
    int8_t   usbc_temp_c;      /* USB-C NTC temperature in signed Celsius (-20..+125) */
    int8_t   pogo_temp_c;      /* Pogo-pin NTC temperature in signed Celsius (-20..+125) */
    uint8_t  reserved;
    Ap01PowerPort ports[AP01_POWER_MAX_PORTS]; /* 0:C1, 1:C2, 2:C3, 3:USB-A */
} Ap01PowerSnapshot;

typedef struct Ap01DeviceSettings {
    uint32_t struct_bytes;       /* Caller sets sizeof(Ap01DeviceSettings) */
    uint8_t  backlight;          /* LCD backlight level (0..100) */
    uint8_t  buzzer_enabled;     /* Buzzer beep enabled flag (0/1) */
    uint8_t  screen_saver_mode;  /* Screen saver mode enum */
    uint8_t  screen_saver_time;  /* Screen saver slide interval */
    uint8_t  screen_power_theme; /* Power screen theme (0055 screen_power_mode) */
    uint8_t  screen_saver_param; /* Screen saver slide bitmask */
    uint8_t  anxin_switch[2];    /* C1 / C2 AnXin switches */
    uint8_t  port_switch[4];     /* C1 / C2 / C3 / USB-A port switches */
} Ap01DeviceSettings;

/* Obtained via api->query_service(app_ctx, AP01_SERVICE_POWER, 1u, &ops, sizeof(ops)).
 * snapshot() and settings() must be called on the platform UI executor. */
typedef struct Ap01PowerOps {
    void *context;
    int32_t (*snapshot)(void *, Ap01PowerSnapshot *);
    int32_t (*settings)(void *, Ap01DeviceSettings *);
    uint32_t reserved;
} Ap01PowerOps;

#ifdef __cplusplus
}
#endif

#if defined(__riscv) && __riscv_xlen == 32
#ifdef __cplusplus
#define AP01_POWER_ASSERT static_assert
#else
#define AP01_POWER_ASSERT _Static_assert
#endif
AP01_POWER_ASSERT(sizeof(Ap01PowerPort) == 24, "power port layout");
AP01_POWER_ASSERT(sizeof(Ap01PowerSnapshot) == 116, "power snapshot layout");
AP01_POWER_ASSERT(sizeof(Ap01DeviceSettings) == 16, "device settings layout");
AP01_POWER_ASSERT(sizeof(Ap01PowerOps) == 16, "power ops layout");
#undef AP01_POWER_ASSERT
#endif

#endif
```

### 3.3 `query_service` 门控与调用合同

在 `Ap01NativeAppPlatform` 构造函数中实现 `api.query_service`：
1. 若 `!out_ops || ops_bytes == 0` → 返回 `AP01_APP_INVALID`。
2. 当 `service_id == AP01_SERVICE_POWER`：
   - 若 `version != AP01_POWER_SERVICE_VERSION` → 返回 `AP01_APP_UNSUPPORTED`。
   - 若 `ops_bytes != sizeof(Ap01PowerOps)` → 返回 `AP01_APP_INVALID`。
   - 若 `!(s.grant.capabilities & AP01_CAP_POWER)` → 返回 `AP01_APP_UNSUPPORTED`。
   - 若当前固件目标不支持电源服务（如未来未适配的 ROM）→ 返回 `AP01_APP_UNSUPPORTED`。
   - 否则填充 `Ap01PowerOps`（`context = this`，`snapshot` / `settings` 包装 `ap01NativePowerSnapshot` / `ap01NativeDeviceSettings` 并校验 `out` 与 `out->struct_bytes`），返回 `AP01_APP_OK`。
3. 其他未知 `service_id` → 返回 `AP01_APP_UNSUPPORTED`。

---

## 4. `1.0.2_0055` ROM 适配实现

### 4.1 `native_rom_map.h` 映射清单（11 个 RAM 全局地址）

| 地址宏 | 含义 | 类型 / 步长 |
| :--- | :--- | :--- |
| `0x62fcae98` | `gPortRuntimePtr` | 指针 → `PortRuntimeEntry[]`，步长 `8 B`（`+0` mV, `+2` mA, `+4` flags, `+7` tier） |
| `0x62fcaea0` | `gPortCapPtr` | 指针 → `PortCapEntry[]`，步长 `8 B`（`+0` proto, `+1` sub, `+2` cap_cw, `+4` VID, `+6` PID） |
| `0x62fcae94` | `gIfaceShowHdr` | 指针 → `+0` items 指针（步长 `424 B`）, `+4` total_dw, `+6` count |
| `0x62fcba5d` | `gPortCount` | `uint8_t` |
| `0x62fcba60` | `gPowerMode` | `uint8_t`（`0..3`，映射到 `1..4`） |
| `0x62fca860` | `gTotalAvgPower` | `uint16_t`（`0.1 W`） |
| `0x62fcae3e` | `gUsbIfaceFixedInfo.PID` | `uint16_t` |
| `0x62fcb892` | `gChargerModel` | `uint8_t` |
| `0x62fcba61` | `UsbC Temp` | `int8_t`（`-20..+125 °C`） |
| `0x62fcb893` | `Pogo Temp` | `int8_t`（`-20..+125 °C`，**相对原 Fork 新增**） |
| `0x62fcb930` | `gMiIotSpecProp` | `uint8_t[256]`（`+200/+203/+204/+205/+207/+208/+249..254`） |

### 4.2 `native_power.h/.cpp` 解析规则

保留原 Fork 的分层设计：
- 纯内存解析函数 `ap01ReadPowerFromMemory(const Ap01NativePowerMemory &, Ap01PowerSnapshot *)` 与 `ap01ReadSettingsFromMemory(const uint8_t *, Ap01DeviceSettings *)` 供宿主 ASan/UBSan 测试与 RV32 固件共用。
- 边界与安全规则：
  - `count = min(mem.port_count, AP01_POWER_MAX_PORTS)`，`showCount = min(mem.show_count, AP01_POWER_MAX_PORTS)`。
  - `runtime_entries` / `cap_entries` / `show_header` / `show_items` 均做空指针保护；全空时返回 `AP01_APP_OK` 且 `flags == 0`、`power_mode == AP01_POWER_MODE_UNKNOWN (0)`。
  - `C1/C2`（`i <= 1`）且 `proto == AP01_PROTO_PD && capCw <= 11` 时重映射为 `AP01_PROTO_AVS`（对齐 `0xa00b2db8`）。
  - `remote_vid` 和 `remote_pid` 从已连接端口的链路协商记录读取。VID 为 0 时两字段均为 0。快照要求 116 B，服务版本仍为 1。
  - `usbc_temp_c` 与 `pogo_temp_c` 直接以 `int8_t` 透传。

### 4.3 `tooling/rom-targets/native-abi-checks.json` 需补齐的指令断言

在原 Fork 的 27 条断言基础上，补充以下未覆盖项，防止后续 ROM 迁移漏检：
1. `0x62fcb893`（`Pogo Temp` 在 `pogo_pin_mng_temp_poll_cb` 处的写入指令）。
2. `IfaceShowItem+16`（回退 `negotiated_cw`）与 `IfaceShowItem+18`（回退 `protocol`）。
3. `MiIotSpecProp` 其余偏移：`203`（`screen_saver_mode`）、`204`（`screen_saver_time`）、`208`（`screen_saver_param`）、`249..250`（`anxin_switch`）、`251..254`（`port_switch`）。
4. `PortCapEntry` 步长 `8` 及 `0xa00b2db8` 处 `capCw <= 11 -> AVS` 判定指令。
5. CMD `0x51` 的分派、协商表步长、连接状态判断及 VID/PID 读取偏移。

---

## 5. 分步集成与验收清单

### 5.1 Git 提取步骤

```bash
# 1. 确保主干包含 0.1.4，并切出特性分支
git checkout master
git merge --ff-only 0.1.4
git checkout -b feat/abi4-power-service

# 2. 拉取原作者提交作为起点
git remote add chasedream https://github.com/chasedream1129/cuktech-ap01-firmware.git
git fetch chasedream feat/power-telemetry-api
git cherry-pick 1eb144fb3eb09aeca37a66b7b76d1265d47637ad

# 3. 按第 2、3、4 节改造为 ABI 4 + query_service + 修正字段/断言
# 4. 全部验证通过后合入 master，保留 Co-authored-by 归属
```

### 5.2 离线测试验收（必须全部 PASS）

- [ ] `test-rom-target.py`
- [ ] `test-native-rom.py`（确认新增 `0x62fcb893` 与全部补齐的 `native-abi-checks.json` 断言通过）
- [ ] `test-native-app-platform.py`（覆盖：`query_service` 权限拒绝、未知服务/版本拒绝、无效 `ops_bytes` 拒绝、授权后读取 `snapshot` & `settings`、`test_native_power.cpp` 含负温度 `int8_t` 与 `flags==0` 用例）
- [ ] `test-app-package.py`、`test-app-set-errors.py`、`test-native-services.py`、`test-native-app-set.py`、`test-stock-screen-count.py`
- [ ] `build-firmware.py` + `test-firmware.py` + `test-native-slot.py`（确认 `0` 禁用 `.data/.bss`、`0` 未解析导入）
- [ ] 使用 ABI 4 重新构建 `codex_status`（`capabilities = 127`）与最小电源测试 `.apx`（`capabilities = 128 | ...`），确认两者同机共存正常

### 5.3 `1.0.2_0055` 真机烟雾测试（合入发布前必做）

- [ ] 冷启动初期（UART 未同步前）调用 `snapshot()` / `settings()` 无崩溃、`flags == 0` 行为符合预期
- [ ] 空载状态：4 口 `connected == 0`，温度读数与工厂测试页一致
- [ ] 单口与多口快充（PD / PPS / UFCS / AVS）：`voltage_mv` / `current_ma` 精度与实测一致，`negotiated_cw` 大于 `255` 时无截断，C1/C2 AVS 重映射准确
- [ ] 热插拔与修改原厂背光/蜂鸣器/安心充设置：`settings()` 读数与原厂 UI 同步更新，长时间轮询无内存泄漏或 UI 卡顿
