#pragma once
#include "heal_common.h"
#include <psapi.h>
#include <cstring>

namespace heal {

struct Layout {
    uint32_t match;
    uint32_t yellow;
    uint32_t red;
    uint32_t blue;
    uint32_t blue_cap;
    uint32_t health_max;
    const char* name;
};

struct PlayerScan {
    uintptr_t slot = 0;
    Layout layout{};
    bool ok = false;
};

inline bool read_mem(HANDLE process, uintptr_t address, void* out, size_t size) {
    SIZE_T read = 0;
    return ReadProcessMemory(process, reinterpret_cast<LPCVOID>(address), out, size, &read) && read == size;
}

inline bool read_float(HANDLE process, uintptr_t address, float& out) {
    return read_mem(process, address, &out, sizeof(out));
}

inline bool write_float(HANDLE process, uintptr_t address, float value) {
    DWORD old = 0;
    if (!VirtualProtectEx(process, reinterpret_cast<LPVOID>(address), sizeof(value), PAGE_READWRITE, &old)) return false;
    SIZE_T written = 0;
    bool ok = WriteProcessMemory(process, reinterpret_cast<LPVOID>(address), &value, sizeof(value), &written) && written == sizeof(value);
    DWORD ignored = 0;
    VirtualProtectEx(process, reinterpret_cast<LPVOID>(address), sizeof(value), old, &ignored);
    return ok;
}

inline bool valid_player(HANDLE process, uintptr_t player, const Layout& layout) {
    if (player < 0x10000 || player > 0x00007FFFFFFFFFFFULL) return false;
    float yellow = 0.0f, red = 0.0f, blue = 0.0f, cap = 0.0f;
    if (!read_float(process, player + layout.yellow, yellow)) return false;
    if (!read_float(process, player + layout.red, red)) return false;
    if (!read_float(process, player + layout.blue, blue)) return false;
    if (!read_float(process, player + layout.blue_cap, cap)) return false;
    if (!std::isfinite(yellow) || yellow < 0.0f || yellow > 0.30f) return false;
    if (!std::isfinite(red) || red < 0.0f || red > 0.30f) return false;
    if (!std::isfinite(blue) || blue < 0.0f || blue > 1.05f) return false;
    if (!std::isfinite(cap) || cap < 0.0f || cap > 1.05f) return false;
    if (blue > cap + 0.05f) return false;
    if (layout.health_max != 0) {
        float max = 0.0f;
        if (!read_float(process, player + layout.health_max, max)) return false;
        if (!std::isfinite(max) || max < 0.245f || max > 0.255f) return false;
        if (red > max + 0.01f) return false;
    }
    return true;
}

inline bool pattern_match(const unsigned char* data, size_t offset, const unsigned char* pattern, const char* mask, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        if (mask[i] == '?') continue;
        if (data[offset + i] != pattern[i]) return false;
    }
    return true;
}

inline PlayerScan scan_player(HANDLE process, uintptr_t base, std::string& reason) {
    static const unsigned char pattern[] = {0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x8B, 0x80, 0, 0, 0, 0};
    static const char mask[] = "xxx????xx????";
    static const Layout layouts[] = {
        {0xD70, 0xD58, 0xD5C, 0xD74, 0xD78, 0x103C, "0.9.5.2g"},
        {0xE80, 0xE80, 0xE6C, 0xE84, 0xE88, 0, "0.9.5.2c"},
    };

    PlayerScan found{};
    bool ambiguous = false;

    MODULEINFO info{};
    if (!GetModuleInformation(process, reinterpret_cast<HMODULE>(base), &info, sizeof(info)) || info.SizeOfImage == 0) {
        reason = "GetModuleInformation failed";
        return found;
    }
    const uintptr_t end = base + info.SizeOfImage;
    if (end <= base) {
        reason = "invalid module range";
        return found;
    }

    uintptr_t address = base;
    while (address < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQueryEx(process, reinterpret_cast<LPCVOID>(address), &mbi, sizeof(mbi)) != sizeof(mbi)) break;
        uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= address) break;

        if (mbi.State == MEM_COMMIT && mbi.Type == MEM_IMAGE &&
            reinterpret_cast<uintptr_t>(mbi.AllocationBase) == base &&
            (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) {
            std::vector<unsigned char> buffer(mbi.RegionSize);
            SIZE_T read = 0;
            if (ReadProcessMemory(process, mbi.BaseAddress, buffer.data(), buffer.size(), &read) && read >= sizeof(pattern)) {
                for (size_t i = 0; i + sizeof(pattern) <= read; ++i) {
                    if (!pattern_match(buffer.data(), i, pattern, mask, sizeof(pattern))) continue;

                    uint32_t field = 0;
                    std::memcpy(&field, buffer.data() + i + 9, sizeof(field));
                    int32_t displacement = 0;
                    std::memcpy(&displacement, buffer.data() + i + 3, sizeof(displacement));
                    uintptr_t slot = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + i + 7 + static_cast<intptr_t>(displacement);
                    if (slot < base || slot + sizeof(uint64_t) > end) continue;

                    uint64_t player = 0;
                    if (!read_mem(process, slot, &player, sizeof(player)) || player == 0) continue;

                    for (const Layout& layout : layouts) {
                        if (field != layout.match) continue;
                        if (!valid_player(process, static_cast<uintptr_t>(player), layout)) continue;
                        if (found.ok && (found.slot != slot || std::strcmp(found.layout.name, layout.name) != 0)) {
                            ambiguous = true;
                        } else if (!found.ok) {
                            found.ok = true;
                            found.slot = slot;
                            found.layout = layout;
                        }
                    }
                }
            }
        }
        address = next;
    }

    if (ambiguous) {
        found.ok = false;
        reason = "more than one player candidate matched";
    } else if (!found.ok) {
        reason = "player pointer did not match a known layout";
    }
    return found;
}

} // namespace heal
