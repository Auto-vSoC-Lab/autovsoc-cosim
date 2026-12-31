#pragma once

#include <cstdint>
#include <string>

namespace autovsoc {

enum class RegionKind { Rom, Ram, Mmio, Device, Periph };
enum class StorageOwner { Qemu, SystemC };
enum class AccessMode { None, ReadOnly, ReadWrite, Exec };
enum class SecurityState { NonSecure, Secure };
enum class PrivilegeLevel { User, Privileged };

inline const char *to_string(RegionKind k)
{
    switch (k) {
    case RegionKind::Rom: return "rom";
    case RegionKind::Ram: return "ram";
    case RegionKind::Mmio: return "mmio";
    case RegionKind::Device: return "device";
    case RegionKind::Periph: return "periph";
    }
    return "unknown";
}

inline const char *to_string(StorageOwner o)
{
    return o == StorageOwner::Qemu ? "qemu" : "systemc";
}

inline const char *to_string(AccessMode a)
{
    switch (a) {
    case AccessMode::None: return "none";
    case AccessMode::ReadOnly: return "ro";
    case AccessMode::ReadWrite: return "rw";
    case AccessMode::Exec: return "exec";
    }
    return "none";
}

} // namespace autovsoc
