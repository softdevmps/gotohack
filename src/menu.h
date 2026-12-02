#pragma once
#include <d2d1.h>
#include <dwrite.h>
#include <cstdint>
#include <unordered_map>

struct ESPConfig {
    bool show_box       = true;
    bool show_skeleton  = true;
    bool show_info      = true;
    bool show_hp        = true;
    bool show_radar     = true;
    bool show_dead      = true;
    bool show_equipment = true;
    bool show_weapon    = true;
    bool show_glow      = true;

    uint32_t col_box      = 0x00EEFF;
    uint32_t col_skeleton = 0x00EEFF;
    uint32_t col_name     = 0xEEEEFF;
    uint32_t col_distance = 0x00EEFF;
    uint32_t col_snapline = 0x00EEFF;
    bool     show_snapline = false;
    bool     show_head_dot = true;
};

extern ESPConfig g_config;

void SaveConfig();
void LoadConfig();

class MenuRenderer {
public:
    bool visible = false;

    void HandleInput();
    void Render(ID2D1RenderTarget* rt);

private:
    int selected = 0;

    bool prev_keys[256] = {};
    bool KeyPressed(int vk);

    IDWriteTextFormat* m_font      = nullptr;
    IDWriteTextFormat* m_fontTitle  = nullptr;
    std::unordered_map<uint64_t, ID2D1SolidColorBrush*> m_brushes;

    ID2D1SolidColorBrush* GetBrush(ID2D1RenderTarget* rt, uint32_t hex, float a = 1.0f);
    void ReleaseBrushes();

    static constexpr uint32_t PRESETS[] = {
        0x00EEFF, 0xFF44FF, 0x44FF88, 0xFF9944,
        0xFF4455, 0xEEEEFF, 0xFFDD44, 0xBB55FF
    };
    static constexpr int NUM_PRESETS = 8;

    int PresetIndex(uint32_t col);
    uint32_t CycleColor(uint32_t col, int dir);

    static const wchar_t* PresetName(uint32_t col);
    void m_rt_FillRoundedRect(ID2D1RenderTarget* rt, float l, float t, float r, float b,
                               ID2D1SolidColorBrush* br);
};
