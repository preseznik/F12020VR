#pragma once
#include <windows.h>
#include <d3d12.h>

// Where the game's command lists read g_scene (cbuffer b4, docs/research/camera-constants.md), for one-frame stereo
// (ProJict 67f01b81, hud_redirect.h). F1 2020 binds g_scene through descriptor tables (render-boundary.md, frame map of
// 2026-12-02), so the chain is: the root signature's b4 slot (from its serialized blob) -> the table bound at that
// slot -> the descriptor in the shader-visible heap -> the constant buffer view created or copied there -> its address
// -> the CPU mapping of the buffer (ID3D12Resource::Map). Lab only; every hook passes the call through unchanged.
namespace f12020vr::sceneconstants {
using Logger=void (*)(const char*,...);
// Hooks root signature and constant buffer view creation, descriptor copies, Map, and the lists' descriptor heaps,
// root signatures and descriptor tables (the list vtable comes from a list of our own). Once; later calls return the
// first result.
bool Install(ID3D12Device* device,Logger log) noexcept;
// Before the game creates its device (the first factory): D3D12CreateDevice installs the tracking on the new device,
// so root signatures and views the game creates at start-up are seen too.
bool InstallAtDeviceCreation(Logger log) noexcept;
// hud_redirect's Reset hook: the list's binds start again.
void ListReset(const void* list) noexcept;
// A g_scene bind: the buffer address the view shows, the shader-visible descriptor (CPU handle) holding the view, and
// the view's size.
struct SceneBind { D3D12_GPU_VIRTUAL_ADDRESS address{}; SIZE_T descriptor{}; UINT size{}; };
// The g_scene binds the list made since its reset, at most max; returns how many.
unsigned ListScenes(const void* list,SceneBind* scenes,unsigned max) noexcept;
// For a GPU copy of a bound g_scene: the mapped buffer that holds the address, the offset in it and the bytes from there
// to the buffer's end (false when the address is not in a mapped buffer).
bool Source(D3D12_GPU_VIRTUAL_ADDRESS address,ID3D12Resource*& buffer,UINT64& offset,UINT64& available) noexcept;
// Every descriptor (any heap) whose view shows the address, at most max; returns how many. Binds the tracking could not
// resolve still read through one of these.
unsigned DescriptorsOf(D3D12_GPU_VIRTUAL_ADDRESS address,SIZE_T* descriptors,unsigned max) noexcept;
// Points a shader-visible descriptor at another buffer range (one-frame stereo's own copy of the constants). Tracking
// keeps the game's address for it, so later binds still name the game's buffer.
void Redirect(SIZE_T descriptor,D3D12_GPU_VIRTUAL_ADDRESS address,UINT size) noexcept;
// Copies through the buffer's mapping (false when the address is not in a mapped buffer or the copy faults).
bool Read(D3D12_GPU_VIRTUAL_ADDRESS address,void* data,size_t size) noexcept;
bool Write(D3D12_GPU_VIRTUAL_ADDRESS address,const void* data,size_t size) noexcept;
// Diagnostics: root signatures with a g_scene slot, views tracked, mapped buffers, table binds resolved / seen.
struct Counts { unsigned roots{},sceneRoots{},views{},mapped{},resolved{},binds{},cbvRoots{},cbvBinds{},noHeap{},noView{},smallView{},smallSize{}; };
Counts TakeCounts() noexcept;
}
