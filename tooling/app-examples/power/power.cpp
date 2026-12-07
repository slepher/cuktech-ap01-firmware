#include "app_platform_api.h"
#include "app_power_api.h"
#include <atomic>

namespace {
Ap01PowerOps ops;
std::atomic<int32_t> lastResult{AP01_APP_PENDING};

int32_t sample(const Ap01PowerOps &power){
    Ap01PowerSnapshot snapshot{};
    snapshot.struct_bytes=sizeof(snapshot);
    const int32_t read=power.snapshot(power.context,&snapshot);
    if(read!=AP01_APP_OK)return read;
    if(snapshot.port_count>AP01_POWER_MAX_PORTS||
       (!snapshot.flags&&snapshot.power_mode!=AP01_POWER_MODE_UNKNOWN))return AP01_APP_FAILED;

    Ap01DeviceSettings settings{};
    settings.struct_bytes=sizeof(settings);
    return power.settings(power.context,&settings);
}
}

extern "C" int32_t ap01_app_start(const Ap01PlatformApi *api,void *context,void **instance){
    if(!api||api->abi_version!=AP01_APP_ABI_VERSION||api->struct_bytes<sizeof(*api)||
       !api->query_service||!instance)return AP01_APP_INVALID;
    const int32_t result=api->query_service(context,AP01_SERVICE_POWER,AP01_POWER_SERVICE_VERSION,
                                            &ops,sizeof(ops));
    if(result!=AP01_APP_OK)return result;
    const int32_t initial=sample(ops);
    lastResult.store(initial,std::memory_order_release);
    if(initial==AP01_APP_OK)*instance=&ops;
    return initial;
}

extern "C" int32_t ap01_app_event(void *instance,uint32_t event,const void *,uint32_t){
    if(event==3){
        const int32_t result=sample(*static_cast<const Ap01PowerOps *>(instance));
        lastResult.store(result,std::memory_order_release);
    }
    return AP01_APP_OK;
}

extern "C" int32_t ap01_app_health(void *){
    return lastResult.load(std::memory_order_acquire);
}
