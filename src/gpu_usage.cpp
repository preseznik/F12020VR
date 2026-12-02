#include "gpu_usage.h"
#include "performance_stats.h"
#include <dxgi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <wrl/client.h>
#include <atomic>
#include <cstdio>
#include <string>
#include <vector>

// GRID2VR's src/performance_display.cpp GPU sampler, apart from the namespace and NVML.
namespace f12020vr {
struct GpuCounterState {
    HANDLE stop{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    std::atomic<double> percent{-1};
    std::atomic<bool> driver{};
    std::wstring adapter;
    GpuAdapter ids;
    ~GpuCounterState() {if(stop)CloseHandle(stop);}
};
namespace {
struct GpuWorker {std::shared_ptr<GpuCounterState> state;HMODULE module;};
// NVIDIA's management library (nvml.h), loaded from System32 where the driver installs it; only these entry points.
struct NvmlPciInfo {char busIdLegacy[16];unsigned domain,bus,device,pciDeviceId,pciSubSystemId;char busId[32];};
struct NvmlUtilization {unsigned gpu,memory;};
class Nvml {
public:
    explicit Nvml(const GpuAdapter& ids) {
        if(ids.vendorId!=0x10de)return;
        module_=LoadLibraryExW(L"nvml.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!module_)return;
        const auto init=Get<int(*)()>("nvmlInit_v2");const auto count=Get<int(*)(unsigned*)>("nvmlDeviceGetCount_v2");
        const auto byIndex=Get<int(*)(unsigned,void**)>("nvmlDeviceGetHandleByIndex_v2");const auto pci=Get<int(*)(void*,NvmlPciInfo*)>("nvmlDeviceGetPciInfo_v3");
        shutdown_=Get<int(*)()>("nvmlShutdown");utilization_=Get<int(*)(void*,NvmlUtilization*)>("nvmlDeviceGetUtilizationRates");
        if(!init || !count || !byIndex || !pci || !shutdown_ || !utilization_ || init()!=0)return;
        initialized_=true;
        // The game's adapter by its PCI device and subsystem ids; the first match if several are alike.
        unsigned devices{};
        if(count(&devices)!=0)return;
        const unsigned wanted=(ids.deviceId<<16)|ids.vendorId;
        for(unsigned i=0;i<devices && i<16 && !device_;++i) {
            void* handle{};NvmlPciInfo info{};
            if(byIndex(i,&handle)==0 && pci(handle,&info)==0 && info.pciDeviceId==wanted && (!ids.subSysId || info.pciSubSystemId==ids.subSysId)) device_=handle;
        }
    }
    ~Nvml() {if(initialized_)shutdown_();if(module_)FreeLibrary(module_);}
    Nvml(const Nvml&)=delete;Nvml& operator=(const Nvml&)=delete;
    bool Found() const {return device_!=nullptr;}
    double Percent() const {
        NvmlUtilization value{};
        return device_ && utilization_(device_,&value)==0 && value.gpu<=100 ? double(value.gpu) : -1.;
    }
private:
    template<class F> F Get(const char* name) const {return reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(module_,name)));}
    HMODULE module_{};bool initialized_{};void* device_{};
    int(*shutdown_)(){};int(*utilization_)(void*,NvmlUtilization*){};
};
}
static void CollectGpu(GpuCounterState& self) {
    PDH_HQUERY query{};PDH_HCOUNTER counter{};
    if(PdhOpenQueryW(nullptr,0,&query)!=ERROR_SUCCESS)return;
    if(PdhAddEnglishCounterW(query,L"\\GPU Engine(*)\\Utilization Percentage",0,&counter)!=ERROR_SUCCESS) {PdhCloseQuery(query);return;}
    PdhCollectQueryData(query);
    try { const Nvml nvml(self.ids); self.driver.store(nvml.Found()); while(WaitForSingleObject(self.stop,1000)==WAIT_TIMEOUT) {
        double value=nvml.Percent();DWORD bytes{},count{};
        if(PdhCollectQueryData(query)==ERROR_SUCCESS &&
           PdhGetFormattedCounterArrayW(counter,PDH_FMT_DOUBLE,&bytes,&count,nullptr)==PDH_MORE_DATA && bytes<=4*1024*1024) {
            std::vector<unsigned char> storage(bytes);
            auto* items=reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(storage.data());
            if(PdhGetFormattedCounterArrayW(counter,PDH_FMT_DOUBLE,&bytes,&count,items)==ERROR_SUCCESS &&
               count<=storage.size()/sizeof(*items)) {
                GpuEngineUsage usage;
                for(DWORD i=0;i<count;++i)if(items[i].szName)usage.Add(items[i].szName,self.adapter,items[i].FmtValue.doubleValue,
                    items[i].FmtValue.CStatus==PDH_CSTATUS_VALID_DATA || items[i].FmtValue.CStatus==PDH_CSTATUS_NEW_DATA);
                value=std::max(value,usage.Percent());
            }
        }
        self.percent.store(value);
    } } catch(...) {self.percent.store(-1);}
    PdhCloseQuery(query);
}
static DWORD WINAPI SampleGpu(void* raw) {
    auto* worker=static_cast<GpuWorker*>(raw);const auto module=worker->module;
    CollectGpu(*worker->state);
    delete worker;
    // The counter owns no D3D/XR objects. Keep its code loaded until it exits,
    // without making game Quit wait for a slow Windows performance provider.
    FreeLibraryAndExitThread(module,0);
}
bool GpuUsageSampler::Start(ID3D11Device* device) {
    if(state_ || !device)return false;
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;DXGI_ADAPTER_DESC desc{};
    if(FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetDesc(&desc)))return false;
    return Start(GpuAdapter{desc.AdapterLuid,desc.VendorId,desc.DeviceId,desc.SubSysId});
}
bool GpuUsageSampler::Start(const GpuAdapter& ids) {
    if(state_)return false;
    wchar_t name[64]{};swprintf_s(name,L"luid_0x%08x_0x%08x",unsigned(ids.luid.HighPart),ids.luid.LowPart);
    auto state=std::make_shared<GpuCounterState>();state->adapter=name;state->ids=ids;HMODULE module{};
    if(!state->stop || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,reinterpret_cast<LPCWSTR>(&SampleGpu),&module))return false;
    auto* worker=new GpuWorker{state,module};const auto handle=CreateThread(nullptr,0,SampleGpu,worker,0,nullptr);
    if(!handle) {delete worker;FreeLibrary(module);return false;}
    CloseHandle(handle);state_=std::move(state);return true;
}
double GpuUsageSampler::Percent() const {return state_?state_->percent.load():-1.;}
bool GpuUsageSampler::UsesDriver() const {return state_ && state_->driver.load();}
void GpuUsageSampler::Stop() {if(state_) {SetEvent(state_->stop);state_.reset();}}
}
