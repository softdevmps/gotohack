#pragma once
#include "core.h"
#include "offsets.h"
#include <vector>
#include <unordered_map>
#include <set>
#include <string>

// ── Skeleton topology ──

struct BoneConnection { int a, b; };

constexpr BoneConnection SKELETON[] = {
    {1,2},{2,3},{3,4},{4,30},{30,31},
    {4,33},{33,34},{34,35},{35,38},
    {4,5},{5,6},{6,7},{7,10},
    {1,58},{58,59},{59,60},
    {1,62},{62,63},{63,64},
};
constexpr int SKELETON_COUNT = sizeof(SKELETON) / sizeof(SKELETON[0]);
constexpr int HEAD_BONE = 31;

// ── Player data ──

struct PlayerData {
    uintptr_t ps       = 0;
    uintptr_t pawn     = 0;
    uintptr_t mesh     = 0;
    uintptr_t stale_pawn = 0;
    uintptr_t stale_mesh = 0;
    Vec3      position = {};
    int       team     = -1;
    float     hp_cur   = 0;
    float     hp_max   = 100;
    int       helmet_tier   = 0;
    int       vest_tier     = 0;
    int       backpack_tier = 0;
    std::string weapon_type;
    std::string operator_name;
    bool      is_local    = false;
    bool      is_dead     = false;
    bool      is_extracted = false;
    float     last_seen  = 0;
    std::wstring name;
    std::unordered_map<int, Vec3> bones;
};

// ── Game reader ──

class GameReader {
public:
    bool Init();
    void FullScan();
    void Update();

    Vec3  cam_pos     = {};
    Rot3  cam_rot     = {};
    float fov         = 90.0f;
    bool  camera_ok   = false;
    int   local_team  = -1;

    std::vector<PlayerData> players;
    uintptr_t local_pc   = 0;

private:
    uintptr_t base       = 0;
    uintptr_t pool       = 0;
    uintptr_t gisc       = 0;
    uintptr_t gs         = 0;
    uintptr_t level      = 0;
    uintptr_t local_ps   = 0;
    uintptr_t local_pawn = 0;
    uintptr_t cam_mgr    = 0;
    uintptr_t prev_gs    = 0;

    float last_full_scan = 0;
    float last_equip     = 0;
    float last_vitals    = 0;

    std::unordered_map<uintptr_t, PlayerData> persistent_players;
    std::unordered_map<uintptr_t, uintptr_t> mesh_cache;
    std::unordered_map<uintptr_t, std::string> cls_cache;
    std::unordered_map<uintptr_t, uint64_t> tea_key_cache;

    // FName
    std::string  ResolveFName(uint32_t nid);
    std::string  ClassName(uintptr_t obj);
    std::string  ObjName(uintptr_t obj);
    std::wstring ReadFString(uintptr_t addr);

    bool IsUObject(uintptr_t p);
    std::vector<uintptr_t> FindGObjects(const char* cls_contains, bool no_cdo = true);

    // Chain traversal
    void FindGISC();
    void FindGameState();
    void WalkChain();
    void FindLevel();
    void FindGameStateFromLevel();
    void FindCameraManagerFromLevel();
    void ScanPlayers();
    void RefreshPlayers();
    uintptr_t FindPawn(uintptr_t ps);
    void FindMeshForPawn(uintptr_t pawn);
    void ScanMeshesGObjects();
    void FindCameraManager();

    // Per-frame
    void UpdateCamera();
    void UpdatePositions();
    Vec3 ReadPosition(uintptr_t component);
    void UpdateBones(PlayerData& p);
    void UpdateVitals();
    void UpdateEquipment();

    // TEA key derivation
    uint64_t ContextKey(uintptr_t context);
public:
    uint64_t DeriveTeaKey(const uint8_t* descriptor);
private:

    // Equipment tier from item ID
    int TierFromItemId(uint64_t item_id);
};
