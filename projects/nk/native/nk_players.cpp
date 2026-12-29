#include "nk_players.h"

#include "nk_kill_effects.h"
#include "nk_radar.h"
#include "nk_ui.h"

#include <android/log.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

extern "C" {
__attribute__((visibility("hidden"))) void* g_nk_orig_local_tick = nullptr;
__attribute__((visibility("hidden"))) void* g_nk_orig_remote_tick = nullptr;
__attribute__((visibility("hidden"))) void nk_local_tick_hook();
__attribute__((visibility("hidden"))) void nk_remote_tick_hook();
__attribute__((visibility("hidden"))) void nk_on_local_tick(void* self);
__attribute__((visibility("hidden"))) void nk_on_remote_tick(void* self);
}

namespace {

constexpr const char* kTag = "NK";
constexpr const char* kStatusPath =
    "/data/data/com.netease.x19/files/nk_hooks_status.txt";

// libminecraftpe offsets for the current game build.
constexpr uintptr_t kOffLocalVtable = 0x11d0dc10;
constexpr uintptr_t kOffRemoteVtable = 0x11d0e768;
constexpr uintptr_t kOffLocalTick = 0x759b6c8;
constexpr uintptr_t kOffRemoteTick = 0x75c9b8c;
constexpr size_t kTickSlotOffset = 0xe8;
constexpr size_t kPositionOffset = 0xbf8;
constexpr size_t kOffGameModeInLocal = 0x1400;
constexpr size_t kGameModeAttackSlot = 16;
constexpr size_t kGameModeBuildBlockSlot = 7;
constexpr int kAutoBridgeModuleIndex = 6;
constexpr uint8_t kFaceNorth = 2;
constexpr uint8_t kFaceSouth = 3;
constexpr uint8_t kFaceWest = 4;
constexpr uint8_t kFaceEast = 5;
constexpr float kAutoBridgeMinSpeed = 0.5f;
constexpr float kAutoBridgeMaxRise = 0.10f;
constexpr uint64_t kAutoBridgeFailRetryMs = 40;
constexpr uint64_t kAutoBridgeSuccessRetryMs = 800;
constexpr int kAutoBridgeAttemptSlots = 12;
constexpr int kAutoBridgeMaxExtend = 3;
constexpr uint64_t kKillAuraFreshMs = 300;
constexpr float kPlayerEyeHeight = 1.62f;
constexpr float kKillAuraTargetCenterHeight = 0.9f;

// Health/attributes through the game's ECS. Values verified against this build:
// EntityRegistry is the shared_ptr_emplace held by LocalPlayer+0x140; its
// component pool vector is at +0x98 and entries carry {component id, storage}.
constexpr size_t kOffEntityRegistryInLocal = 0x140;
constexpr size_t kOffEntityRegistryPools = 0x98;
constexpr uint32_t kCompActorOwner = 0x85b93800u;
constexpr uint32_t kCompAttributes = 0xfd3b0613u;
constexpr uint32_t kCompLocalPlayer = 0xacb47b38u;
constexpr uint32_t kEntityIndexMask = 0x3ffffu;
constexpr uint32_t kHealthAttributeId = 1;
constexpr size_t kEntityAttributeComponentSize = 0x50;
constexpr size_t kActorOwnerComponentSize = 8;
constexpr size_t kAttributeMaxOffset = 0x74;
constexpr size_t kAttributeCurrentOffset = 0x78;
constexpr size_t kEnttSparsePage = 2048;
constexpr size_t kEnttValuePage = 128;
constexpr uint64_t kPointerTagMask = 0x0000ffffffffffffull;
constexpr uint64_t kHealthRefreshIntervalMs = 200;

// The local player holds the client, which holds the level renderer, which
// holds the LevelRendererPlayer shared_ptr. Camera orientation lives in that
// object's view-frustum planes.
constexpr size_t kOffClientInstanceInLocal = 0x1998;
constexpr size_t kOffLevelRendererInClient = 0x1a0;
constexpr size_t kOffLevelRendererPlayerInLevelRenderer = 0x560;
// The six vectors are outward view-frustum plane normals. Verified against
// player movement: actual forward is -v4, right is v1-v0, up is v2-v3.
constexpr size_t kCameraSidePlaneA = 0xe94;
constexpr size_t kCameraSidePlaneB = 0xea4;
constexpr size_t kCameraBottomPlane = 0xeb4;
constexpr size_t kCameraTopPlane = 0xec4;
constexpr size_t kCameraBackPlane = 0xed4;

constexpr int kMaxRemote = 128;
constexpr uint64_t kLocalTimeoutMs = 1500;
constexpr uint64_t kRemoteTimeoutMs = 3000;

struct RemoteEntry {
    void* ptr = nullptr;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float hp = 0.0f;
    float hpMax = 0.0f;
    uint64_t lastMs = 0;
    uint64_t lastHitMs = 0;
    bool confirmedAlive = false;
};

struct CameraState {
    float yawDeg = 0.0f;
    float pitchDeg = 0.0f;
    float forward[3] = {0.0f, 0.0f, -1.0f};
    float right[3] = {1.0f, 0.0f, 0.0f};
    float up[3] = {0.0f, 1.0f, 0.0f};
    float tanHalfH = 0.0f;
    float tanHalfV = 0.0f;
};

struct BlockPosition {
    int x = 0;
    int y = 0;
    int z = 0;
};

struct AutoBridgeAttempt {
    int x = 0;
    int y = 0;
    int z = 0;
    uint8_t face = 0;
    uint64_t ms = 0;
    bool success = false;
};

std::mutex g_mutex;
RemoteEntry g_remote[kMaxRemote];
int g_remoteCount = 0;
void* g_localPtr = nullptr;
float g_localX = 0.0f;
float g_localY = 0.0f;
float g_localZ = 0.0f;
float g_localHp = 0.0f;
float g_localHpMax = 0.0f;
CameraState g_camera;
bool g_cameraReady = false;
uint64_t g_localLastMs = 0;
std::atomic<uint64_t> g_localTicks{0};
std::atomic<uint64_t> g_remoteTicks{0};
uintptr_t g_base = 0;
uintptr_t g_localSlot = 0;
uintptr_t g_remoteSlot = 0;
uint64_t g_lastHealthRefreshMs = 0;
uintptr_t g_lastHealthRegistry = 0;
uint64_t g_lastKillAuraAttackMs = 0;
uintptr_t g_killAuraLastActor = 0;
AutoBridgeAttempt g_autoBridgeAttempts[kAutoBridgeAttemptSlots];
float g_autoBridgeLastX = 0.0f;
float g_autoBridgeLastY = 0.0f;
float g_autoBridgeLastZ = 0.0f;
uint64_t g_autoBridgeLastMs = 0;

uint64_t nowMs() {
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

uintptr_t findMinecraftBase() {
    FILE* f = fopen("/proc/self/maps", "r");
    if (f == nullptr) return 0;
    char line[512];
    uintptr_t best = 0;
    while (fgets(line, sizeof(line), f) != nullptr) {
        if (strstr(line, "libminecraftpe.so") == nullptr) continue;
        unsigned long start = 0;
        unsigned long end = 0;
        unsigned long offset = 0;
        char perms[8] = {0};
        if (sscanf(line, "%lx-%lx %7s %lx", &start, &end, perms, &offset) != 4) {
            continue;
        }
        if (offset > start) continue;
        const uintptr_t base = (uintptr_t)(start - offset);
        if (base != 0 && (best == 0 || base < best)) best = base;
    }
    fclose(f);
    return best;
}

bool readPosition(void* self, float& x, float& y, float& z) {
    if (self == nullptr) return false;
    const char* p = static_cast<const char*>(self);
    std::memcpy(&x, p + kPositionOffset, sizeof(float));
    std::memcpy(&y, p + kPositionOffset + 4, sizeof(float));
    std::memcpy(&z, p + kPositionOffset + 8, sizeof(float));
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return false;
    if (std::fabs(x) > 30000000.0f || std::fabs(y) > 30000000.0f ||
        std::fabs(z) > 30000000.0f) {
        return false;
    }
    // The actor position field is stored at eye level; NK code expects feet.
    y -= kPlayerEyeHeight;
    return true;
}

bool readPointerAt(void* base, size_t offset, void*& out) {
    if (base == nullptr) return false;
    std::memcpy(&out, static_cast<const char*>(base) + offset, sizeof(void*));
    return out != nullptr;
}

uintptr_t stripPointer(uint64_t raw) {
    return static_cast<uintptr_t>(raw & kPointerTagMask);
}

bool validHeapAddress(uintptr_t addr) {
    return addr >= 0x10000 && addr < (1ULL << 47);
}

bool nkReadMemory(uintptr_t addr, void* out, size_t size) {
    addr &= static_cast<uintptr_t>(kPointerTagMask);
    if (!validHeapAddress(addr) || out == nullptr || size == 0 ||
        size > (1ULL << 24)) {
        return false;
    }
    std::memcpy(out, reinterpret_cast<const void*>(addr), size);
    return true;
}

template <typename T>
bool nkReadValue(uintptr_t addr, T& out) {
    return nkReadMemory(addr, &out, sizeof(T));
}

bool nkReadPointer(uintptr_t addr, uintptr_t& out) {
    uint64_t raw = 0;
    if (!nkReadMemory(addr, &raw, sizeof(raw))) return false;
    out = stripPointer(raw);
    return validHeapAddress(out);
}

bool nkReadVector(uintptr_t base, size_t offset, uintptr_t& begin,
                  uintptr_t& end, uint64_t& bytes) {
    if (!nkReadPointer(base + offset, begin) ||
        !nkReadPointer(base + offset + 8, end)) {
        return false;
    }
    if (end < begin) return false;
    bytes = static_cast<uint64_t>(end - begin);
    return bytes <= (1ULL << 24);
}

bool findComponentStorageById(uintptr_t registryControl, uint32_t wantedId,
                              uintptr_t& storage) {
    uintptr_t begin = 0;
    uintptr_t end = 0;
    uint64_t bytes = 0;
    if (!nkReadVector(registryControl, kOffEntityRegistryPools, begin, end,
                      bytes)) {
        return false;
    }
    if (bytes == 0 || bytes % 32 != 0 || bytes / 32 > 20000) return false;
    std::vector<uint8_t> table(static_cast<size_t>(bytes));
    if (!nkReadMemory(begin, table.data(), table.size())) return false;
    const uint64_t count = bytes / 32;
    for (uint64_t i = 0; i < count; ++i) {
        const uint8_t* entry = table.data() + i * 32;
        uint32_t id = 0;
        std::memcpy(&id, entry + 8, sizeof(id));
        if (id != wantedId) continue;
        uint64_t rawStorage = 0;
        std::memcpy(&rawStorage, entry + 16, sizeof(rawStorage));
        storage = stripPointer(rawStorage);
        return validHeapAddress(storage);
    }
    return false;
}

bool findHealthPools(uintptr_t registryControl, uintptr_t& actorOwnerStorage,
                     uintptr_t& attributesStorage) {
    uintptr_t begin = 0;
    uintptr_t end = 0;
    uint64_t bytes = 0;
    if (!nkReadVector(registryControl, kOffEntityRegistryPools, begin, end,
                      bytes)) {
        return false;
    }
    if (bytes == 0 || bytes % 32 != 0 || bytes / 32 > 20000) return false;
    std::vector<uint8_t> table(static_cast<size_t>(bytes));
    if (!nkReadMemory(begin, table.data(), table.size())) return false;
    actorOwnerStorage = 0;
    attributesStorage = 0;
    const uint64_t count = bytes / 32;
    for (uint64_t i = 0; i < count; ++i) {
        const uint8_t* entry = table.data() + i * 32;
        uint32_t id = 0;
        uint64_t rawStorage = 0;
        std::memcpy(&id, entry + 8, sizeof(id));
        if (id != kCompActorOwner && id != kCompAttributes) continue;
        std::memcpy(&rawStorage, entry + 16, sizeof(rawStorage));
        const uintptr_t storage = stripPointer(rawStorage);
        if (!validHeapAddress(storage)) return false;
        if (id == kCompActorOwner) actorOwnerStorage = storage;
        if (id == kCompAttributes) attributesStorage = storage;
    }
    return actorOwnerStorage != 0 && attributesStorage != 0;
}

bool enttComponentAddress(uintptr_t storage, uint32_t entity,
                          uint32_t componentSize, uintptr_t& out) {
    uintptr_t sparseBegin = 0;
    if (!nkReadPointer(storage + 0x08, sparseBegin)) return false;
    const uint32_t entityIndex = entity & kEntityIndexMask;
    const uintptr_t sparsePageIndex = entityIndex / kEnttSparsePage;
    uintptr_t sparsePage = 0;
    if (!nkReadPointer(sparseBegin + sparsePageIndex * 8, sparsePage)) {
        return false;
    }
    uint32_t at = 0;
    if (!nkReadValue(sparsePage + (entityIndex % kEnttSparsePage) * 4, at)) {
        return false;
    }
    if (((at ^ entity) & ~kEntityIndexMask) != 0) return false;
    const uint32_t slot = at & kEntityIndexMask;
    if (componentSize == 0) {
        out = 0;
        return true;
    }
    uintptr_t valuesBegin = 0;
    if (!nkReadPointer(storage + 0x50, valuesBegin)) return false;
    const uintptr_t pageIndex = slot / kEnttValuePage;
    uintptr_t valuePage = 0;
    if (!nkReadPointer(valuesBegin + pageIndex * 8, valuePage)) return false;
    out = valuePage + static_cast<uintptr_t>(componentSize) *
                          (slot % kEnttValuePage);
    return validHeapAddress(out);
}

bool readHealthFromAttributes(uintptr_t attributesStorage, uint32_t entity,
                              float& current, float& maximum) {
    uintptr_t componentAddress = 0;
    if (!enttComponentAddress(attributesStorage, entity,
                              static_cast<uint32_t>(
                                  kEntityAttributeComponentSize),
                              componentAddress)) {
        return false;
    }
    uintptr_t idsBegin = 0;
    uintptr_t idsEnd = 0;
    uint64_t idsBytes = 0;
    if (!nkReadVector(componentAddress, 0x00, idsBegin, idsEnd, idsBytes) ||
        idsBytes == 0 || idsBytes % 4 != 0) {
        return false;
    }
    const uint32_t count = static_cast<uint32_t>(idsBytes / 4);
    if (count == 0 || count > 1024) return false;
    uintptr_t recordsBegin = 0;
    uintptr_t recordsEnd = 0;
    uint64_t recordsBytes = 0;
    if (!nkReadVector(componentAddress, 0x18, recordsBegin, recordsEnd,
                      recordsBytes) ||
        recordsBytes == 0 || recordsBytes % count != 0) {
        return false;
    }
    const uint64_t recordSize = recordsBytes / count;
    if (recordSize < 0x80 || recordSize > 0x400) return false;
    std::vector<uint32_t> ids(count);
    if (!nkReadMemory(idsBegin, ids.data(), ids.size() * sizeof(uint32_t))) {
        return false;
    }
    int healthIndex = -1;
    for (uint32_t i = 0; i < count; ++i) {
        if (ids[i] == kHealthAttributeId) {
            healthIndex = static_cast<int>(i);
            break;
        }
    }
    if (healthIndex < 0) return false;
    const uintptr_t record =
        recordsBegin + static_cast<uintptr_t>(healthIndex) * recordSize;
    float hp = 0.0f;
    float hpMax = 0.0f;
    if (!nkReadValue(record + kAttributeCurrentOffset, hp) ||
        !nkReadValue(record + kAttributeMaxOffset, hpMax)) {
        return false;
    }
    if (!std::isfinite(hp) || !std::isfinite(hpMax) || hp < 0.0f ||
        hpMax < 0.0f || hpMax > 100000.0f || hp > hpMax + 0.5f) {
        return false;
    }
    current = hp;
    maximum = hpMax;
    return true;
}

void refreshHealth(uint64_t now) {
    struct HealthTarget {
        uintptr_t actor = 0;
        uint32_t entity = 0;
        int remoteIndex = -1;
        bool found = false;
    };

    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_localPtr == nullptr) {
        g_localHp = 0.0f;
        g_localHpMax = 0.0f;
        for (int i = 0; i < g_remoteCount; ++i) {
            g_remote[i].hp = 0.0f;
            g_remote[i].hpMax = 0.0f;
        }
        return;
    }

    g_localHp = 0.0f;
    g_localHpMax = 0.0f;
    for (int i = 0; i < g_remoteCount; ++i) {
        g_remote[i].hp = 0.0f;
        g_remote[i].hpMax = 0.0f;
    }

    const uintptr_t localActor =
        stripPointer(reinterpret_cast<uint64_t>(g_localPtr));
    if (!validHeapAddress(localActor)) return;

    uintptr_t registryControl = 0;
    if (!nkReadPointer(localActor + kOffEntityRegistryInLocal,
                       registryControl)) {
        return;
    }
    uintptr_t ownerStorage = 0;
    uintptr_t attributesStorage = 0;
    if (!findHealthPools(registryControl, ownerStorage, attributesStorage)) {
        return;
    }
    if (g_lastHealthRegistry != 0 && g_lastHealthRegistry != registryControl) {
        g_remoteCount = 0;
    }
    g_lastHealthRegistry = registryControl;

    std::vector<HealthTarget> targets;
    targets.push_back({localActor, 0, -1, false});
    for (int i = 0; i < g_remoteCount; ++i) {
        const RemoteEntry& e = g_remote[i];
        if (e.ptr == nullptr) continue;
        const uintptr_t actor =
            stripPointer(reinterpret_cast<uint64_t>(e.ptr));
        if (validHeapAddress(actor)) {
            targets.push_back({actor, 0, i, false});
        }
    }

    uintptr_t ownerIdsBegin = 0;
    uintptr_t ownerIdsEnd = 0;
    uint64_t ownerIdsBytes = 0;
    if (!nkReadVector(ownerStorage, 0x20, ownerIdsBegin, ownerIdsEnd,
                      ownerIdsBytes) ||
        ownerIdsBytes == 0 || ownerIdsBytes % 4 != 0) {
        return;
    }
    const uint32_t ownerCount = static_cast<uint32_t>(ownerIdsBytes / 4);
    if (ownerCount == 0 || ownerCount > 20000) return;
    std::vector<uint32_t> ownerIds(ownerCount);
    if (!nkReadMemory(ownerIdsBegin, ownerIds.data(),
                      ownerIds.size() * sizeof(uint32_t))) {
        return;
    }
    bool anyActorFound = false;
    for (uint32_t i = 0; i < ownerCount; ++i) {
        const uint32_t entity = ownerIds[i];
        if ((entity >> 18) == 0x3fff) continue;
        uintptr_t actorAddress = 0;
        if (!enttComponentAddress(ownerStorage, entity,
                                  static_cast<uint32_t>(
                                      kActorOwnerComponentSize),
                                  actorAddress)) {
            continue;
        }
        uint64_t rawActor = 0;
        if (!nkReadValue(actorAddress, rawActor)) continue;
        const uintptr_t actor = stripPointer(rawActor);
        anyActorFound = true;
        for (HealthTarget& target : targets) {
            if (!target.found && target.actor == actor) {
                target.entity = entity;
                target.found = true;
            }
        }
    }
    if (!anyActorFound) return;

    for (const HealthTarget& target : targets) {
        if (!target.found) {
            if (target.remoteIndex >= 0 &&
                target.remoteIndex < g_remoteCount) {
                RemoteEntry& e = g_remote[target.remoteIndex];
                if (e.confirmedAlive && nk::uiGetKillEffectEnabled()) {
                    const float dx = e.x - g_localX;
                    const float dy = e.y - g_localY;
                    const float dz = e.z - g_localZ;
                    const float maxDist = 128.0f;
                    if (dx * dx + dy * dy + dz * dz <= maxDist * maxDist) {
                        nk::pushKillEffect(e.x, e.y, e.z,
                                           nk::uiGetKillEffectType());
                    }
                }
                e.confirmedAlive = false;
                e.lastMs = 0;
                e.lastHitMs = 0;
                e.hp = 0.0f;
                e.hpMax = 0.0f;
            }
            continue;
        }
        if (target.remoteIndex >= 0 && target.remoteIndex < g_remoteCount) {
            g_remote[target.remoteIndex].confirmedAlive = true;
        }
        float hp = 0.0f;
        float hpMax = 0.0f;
        if (!readHealthFromAttributes(attributesStorage, target.entity, hp,
                                      hpMax)) {
            continue;
        }
        if (target.remoteIndex < 0) {
            g_localHp = hp;
            g_localHpMax = hpMax;
        } else if (target.remoteIndex < g_remoteCount) {
            g_remote[target.remoteIndex].hp = hp;
            g_remote[target.remoteIndex].hpMax = hpMax;
        }
    }
}

bool callGameModeAttack(uintptr_t localRaw, void* target) {
    if (target == nullptr || localRaw == 0 || g_base == 0) return false;
    uint64_t gameModeRaw = 0;
    if (!nkReadMemory(localRaw + kOffGameModeInLocal, &gameModeRaw,
                      sizeof(gameModeRaw))) {
        return false;
    }
    const uintptr_t gameMode = stripPointer(gameModeRaw);
    if (!validHeapAddress(gameMode)) return false;

    uint64_t vtableRaw = 0;
    if (!nkReadMemory(gameMode, &vtableRaw, sizeof(vtableRaw))) return false;
    const uintptr_t vtable = stripPointer(vtableRaw);
    if (vtable < g_base || vtable >= g_base + 0x20000000ULL) return false;

    uint64_t functionRaw = 0;
    if (!nkReadMemory(vtable + kGameModeAttackSlot * 8, &functionRaw,
                      sizeof(functionRaw))) {
        return false;
    }
    const uintptr_t attack = stripPointer(functionRaw);
    if (attack < g_base || attack >= g_base + 0x20000000ULL) return false;

    using AttackFn = void (*)(void*, void*);
    reinterpret_cast<AttackFn>(attack)(reinterpret_cast<void*>(gameModeRaw),
                                      target);
    return true;
}

bool callGameModeBuildBlock(uintptr_t localRaw, int x, int y, int z,
                            uint8_t face) {
    if (localRaw == 0 || g_base == 0) return false;
    uint64_t gameModeRaw = 0;
    if (!nkReadMemory(localRaw + kOffGameModeInLocal, &gameModeRaw,
                      sizeof(gameModeRaw))) {
        return false;
    }
    const uintptr_t gameMode = stripPointer(gameModeRaw);
    if (!validHeapAddress(gameMode)) return false;

    uint64_t vtableRaw = 0;
    if (!nkReadMemory(gameMode, &vtableRaw, sizeof(vtableRaw))) return false;
    const uintptr_t vtable = stripPointer(vtableRaw);
    if (vtable < g_base || vtable >= g_base + 0x20000000ULL) return false;

    uint64_t functionRaw = 0;
    if (!nkReadMemory(vtable + kGameModeBuildBlockSlot * 8, &functionRaw,
                      sizeof(functionRaw))) {
        return false;
    }
    const uintptr_t buildBlock = stripPointer(functionRaw);
    if (buildBlock < g_base || buildBlock >= g_base + 0x20000000ULL) {
        return false;
    }

    BlockPosition position;
    position.x = x;
    position.y = y;
    position.z = z;
    using BuildBlockFn = bool (*)(void*, const BlockPosition*, uint8_t, bool,
                                  bool);
    return reinterpret_cast<BuildBlockFn>(buildBlock)(
        reinterpret_cast<void*>(gameModeRaw), &position, face, false, true);
}

bool isRemotePlayerObject(void* self) {
    if (self == nullptr) return false;
    uint64_t vtableRaw = 0;
    if (!nkReadMemory(reinterpret_cast<uintptr_t>(self), &vtableRaw,
                      sizeof(vtableRaw))) {
        return false;
    }
    const uintptr_t vtable = stripPointer(vtableRaw);
    if (!validHeapAddress(vtable) || vtable < 8) return false;
    uint64_t typeinfoRaw = 0;
    if (!nkReadMemory(vtable - 8, &typeinfoRaw, sizeof(typeinfoRaw))) {
        return false;
    }
    const uintptr_t typeinfo = stripPointer(typeinfoRaw);
    if (!validHeapAddress(typeinfo)) return false;
    uint64_t nameRaw = 0;
    if (!nkReadMemory(typeinfo + 8, &nameRaw, sizeof(nameRaw))) return false;
    const uintptr_t namePtr = stripPointer(nameRaw);
    if (!validHeapAddress(namePtr)) return false;
    char name[64] = {0};
    if (!nkReadMemory(namePtr, name, sizeof(name) - 1)) return false;
    name[sizeof(name) - 1] = '\0';
    return std::strstr(name, "RemotePlayer") != nullptr;
}

enum class ActorLiveness { Unknown, Absent, Present };

ActorLiveness checkActorLiveness(uintptr_t localRaw, void* target) {
    if (!validHeapAddress(localRaw) || target == nullptr) {
        return ActorLiveness::Unknown;
    }
    const uintptr_t targetActor =
        stripPointer(reinterpret_cast<uint64_t>(target));
    uintptr_t registryControl = 0;
    if (!nkReadPointer(localRaw + kOffEntityRegistryInLocal,
                       registryControl)) {
        return ActorLiveness::Unknown;
    }
    uintptr_t ownerStorage = 0;
    if (!findComponentStorageById(registryControl, kCompActorOwner,
                                  ownerStorage)) {
        return ActorLiveness::Unknown;
    }
    uintptr_t idsBegin = 0;
    uintptr_t idsEnd = 0;
    uint64_t idsBytes = 0;
    if (!nkReadVector(ownerStorage, 0x20, idsBegin, idsEnd, idsBytes) ||
        idsBytes == 0 || idsBytes % 4 != 0) {
        return ActorLiveness::Unknown;
    }
    const uint32_t ownerCount = static_cast<uint32_t>(idsBytes / 4);
    if (ownerCount == 0 || ownerCount > 20000) return ActorLiveness::Unknown;
    std::vector<uint32_t> ownerIds(ownerCount);
    if (!nkReadMemory(idsBegin, ownerIds.data(),
                      ownerIds.size() * sizeof(uint32_t))) {
        return ActorLiveness::Unknown;
    }
    bool anyActorFound = false;
    for (uint32_t i = 0; i < ownerCount; ++i) {
        const uint32_t entity = ownerIds[i];
        if ((entity >> 18) == 0x3fff) continue;
        uintptr_t actorAddress = 0;
        if (!enttComponentAddress(
                ownerStorage, entity,
                static_cast<uint32_t>(kActorOwnerComponentSize),
                actorAddress)) {
            continue;
        }
        uint64_t rawActor = 0;
        if (!nkReadValue(actorAddress, rawActor)) continue;
        anyActorFound = true;
        if (stripPointer(rawActor) == targetActor) {
            return ActorLiveness::Present;
        }
    }
    if (anyActorFound) return ActorLiveness::Absent;
    return ActorLiveness::Unknown;
}

void maybeKillAura(uint64_t now) {
    if (!nk::uiGetModule(1)) return;
    const int mode = nk::uiGetKillAuraMode();
    const int cps = nk::uiGetKillAuraCps();
    const float range = nk::uiGetKillAuraRange();
    const int hitInterval = nk::uiGetKillAuraHitInterval();
    const bool viewCheck = nk::uiGetKillAuraViewCheck();
    const uint64_t attackInterval =
        1000 / static_cast<uint64_t>(cps > 0 ? cps : 1);
    if (g_lastKillAuraAttackMs != 0 && now >= g_lastKillAuraAttackMs &&
        now - g_lastKillAuraAttackMs < attackInterval) {
        return;
    }

    struct Candidate {
        void* ptr;
        uintptr_t actor;
        float dist2;
        int remoteIndex;
    };
    Candidate candidates[kMaxRemote];
    int candidateCount = 0;
    uintptr_t localRaw = 0;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_localPtr == nullptr) return;
        if (viewCheck && !g_cameraReady) return;
        localRaw = reinterpret_cast<uintptr_t>(g_localPtr);
        const float range2 = range * range;
        for (int i = 0; i < g_remoteCount; ++i) {
            const RemoteEntry& e = g_remote[i];
            if (e.ptr == nullptr || e.lastMs == 0 || now < e.lastMs ||
                now - e.lastMs > kKillAuraFreshMs) {
                continue;
            }
            if (e.ptr == g_localPtr) continue;
            if (hitInterval > 0 && e.lastHitMs != 0 && now >= e.lastHitMs &&
                now - e.lastHitMs < static_cast<uint64_t>(hitInterval)) {
                continue;
            }
            const float dx = e.x - g_localX;
            const float dy = e.y - g_localY;
            const float dz = e.z - g_localZ;
            const float dist2 = dx * dx + dy * dy + dz * dz;
            if (!(dist2 <= range2)) continue;
            if (viewCheck) {
                const float vx = e.x - g_localX;
                const float vy = (e.y + kKillAuraTargetCenterHeight) -
                                 (g_localY + kPlayerEyeHeight);
                const float vz = e.z - g_localZ;
                const float depth =
                    vx * g_camera.forward[0] + vy * g_camera.forward[1] +
                    vz * g_camera.forward[2];
                if (!(depth > 0.05f)) continue;
                const float rx = vx * g_camera.right[0] +
                                 vy * g_camera.right[1] +
                                 vz * g_camera.right[2];
                const float uy = vx * g_camera.up[0] +
                                 vy * g_camera.up[1] +
                                 vz * g_camera.up[2];
                if (std::fabs(rx) >
                        depth * g_camera.tanHalfH * 0.95f ||
                    std::fabs(uy) >
                        depth * g_camera.tanHalfV * 0.95f) {
                    continue;
                }
            }
            candidates[candidateCount++] = {
                e.ptr, stripPointer(reinterpret_cast<uint64_t>(e.ptr)), dist2,
                i};
        }
    }
    if (candidateCount == 0) return;
    std::sort(candidates, candidates + candidateCount,
              [](const Candidate& a, const Candidate& b) {
                  return a.dist2 < b.dist2;
              });

    const auto attackCandidate = [&](const Candidate& candidate) -> bool {
        const ActorLiveness liveness =
            checkActorLiveness(localRaw, candidate.ptr);
        if (liveness == ActorLiveness::Absent) {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (candidate.remoteIndex >= 0 &&
                candidate.remoteIndex < g_remoteCount &&
                g_remote[candidate.remoteIndex].ptr == candidate.ptr) {
                RemoteEntry& stale = g_remote[candidate.remoteIndex];
                stale.lastMs = 0;
                stale.lastHitMs = 0;
                stale.hp = 0.0f;
                stale.hpMax = 0.0f;
            }
            return false;
        }
        if (!callGameModeAttack(localRaw, candidate.ptr)) return false;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (candidate.remoteIndex >= 0 &&
                candidate.remoteIndex < g_remoteCount &&
                g_remote[candidate.remoteIndex].ptr == candidate.ptr) {
                g_remote[candidate.remoteIndex].lastHitMs = now;
            }
        }
        return true;
    };

    bool called = false;
    if (mode == 2) {
        for (int i = 0; i < candidateCount; ++i) {
            if (attackCandidate(candidates[i])) {
                called = true;
                g_killAuraLastActor = candidates[i].actor;
            }
        }
    } else if (mode == 1) {
        int start = 0;
        if (g_killAuraLastActor != 0) {
            for (int i = 0; i < candidateCount; ++i) {
                if (candidates[i].actor == g_killAuraLastActor) {
                    start = (i + 1) % candidateCount;
                    break;
                }
            }
        }
        for (int n = 0; n < candidateCount; ++n) {
            const int i = (start + n) % candidateCount;
            if (attackCandidate(candidates[i])) {
                called = true;
                g_killAuraLastActor = candidates[i].actor;
                break;
            }
        }
    } else {
        for (int i = 0; i < candidateCount; ++i) {
            if (attackCandidate(candidates[i])) {
                called = true;
                g_killAuraLastActor = candidates[i].actor;
                break;
            }
        }
    }
    if (called) g_lastKillAuraAttackMs = now;
}

AutoBridgeAttempt* findAutoBridgeAttempt(int x, int y, int z, uint8_t face) {
    AutoBridgeAttempt* empty = nullptr;
    AutoBridgeAttempt* oldest = nullptr;
    for (AutoBridgeAttempt& attempt : g_autoBridgeAttempts) {
        if (attempt.ms != 0 && attempt.x == x && attempt.y == y &&
            attempt.z == z && attempt.face == face) {
            return &attempt;
        }
        if (attempt.ms == 0 && empty == nullptr) empty = &attempt;
        if (oldest == nullptr || attempt.ms < oldest->ms) oldest = &attempt;
    }
    return empty != nullptr ? empty : oldest;
}

bool tryAutoBridgeFace(uintptr_t localRaw, int x, int y, int z, uint8_t face,
                       uint64_t now) {
    AutoBridgeAttempt* attempt = findAutoBridgeAttempt(x, y, z, face);
    if (attempt == nullptr) return false;
    if (attempt->ms != 0 && now >= attempt->ms) {
        const uint64_t retry =
            attempt->success ? kAutoBridgeSuccessRetryMs :
                               kAutoBridgeFailRetryMs;
        if (now - attempt->ms < retry) return false;
    }
    attempt->x = x;
    attempt->y = y;
    attempt->z = z;
    attempt->face = face;
    attempt->ms = now;
    attempt->success = false;
    const bool ok = callGameModeBuildBlock(localRaw, x, y, z, face);
    attempt->success = ok;
    return ok;
}

bool tryAutoBridgeExtend(uintptr_t localRaw, int x, int y, int z,
                         uint8_t face, uint64_t now) {
    int dx = 0;
    int dz = 0;
    switch (face) {
        case kFaceEast:
            dx = 1;
            break;
        case kFaceWest:
            dx = -1;
            break;
        case kFaceSouth:
            dz = 1;
            break;
        case kFaceNorth:
            dz = -1;
            break;
        default:
            return false;
    }
    bool placed = false;
    for (int i = 0; i < kAutoBridgeMaxExtend; ++i) {
        if (tryAutoBridgeFace(localRaw, x + i * dx, y, z + i * dz, face,
                              now)) {
            placed = true;
        }
    }
    return placed;
}

void maybeAutoBridge(void* self, uint64_t now, float x, float y, float z) {
    if (self == nullptr || !nk::uiGetModule(kAutoBridgeModuleIndex)) {
        g_autoBridgeLastMs = 0;
        return;
    }
    if (g_autoBridgeLastMs == 0) {
        g_autoBridgeLastX = x;
        g_autoBridgeLastY = y;
        g_autoBridgeLastZ = z;
        g_autoBridgeLastMs = now;
        return;
    }
    const uint64_t dtMs = now >= g_autoBridgeLastMs ? now - g_autoBridgeLastMs
                                                   : 0;
    const float dt = static_cast<float>(dtMs) / 1000.0f;
    if (!(dt > 0.0f) || dt > 0.30f) {
        g_autoBridgeLastX = x;
        g_autoBridgeLastY = y;
        g_autoBridgeLastZ = z;
        g_autoBridgeLastMs = now;
        return;
    }
    const float vx = (x - g_autoBridgeLastX) / dt;
    const float vy = (y - g_autoBridgeLastY) / dt;
    const float vz = (z - g_autoBridgeLastZ) / dt;
    g_autoBridgeLastX = x;
    g_autoBridgeLastY = y;
    g_autoBridgeLastZ = z;
    g_autoBridgeLastMs = now;
    if (!std::isfinite(vx) || !std::isfinite(vy) || !std::isfinite(vz)) return;
    const float horizontalSpeed = std::sqrt(vx * vx + vz * vz);
    if (horizontalSpeed < kAutoBridgeMinSpeed ||
        vy > kAutoBridgeMaxRise) {
        return;
    }
    if (horizontalSpeed > 30.0f || std::fabs(vy) > 30.0f) return;

    const int supportX = static_cast<int>(std::floor(x));
    const int supportY = static_cast<int>(std::floor(y + 0.001f)) - 1;
    const int supportZ = static_cast<int>(std::floor(z));
    const uintptr_t localRaw = reinterpret_cast<uintptr_t>(self);
    const bool xSignificant = std::fabs(vx) >= 0.25f;
    const bool zSignificant = std::fabs(vz) >= 0.25f;
    const uint8_t xFace = vx > 0.0f ? kFaceEast : kFaceWest;
    const uint8_t zFace = vz > 0.0f ? kFaceSouth : kFaceNorth;

    if (xSignificant &&
        (!zSignificant || std::fabs(vx) >= std::fabs(vz))) {
        if (tryAutoBridgeExtend(localRaw, supportX, supportY, supportZ, xFace,
                                now) ||
            !zSignificant) {
            return;
        }
        tryAutoBridgeExtend(localRaw, supportX, supportY, supportZ, zFace,
                            now);
    } else {
        if (zSignificant &&
            tryAutoBridgeExtend(localRaw, supportX, supportY, supportZ, zFace,
                                now)) {
            return;
        }
        if (xSignificant) {
            tryAutoBridgeExtend(localRaw, supportX, supportY, supportZ, xFace,
                                now);
        }
    }
}

float length3(const float v[3]) {
    return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

float dot3(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

bool readCameraState(void* self, CameraState& out) {
    void* client = nullptr;
    void* levelRenderer = nullptr;
    void* levelRendererPlayer = nullptr;
    if (!readPointerAt(self, kOffClientInstanceInLocal, client) ||
        !readPointerAt(client, kOffLevelRendererInClient, levelRenderer) ||
        !readPointerAt(levelRenderer, kOffLevelRendererPlayerInLevelRenderer,
                       levelRendererPlayer)) {
        return false;
    }

    float sideA[3] = {0.0f, 0.0f, 0.0f};
    float sideB[3] = {0.0f, 0.0f, 0.0f};
    float bottom[3] = {0.0f, 0.0f, 0.0f};
    float top[3] = {0.0f, 0.0f, 0.0f};
    float back[3] = {0.0f, 0.0f, 0.0f};
    const char* camera = static_cast<const char*>(levelRendererPlayer);
    std::memcpy(sideA, camera + kCameraSidePlaneA, sizeof(sideA));
    std::memcpy(sideB, camera + kCameraSidePlaneB, sizeof(sideB));
    std::memcpy(bottom, camera + kCameraBottomPlane, sizeof(bottom));
    std::memcpy(top, camera + kCameraTopPlane, sizeof(top));
    std::memcpy(back, camera + kCameraBackPlane, sizeof(back));
    for (int i = 0; i < 3; ++i) {
        if (!std::isfinite(sideA[i]) || !std::isfinite(sideB[i]) ||
            !std::isfinite(bottom[i]) || !std::isfinite(top[i]) ||
            !std::isfinite(back[i])) {
            return false;
        }
    }

    const float backNorm = length3(back);
    if (!(backNorm > 0.5f && backNorm < 1.5f)) return false;
    const float forward[3] = {-back[0] / backNorm, -back[1] / backNorm,
                              -back[2] / backNorm};

    const float rawRight[3] = {sideB[0] - sideA[0], sideB[1] - sideA[1],
                               sideB[2] - sideA[2]};
    const float rawUp[3] = {bottom[0] - top[0], bottom[1] - top[1],
                            bottom[2] - top[2]};
    const float rightNorm = length3(rawRight);
    const float upNorm = length3(rawUp);
    if (!(rightNorm > 0.05f && rightNorm < 3.0f) ||
        !(upNorm > 0.05f && upNorm < 3.0f)) {
        return false;
    }
    const float right[3] = {rawRight[0] / rightNorm, rawRight[1] / rightNorm,
                            rawRight[2] / rightNorm};
    const float up[3] = {rawUp[0] / upNorm, rawUp[1] / upNorm,
                         rawUp[2] / upNorm};
    if (std::fabs(dot3(right, forward)) > 0.15f ||
        std::fabs(dot3(up, forward)) > 0.15f ||
        std::fabs(dot3(right, up)) > 0.15f) {
        return false;
    }

    const float tanHalfH =
        std::fabs(dot3(sideA, forward)) / (0.5f * rightNorm);
    const float tanHalfV =
        std::fabs(dot3(bottom, forward)) / (0.5f * upNorm);
    if (!(tanHalfH > 0.05f && tanHalfH < 10.0f) ||
        !(tanHalfV > 0.05f && tanHalfV < 10.0f)) {
        return false;
    }

    const float horizontal = forward[0] * forward[0] + forward[2] * forward[2];
    const float yawRad = (horizontal > 0.0025f)
                             ? std::atan2(forward[0], -forward[2])
                             : std::atan2(right[2], right[0]);
    const float pitchRad =
        std::asin(std::max(-1.0f, std::min(1.0f, forward[1])));
    out.yawDeg = yawRad * 57.29577951308232f;
    out.pitchDeg = pitchRad * 57.29577951308232f;
    for (int i = 0; i < 3; ++i) {
        out.forward[i] = forward[i];
        out.right[i] = right[i];
        out.up[i] = up[i];
    }
    out.tanHalfH = tanHalfH;
    out.tanHalfV = tanHalfV;
    return std::isfinite(out.yawDeg) && std::isfinite(out.pitchDeg);
}

void updateLocalPlayer(void* self) {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    if (!readPosition(self, x, y, z)) return;
    CameraState camera;
    const bool haveCamera = readCameraState(self, camera);
    const uint64_t now = nowMs();
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_localPtr = self;
        g_localX = x;
        g_localY = y;
        g_localZ = z;
        g_localLastMs = now;
        if (haveCamera) {
            g_camera = camera;
            g_cameraReady = true;
        }
    }
    g_localTicks.fetch_add(1, std::memory_order_relaxed);
    if (now >= g_lastHealthRefreshMs &&
        now - g_lastHealthRefreshMs >= kHealthRefreshIntervalMs) {
        g_lastHealthRefreshMs = now;
        refreshHealth(now);
    }
    maybeKillAura(now);
    maybeAutoBridge(self, now, x, y, z);
}

void updateRemotePlayer(void* self) {
    if (!isRemotePlayerObject(self)) return;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    if (!readPosition(self, x, y, z)) return;
    const uint64_t now = nowMs();
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        int found = -1;
        for (int i = 0; i < g_remoteCount; ++i) {
            if (g_remote[i].ptr == self) {
                found = i;
                break;
            }
        }
        if (found < 0) {
            if (g_remoteCount < kMaxRemote) {
                found = g_remoteCount++;
            } else {
                found = 0;
                for (int i = 1; i < g_remoteCount; ++i) {
                    if (g_remote[i].lastMs < g_remote[found].lastMs) found = i;
                }
            }
            g_remote[found] = RemoteEntry{};
        }
        g_remote[found].ptr = self;
        g_remote[found].x = x;
        g_remote[found].y = y;
        g_remote[found].z = z;
        g_remote[found].lastMs = now;
    }
    g_remoteTicks.fetch_add(1, std::memory_order_relaxed);
}

void writeStatus(bool installed, bool withDetail) {
    const uint64_t now = nowMs();
    const uint64_t localTicks = g_localTicks.load(std::memory_order_relaxed);
    const uint64_t remoteTicks = g_remoteTicks.load(std::memory_order_relaxed);
    int remoteEntries = 0;
    int activeRemotes = 0;
    bool localActive = false;
    bool cameraReady = false;
    float yaw = 0.0f;
    float pitch = 0.0f;
    uintptr_t localCur = 0;
    uintptr_t remoteCur = 0;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        remoteEntries = g_remoteCount;
        for (int i = 0; i < g_remoteCount; ++i) {
            if (g_remote[i].ptr != nullptr && g_remote[i].lastMs != 0 &&
                now >= g_remote[i].lastMs &&
                now - g_remote[i].lastMs <= kRemoteTimeoutMs) {
                ++activeRemotes;
            }
        }
        localActive = g_localPtr != nullptr && g_localLastMs != 0 &&
                      now >= g_localLastMs && now - g_localLastMs <= kLocalTimeoutMs;
        cameraReady = g_cameraReady;
        yaw = g_camera.yawDeg;
        pitch = g_camera.pitchDeg;
    }
    if (g_localSlot != 0) {
        localCur = *reinterpret_cast<volatile uintptr_t*>(g_localSlot);
    }
    if (g_remoteSlot != 0) {
        remoteCur = *reinterpret_cast<volatile uintptr_t*>(g_remoteSlot);
    }

    char buf[640];
    if (withDetail) {
        std::snprintf(
            buf, sizeof(buf),
            "installed=%d base=0x%llx local_slot=0x%llx remote_slot=0x%llx "
            "local_cur=0x%llx remote_cur=0x%llx local_orig=0x%llx remote_orig=0x%llx "
            "local_ticks=%llu remote_ticks=%llu remote_entries=%d active_remotes=%d "
            "local_active=%d yaw=%.1f pitch=%.1f camera=%d\n",
            installed ? 1 : 0,
            (unsigned long long)g_base,
            (unsigned long long)g_localSlot,
            (unsigned long long)g_remoteSlot,
            (unsigned long long)localCur,
            (unsigned long long)remoteCur,
            (unsigned long long)(uintptr_t)g_nk_orig_local_tick,
            (unsigned long long)(uintptr_t)g_nk_orig_remote_tick,
            (unsigned long long)localTicks,
            (unsigned long long)remoteTicks,
            remoteEntries, activeRemotes, localActive ? 1 : 0,
            yaw, pitch, cameraReady ? 1 : 0);
    } else {
        std::snprintf(
            buf, sizeof(buf),
            "installed=%d local_ticks=%llu remote_ticks=%llu remote_entries=%d "
            "active_remotes=%d local_active=%d yaw=%.1f pitch=%.1f camera=%d\n",
            installed ? 1 : 0,
            (unsigned long long)localTicks,
            (unsigned long long)remoteTicks,
            remoteEntries, activeRemotes, localActive ? 1 : 0,
            yaw, pitch, cameraReady ? 1 : 0);
    }
    FILE* f = fopen(kStatusPath, "w");
    if (f == nullptr) return;
    fputs(buf, f);
    fclose(f);
}

bool patchSlot(uintptr_t slotAddr, uintptr_t expected, uintptr_t replacement) {
    volatile uintptr_t* slot = reinterpret_cast<volatile uintptr_t*>(slotAddr);
    if (*slot != expected) return false;
    long pageSize = sysconf(_SC_PAGESIZE);
    if (pageSize <= 0) pageSize = 4096;
    const uintptr_t page =
        slotAddr & ~(static_cast<uintptr_t>(pageSize) - 1);
    if (mprotect(reinterpret_cast<void*>(page), static_cast<size_t>(pageSize),
                 PROT_READ | PROT_WRITE) != 0) {
        return false;
    }
    *slot = replacement;
    __builtin___clear_cache(reinterpret_cast<char*>(slotAddr),
                            reinterpret_cast<char*>(slotAddr) +
                                sizeof(uintptr_t));
    (void)mprotect(reinterpret_cast<void*>(page), static_cast<size_t>(pageSize),
                   PROT_READ);
    return true;
}

void watchdogThread() {
    for (;;) {
        std::this_thread::sleep_for(std::chrono::seconds(2));
        writeStatus(true, false);
    }
}

void initThread() {
    while ((g_base = findMinecraftBase()) == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    g_localSlot = g_base + kOffLocalVtable + kTickSlotOffset;
    g_remoteSlot = g_base + kOffRemoteVtable + kTickSlotOffset;
    const uintptr_t localExpected = g_base + kOffLocalTick;
    const uintptr_t remoteExpected = g_base + kOffRemoteTick;
    g_nk_orig_local_tick = reinterpret_cast<void*>(localExpected);
    g_nk_orig_remote_tick = reinterpret_cast<void*>(remoteExpected);
    writeStatus(false, true);
    __android_log_print(ANDROID_LOG_INFO, kTag,
                        "player hooks: base=0x%llx local_slot=0x%llx remote_slot=0x%llx",
                        (unsigned long long)g_base,
                        (unsigned long long)g_localSlot,
                        (unsigned long long)g_remoteSlot);

    bool localPatched = false;
    bool remotePatched = false;
    for (;;) {
        if (!localPatched &&
            *reinterpret_cast<volatile uintptr_t*>(g_localSlot) == localExpected) {
            localPatched =
                patchSlot(g_localSlot, localExpected,
                          reinterpret_cast<uintptr_t>(&nk_local_tick_hook));
        }
        if (!remotePatched &&
            *reinterpret_cast<volatile uintptr_t*>(g_remoteSlot) == remoteExpected) {
            remotePatched =
                patchSlot(g_remoteSlot, remoteExpected,
                          reinterpret_cast<uintptr_t>(&nk_remote_tick_hook));
        }
        if (localPatched && remotePatched) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    writeStatus(true, true);
    __android_log_print(ANDROID_LOG_INFO, kTag, "player hooks: installed");
    std::thread(watchdogThread).detach();
}

}  // namespace

extern "C" {
__attribute__((visibility("hidden"))) void nk_on_local_tick(void* self) {
    updateLocalPlayer(self);
}
__attribute__((visibility("hidden"))) void nk_on_remote_tick(void* self) {
    updateRemotePlayer(self);
}
}

// The two stubs replace the Player vtable tick slots. They call the original
// tick first so positions are sampled after the game updates them, preserve
// the original return registers across the tracker call, then return the
// original result to the caller.
__asm__(
    R"ASM(
.text
.p2align 2
.hidden nk_local_tick_hook
.global nk_local_tick_hook
.type nk_local_tick_hook, %function
nk_local_tick_hook:
    stp x30, x0, [sp, #-0xb0]!
    adrp x16, g_nk_orig_local_tick
    ldr x16, [x16, :lo12:g_nk_orig_local_tick]
    blr x16
    stp x0, x1, [sp, #0x10]
    stp x2, x3, [sp, #0x20]
    stp q0, q1, [sp, #0x30]
    stp q2, q3, [sp, #0x50]
    stp q4, q5, [sp, #0x70]
    stp q6, q7, [sp, #0x90]
    ldr x0, [sp, #0x08]
    bl nk_on_local_tick
    ldp q6, q7, [sp, #0x90]
    ldp q4, q5, [sp, #0x70]
    ldp q2, q3, [sp, #0x50]
    ldp q0, q1, [sp, #0x30]
    ldp x2, x3, [sp, #0x20]
    ldp x0, x1, [sp, #0x10]
    ldr x30, [sp, #0x00]
    add sp, sp, #0xb0
    ret
.size nk_local_tick_hook, .-nk_local_tick_hook

.p2align 2
.hidden nk_remote_tick_hook
.global nk_remote_tick_hook
.type nk_remote_tick_hook, %function
nk_remote_tick_hook:
    stp x30, x0, [sp, #-0xb0]!
    adrp x16, g_nk_orig_remote_tick
    ldr x16, [x16, :lo12:g_nk_orig_remote_tick]
    blr x16
    stp x0, x1, [sp, #0x10]
    stp x2, x3, [sp, #0x20]
    stp q0, q1, [sp, #0x30]
    stp q2, q3, [sp, #0x50]
    stp q4, q5, [sp, #0x70]
    stp q6, q7, [sp, #0x90]
    ldr x0, [sp, #0x08]
    bl nk_on_remote_tick
    ldp q6, q7, [sp, #0x90]
    ldp q4, q5, [sp, #0x70]
    ldp q2, q3, [sp, #0x50]
    ldp q0, q1, [sp, #0x30]
    ldp x2, x3, [sp, #0x20]
    ldp x0, x1, [sp, #0x10]
    ldr x30, [sp, #0x00]
    add sp, sp, #0xb0
    ret
.size nk_remote_tick_hook, .-nk_remote_tick_hook
)ASM");

namespace nk {

bool playerGetRadarSnapshot(RadarSnapshot& out) {
    out.valid = false;
    out.lx = 0.0f;
    out.ly = 0.0f;
    out.lz = 0.0f;
    out.yaw = 0.0f;
    out.lhp = 0.0f;
    out.lhpMax = 0.0f;
    out.cameraValid = false;
    out.tanHalfH = 0.0f;
    out.tanHalfV = 0.0f;
    out.entities.clear();

    const uint64_t now = nowMs();
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_localPtr == nullptr || g_localLastMs == 0 || now < g_localLastMs ||
        now - g_localLastMs > kLocalTimeoutMs) {
        return false;
    }
    out.lx = g_localX;
    out.ly = g_localY;
    out.lz = g_localZ;
    out.lhp = g_localHp;
    out.lhpMax = g_localHpMax;
    if (g_cameraReady) {
        out.yaw = g_camera.yawDeg;
        out.cameraValid = true;
        for (int i = 0; i < 3; ++i) {
            out.camForward[i] = g_camera.forward[i];
            out.camRight[i] = g_camera.right[i];
            out.camUp[i] = g_camera.up[i];
        }
        out.tanHalfH = g_camera.tanHalfH;
        out.tanHalfV = g_camera.tanHalfV;
    }
    out.valid = true;
    for (int i = 0; i < g_remoteCount; ++i) {
        const RemoteEntry& e = g_remote[i];
        if (e.ptr == nullptr || e.lastMs == 0 || now < e.lastMs ||
            now - e.lastMs > kRemoteTimeoutMs) {
            continue;
        }
        RadarEntity entity;
        entity.x = e.x;
        entity.y = e.y;
        entity.z = e.z;
        entity.hp = e.hp;
        entity.hpMax = e.hpMax;
        out.entities.push_back(entity);
    }
    return true;
}

void playerHooksStart() {
    static std::once_flag once;
    std::call_once(once, [] { std::thread(initThread).detach(); });
}

}  // namespace nk
