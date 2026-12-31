/* Windows 7 only. The drawing library (Skia) imports WaitOnAddress and WakeByAddressSingle, which came with Windows 8. This stand-in is
 * loaded before it under the name it asks for. WaitOnAddress may return without a reason ("spurious wake-ups": callers check the value
 * again), so waiting a millisecond and returning is a correct, if plain, version of it, and waking has nothing left to do. */
#include <windows.h>
#include <string.h>

/* MSVC raises C2375 when a definition adds dllexport to a function its headers already declared without it; the exports of that build come
 * from synch_shim.def instead. */
#ifdef _MSC_VER
#define FALCON_SYNCH_EXPORT
#else
#define FALCON_SYNCH_EXPORT __declspec(dllexport)
#endif

FALCON_SYNCH_EXPORT BOOL WINAPI WaitOnAddress(volatile VOID* address, PVOID compare, SIZE_T size, DWORD milliseconds) {
    if (memcmp((const void*)address, compare, size) == 0) Sleep(milliseconds == 0 ? 0 : 1);
    return TRUE;
}

FALCON_SYNCH_EXPORT VOID WINAPI WakeByAddressSingle(PVOID address) { (void)address; }
