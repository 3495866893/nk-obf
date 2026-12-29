#include "nk_python.h"

#include "nk_python_blob.h"
#include "nk_qsec_blob.h"

#include <android/log.h>
#include <unistd.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace nk {
namespace {

constexpr const char* kTag = "NK";
constexpr const char* kRadarPath = "/data/data/com.netease.x19/files/nk_radar.txt";
constexpr const char* kRadarTmpPath = "/data/data/com.netease.x19/files/nk_radar.tmp";
constexpr const char* kBridgeStatusPath =
    "/data/data/com.netease.x19/files/nk_bridge_status.txt";

constexpr uintptr_t kOffPyIsInitialized = 0x119c3b64;
constexpr uintptr_t kOffPyGILStateEnsure = 0x119c3150;
constexpr uintptr_t kOffPyGILStateRelease = 0x119c31e8;
constexpr uintptr_t kOffPyImportAddModule = 0x11943a40;
constexpr uintptr_t kOffPyModuleGetDict = 0x118c174c;
constexpr uintptr_t kOffPyListNew = 0x118b0080;
constexpr uintptr_t kOffRObject = 0x119bdd64;
constexpr uintptr_t kOffPyEvalEvalCode = 0x1191ef08;
constexpr uintptr_t kOffPyErrFetch = 0x1193c31c;

using PyIsInitializedFn = int (*)();
using PyGILStateEnsureFn = int (*)();
using PyGILStateReleaseFn = void (*)(int);
using PyImportAddModuleFn = void* (*)(const char*);
using PyModuleGetDictFn = void* (*)(void*);
using PyListNewFn = void* (*)(long);
using PyRObjectFn = void* (*)(void*);
using PyEvalEvalCodeFn = void* (*)(void*, void*, void*);
using PyErrFetchFn = void (*)(void**, void**, void**);

struct Api {
    PyIsInitializedFn isInitialized = nullptr;
    PyGILStateEnsureFn gilEnsure = nullptr;
    PyGILStateReleaseFn gilRelease = nullptr;
    PyImportAddModuleFn importAddModule = nullptr;
    PyModuleGetDictFn moduleGetDict = nullptr;
    PyListNewFn listNew = nullptr;
    PyRObjectFn rObject = nullptr;
    PyEvalEvalCodeFn evalCode = nullptr;
    PyErrFetchFn errFetch = nullptr;
};

struct alignas(8) RFILE {
    void* fp;
    int error;
    int depth;
    void* str;
    char* ptr;
    char* end;
    void* strings;
    int version;
    int reserved;
    unsigned long long reserved2;
};

static_assert(offsetof(RFILE, fp) == 0, "RFILE.fp offset mismatch");
static_assert(offsetof(RFILE, error) == 8, "RFILE.error offset mismatch");
static_assert(offsetof(RFILE, depth) == 12, "RFILE.depth offset mismatch");
static_assert(offsetof(RFILE, str) == 16, "RFILE.str offset mismatch");
static_assert(offsetof(RFILE, ptr) == 24, "RFILE.ptr offset mismatch");
static_assert(offsetof(RFILE, end) == 32, "RFILE.end offset mismatch");
static_assert(offsetof(RFILE, strings) == 40, "RFILE.strings offset mismatch");
static_assert(offsetof(RFILE, version) == 48, "RFILE.version offset mismatch");

void writeStatus(const char* text) {
    if (text == nullptr) return;
    FILE* f = fopen(kBridgeStatusPath, "w");
    if (f == nullptr) return;
    fputs(text, f);
    fclose(f);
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

Api makeApi(uintptr_t base) {
    Api api;
    api.isInitialized = reinterpret_cast<PyIsInitializedFn>(base + kOffPyIsInitialized);
    api.gilEnsure = reinterpret_cast<PyGILStateEnsureFn>(base + kOffPyGILStateEnsure);
    api.gilRelease = reinterpret_cast<PyGILStateReleaseFn>(base + kOffPyGILStateRelease);
    api.importAddModule = reinterpret_cast<PyImportAddModuleFn>(base + kOffPyImportAddModule);
    api.moduleGetDict = reinterpret_cast<PyModuleGetDictFn>(base + kOffPyModuleGetDict);
    api.listNew = reinterpret_cast<PyListNewFn>(base + kOffPyListNew);
    api.rObject = reinterpret_cast<PyRObjectFn>(base + kOffRObject);
    api.evalCode = reinterpret_cast<PyEvalEvalCodeFn>(base + kOffPyEvalEvalCode);
    api.errFetch = reinterpret_cast<PyErrFetchFn>(base + kOffPyErrFetch);
    return api;
}

void clearErrors(const Api& api) {
    void* type = nullptr;
    void* value = nullptr;
    void* traceback = nullptr;
    api.errFetch(&type, &value, &traceback);
}

// Loads the embedded code object once. The GIL must be held by the caller.
void* loadCode(const Api& api, char* blob, unsigned int blobSize, void*& stringsList) {
    clearErrors(api);
    void* module = api.importAddModule("__main__");
    if (module != nullptr) {
        (void)api.moduleGetDict(module);
    }
    stringsList = api.listNew(0);
    if (stringsList == nullptr) {
        clearErrors(api);
        return nullptr;
    }
    RFILE rf{};
    rf.fp = nullptr;
    rf.depth = 1;
    rf.str = nullptr;
    rf.ptr = blob;
    rf.end = blob + blobSize;
    rf.strings = stringsList;
    rf.version = 0;
    void* code = api.rObject(reinterpret_cast<void*>(&rf));
    if (code == nullptr) {
        clearErrors(api);
    }
    return code;
}

void runBridge() {
    const std::chrono::milliseconds kPoll(200);

    uintptr_t base = 0;
    while (base == 0) {
        base = findMinecraftBase();
        if (base == 0) std::this_thread::sleep_for(kPoll);
    }
    __android_log_print(ANDROID_LOG_INFO, kTag, "python bridge: minecraft base=0x%llx",
                        (unsigned long long)base);
    writeStatus("waiting-python");

    const Api api = makeApi(base);
    while (api.isInitialized() == 0) {
        std::this_thread::sleep_for(kPoll);
    }

    unlink(kRadarPath);
    unlink(kRadarTmpPath);
    writeStatus("loading-code");
    __android_log_print(ANDROID_LOG_INFO, kTag, "python bridge: python initialized");

    std::vector<unsigned char> radarBlob(kNkRadarBlob, kNkRadarBlob + kNkRadarBlobSize);
    std::vector<unsigned char> qsecBlob(kNkQsecBlob, kNkQsecBlob + kNkQsecBlobSize);
    void* radarStrings = nullptr;
    void* qsecStrings = nullptr;

    auto loadOne = [&](std::vector<unsigned char>& blob, void*& strings, const char* label) {
        for (;;) {
            const int gil = api.gilEnsure();
            void* code = loadCode(api, reinterpret_cast<char*>(blob.data()),
                                  (unsigned int)blob.size(), strings);
            api.gilRelease(gil);
            if (code != nullptr) return code;
            writeStatus(label);
            std::this_thread::sleep_for(std::chrono::seconds(2));
        }
    };

    void* qsecCode = loadOne(qsecBlob, qsecStrings, "loading-qsec-retry");
    void* radarCode = loadOne(radarBlob, radarStrings, "loading-radar-retry");
    writeStatus("code-loaded");
    __android_log_print(ANDROID_LOG_INFO, kTag, "python bridge: qsec and radar code loaded");

    bool radarStarted = false;
    int iteration = 0;
    for (;;) {
        const int gil = api.gilEnsure();
        void* module = api.importAddModule("__main__");
        void* dict = module != nullptr ? api.moduleGetDict(module) : nullptr;
        if (dict != nullptr) {
            clearErrors(api);
            void* qsecResult = api.evalCode(qsecCode, dict, dict);
            if (qsecResult == nullptr) clearErrors(api);
            if (!radarStarted) {
                clearErrors(api);
                void* radarResult = api.evalCode(radarCode, dict, dict);
                if (radarResult == nullptr) clearErrors(api);
            }
        } else {
            clearErrors(api);
        }
        api.gilRelease(gil);

        if (!radarStarted && access(kRadarPath, F_OK) == 0) {
            radarStarted = true;
            writeStatus("running");
            __android_log_print(ANDROID_LOG_INFO, kTag, "python bridge: radar started");
        }
        const int waitMs = iteration < 50 ? 200 : 1000;
        std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));
        ++iteration;
    }
}

}  // namespace

void pythonBridgeStart() {
    static std::once_flag once;
    std::call_once(once, [] { std::thread(runBridge).detach(); });
}

}  // namespace nk
