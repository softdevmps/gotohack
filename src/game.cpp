#include "game.h"
#include "stealth.h"
#include "log.h"
#include <algorithm>

static float Now() {
    static LARGE_INTEGER freq = {};
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (float)t.QuadPart / (float)freq.QuadPart;
}

// ── Init ──

bool GameReader::Init() {
    base = (uintptr_t)GetModuleHandleA(XS("DeltaForceClient-Win64-Shipping.exe").c_str());
    if (!base) return false;
    pool = base + off::FNAMEPOOL;
    return true;
}

// ── FName resolution ──

std::string GameReader::ResolveFName(uint32_t nid) {
    if (nid == 0) return "None";
    uint32_t bi = nid >> off::FNAME_BLOCK_BITS;
    uint32_t bo = nid & ((1u << off::FNAME_BLOCK_BITS) - 1);
    uintptr_t bp = R64(pool + off::FNAME_BLOCK_TABLE + bi * 8);
    if (!IsValid(bp)) return "";
    uintptr_t ea = bp + bo * off::FNAME_ENTRY_STRIDE;
    uint16_t hdr = R16(ea);
    uint16_t sl = (hdr >> off::FNAME_LENGTH_SHIFT) & off::FNAME_LENGTH_MASK;
    if (sl == 0 || sl > 256) return "";
    char raw[256];
    if (!ReadBytes(ea + off::FNAME_TEXT_OFFSET, raw, sl)) return "";
    uint8_t k = FNameXorKey(sl);
    for (uint16_t i = 0; i < sl; i++) raw[i] ^= k;
    for (uint16_t i = 0; i < sl; i++)
        if (raw[i] < ' ' || raw[i] > '~') return "";
    return std::string(raw, sl);
}

std::string GameReader::ObjName(uintptr_t obj) {
    return ResolveFName(R32(obj + off::UOBJECT_NAME));
}

std::string GameReader::ClassName(uintptr_t obj) {
    uintptr_t cls = R64(obj + off::UOBJECT_CLASS);
    return IsValid(cls) ? ObjName(cls) : "";
}

std::wstring GameReader::ReadFString(uintptr_t addr) {
    uintptr_t p = R64(addr);
    int32_t c = (int32_t)R32(addr + 8);
    if (c <= 0 || c > 512 || !IsValid(p)) return L"";
    wchar_t buf[256] = {};
    int n = (c < 256) ? c : 255;
    if (!ReadBytes(p, buf, n * 2)) return L"";
    return std::wstring(buf);
}

bool GameReader::IsUObject(uintptr_t p) {
    if (!IsValid(p)) return false;
    uintptr_t vt = R64(p);
    return vt >= base && vt < base + 0x80000000;
}

// ── GObjects scan ──

std::vector<uintptr_t> GameReader::FindGObjects(const char* cls_contains, bool no_cdo) {
    uintptr_t gp = base + off::GOBJECTS;
    uintptr_t chunkArray = R64(gp);
    if (!IsValid(chunkArray)) return {};

    static bool diag_done = false;
    if (!diag_done) {
        diag_done = true;
        Log("GObjects diag: gp=0x%llx chunkArray=0x%llx", (unsigned long long)gp, (unsigned long long)chunkArray);
        for (int d = 0; d <= 0x20; d += 4)
            Log("  gp+0x%x = 0x%08x", d, R32(gp + d));
        uint64_t v8 = R64(gp + 8);
        uint64_t v10 = R64(gp + 0x10);
        Log("  gp+0x8 (64bit) = 0x%llx", (unsigned long long)v8);
        Log("  gp+0x10 (64bit) = 0x%llx", (unsigned long long)v10);
    }

    int numChunks = 0;
    int gaps = 0;
    for (int c = 0; c < 256; c++) {
        uintptr_t cp = R64(chunkArray + (uintptr_t)c * 8);
        if (IsValid(cp)) { numChunks = c + 1; gaps = 0; }
        else if (numChunks > 0) { gaps++; if (gaps > 3) break; }
    }
    if (numChunks == 0) return {};

    constexpr uint32_t ITEMS_PER_CHUNK = 65536;
    constexpr uint32_t MAX_TOTAL = 300000;
    uint32_t totalScanned = 0;

    std::vector<uintptr_t> results;
    cls_cache.clear();

    for (int ci = 0; ci < numChunks; ci++) {
        uintptr_t chunkPtr = R64(chunkArray + (uintptr_t)ci * 8);
        if (!IsValid(chunkPtr)) continue;

        constexpr uint32_t BATCH = 512;
        uint8_t buf[BATCH * off::GOBJECTS_STRIDE];
        uint32_t consecutive_null = 0;

        bool chunk_done = false;
        for (uint32_t start = 0; start < ITEMS_PER_CHUNK && !chunk_done; start += BATCH) {
            uint32_t n = ((ITEMS_PER_CHUNK - start) < BATCH) ? (ITEMS_PER_CHUNK - start) : BATCH;
            uint32_t bytes = n * off::GOBJECTS_STRIDE;
            if (!ReadBytes(chunkPtr + (uintptr_t)start * off::GOBJECTS_STRIDE, buf, bytes)) break;

            for (uint32_t j = 0; j < n; j++) {
                uintptr_t obj;
                memcpy(&obj, buf + j * off::GOBJECTS_STRIDE, 8);
                if (!IsValid(obj)) { consecutive_null++; if (consecutive_null > 2048) { chunk_done = true; break; } continue; }
                consecutive_null = 0;

                uintptr_t cls = R64(obj + off::UOBJECT_CLASS);
                if (!IsValid(cls)) continue;

                auto it = cls_cache.find(cls);
                if (it == cls_cache.end())
                    it = cls_cache.emplace(cls, ObjName(cls)).first;

                if (it->second.find(cls_contains) != std::string::npos) {
                    if (no_cdo) {
                        std::string on = ObjName(obj);
                        if (on.find(XS("Default__")) != std::string::npos) continue;
                    }
                    results.push_back(obj);
                }
            }
            totalScanned += n;
            if (totalScanned >= MAX_TOTAL) { chunk_done = true; break; }
        }
        if (totalScanned >= MAX_TOTAL) break;
    }
    return results;
}

// ── Chain traversal ──

void GameReader::FindGISC() {
    auto res = FindGObjects(XS("GameInstanceSingletonCollection").c_str());
    gisc = res.empty() ? 0 : res[0];
}

void GameReader::WalkChain() {
    bool gisc_ok = false;
    if (gisc) {
        uintptr_t gi = R64(gisc + off::GISC_TO_GI);
        if (IsUObject(gi)) {
            uintptr_t la = R64(gi + off::GI_TO_LP_ARRAY);
            int32_t lc = (int32_t)R32(gi + off::GI_TO_LP_ARRAY + 8);
            if (IsValid(la) && lc >= 1) {
                uintptr_t lp = R64(la);
                if (IsUObject(lp)) {
                    uintptr_t pc = R64(lp + off::LP_TO_PC);
                    if (IsUObject(pc)) {
                        local_pc   = pc;
                        local_pawn = R64(pc + off::PC_TO_PAWN);
                        local_ps   = R64(pc + off::PC_TO_PS);
                        gisc_ok = true;
                    }
                }
            }
        }
    }
    if (gisc_ok) return;

    auto pcs = FindGObjects(XS("PlayerController").c_str());
    for (auto pc : pcs) {
        std::string cn = ClassName(pc);
        if (cn.find(XS("PlayerController")) == std::string::npos) continue;
        if (cn.find(XS("Spectator")) != std::string::npos) continue;
        uintptr_t ps = R64(pc + off::PC_TO_PS);
        if (!IsUObject(ps)) continue;
        local_pc   = pc;
        local_pawn = R64(pc + off::PC_TO_PAWN);
        local_ps   = ps;
        Log("WalkChain: PC fallback 0x%llX cls=%s", pc, cn.c_str());
        return;
    }
    Log("WalkChain: no PC found");
}

void GameReader::FindGameState() {
    gs = 0;
    auto cands = FindGObjects(XS("GameState").c_str());
    for (auto c : cands) {
        std::string cn = ClassName(c);
        if (cn.find(XS("Component")) != std::string::npos) continue;
        if (cn.find(XS("SafeHouse")) != std::string::npos) continue;
        for (uint32_t off_pa = 0x370; off_pa <= 0x3b0; off_pa += 8) {
            uintptr_t pp = R64(c + off_pa);
            int32_t pc = (int32_t)R32(c + off_pa + 8);
            if (!IsValid(pp) || pc < 2 || pc > 200) continue;
            for (int i = 0; i < pc; i++) {
                if (R64(pp + (uintptr_t)i * 8) == local_ps) {
                    gs = c;
                    Log("FindGameState: 0x%llX players=%d off=0x%X", c, pc, off_pa);
                    return;
                }
            }
        }
    }
    Log("FindGameState: not found (cands=%d)", (int)cands.size());
}

// ── Level-based discovery (Dec 2026 — gameplay actors hidden from GObjects) ──

void GameReader::FindLevel() {
    level = 0;

    if (IsUObject(local_pawn)) {
        uintptr_t lvl = R64(local_pawn + off::ACTOR_LEVEL);
        if (IsValid(lvl)) {
            uintptr_t ap = R64(lvl + off::LEVEL_ACTORS);
            int32_t ac = (int32_t)R32(lvl + off::LEVEL_ACTORS + 8);
            if (IsValid(ap) && ac > 10 && ac < 10000) {
                level = lvl;
                Log("FindLevel: from pawn 0x%llX actors=%d", lvl, ac);
                return;
            }
        }
    }

    std::string comp_queries[] = {XS("SOLCharacterEquip"), XS("CharacterAudio"), XS("InventoryManager")};
    for (auto& name : comp_queries) {
        auto comps = FindGObjects(name.c_str());
        for (auto comp : comps) {
            uintptr_t character = R64(comp + off::UOBJECT_OUTER);
            if (!IsUObject(character)) continue;
            uintptr_t lvl = R64(character + off::ACTOR_LEVEL);
            if (!IsValid(lvl)) continue;
            uintptr_t ap = R64(lvl + off::LEVEL_ACTORS);
            int32_t ac = (int32_t)R32(lvl + off::LEVEL_ACTORS + 8);
            if (IsValid(ap) && ac > 10 && ac < 10000) {
                level = lvl;
                Log("FindLevel: from %s comp outer 0x%llX actors=%d", name.c_str(), lvl, ac);
                return;
            }
        }
    }
    Log("FindLevel: not found");
}

void GameReader::FindGameStateFromLevel() {
    gs = 0;
    if (!level) return;

    uintptr_t ap = R64(level + off::LEVEL_ACTORS);
    int32_t count = (int32_t)R32(level + off::LEVEL_ACTORS + 8);
    if (!IsValid(ap) || count < 1 || count > 10000) return;

    constexpr int BATCH = 512;
    for (int start = 0; start < count; start += BATCH) {
        int n = ((count - start) < BATCH) ? (count - start) : BATCH;
        uint8_t buf[BATCH * 8];
        if (!ReadBytes(ap + (uintptr_t)start * 8, buf, n * 8)) break;

        for (int j = 0; j < n; j++) {
            uintptr_t actor;
            memcpy(&actor, buf + j * 8, 8);
            if (!IsUObject(actor)) continue;

            std::string cn = ClassName(actor);
            if (cn.find(XS("GameState")) == std::string::npos) continue;
            if (cn.find(XS("Component")) != std::string::npos) continue;

            uintptr_t pp = R64(actor + off::GS_PLAYERARRAY);
            int32_t pc = (int32_t)R32(actor + off::GS_PLAYERARRAY + 8);
            if (IsValid(pp) && pc >= 2 && pc <= 200) {
                gs = actor;
                Log("FindGameStateFromLevel: 0x%llX cls=%s players=%d", actor, cn.c_str(), pc);
                return;
            }
        }
    }
    Log("FindGameStateFromLevel: not found (%d actors)", count);
}

void GameReader::FindCameraManagerFromLevel() {
    cam_mgr = 0;
    if (!level) return;

    uintptr_t ap = R64(level + off::LEVEL_ACTORS);
    int32_t count = (int32_t)R32(level + off::LEVEL_ACTORS + 8);
    if (!IsValid(ap) || count < 1 || count > 10000) return;

    constexpr int BATCH = 512;
    for (int start = 0; start < count; start += BATCH) {
        int n = ((count - start) < BATCH) ? (count - start) : BATCH;
        uint8_t buf[BATCH * 8];
        if (!ReadBytes(ap + (uintptr_t)start * 8, buf, n * 8)) break;

        for (int j = 0; j < n; j++) {
            uintptr_t actor;
            memcpy(&actor, buf + j * 8, 8);
            if (!IsUObject(actor)) continue;

            std::string cn = ClassName(actor);
            if (cn.find(XS("PlayerCameraManager")) == std::string::npos) continue;

            float px = RF(actor + off::CACHE_POV);
            float py = RF(actor + off::CACHE_POV + 4);
            float pz = RF(actor + off::CACHE_POV + 8);
            if (std::isfinite(px) && std::isfinite(py) && std::isfinite(pz) &&
                (fabsf(px) > 100 || fabsf(py) > 100 || fabsf(pz) > 100)) {
                cam_mgr = actor;
                Log("FindCameraManagerFromLevel: 0x%llX", actor);
                return;
            }
        }
    }
    Log("FindCameraManagerFromLevel: not found (%d actors)", count);
}

void GameReader::FindCameraManager() {
    cam_mgr = 0;
    auto cams = FindGObjects(XS("CameraManager").c_str());
    for (auto cam : cams) {
        std::string cn = ClassName(cam);
        if (cn.find(XS("PlayerCameraManager")) == std::string::npos) continue;
        float px = RF(cam + off::CACHE_POV);
        float py = RF(cam + off::CACHE_POV + 4);
        float pz = RF(cam + off::CACHE_POV + 8);
        if (std::isfinite(px) && std::isfinite(py) && std::isfinite(pz) &&
            (fabsf(px) > 100 || fabsf(py) > 100 || fabsf(pz) > 100)) {
            cam_mgr = cam;
            return;
        }
    }
}

uintptr_t GameReader::FindPawn(uintptr_t ps) {
    for (uint32_t off_v : off::PS_PAWN_CANDIDATES) {
        uintptr_t v = R64(ps + off_v);
        if (!IsUObject(v)) continue;
        if (R64(v + off::PAWN_TO_PS) != ps) continue;
        std::string cn = ClassName(v);
        if (cn.find(XS("Char")) != std::string::npos || cn.find(XS("Pawn")) != std::string::npos)
            return v;
    }
    for (uint32_t s = off::PS_PAWN_SCAN_START; s < off::PS_PAWN_SCAN_END; s += 8) {
        uintptr_t v = R64(ps + s);
        if (!IsUObject(v)) continue;
        if (R64(v + off::PAWN_TO_PS) != ps) continue;
        std::string cn = ClassName(v);
        if (cn.find(XS("Char")) == std::string::npos && cn.find(XS("Pawn")) == std::string::npos)
            continue;
        if (ObjName(v).find(XS("Default__")) != std::string::npos) continue;
        return v;
    }
    return 0;
}

void GameReader::FindMeshForPawn(uintptr_t pawn) {
    auto cached = mesh_cache.find(pawn);
    if (cached != mesh_cache.end()) {
        if (IsUObject(cached->second) && R64(cached->second + off::UOBJECT_OUTER) == pawn)
            return;
        mesh_cache.erase(cached);
    }
    uint8_t dump[0x800];
    if (!ReadBytes(pawn, dump, sizeof(dump))) return;
    for (uint32_t off_v = 0; off_v + 7 < sizeof(dump); off_v += 8) {
        uintptr_t ptr;
        memcpy(&ptr, dump + off_v, 8);
        if (!IsUObject(ptr)) continue;
        if (R64(ptr + off::UOBJECT_OUTER) != pawn) continue;
        std::string cn = ClassName(ptr);
        if (cn.find(XS("DFMSkeletalMesh")) == std::string::npos) continue;
        std::string on = ObjName(ptr);
        if (on.find(XS("CharacterMesh0")) != std::string::npos) {
            mesh_cache[pawn] = ptr;
            return;
        }
    }
}

void GameReader::ScanMeshesGObjects() {
    std::set<uintptr_t> pawn_set;
    for (auto& p : players) if (p.pawn) pawn_set.insert(p.pawn);
    if (pawn_set.empty()) return;

    auto meshes = FindGObjects(XS("DFMSkeletalMesh").c_str(), true);
    int found = 0;
    for (auto m : meshes) {
        std::string on = ObjName(m);
        if (on.find(XS("CharacterMesh0")) == std::string::npos) continue;
        uintptr_t outer = R64(m + off::UOBJECT_OUTER);
        if (pawn_set.count(outer)) {
            mesh_cache[outer] = m;
            found++;
        }
    }
    static int mesh_scan_count = 0;
    if (mesh_scan_count < 5)
        Log("ScanMeshesGObjects: scanned %d objects, matched %d pawns", (int)meshes.size(), found);
    mesh_scan_count++;
}

// ── Scanning ──

void GameReader::ScanPlayers() {
    if (!gs) return;
    float now = Now();
    uintptr_t pp = R64(gs + off::GS_PLAYERARRAY);
    int32_t count = (int32_t)R32(gs + off::GS_PLAYERARRAY + 8);
    if (!IsValid(pp) || count < 2 || count > 200) return;

    for (int i = 0; i < count; i++) {
        uintptr_t ps = R64(pp + (uintptr_t)i * 8);
        if (!IsUObject(ps)) continue;

        auto it = persistent_players.find(ps);
        if (it != persistent_players.end()) {
            it->second.last_seen = now;
            it->second.is_local = (ps == local_ps);
            it->second.team = (int)R32(ps + off::PS_TEAM);
            uintptr_t new_pawn = FindPawn(ps);
            if (new_pawn) {
                it->second.pawn = new_pawn;
                FindMeshForPawn(new_pawn);
                auto mit = mesh_cache.find(new_pawn);
                if (mit != mesh_cache.end()) it->second.mesh = mit->second;
            }
        } else {
            PlayerData p;
            p.ps = ps;
            p.is_local = (ps == local_ps);
            p.last_seen = now;
            p.name = ReadFString(ps + off::PS_NAME);
            if (p.name.empty()) p.name = ReadFString(ps + off::PS_NAME2);
            if (p.name.empty()) p.name = L"???";
            p.team = (int)R32(ps + off::PS_TEAM);
            p.pawn = FindPawn(ps);
            if (p.pawn) FindMeshForPawn(p.pawn);
            auto mit = mesh_cache.find(p.pawn);
            if (mit != mesh_cache.end()) p.mesh = mit->second;
            persistent_players[ps] = std::move(p);
        }
    }

    for (auto it = persistent_players.begin(); it != persistent_players.end(); ) {
        if (now - it->second.last_seen > 15.0f)
            it = persistent_players.erase(it);
        else
            ++it;
    }

    players.clear();
    for (auto& kv : persistent_players)
        players.push_back(kv.second);
}

void GameReader::RefreshPlayers() {
    if (!gs || !IsUObject(gs)) return;
    float now = Now();
    uintptr_t pp = R64(gs + off::GS_PLAYERARRAY);
    int32_t count = (int32_t)R32(gs + off::GS_PLAYERARRAY + 8);
    if (!IsValid(pp) || count < 2 || count > 200) return;

    for (int i = 0; i < count; i++) {
        uintptr_t ps = R64(pp + (uintptr_t)i * 8);
        if (!IsUObject(ps)) continue;

        auto it = persistent_players.find(ps);
        if (it != persistent_players.end()) {
            it->second.last_seen = now;
            it->second.is_local = (ps == local_ps);
        } else {
            PlayerData p;
            p.ps = ps;
            p.is_local = (ps == local_ps);
            p.last_seen = now;
            p.name = ReadFString(ps + off::PS_NAME);
            if (p.name.empty()) p.name = ReadFString(ps + off::PS_NAME2);
            if (p.name.empty()) p.name = L"???";
            p.team = (int)R32(ps + off::PS_TEAM);
            persistent_players[ps] = std::move(p);
        }
    }

    for (auto& kv : persistent_players) {
        auto& p = kv.second;
        if (p.pawn && (!IsUObject(p.pawn) || R64(p.pawn + off::PAWN_TO_PS) != p.ps)) {
            if (IsUObject(p.pawn)) {
                p.stale_pawn = p.pawn;
                p.stale_mesh = p.mesh;
            }
            p.pawn = 0;
            p.mesh = 0;
        }
        if (!p.pawn) {
            p.pawn = FindPawn(p.ps);
            if (p.pawn) {
                FindMeshForPawn(p.pawn);
                auto mit = mesh_cache.find(p.pawn);
                if (mit != mesh_cache.end()) p.mesh = mit->second;
                p.stale_pawn = 0;
                p.stale_mesh = 0;
            }
        }
        if (p.pawn && p.mesh) {
            if (!IsUObject(p.mesh) || R64(p.mesh + off::UOBJECT_OUTER) != p.pawn) {
                mesh_cache.erase(p.pawn);
                p.mesh = 0;
            }
        }
        if (p.pawn && !p.mesh) {
            FindMeshForPawn(p.pawn);
            auto mit = mesh_cache.find(p.pawn);
            if (mit != mesh_cache.end()) p.mesh = mit->second;
        }
        if (p.stale_pawn && !IsUObject(p.stale_pawn)) {
            p.stale_pawn = 0;
            p.stale_mesh = 0;
        }
    }

    for (auto it = persistent_players.begin(); it != persistent_players.end(); ) {
        if (now - it->second.last_seen > 15.0f)
            it = persistent_players.erase(it);
        else
            ++it;
    }

    players.clear();
    for (auto& kv : persistent_players)
        players.push_back(kv.second);
}

// ── Full scan ──

void GameReader::FullScan() {
    last_full_scan = Now();

    FindGISC();
    WalkChain();
    if (!IsUObject(local_pc)) {
        players.clear();
        persistent_players.clear();
        camera_ok = false;
        return;
    }

    FindLevel();
    if (level) {
        FindGameStateFromLevel();
        if (!gs)
            FindGameState();
    } else {
        FindGameState();
    }

    if (!gs) {
        players.clear();
        persistent_players.clear();
        camera_ok = false;
        return;
    }
    if (gs != prev_gs) {
        Log("Match transition (gs 0x%llx -> 0x%llx), resetting",
            (unsigned long long)prev_gs, (unsigned long long)gs);
        persistent_players.clear();
        mesh_cache.clear();
        tea_key_cache.clear();
        prev_gs = gs;
    }
    ScanPlayers();
    ScanMeshesGObjects();

    if (level)
        FindCameraManagerFromLevel();
    if (!cam_mgr)
        FindCameraManager();

    UpdateVitals();
    UpdateEquipment();
    last_full_scan = Now();
    last_vitals = Now();
    last_equip = Now();
}

// ── TEA key derivation ──

uint64_t GameReader::ContextKey(uintptr_t context) {
    if (!IsValid(context)) return 0;
    uint8_t type = R8(context + off::CONTEXT_TYPE);

    if (type == 2) {
        uintptr_t table = R64(context);
        if (!IsValid(table)) return 0;
        uintptr_t getter = R64(table + off::CONTEXT_TABLE_SLOT);
        if (!IsValid(getter)) return 0;
        uint8_t code[5];
        if (!ReadBytes(getter, code, 5)) return 0;
        const uint8_t expected[] = {0x48, 0x8b, 0x41, 0x10, 0xc3};
        if (memcmp(code, expected, 5) != 0) return 0;
        return R64(context + off::CONTEXT_HEADER);
    }

    if (type != 0) return 0;

    uintptr_t pointer = R64(context + off::CONTEXT_HEADER);
    uint32_t count = R32(context + off::CONTEXT_HEADER + 8);
    if (count < 1 || count > 256 || !IsValid(pointer)) return 0;

    uint64_t node_data[2];
    if (!ReadBytes(pointer, node_data, 16)) return 0;
    uint64_t key = node_data[0];
    uintptr_t current = pointer;

    for (uint32_t i = 1; i < count; i++) {
        uint64_t next_data[2];
        if (!ReadBytes(current, next_data, 16)) return 0;
        uintptr_t following = (uintptr_t)next_data[1];
        if (!IsValid(following)) return 0;

        uint64_t cur_data[2];
        if (!ReadBytes(following, cur_data, 16)) return 0;
        uint32_t a = (uint32_t)(cur_data[0] & 0xFFFFFFFF);
        uint32_t b = (uint32_t)(cur_data[0] >> 32);
        key = RotL64(key ^ (uint64_t)b, -(int)(a + i)) - (uint64_t)a;
        current = following;
    }
    return key;
}

uint64_t GameReader::DeriveTeaKey(const uint8_t* descriptor) {
    if (!(descriptor[3] & 1)) return 0;
    uint16_t index;
    memcpy(&index, descriptor, 2);
    uint32_t mgr_idx = index >> 13;
    uintptr_t manager = base + off::MANAGER_RVA + mgr_idx * off::MANAGER_STRIDE;
    uint8_t mode = R8(manager + off::MANAGER_MODE);
    if (mode != 0 && mode != 1) return 0;
    uintptr_t context = R64(manager + off::MANAGER_CONTEXT);
    uint64_t key = ContextKey(context);
    if (R64(manager + off::MANAGER_CONTEXT) != context) return 0;
    return key;
}


// ── Camera ──

void GameReader::UpdateCamera() {
    camera_ok = false;
    if (!cam_mgr || !IsUObject(cam_mgr)) {
        if (level) FindCameraManagerFromLevel();
        if (!cam_mgr) FindCameraManager();
        if (!cam_mgr) return;
    }
    uintptr_t pov = cam_mgr + off::CACHE_POV;

    float px = RF(pov), py = RF(pov + 4), pz = RF(pov + 8);
    float pitch = RF(pov + off::CACHE_ROTATION);
    float yaw   = RF(pov + off::CACHE_ROTATION + 4);
    float roll  = RF(pov + off::CACHE_ROTATION + 8);
    float f     = RF(pov + off::CACHE_FOV);

    if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz)) return;
    if (!std::isfinite(pitch) || !std::isfinite(yaw) || !std::isfinite(roll)) return;
    if (fabsf(pitch) > 360 || fabsf(yaw) > 360 || fabsf(roll) > 360) return;
    if (!std::isfinite(f) || f < 0.1f || f > 179.0f) return;

    auto wrap = [](float v) { return fmodf(v + 180.0f + 360.0f, 360.0f) - 180.0f; };
    cam_pos = {px, py, pz};
    cam_rot = {wrap(pitch), wrap(yaw), wrap(roll)};
    fov = f;
    camera_ok = (fabsf(px) > 100 || fabsf(py) > 100 || fabsf(pz) > 100);
}

// ── Positions (direct read from mesh CTW, TEA-encrypted) ──

Vec3 GameReader::ReadPosition(uintptr_t component) {
    uint8_t desc[4];
    if (!ReadBytes(component + off::WORLD_DESCRIPTOR, desc, 4)) return {};
    bool encrypted = desc[3] & 1;

    uint8_t ctw[32];
    if (!ReadBytes(component + off::CTW_OFFSET, ctw, 32)) return {};

    float qr[4];
    memcpy(qr, ctw, 16);
    float rn = sqrtf(qr[0]*qr[0] + qr[1]*qr[1] + qr[2]*qr[2] + qr[3]*qr[3]);
    if (rn < 0.8f || rn > 1.2f) return {};

    float x, y, z;
    if (encrypted) {
        uint64_t key = 0;
        for (int attempt = 0; attempt < 3 && !key; attempt++)
            key = DeriveTeaKey(desc);
        if (!key) return {};
        uint8_t block[8];
        memcpy(block, ctw + 16, 8);
        TeaDecryptXY(block, key);
        memcpy(&x, block, 4);
        memcpy(&y, block + 4, 4);
    } else {
        memcpy(&x, ctw + 16, 4);
        memcpy(&y, ctw + 20, 4);
    }
    memcpy(&z, ctw + 24, 4);

    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return {};
    if (fabsf(x) > 10000000.0f || fabsf(y) > 10000000.0f) return {};
    if (fabsf(x) < 500 && fabsf(y) < 500) return {};
    return {x, y, z};
}

static Vec3 ReadCapsulePosition(uintptr_t capsule) {
    float x = RF(capsule + 0x148);
    float y = RF(capsule + 0x14C);
    float z = RF(capsule + 0x150);
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return {};
    if (fabsf(x) > 1e7f || fabsf(y) > 1e7f) return {};
    if (fabsf(x) < 500 && fabsf(y) < 500) return {};
    return {x, y, z};
}

void GameReader::UpdatePositions() {
    for (auto& p : players) {
        if (p.is_local) continue;

        uintptr_t use_pawn = p.pawn ? p.pawn : p.stale_pawn;
        if (!use_pawn) continue;

        Vec3 pos = {};

        uintptr_t use_mesh = p.pawn ? p.mesh : p.stale_mesh;
        if (!use_mesh) {
            auto mit = mesh_cache.find(use_pawn);
            if (mit != mesh_cache.end()) use_mesh = mit->second;
        }
        if (use_mesh)
            pos = ReadPosition(use_mesh);

        if (pos.x == 0 && pos.y == 0 && pos.z == 0) {
            uintptr_t comp = R64(use_pawn + off::PAWN_CAPSULE);
            if (IsValid(comp))
                pos = ReadPosition(comp);
        }

        if (pos.x != 0 || pos.y != 0 || pos.z != 0) {
            p.position.x = pos.x;
            p.position.y = pos.y;
            if (fabsf(pos.z) < 50000.0f)
                p.position.z = pos.z;
        }
    }
}

// ── Bones ──

void GameReader::UpdateBones(PlayerData& p) {
    static int bone_diag = 0;
    bool do_diag = (bone_diag < 10);
    std::unordered_map<int, Vec3> new_bones;
    uintptr_t mesh = p.mesh ? p.mesh : p.stale_mesh;
    if (!mesh) {
        if (do_diag) Log("  BONE %s: no mesh", p.name.c_str());
        return;
    }

    uint8_t ctw_data[48];
    if (!ReadBytes(mesh + off::CTW_OFFSET, ctw_data, 48)) {
        if (do_diag) Log("  BONE %s: CTW read failed", p.name.c_str());
        return;
    }
    float qr[4];
    memcpy(qr, ctw_data, 16);
    float rn = sqrtf(qr[0]*qr[0] + qr[1]*qr[1] + qr[2]*qr[2] + qr[3]*qr[3]);
    bool has_rot = (rn > 0.8f && rn < 1.2f);

    float ctw_scale[3] = {1,1,1};
    float sc[3];
    memcpy(sc, ctw_data + 32, 12);
    if (fabsf(sc[0]) > 0.01f && fabsf(sc[0]) < 100 &&
        fabsf(sc[1]) > 0.01f && fabsf(sc[1]) < 100 &&
        fabsf(sc[2]) > 0.01f && fabsf(sc[2]) < 100) {
        ctw_scale[0] = sc[0]; ctw_scale[1] = sc[1]; ctw_scale[2] = sc[2];
    }

    for (int buf_idx = 0; buf_idx < 2; buf_idx++) {
        uint32_t buf_off = buf_idx == 0 ? off::BONE_BUF_A : off::BONE_BUF_B;
        uintptr_t buf_ptr = R64(mesh + buf_off);
        if (buf_ptr < 0x10000 || buf_ptr > 0x800000000000) {
            if (do_diag) Log("  BONE %s: buf%d ptr=0x%llx INVALID", p.name.c_str(), buf_idx, buf_ptr);
            continue;
        }

        constexpr int RAW_SIZE = off::MAX_BONES * off::BONE_STRIDE;
        uint8_t raw[RAW_SIZE];
        if (!ReadBytes(buf_ptr, raw, RAW_SIZE)) {
            if (do_diag) Log("  BONE %s: buf%d read FAILED ptr=0x%llx", p.name.c_str(), buf_idx, buf_ptr);
            continue;
        }

        if (do_diag) {
            int nonzero = 0;
            for (int i = 0; i < RAW_SIZE; i++) if (raw[i] != 0) nonzero++;
            float b1_qx, b1_px, b1_py;
            memcpy(&b1_qx, raw + off::BONE_STRIDE, 4);
            memcpy(&b1_px, raw + off::BONE_STRIDE + 16, 4);
            memcpy(&b1_py, raw + off::BONE_STRIDE + 20, 4);
            Log("  BONE %s: buf%d ptr=0x%llx nonzero=%d/%d bone1_q0=%.3f bone1_xy=(%.1f,%.1f) rot_ok=%d rn=%.3f",
                p.name.c_str(), buf_idx, buf_ptr, nonzero, RAW_SIZE, b1_qx, b1_px, b1_py, has_rot?1:0, rn);
        }

        bool need_tea = false;
        for (int probe : {1, 4, 31}) {
            int o = probe * off::BONE_STRIDE + 16;
            float px, py;
            memcpy(&px, raw + o, 4);
            memcpy(&py, raw + o + 4, 4);
            if (std::isfinite(px) && std::isfinite(py) &&
                (fabsf(px) > 500 || fabsf(py) > 500)) {
                need_tea = true;
                break;
            }
        }

        uint8_t desc[4];
        if (!ReadBytes(mesh + off::WORLD_DESCRIPTOR, desc, 4)) continue;
        bool pos_encrypted = desc[3] & 1;

        uint64_t tea_key = 0;
        if (need_tea || pos_encrypted) {
            tea_key = DeriveTeaKey(desc);
            if (!tea_key) {
                auto cached = tea_key_cache.find(mesh);
                if (cached != tea_key_cache.end())
                    tea_key = cached->second;
            }
            if (need_tea && !tea_key) continue;
        }
        if (tea_key)
            tea_key_cache[mesh] = tea_key;

        Vec3 origin = p.position;
        {
            float ox, oy, oz;
            bool got_origin = false;
            if (tea_key) {
                uint8_t blk[8];
                memcpy(blk, ctw_data + 16, 8);
                TeaDecryptXY(blk, tea_key);
                memcpy(&ox, blk, 4);
                memcpy(&oy, blk + 4, 4);
                got_origin = true;
            } else if (!pos_encrypted) {
                memcpy(&ox, ctw_data + 16, 4);
                memcpy(&oy, ctw_data + 20, 4);
                got_origin = true;
            }
            if (got_origin) {
                memcpy(&oz, ctw_data + 24, 4);
                if (std::isfinite(ox) && std::isfinite(oy) && std::isfinite(oz) &&
                    fabsf(ox) < 10000000.0f && fabsf(oy) < 10000000.0f &&
                    !(fabsf(ox) < 500 && fabsf(oy) < 500))
                    origin = {ox, oy, oz};
            }
        }

        for (int i = 0; i < off::MAX_BONES; i++) {
            int o = i * off::BONE_STRIDE;
            float br[4];
            memcpy(br, raw + o, 16);
            float bn = sqrtf(br[0]*br[0] + br[1]*br[1] + br[2]*br[2] + br[3]*br[3]);
            if (bn < 0.8f || bn > 1.2f) continue;

            float bz;
            memcpy(&bz, raw + o + 24, 4);
            if (!std::isfinite(bz)) continue;

            float bx, by;
            if (need_tea && tea_key) {
                uint8_t blk[8];
                memcpy(blk, raw + o + 16, 8);
                TeaDecryptXY(blk, tea_key);
                memcpy(&bx, blk, 4);
                memcpy(&by, blk + 4, 4);
            } else {
                memcpy(&bx, raw + o + 16, 4);
                memcpy(&by, raw + o + 20, 4);
            }
            if (!std::isfinite(bx) || !std::isfinite(by)) continue;
            if (fabsf(bx) > 500 || fabsf(by) > 500) continue;

            float lx = bx * ctw_scale[0];
            float ly = by * ctw_scale[1];
            float lz = bz * ctw_scale[2];

            Vec3 w;
            if (has_rot)
                w = QuatRotate(qr, {lx, ly, lz});
            else
                w = {lx, ly, lz};

            new_bones[i] = {w.x + origin.x, w.y + origin.y, w.z + origin.z};
        }
        if (do_diag) Log("  BONE %s: buf%d got %d bones", p.name.c_str(), buf_idx, (int)new_bones.size());
        if (new_bones.size() >= 3) {
            p.bones = std::move(new_bones);
            if (do_diag) bone_diag++;
            return;
        }
        new_bones.clear();
    }

    if (do_diag) {
        Log("  BONE %s: FAILED all buffers, old_bones=%d", p.name.c_str(), (int)p.bones.size());
        bone_diag++;
    }
}

// ── Vitals ──

void GameReader::UpdateVitals() {
    for (auto& p : players) {
        if (!p.pawn) continue;

        // Health (tagged pointers — mask high bits)
        uintptr_t hc = R64(p.pawn + off::PAWN_HEALTH) & 0xFFFFFFFFFFFFULL;
        if (IsValid(hc)) {
            uintptr_t hs = R64(hc + off::HEALTH_SET) & 0xFFFFFFFFFFFFULL;
            if (IsValid(hs)) {
                float cur = RF(hs + off::HEALTH_CURRENT);
                float mx  = RF(hs + off::HEALTH_MAX);
                if (mx > 0 && mx < 10000 && cur >= 0) {
                    p.hp_cur = (std::min)(cur, mx);
                    p.hp_max = mx;
                }
            }
        }
        if (p.hp_max <= 0) p.hp_max = 100;

        // Dead / extracted
        p.is_dead = R8(p.pawn + off::DEAD_FIELD) != 0;
        if (p.ps) {
            uint8_t exit_state = R8(p.ps + off::EXIT_STATE_FIELD);
            p.is_extracted = (exit_state >= 1 && exit_state <= 5 && exit_state == off::ESCAPED_VALUE);
        }
    }
}

// ── Equipment ──

static const char* HeroName(uint64_t id) {
    switch (id) {
    case 88000000025: return "Vyron";
    case 88000000026: return "Hackclaw";
    case 88000000027: return "Stinger";
    case 88000000028: return "Luna";
    case 88000000029: return "Shepherd";
    case 88000000030: return "D-Wolf";
    case 88000000035: return "Uluru";
    case 88000000036: return "Toxik";
    case 88000000037: return "Sineva";
    case 88000000038: return "Nox";
    case 88000000039: return "Tempest";
    case 88000000040: return "Raptor";
    case 88000000041: return "Gizmo";
    case 88000000045: return "Vlinder";
    case 88000000046: return "Morse";
    case 88000000047: return "N-Two";
    case 88000000048: return "Desmoulins";
    case 88000000051: return "Rover";
    case 88000000052: return "Martelo";
    default: return "";
    }
}

int GameReader::TierFromItemId(uint64_t item_id) {
    if (item_id < 10000000000ULL || item_id >= 100000000000ULL) return 0;
    if (item_id / 1000000000ULL != 11) return 0;
    return (int)((item_id / 1000) % 10000);
}

void GameReader::UpdateEquipment() {
    for (auto& p : players) {
        if (!p.pawn) continue;

        // Armor tiers (tagged pointer for equipment component)
        uintptr_t ec_raw = R64(p.pawn + off::PAWN_EQUIPMENT);
        uintptr_t ec = ec_raw & 0xFFFFFFFFFFFFULL;
        if (IsValid(ec)) {
            p.helmet_tier = p.vest_tier = p.backpack_tier = 0;
            uintptr_t arr = R64(ec + off::EQUIP_ARRAY);
            int32_t cnt = (int32_t)R32(ec + off::EQUIP_ARRAY + 8);
            if (IsValid(arr) && cnt > 0 && cnt <= 64) {
                for (int i = 0; i < cnt; i++) {
                    uintptr_t entry = arr + (uintptr_t)i * off::EQUIP_STRIDE;
                    uint64_t iid = R64(entry + 0x0);
                    if (!iid) continue;
                    if (iid < 10000000000ULL || iid >= 100000000000ULL) continue;
                    if (iid / 1000000000ULL != 11) continue;
                    int part = (int)((iid / 10000000ULL) % 100);
                    int tier = (int)((iid / 1000) % 10000);
                    if (tier <= 0 || tier > 6) continue;
                    if (part == 1)  p.helmet_tier = tier;
                    if (part == 5)  p.vest_tier = tier;
                    if (part == 8)  p.backpack_tier = tier;
                }
            }
        }

        // Operator (from PlayerState)
        if (p.operator_name.empty() && p.ps) {
            uint64_t hero_id = R64(p.ps + off::HERO_ID_FIELD);
            if (hero_id) p.operator_name = HeroName(hero_id);
        }

        // Current weapon
        p.weapon_type.clear();
        uintptr_t weapon = R64(p.pawn + off::PAWN_WEAPON);
        if (IsUObject(weapon)) {
            std::string cn = ClassName(weapon);
            if (cn.find("WeaponModular") != std::string::npos) {
                p.weapon_type = (cn.find("RPG") != std::string::npos) ? "RPG" : "RIFLE";
            } else if (cn.find("WeaponSupport") != std::string::npos) {
                p.weapon_type = "LMG";
            } else if (cn.find("Melee") != std::string::npos || cn.find("Knife") != std::string::npos) {
                p.weapon_type = "MELEE";
            } else if (cn.find("Throw") != std::string::npos) {
                p.weapon_type = "NADE";
            } else if (cn.find("Sniper") != std::string::npos) {
                p.weapon_type = "SNIPER";
            } else if (cn.find("Shotgun") != std::string::npos) {
                p.weapon_type = "SHOTGUN";
            } else if (cn.find("Pistol") != std::string::npos || cn.find("SMG") != std::string::npos) {
                p.weapon_type = "SMG";
            } else if (cn.find("EmptyHand") == std::string::npos && !cn.empty()) {
                p.weapon_type = "GUN";
            }
        }
    }
}

// ── Per-frame update ──

void GameReader::Update() {
    float now = Now();
    static uint32_t frame_num = 0;
    frame_num++;

    float scan_interval = gs ? 10.0f : 3.0f;
    if (now - last_full_scan >= scan_interval) {
        FullScan();
        return;
    }
    if (!gs || !IsUObject(gs)) return;

    WalkChain();
    UpdateCamera();

    static float last_refresh = 0;
    if (now - last_refresh > 1.0f) {
        RefreshPlayers();
        last_refresh = now;
    }

    UpdatePositions();

    for (auto& p : players) {
        if (p.is_local) continue;
        if (p.is_dead || p.is_extracted) continue;
        if (p.position.x == 0 && p.position.y == 0 && p.position.z == 0) continue;
        if (!p.mesh && !p.stale_mesh) continue;
        float dx = p.position.x - cam_pos.x;
        float dy = p.position.y - cam_pos.y;
        float dist_sq = dx * dx + dy * dy;
        if (dist_sq > 60000.0f * 60000.0f) continue;
        if (dist_sq > 30000.0f * 30000.0f && (frame_num % 3) != 0) continue;
        UpdateBones(p);
    }

    if (now - last_vitals > 1.0f) {
        UpdateVitals();
        last_vitals = now;
    }
    if (now - last_equip > 5.0f) {
        UpdateEquipment();
        last_equip = now;
    }

    for (auto& p : players) {
        if (p.is_local) {
            local_team = p.team;
            continue;
        }
        auto it = persistent_players.find(p.ps);
        if (it == persistent_players.end()) continue;
        auto& pp = it->second;
        pp.hp_cur = p.hp_cur;
        pp.hp_max = p.hp_max;
        if (p.is_dead && p.hp_cur <= 1.0f)
            pp.is_dead = true;
        else if (!p.is_dead)
            pp.is_dead = false;
        if (p.is_extracted)
            pp.is_extracted = true;
        if (p.helmet_tier)          pp.helmet_tier = p.helmet_tier;
        if (p.vest_tier)            pp.vest_tier = p.vest_tier;
        if (p.backpack_tier)        pp.backpack_tier = p.backpack_tier;
        if (!p.weapon_type.empty()) pp.weapon_type = p.weapon_type;
        if (!p.operator_name.empty()) pp.operator_name = p.operator_name;
        bool pos_ok = (p.position.x != 0 || p.position.y != 0 || p.position.z != 0);
        if (pos_ok)
            pp.position = p.position;
        if (p.bones.size() >= 3)
            pp.bones = p.bones;
        pp.stale_pawn = p.stale_pawn;
        pp.stale_mesh = p.stale_mesh;
    }

    for (auto& p : players) {
        if (p.is_local) {
            local_team = p.team;
            break;
        }
    }
}
