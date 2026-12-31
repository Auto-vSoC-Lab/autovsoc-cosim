#pragma once

#include "memory/legacy_memory_adapter.h"

namespace autovsoc {

// Compatibility bridge for legacy SecureMemory/DmaChannel-based IPs. Default
// IP/bridge paths keep using RemoteMemory/MasterSecureMemory unchanged until
// QWP-4 migration; tests and future IP migration can inject this adapter.
using LegacyDmaChannelAdapter = LegacyMemoryAdapter;

} // namespace autovsoc
