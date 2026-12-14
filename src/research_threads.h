#pragma once

// Lab (F12020VR_RESEARCH_THREADS=1 with --diagnostics, docs/research/performance.md): each thread's share of one CPU
// over every 5 s diagnostics window, to find the thread that holds the game's frame. The Present thread and the game's
// main thread (the one that runs the frame tick, eye_time.h) are marked. Reads thread times only; changes nothing.
namespace f12020vr::researchthreads {
using Logger=void (*)(const char*,...);
bool Requested() noexcept;
// The thread calling Present.
void MarkPresent() noexcept;
// The game's main thread, from its frame tick (3D only: eye_time's step callback).
void MarkTick() noexcept;
// The busiest threads since the last call, a line each; windowMs is the window's length.
void Log(Logger log,double windowMs) noexcept;
}
