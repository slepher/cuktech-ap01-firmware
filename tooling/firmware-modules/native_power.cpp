#include "native_power.h"
#include "native_rom_addresses.h"
#include <string.h>

namespace {
constexpr size_t kRuntimeStride = 8;
constexpr size_t kCapStride = 8;
constexpr size_t kShowItemStride = 424;

inline uint16_t readU16(const uint8_t *p) {
    return uint16_t(p[0]) | uint16_t(uint16_t(p[1]) << 8);
}
} // namespace

int32_t ap01ReadPowerFromMemory(const Ap01NativePowerMemory &mem, Ap01PowerSnapshot *out) {
    if (!out || out->struct_bytes != sizeof(*out)) return AP01_APP_INVALID;
    memset(out, 0, sizeof(*out));
    out->struct_bytes = sizeof(*out);

    uint8_t count = mem.port_count;
    if (count > AP01_POWER_MAX_PORTS) count = AP01_POWER_MAX_PORTS;

    out->avg_power_dw = mem.avg_power_dw;
    out->charger_pid = mem.charger_pid;
    out->charger_model = mem.charger_model;
    out->usbc_temp_c = mem.usbc_temp_c;
    out->pogo_temp_c = mem.pogo_temp_c;

    if (mem.runtime_entries && count) {
        out->port_count = count;
        out->flags |= AP01_POWER_FLAG_ELECTRICAL;
        for (uint8_t i = 0; i < count; ++i) {
            const uint8_t *entry = mem.runtime_entries + size_t(i) * kRuntimeStride;
            out->ports[i].voltage_mv = readU16(entry + 0);
            out->ports[i].current_ma = readU16(entry + 2);
            out->ports[i].status_flags = readU16(entry + 4);
            out->ports[i].power_cap_tier = entry[7];
        }
    }

    if (mem.cap_entries && count) {
        out->port_count = count;
        out->flags |= AP01_POWER_FLAG_PROTOCOL;
        for (uint8_t i = 0; i < count; ++i) {
            const uint8_t *entry = mem.cap_entries + size_t(i) * kCapStride;
            uint8_t proto = entry[0];
            uint16_t capCw = readU16(entry + 2);
            // Match stock MiIotMnDataHandleProcess @0xa00b2db8: C1/C2 PD with cap<=11 is AVS.
            if (i <= 1 && proto == AP01_PROTO_PD && capCw <= 11u) {
                proto = AP01_PROTO_AVS;
            }
            out->ports[i].protocol = proto;
            out->ports[i].protocol_sub = entry[1];
            out->ports[i].negotiated_cw = capCw;
        }
    }

    if (mem.show_header) {
        out->flags |= AP01_POWER_FLAG_SUMMARY;
        out->total_power_dw = mem.show_total_dw;
        uint8_t showCount = mem.show_count;
        if (showCount > AP01_POWER_MAX_PORTS) showCount = AP01_POWER_MAX_PORTS;
        if (mem.show_items) {
            for (uint8_t i = 0; i < showCount; ++i) {
                const uint8_t *item = mem.show_items + size_t(i) * kShowItemStride;
                auto &port = out->ports[i];
                port.power_dw = readU16(item + 8);
                port.allocated_cap_dw = readU16(item + 10);
                port.anxin_mode = item[12];
                port.connected = item[13];
                if (!mem.cap_entries || i >= count) {
                    port.negotiated_cw = readU16(item + 16);
                    port.protocol = item[18];
                } else if (port.connected) {
                    // Stock CMD 0x51 consults the identity only for connected ports.
                    const uint8_t *entry = mem.cap_entries + size_t(i) * kCapStride;
                    port.remote_vid = readU16(entry + 4);
                    if (port.remote_vid) port.remote_pid = readU16(entry + 6);
                }
            }
            if (out->port_count < showCount) out->port_count = showCount;
        }
    }
    if (out->flags && mem.raw_power_mode < AP01_POWER_MODE_CUSTOM) {
        out->power_mode = uint8_t(mem.raw_power_mode + 1u);
    }
    return AP01_APP_OK;
}

int32_t ap01ReadSettingsFromMemory(const uint8_t *specProp256, Ap01DeviceSettings *out) {
    if (!out || out->struct_bytes != sizeof(*out)) return AP01_APP_INVALID;
    memset(out, 0, sizeof(*out));
    out->struct_bytes = sizeof(*out);
    if (!specProp256) return AP01_APP_FAILED;

    out->backlight = specProp256[200];
    out->screen_saver_mode = specProp256[203];
    out->screen_saver_time = specProp256[204];
    out->screen_power_theme = specProp256[205];
    out->buzzer_enabled = specProp256[207];
    out->screen_saver_param = specProp256[208];
    out->anxin_switch[0] = specProp256[249];
    out->anxin_switch[1] = specProp256[250];
    out->port_switch[0] = specProp256[251];
    out->port_switch[1] = specProp256[252];
    out->port_switch[2] = specProp256[253];
    out->port_switch[3] = specProp256[254];
    return AP01_APP_OK;
}

#ifdef __riscv
#if defined(AP01_ROM_ADDRESS_0x62fcae98)
namespace {
int32_t snapshot(void *, Ap01PowerSnapshot *out) {
    if (!out || out->struct_bytes != sizeof(*out)) return AP01_APP_INVALID;
    Ap01NativePowerMemory mem{};
    mem.runtime_entries = *(const uint8_t * const volatile *)AP01_ROM_ADDR(0x62fcae98);
    mem.cap_entries = *(const uint8_t * const volatile *)AP01_ROM_ADDR(0x62fcaea0);
    const uint8_t *hdr = *(const uint8_t * const volatile *)AP01_ROM_ADDR(0x62fcae94);
    if (hdr) {
        mem.show_header = hdr;
        mem.show_items = *(const uint8_t * const volatile *)hdr;
        mem.show_total_dw = readU16(hdr + 4);
        mem.show_count = hdr[6];
    }
    mem.port_count = *(const volatile uint8_t *)AP01_ROM_ADDR(0x62fcba5d);
    mem.raw_power_mode = *(const volatile uint8_t *)AP01_ROM_ADDR(0x62fcba60);
    mem.avg_power_dw = *(const volatile uint16_t *)AP01_ROM_ADDR(0x62fca860);
    mem.charger_pid = *(const volatile uint16_t *)AP01_ROM_ADDR(0x62fcae3e);
    mem.charger_model = *(const volatile uint8_t *)AP01_ROM_ADDR(0x62fcb892);
    mem.usbc_temp_c = *(const volatile int8_t *)AP01_ROM_ADDR(0x62fcba61);
    mem.pogo_temp_c = *(const volatile int8_t *)AP01_ROM_ADDR(0x62fcb893);
    return ap01ReadPowerFromMemory(mem, out);
}

int32_t settings(void *, Ap01DeviceSettings *out) {
    const uint8_t *spec = (const uint8_t *)AP01_ROM_ADDR(0x62fcb930);
    return ap01ReadSettingsFromMemory(spec, out);
}
} // namespace

Ap01PowerOps ap01NativePowerOps(void *context) {
    return {context, snapshot, settings, 0};
}
#else
Ap01PowerOps ap01NativePowerOps(void *) { return {}; }
#endif
#endif
