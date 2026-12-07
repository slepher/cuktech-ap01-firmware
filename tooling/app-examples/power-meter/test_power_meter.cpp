#include "app_platform_api.h"
#include "app_power_api.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <string>

extern "C" int32_t ap01_app_start(const Ap01PlatformApi *, void *, void **);
extern "C" int32_t ap01_app_event(void *, uint32_t, const void *, uint32_t);
extern "C" int32_t ap01_app_health(void *);

namespace {
struct Fixture {
    ap01_screen_app app{};
    ap01_screen_slot slot{};
    ap01_screen_desc desc{};
    void (*poll)(void *, uint32_t) = nullptr;
    void *instance = nullptr;
    std::array<std::string, 18> labels;
    unsigned created = 0, deleted = 0, snapshots = 0, edits = 0;
    bool busy = true, visible = true, disconnected = false, waiting = false;
} fixture;

int32_t snapshot(void *, Ap01PowerSnapshot *out) {
    assert(out->struct_bytes == sizeof(*out));
    ++fixture.snapshots;
    if (fixture.waiting) return AP01_APP_OK;
    out->flags = AP01_POWER_FLAG_SUMMARY | AP01_POWER_FLAG_ELECTRICAL | AP01_POWER_FLAG_PROTOCOL;
    out->port_count = 4;
    out->total_power_dw = 653;
    out->usbc_temp_c = -2;
    out->pogo_temp_c = 29;
    auto &port = out->ports[0];
    port.connected = fixture.disconnected ? 0 : 1;
    port.voltage_mv = 20010;
    port.current_ma = 3250;
    port.power_dw = 653;
    port.protocol = AP01_PROTO_PPS;
    port.remote_vid = 0x05ac;
    port.remote_pid = 0x7a16;
    return AP01_APP_OK;
}

int32_t query(void *, uint32_t id, uint32_t version, void *out, uint32_t bytes) {
    assert(id == AP01_SERVICE_POWER && version == 1 && bytes == sizeof(Ap01PowerOps));
    *static_cast<Ap01PowerOps *>(out) = {nullptr, snapshot, nullptr, 0};
    return AP01_APP_OK;
}

bool has(const char *text) {
    for (const auto &label : fixture.labels)
        if (label == text) return true;
    return false;
}
} // namespace

int main() {
    Ap01PlatformApi api{};
    api.abi_version = AP01_APP_ABI_VERSION;
    api.struct_bytes = sizeof(api);
    api.capabilities = AP01_CAP_CORE | AP01_CAP_UI;
    api.query_service = query;
    api.now_ms = [](void *) -> uint64_t { return 100; };
    api.format = snprintf;
    ap01_lvgl_api lv{};
    lv.label = [](void *, const char *, int, int) -> void * {
        assert(fixture.created < fixture.labels.size());
        return &fixture.labels[fixture.created++];
    };
    lv.label_text = [](void *label, const char *text) {
        ++fixture.edits;
        *static_cast<std::string *>(label) = text;
    };
    lv.obj_delete = [](void *label) {
        ++fixture.deleted;
        static_cast<std::string *>(label)->clear();
    };
    lv.text_color = [](void *, uint32_t) {};
    lv.background = [](void *, uint32_t) {};
    ap01_host_api screens{};
    screens.replace_screen_set = [](ap01_screen_app *, uint32_t, const ap01_screen_desc *desc, unsigned count) {
        assert(count == 1);
        if (fixture.busy) return int(AP01_HOST_BUSY);
        fixture.desc = *desc;
        return int(AP01_HOST_OK);
    };
    screens.is_visible = [](ap01_screen_app *, const char *) { return int(fixture.visible); };
    api.ui.lvgl = &lv;
    api.ui.screens = &screens;
    api.ui.app = &fixture.app;
    api.ui.attach = [](void *, void *instance, ap01_screen_slot *, ap01_page *, uint32_t count,
                       void (*poll)(void *, uint32_t), void (*)(void *), void (*)(void *, void *)) -> int32_t {
        assert(count == 1);
        fixture.instance = instance;
        fixture.poll = poll;
        return AP01_APP_OK;
    };

    void *instance = nullptr;
    assert(ap01_app_start(&api, &fixture, &instance) == AP01_APP_UNSUPPORTED);
    api.capabilities |= AP01_CAP_POWER;
    assert(ap01_app_start(&api, &fixture, &instance) == AP01_APP_OK);
    assert(ap01_app_health(instance) == AP01_APP_PENDING);
    fixture.busy = false;
    fixture.poll(instance, 100);
    assert(ap01_app_health(instance) == AP01_APP_OK);

    assert(fixture.desc.prepare(instance, &fixture.slot, 1) == AP01_ENTER_READY);
    assert(has("TOTAL 65.3 W") && has("20.010V 3.250A") && has("05AC:7A16"));
    assert(has("C1 / PPS") && has("USB -2 C  BASE 29 C"));
    fixture.poll(instance, 599);
    assert(fixture.snapshots == 1);
    const unsigned edits = fixture.edits;
    fixture.poll(instance, 600);
    assert(fixture.snapshots == 2 && fixture.edits == edits);
    fixture.visible = false;
    fixture.poll(instance, 1100);
    assert(fixture.snapshots == 2);
    fixture.visible = true;
    fixture.disconnected = true;
    fixture.poll(instance, 1100);
    assert(has("C1 / OFF") && !has("05AC:7A16"));
    fixture.waiting = true;
    fixture.poll(instance, 1600);
    assert(has("WAITING FOR DATA") && !has("20.010V 3.250A"));

    fixture.desc.unbind(instance, &fixture.slot);
    assert(fixture.deleted == fixture.labels.size());
    fixture.created = 0;
    assert(ap01_app_event(instance, 3, nullptr, 0) == AP01_APP_OK);
    assert(fixture.desc.prepare(instance, &fixture.slot, 2) == AP01_ENTER_READY);
    assert(fixture.created == fixture.labels.size() && has("WAITING FOR DATA"));
    fixture.desc.unbind(instance, &fixture.slot);
    puts("power meter: service v1, screen registration, refresh, VID/PID, unplug and window rebind passed");
}
