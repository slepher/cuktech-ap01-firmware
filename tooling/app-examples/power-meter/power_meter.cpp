#include "app_platform_api.h"
#include "app_power_api.h"
#include <atomic>
#include <string.h>

namespace {
constexpr char screenId[] = "power-meter";
constexpr uint32_t refreshMs = 500;
constexpr uint64_t capabilities = AP01_CAP_CORE | AP01_CAP_UI | AP01_CAP_POWER;
constexpr unsigned linesPerPort = 4;
constexpr const char *portNames[] = {"C1", "C2", "C3", "USB-A"};
constexpr const char *protocolNames[] = {
    "-", "5V", "5V", "QC", "AFC", "FCP", "SCP", "PD", "PPS", "MI", "UFCS", "-", "AVS"
};

struct Line {
    void *label = nullptr;
    char text[32] = {};
};

struct Meter {
    const Ap01PlatformApi *api = nullptr;
    void *context = nullptr;
    Ap01PowerOps power{};
    ap01_screen_slot slot{};
    ap01_page page{};
    std::atomic<int32_t> health{AP01_APP_PENDING};
    Line heading, temperature, ports[AP01_POWER_MAX_PORTS][linesPerPort];
    uint32_t sampledAt = 0;
};

Meter meter;

void update(Meter &s, Line &line, const char *value) {
    if (strcmp(line.text, value) == 0) return;
    strcpy(line.text, value);
    s.api->ui.lvgl->label_text(line.label, line.text);
}

void render(Meter &s, uint32_t now) {
    s.sampledAt = now;
    Ap01PowerSnapshot snapshot{};
    snapshot.struct_bytes = sizeof(snapshot);
    const int32_t result = s.power.snapshot(s.power.context, &snapshot);
    const uint32_t flags = result == AP01_APP_OK ? snapshot.flags : 0;
    const bool summary = (flags & AP01_POWER_FLAG_SUMMARY) != 0;
    char value[sizeof(Line::text)];

    if (summary) {
        s.api->format(value, sizeof(value), "TOTAL %u.%u W",
                      unsigned(snapshot.total_power_dw / 10), unsigned(snapshot.total_power_dw % 10));
        update(s, s.heading, value);
    } else {
        update(s, s.heading, result == AP01_APP_OK ? "WAITING FOR DATA" : "DATA UNAVAILABLE");
    }

    for (unsigned i = 0; i < AP01_POWER_MAX_PORTS; ++i) {
        const auto &port = snapshot.ports[i];
        const bool present = i < snapshot.port_count;
        const bool disconnected = present && summary && !port.connected;
        const bool electrical = present && !disconnected && (flags & AP01_POWER_FLAG_ELECTRICAL);
        const bool protocol = present && (flags & (AP01_POWER_FLAG_PROTOCOL | AP01_POWER_FLAG_SUMMARY));
        const char *protocolName = protocol && port.protocol < sizeof(protocolNames) / sizeof(*protocolNames)
            ? protocolNames[port.protocol] : "-";
        auto &row = s.ports[i];

        s.api->format(value, sizeof(value), "%s / %s", portNames[i], disconnected ? "OFF" : protocolName);
        update(s, row[0], value);
        if (electrical) {
            s.api->format(value, sizeof(value), "%u.%03uV %u.%03uA",
                          unsigned(port.voltage_mv / 1000), unsigned(port.voltage_mv % 1000),
                          unsigned(port.current_ma / 1000), unsigned(port.current_ma % 1000));
            update(s, row[1], value);
        } else {
            update(s, row[1], "-- V  -- A");
        }
        if (present && summary && !disconnected) {
            s.api->format(value, sizeof(value), "%u.%u W",
                          unsigned(port.power_dw / 10), unsigned(port.power_dw % 10));
            update(s, row[2], value);
        } else {
            update(s, row[2], "-- W");
        }
        if (present && summary && port.connected && port.remote_vid) {
            s.api->format(value, sizeof(value), "%04X:%04X",
                          unsigned(port.remote_vid), unsigned(port.remote_pid));
            update(s, row[3], value);
        } else {
            update(s, row[3], "----:----");
        }
    }

    if (flags) {
        s.api->format(value, sizeof(value), "USB %d C  BASE %d C",
                      int(snapshot.usbc_temp_c), int(snapshot.pogo_temp_c));
        update(s, s.temperature, value);
    } else {
        update(s, s.temperature, "USB -- C  BASE -- C");
    }
}

void unbind(void *context, ap01_screen_slot *) {
    auto &s = *static_cast<Meter *>(context);
    const auto remove = [&](Line &line) {
        if (line.label) s.api->ui.lvgl->obj_delete(line.label);
        line = {};
    };
    remove(s.heading);
    remove(s.temperature);
    for (auto &port : s.ports)
        for (auto &line : port) remove(line);
}

int prepare(void *context, ap01_screen_slot *slot, uint32_t) {
    auto &s = *static_cast<Meter *>(context);
    if (!s.heading.label) {
        const auto &lv = *s.api->ui.lvgl;
        const auto create = [&](Line &line, int x, int y, uint32_t color) {
            line.label = lv.label(slot->root, "", x, y);
            if (line.label) lv.text_color(line.label, color);
            return line.label != nullptr;
        };
        lv.background(slot->root, 0x141c22);
        bool ready = create(s.heading, 14, 12, 0x7de3c4) &&
                     create(s.temperature, 14, 215, 0xb8c8d2);
        for (unsigned i = 0; ready && i < AP01_POWER_MAX_PORTS; ++i) {
            const int x = 14 + 156 * int(i % 2);
            const int y = 45 + 82 * int(i / 2);
            for (unsigned line = 0; ready && line < linesPerPort; ++line)
                ready = create(s.ports[i][line], x, y + 18 * int(line), line == 3 ? 0xb8c8d2 : 0xffffff);
        }
        if (!ready) {
            unbind(context, slot);
            return AP01_ENTER_FAILED;
        }
    }
    render(s, uint32_t(s.api->now_ms(s.context)));
    return AP01_ENTER_READY;
}

int32_t registerPage(Meter &s) {
    const auto &ui = s.api->ui;
    const ap01_screen_desc desc{AP01_SCREEN_ABI, sizeof(ap01_screen_desc), screenId,
                                &s, prepare, nullptr, nullptr, unbind, nullptr, 1};
    const int result = ui.screens->replace_screen_set(ui.app, ui.app->revision, &desc, 1);
    const int32_t health = result == AP01_HOST_OK ? AP01_APP_OK :
                           result == AP01_HOST_BUSY ? AP01_APP_PENDING : AP01_APP_FAILED;
    s.health.store(health, std::memory_order_release);
    return health == AP01_APP_FAILED ? health : AP01_APP_OK;
}

void poll(void *context, uint32_t now) {
    auto &s = *static_cast<Meter *>(context);
    if (s.health.load(std::memory_order_relaxed) == AP01_APP_PENDING) {
        registerPage(s);
        return;
    }
    const auto &ui = s.api->ui;
    if (s.heading.label && uint32_t(now - s.sampledAt) >= refreshMs &&
        ui.screens->is_visible(ui.app, screenId))
        render(s, now);
}

void tick(void *) {}

void event(void *context, void *event) {
    auto &s = *static_cast<Meter *>(context);
    const auto &ui = s.api->ui;
    if (ui.event_code(event) == 0x29 && ui.event_target(event) == ui.window->win)
        s.health.store(AP01_APP_PENDING, std::memory_order_release);
}

int32_t attach(Meter &s) {
    if (s.api->ui.attach(s.context, &s, &s.slot, &s.page, 1, poll, tick, event))
        return AP01_APP_FAILED;
    return registerPage(s);
}
} // namespace

extern "C" int32_t ap01_app_start(const Ap01PlatformApi *api, void *context, void **instance) {
    if (!api || api->abi_version != AP01_APP_ABI_VERSION || api->struct_bytes < sizeof(*api) ||
        !api->query_service || !instance) return AP01_APP_INVALID;
    if ((api->capabilities & capabilities) != capabilities) return AP01_APP_UNSUPPORTED;

    const int32_t result = api->query_service(context, AP01_SERVICE_POWER, AP01_POWER_SERVICE_VERSION,
                                              &meter.power, sizeof(meter.power));
    if (result != AP01_APP_OK) return result;
    meter.api = api;
    meter.context = context;
    const int32_t installed = attach(meter);
    if (installed == AP01_APP_OK) *instance = &meter;
    return installed;
}

extern "C" int32_t ap01_app_event(void *instance, uint32_t event, const void *, uint32_t) {
    if (!instance) return AP01_APP_INVALID;
    return event == 3 ? attach(*static_cast<Meter *>(instance)) : AP01_APP_OK;
}

extern "C" int32_t ap01_app_health(void *instance) {
    return instance ? static_cast<Meter *>(instance)->health.load(std::memory_order_acquire) : AP01_APP_FAILED;
}
