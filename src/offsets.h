#pragma once
#include <cstdint>

namespace off {

constexpr const char* MODULE_NAME = "DeltaForceClient-Win64-Shipping.exe";

// ── Core (Dec 2026 update) ──
constexpr uintptr_t FNAMEPOOL          = 0x1f0d6f40;
constexpr uintptr_t GOBJECTS           = 0x1f0ff3e8;
constexpr uint32_t  GOBJECTS_STRIDE    = 0x18;
constexpr uint32_t  GOBJECTS_COUNT     = 0x8;
constexpr uint32_t  UOBJECT_CLASS      = 0x8;
constexpr uint32_t  UOBJECT_OUTER      = 0x10;
constexpr uint32_t  UOBJECT_NAME       = 0x1c;

constexpr uint32_t  FNAME_BLOCK_BITS   = 0x12;
constexpr uint32_t  FNAME_ENTRY_STRIDE = 0x2;
constexpr uint32_t  FNAME_LENGTH_SHIFT = 0x6;
constexpr uint32_t  FNAME_LENGTH_MASK  = 0x3ff;
constexpr uint32_t  FNAME_TEXT_OFFSET  = 0x2;
constexpr uint32_t  FNAME_BLOCK_TABLE  = 0x8;

// ── Traversal chain ──
constexpr uint32_t  GISC_TO_GI         = 0x10;
constexpr uint32_t  GI_TO_LP_ARRAY     = 0x38;
constexpr uint32_t  LP_TO_PC           = 0x30;
constexpr uint32_t  PC_TO_PS           = 0x378;
constexpr uint32_t  PC_TO_PAWN         = 0x3a0;
constexpr uint32_t  PAWN_TO_PS         = 0x390;
constexpr uint32_t  GS_PLAYERARRAY     = 0x388;

// ── Level-based traversal (Dec 2026 — gameplay actors hidden from GObjects) ──
constexpr uint32_t  ACTOR_LEVEL        = 0x050;
constexpr uint32_t  LEVEL_ACTORS       = 0x1F0;
constexpr uint32_t  PS_NAME            = 0x388;
constexpr uint32_t  PS_NAME2           = 0x478;
constexpr uint32_t  PS_TEAM            = 0x66c;
constexpr uint32_t  PAWN_CAPSULE       = 0x3e8;
constexpr uint32_t  PC_ROTATION        = 0x3d8;

constexpr uint32_t  PS_PAWN_CANDIDATES[] = {0x3f8, 0x310, 0x318, 0x320, 0x328, 0x330};
constexpr uint32_t  PS_PAWN_SCAN_START = 0x200;
constexpr uint32_t  PS_PAWN_SCAN_END   = 0x600;

// ── Position (TEA encryption) ──
constexpr uint32_t  WORLD_VECTOR       = 0x220;
constexpr uint32_t  WORLD_DESCRIPTOR   = 0x240;
constexpr uintptr_t MANAGER_RVA        = 0x1eb641c0;
constexpr uint32_t  CONTEXT_TYPE       = 0xc;
constexpr uint32_t  CONTEXT_HEADER     = 0x10;
constexpr uint32_t  CONTEXT_TABLE_SLOT = 0x8;
constexpr uint32_t  MANAGER_STRIDE     = 0x2c0;
constexpr uint32_t  MANAGER_MODE       = 0x1f0;
constexpr uint32_t  MANAGER_CONTEXT    = 0x258;
constexpr uint32_t  MANAGER_BANKS      = 0x228;
constexpr uint32_t  BANK_STRIDE        = 0x18;
constexpr uint32_t  SLOT_STRIDE        = 0x28;
constexpr uint32_t  SLOT_FLAG          = 0x3;

// ── Camera ──
constexpr uint32_t  CACHE_POV          = 0x32270;
constexpr uint32_t  CACHE_ROTATION     = 0x10;
constexpr uint32_t  CACHE_FOV          = 0x1c;

// ── Mesh / Bones ──
constexpr uint32_t  CTW_OFFSET         = 0x210;
constexpr uint32_t  BONE_BUF_A         = 0x760;
constexpr uint32_t  BONE_BUF_B         = 0x770;
constexpr uint32_t  BONE_STRIDE        = 48;
constexpr int       MAX_BONES          = 80;

// ── Vitals ──
constexpr uint32_t  PAWN_HEALTH        = 0x10f8;
constexpr uint32_t  HEALTH_SET         = 0x280;
constexpr uint32_t  HEALTH_CURRENT     = 0x3c;
constexpr uint32_t  HEALTH_MAX         = 0x54;

// ── Life ──
constexpr uint32_t  DEAD_FIELD         = 0xe00;
constexpr uint32_t  EXIT_STATE_FIELD   = 0x1008;
constexpr uint32_t  ESCAPED_VALUE      = 3;

// ── Equipment ──
constexpr uint32_t  PAWN_EQUIPMENT     = 0x25d0;
constexpr uint32_t  EQUIP_ARRAY        = 0x1d8;
constexpr uint32_t  EQUIP_STRIDE       = 0x30;
constexpr uint32_t  ARMOR_ARRAY        = 0x1e8;
constexpr uint32_t  ARMOR_STRIDE       = 0x88;
constexpr uint32_t  ARMOR_PART         = 0x0;
constexpr uint32_t  ARMOR_ITEM_ID      = 0x8;
constexpr uint32_t  HELMET_PART_VAL    = 0x1;
constexpr uint32_t  VEST_PART_VAL      = 0x5;
constexpr uint32_t  BACKPACK_PART_VAL  = 8;

// ── Weapon ──
constexpr uint32_t  PAWN_WEAPON        = 0x1818;

// ── Operator ──
constexpr uint32_t  HERO_ID_FIELD      = 0xa90;

} // namespace off
