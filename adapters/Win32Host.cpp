#include "../src/MaterialInternal.h"
#include <mutex>
#include <unordered_map>

namespace dk::material::detail {

namespace {
std::mutex g_registryMutex;
std::unordered_map<HWND, void*> g_activeHosts;
} // namespace

bool registerActiveHost(HWND hwnd, void* token) noexcept {
    if (!hwnd || !token) return false;
    try {
        std::lock_guard<std::mutex> lock(g_registryMutex);
        auto [it, inserted] = g_activeHosts.emplace(hwnd, token);
        if (!inserted && it->second != token) {
            return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

void unregisterActiveHost(HWND hwnd, void* token) noexcept {
    if (!hwnd) return;
    try {
        std::lock_guard<std::mutex> lock(g_registryMutex);
        auto it = g_activeHosts.find(hwnd);
        if (it != g_activeHosts.end() && it->second == token) {
            g_activeHosts.erase(it);
        }
    } catch (...) {
    }
}

bool hasActiveHost(HWND hwnd) noexcept {
    if (!hwnd) return false;
    try {
        std::lock_guard<std::mutex> lock(g_registryMutex);
        return g_activeHosts.find(hwnd) != g_activeHosts.end();
    } catch (...) {
        return false;
    }
}

} // namespace dk::material::detail
