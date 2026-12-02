#include "menu.h"
#include "hook.h"
#include "aimbot.h"
#include <Windows.h>
#include <cstdio>
#include <algorithm>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

ESPConfig g_config;

// ── Config path ──

static const char* GetConfigPath() {
    static char path[MAX_PATH] = {};
    if (!path[0]) {
        if (GetEnvironmentVariableA("USERPROFILE", path, MAX_PATH))
            strcat_s(path, "\\Desktop\\esp_config.ini");
        else
            strcpy_s(path, "C:\\Users\\Mauri\\Desktop\\esp_config.ini");
    }
    return path;
}

void SaveConfig() {
    FILE* f = nullptr;
    fopen_s(&f, GetConfigPath(), "w");
    if (!f) return;

    fprintf(f, "[features]\n");
    fprintf(f, "box=%d\n",        g_config.show_box);
    fprintf(f, "skeleton=%d\n",   g_config.show_skeleton);
    fprintf(f, "info=%d\n",       g_config.show_info);
    fprintf(f, "hp=%d\n",         g_config.show_hp);
    fprintf(f, "radar=%d\n",      g_config.show_radar);
    fprintf(f, "dead=%d\n",       g_config.show_dead);
    fprintf(f, "equipment=%d\n",  g_config.show_equipment);
    fprintf(f, "weapon=%d\n",     g_config.show_weapon);
    fprintf(f, "glow=%d\n",       g_config.show_glow);
    fprintf(f, "snapline=%d\n",   g_config.show_snapline);
    fprintf(f, "head_dot=%d\n",   g_config.show_head_dot);

    fprintf(f, "\n[colors]\n");
    fprintf(f, "box=0x%06X\n",      g_config.col_box);
    fprintf(f, "skeleton=0x%06X\n", g_config.col_skeleton);
    fprintf(f, "name=0x%06X\n",     g_config.col_name);
    fprintf(f, "distance=0x%06X\n", g_config.col_distance);
    fprintf(f, "snapline=0x%06X\n", g_config.col_snapline);

    Aimbot* ab = GetAimbot();
    if (ab) {
        fprintf(f, "\n[aimbot]\n");
        fprintf(f, "enabled=%d\n",     ab->config.enabled);
        fprintf(f, "fov=%.1f\n",       ab->config.fov);
        fprintf(f, "smooth=%.1f\n",    ab->config.smooth);
        fprintf(f, "fov_circle=%d\n",  ab->config.showFovCircle);
        fprintf(f, "key=0x%02X\n",     ab->config.aimKey);
        fprintf(f, "hold_mode=%d\n",   ab->config.holdMode);
    }

    fclose(f);
}

void LoadConfig() {
    FILE* f = nullptr;
    fopen_s(&f, GetConfigPath(), "r");
    if (!f) return;

    int section = 0; // 0=none, 1=features, 2=colors, 3=aimbot
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, "[features]")) { section = 1; continue; }
        if (strstr(line, "[colors]"))   { section = 2; continue; }
        if (strstr(line, "[aimbot]"))   { section = 3; continue; }

        int val; unsigned int hex; float fval;
        if (section == 1) {
            if (sscanf_s(line, "box=%d", &val) == 1)        g_config.show_box = val != 0;
            if (sscanf_s(line, "skeleton=%d", &val) == 1)    g_config.show_skeleton = val != 0;
            if (sscanf_s(line, "info=%d", &val) == 1)        g_config.show_info = val != 0;
            if (sscanf_s(line, "hp=%d", &val) == 1)          g_config.show_hp = val != 0;
            if (sscanf_s(line, "radar=%d", &val) == 1)       g_config.show_radar = val != 0;
            if (sscanf_s(line, "dead=%d", &val) == 1)        g_config.show_dead = val != 0;
            if (sscanf_s(line, "equipment=%d", &val) == 1)   g_config.show_equipment = val != 0;
            if (sscanf_s(line, "weapon=%d", &val) == 1)      g_config.show_weapon = val != 0;
            if (sscanf_s(line, "glow=%d", &val) == 1)        g_config.show_glow = val != 0;
            if (sscanf_s(line, "snapline=%d", &val) == 1)    g_config.show_snapline = val != 0;
            if (sscanf_s(line, "head_dot=%d", &val) == 1)    g_config.show_head_dot = val != 0;
        } else if (section == 2) {
            if (sscanf_s(line, "box=0x%X", &hex) == 1)      g_config.col_box = hex;
            if (sscanf_s(line, "skeleton=0x%X", &hex) == 1)  g_config.col_skeleton = hex;
            if (sscanf_s(line, "name=0x%X", &hex) == 1)      g_config.col_name = hex;
            if (sscanf_s(line, "distance=0x%X", &hex) == 1)  g_config.col_distance = hex;
            if (sscanf_s(line, "snapline=0x%X", &hex) == 1)  g_config.col_snapline = hex;
        } else if (section == 3) {
            Aimbot* ab = GetAimbot();
            if (ab) {
                if (sscanf_s(line, "enabled=%d", &val) == 1)     ab->config.enabled = val != 0;
                if (sscanf_s(line, "fov=%f", &fval) == 1)        ab->config.fov = fval;
                if (sscanf_s(line, "smooth=%f", &fval) == 1)     ab->config.smooth = fval;
                if (sscanf_s(line, "fov_circle=%d", &val) == 1)  ab->config.showFovCircle = val != 0;
                if (sscanf_s(line, "key=0x%X", &hex) == 1)       ab->config.aimKey = (int)hex;
                if (sscanf_s(line, "hold_mode=%d", &val) == 1)   ab->config.holdMode = val != 0;
            }
        }
    }
    fclose(f);
}

// ── Input ──

bool MenuRenderer::KeyPressed(int vk) {
    bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    bool pressed = down && !prev_keys[vk];
    prev_keys[vk] = down;
    return pressed;
}

// ── Brush cache ──

ID2D1SolidColorBrush* MenuRenderer::GetBrush(ID2D1RenderTarget* rt, uint32_t hex, float a) {
    uint64_t key = ((uint64_t)hex << 8) | (uint64_t)(uint8_t)(a * 255.0f);
    auto it = m_brushes.find(key);
    if (it != m_brushes.end()) return it->second;
    float r = ((hex >> 16) & 0xFF) / 255.0f;
    float g = ((hex >> 8) & 0xFF) / 255.0f;
    float b = (hex & 0xFF) / 255.0f;
    ID2D1SolidColorBrush* br = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(r, g, b, a), &br);
    if (br) m_brushes[key] = br;
    return br;
}

void MenuRenderer::ReleaseBrushes() {
    for (auto& kv : m_brushes) if (kv.second) kv.second->Release();
    m_brushes.clear();
}

// ── Color presets ──

int MenuRenderer::PresetIndex(uint32_t col) {
    for (int i = 0; i < NUM_PRESETS; i++)
        if (PRESETS[i] == col) return i;
    return 0;
}

uint32_t MenuRenderer::CycleColor(uint32_t col, int dir) {
    int idx = PresetIndex(col) + dir;
    if (idx < 0) idx = NUM_PRESETS - 1;
    if (idx >= NUM_PRESETS) idx = 0;
    return PRESETS[idx];
}

const wchar_t* MenuRenderer::PresetName(uint32_t col) {
    switch (col) {
    case 0x00EEFF: return L"Cyan";
    case 0xFF44FF: return L"Magenta";
    case 0x44FF88: return L"Green";
    case 0xFF9944: return L"Orange";
    case 0xFF4455: return L"Red";
    case 0xEEEEFF: return L"White";
    case 0xFFDD44: return L"Yellow";
    case 0xBB55FF: return L"Purple";
    default:       return L"Custom";
    }
}

// ── Menu items definition ──

enum ItemType { TOGGLE, COLOR, SEPARATOR, HEADER, AIM_TOGGLE, AIM_FLOAT, AIM_KEY, AIM_MODE };

struct MenuItem {
    const wchar_t* label;
    ItemType type;
    int data_index;
    float step = 0, lo = 0, hi = 0;
};

struct KeyPreset { int vk; const wchar_t* name; };
static const KeyPreset KEY_PRESETS[] = {
    {0x02, L"RMB"},
    {0x01, L"LMB"},
    {0x05, L"Mouse4"},
    {0x06, L"Mouse5"},
    {0xA0, L"LShift"},
    {0xA2, L"LCtrl"},
    {0xA4, L"LAlt"},
    {0x14, L"CapsLk"},
};
static constexpr int NUM_KEY_PRESETS = sizeof(KEY_PRESETS) / sizeof(KEY_PRESETS[0]);

static bool* TogglePtr(int idx) {
    switch (idx) {
    case 0: return &g_config.show_box;
    case 1: return &g_config.show_skeleton;
    case 2: return &g_config.show_info;
    case 3: return &g_config.show_hp;
    case 4: return &g_config.show_radar;
    case 5: return &g_config.show_dead;
    case 6: return &g_config.show_equipment;
    case 7: return &g_config.show_weapon;
    case 8: return &g_config.show_glow;
    case 9: return &g_config.show_snapline;
    case 10: return &g_config.show_head_dot;
    default: return nullptr;
    }
}

static uint32_t* ColorPtr(int idx) {
    switch (idx) {
    case 0: return &g_config.col_box;
    case 1: return &g_config.col_skeleton;
    case 2: return &g_config.col_name;
    case 3: return &g_config.col_distance;
    case 4: return &g_config.col_snapline;
    default: return nullptr;
    }
}

static bool* AimTogglePtr(int idx) {
    Aimbot* ab = GetAimbot();
    if (!ab) return nullptr;
    switch (idx) {
    case 0: return &ab->config.enabled;
    case 1: return &ab->config.showFovCircle;
    default: return nullptr;
    }
}

static float* AimFloatPtr(int idx) {
    Aimbot* ab = GetAimbot();
    if (!ab) return nullptr;
    switch (idx) {
    case 0: return &ab->config.fov;
    case 1: return &ab->config.smooth;
    default: return nullptr;
    }
}

static int KeyPresetIndex(int vk) {
    for (int i = 0; i < NUM_KEY_PRESETS; i++)
        if (KEY_PRESETS[i].vk == vk) return i;
    return 0;
}

static int CycleKey(int vk, int dir) {
    int idx = KeyPresetIndex(vk) + dir;
    if (idx < 0) idx = NUM_KEY_PRESETS - 1;
    if (idx >= NUM_KEY_PRESETS) idx = 0;
    return KEY_PRESETS[idx].vk;
}

static const wchar_t* KeyName(int vk) {
    for (int i = 0; i < NUM_KEY_PRESETS; i++)
        if (KEY_PRESETS[i].vk == vk) return KEY_PRESETS[i].name;
    return L"???";
}

static const MenuItem ITEMS[] = {
    {L"FEATURES",       HEADER,     -1},
    {L"Box",            TOGGLE,      0},
    {L"Skeleton",       TOGGLE,      1},
    {L"Info",           TOGGLE,      2},
    {L"HP Bar",         TOGGLE,      3},
    {L"Radar",          TOGGLE,      4},
    {L"Dead/Extract",   TOGGLE,      5},
    {L"Equipment",      TOGGLE,      6},
    {L"Weapon",         TOGGLE,      7},
    {L"Glow Effect",    TOGGLE,      8},
    {L"Snap Lines",     TOGGLE,      9},
    {L"Head Dot",       TOGGLE,     10},
    {L"",               SEPARATOR,  -1},
    {L"COLORS",         HEADER,     -1},
    {L"Box",            COLOR,       0},
    {L"Skeleton",       COLOR,       1},
    {L"Name",           COLOR,       2},
    {L"Distance",       COLOR,       3},
    {L"Snap Line",      COLOR,       4},
    {L"",               SEPARATOR,  -1},
    {L"AIMBOT",         HEADER,     -1},
    {L"Aim Enabled",    AIM_TOGGLE,  0},
    {L"Aim Key",        AIM_KEY,     0},
    {L"Aim Mode",       AIM_MODE,    0},
    {L"Aim FOV",        AIM_FLOAT,   0, 0.5f, 1.0f, 30.0f},
    {L"Aim Smooth",     AIM_FLOAT,   1, 0.5f, 1.0f, 15.0f},
    {L"FOV Circle",     AIM_TOGGLE,  1},
};
static constexpr int ITEM_COUNT = sizeof(ITEMS) / sizeof(ITEMS[0]);

// ── Input handling ──

void MenuRenderer::HandleInput() {
    if (KeyPressed(VK_INSERT)) {
        visible = !visible;
        if (visible) ReleaseBrushes();
    }

    if (!visible) return;

    if (KeyPressed(VK_UP)) {
        do { selected--; if (selected < 0) selected = ITEM_COUNT - 1; }
        while (ITEMS[selected].type == SEPARATOR || ITEMS[selected].type == HEADER);
    }
    if (KeyPressed(VK_DOWN)) {
        do { selected++; if (selected >= ITEM_COUNT) selected = 0; }
        while (ITEMS[selected].type == SEPARATOR || ITEMS[selected].type == HEADER);
    }

    bool changed = false;
    auto& item = ITEMS[selected];
    if (item.type == TOGGLE) {
        if (KeyPressed(VK_LEFT) || KeyPressed(VK_RIGHT) || KeyPressed(VK_RETURN)) {
            bool* p = TogglePtr(item.data_index);
            if (p) { *p = !*p; changed = true; }
        }
    } else if (item.type == COLOR) {
        uint32_t* p = ColorPtr(item.data_index);
        if (p) {
            if (KeyPressed(VK_LEFT))  { *p = CycleColor(*p, -1); changed = true; }
            if (KeyPressed(VK_RIGHT)) { *p = CycleColor(*p, +1); changed = true; }
        }
    } else if (item.type == AIM_TOGGLE) {
        if (KeyPressed(VK_LEFT) || KeyPressed(VK_RIGHT) || KeyPressed(VK_RETURN)) {
            bool* p = AimTogglePtr(item.data_index);
            if (p) { *p = !*p; changed = true; }
        }
    } else if (item.type == AIM_KEY) {
        Aimbot* ab = GetAimbot();
        if (ab) {
            if (KeyPressed(VK_LEFT))  { ab->config.aimKey = CycleKey(ab->config.aimKey, -1); changed = true; }
            if (KeyPressed(VK_RIGHT)) { ab->config.aimKey = CycleKey(ab->config.aimKey, +1); changed = true; }
        }
    } else if (item.type == AIM_MODE) {
        Aimbot* ab = GetAimbot();
        if (ab) {
            if (KeyPressed(VK_LEFT) || KeyPressed(VK_RIGHT) || KeyPressed(VK_RETURN)) {
                ab->config.holdMode = !ab->config.holdMode;
                changed = true;
            }
        }
    } else if (item.type == AIM_FLOAT) {
        float* p = AimFloatPtr(item.data_index);
        if (p) {
            if (KeyPressed(VK_LEFT))  { *p = (std::max)(item.lo, *p - item.step); changed = true; }
            if (KeyPressed(VK_RIGHT)) { *p = (std::min)(item.hi, *p + item.step); changed = true; }
        }
    }
    if (changed) SaveConfig();
}

// ── Render ──

void MenuRenderer::Render(ID2D1RenderTarget* rt) {
    if (!visible || !rt) return;

    IDWriteFactory* dw = GetDWriteFactory();
    if (!dw) return;

    if (!m_font) {
        dw->CreateTextFormat(L"Consolas", NULL,
            DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 13.0f, L"en-us", &m_font);
        if (m_font) m_font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    if (!m_fontTitle) {
        dw->CreateTextFormat(L"Consolas", NULL,
            DWRITE_FONT_WEIGHT_EXTRA_BOLD, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 15.0f, L"en-us", &m_fontTitle);
        if (m_fontTitle) {
            m_fontTitle->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            m_fontTitle->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }
    if (!m_font) return;

    float mx = 30.0f, my = 60.0f;
    float mw = 260.0f;
    float row_h = 22.0f;
    float pad = 10.0f;
    float title_h = 32.0f;
    float total_h = title_h + pad + ITEM_COUNT * row_h + pad + 20.0f;

    // Menu background (subtle dark, NOT solid black)
    auto bg = GetBrush(rt, 0x0A0A20, 0.75f);
    auto border_br = GetBrush(rt, 0x00EEFF, 0.3f);
    auto accent = GetBrush(rt, 0x00EEFF, 0.6f);

    if (bg) m_rt_FillRoundedRect(rt, mx, my, mx + mw, my + total_h, bg);
    if (border_br) rt->DrawRoundedRectangle(
        {{mx, my, mx + mw, my + total_h}, 6.0f, 6.0f}, border_br, 1.2f);

    // Title
    if (accent) {
        D2D1_RECT_F tr = {mx, my, mx + mw, my + title_h};
        rt->DrawText(L"GOLDSPOOF ESP", 13, m_fontTitle, tr, accent);
    }

    // Title underline
    auto line_br = GetBrush(rt, 0x00EEFF, 0.15f);
    if (line_br) rt->DrawLine(
        {mx + 10, my + title_h}, {mx + mw - 10, my + title_h}, line_br, 1.0f);

    float cy = my + title_h + pad;

    for (int i = 0; i < ITEM_COUNT; i++) {
        auto& item = ITEMS[i];
        float ry = cy + i * row_h;

        if (item.type == SEPARATOR) continue;

        if (item.type == HEADER) {
            auto hdr = GetBrush(rt, 0x00EEFF, 0.4f);
            if (hdr) {
                D2D1_RECT_F r = {mx + pad, ry, mx + mw - pad, ry + row_h};
                rt->DrawText(item.label, (UINT32)wcslen(item.label), m_font, r, hdr);
            }
            continue;
        }

        bool is_sel = (i == selected);

        // Selection highlight
        if (is_sel) {
            auto sel_bg = GetBrush(rt, 0x00EEFF, 0.08f);
            if (sel_bg) rt->FillRectangle({mx + 4, ry, mx + mw - 4, ry + row_h}, sel_bg);
            auto sel_bar = GetBrush(rt, 0x00EEFF, 0.7f);
            if (sel_bar) rt->FillRectangle({mx + 4, ry + 2, mx + 7, ry + row_h - 2}, sel_bar);
        }

        // Label
        auto lbl_br = GetBrush(rt, 0xCCCCDD, is_sel ? 1.0f : 0.6f);
        if (lbl_br) {
            D2D1_RECT_F r = {mx + pad + 8, ry, mx + 150, ry + row_h};
            rt->DrawText(item.label, (UINT32)wcslen(item.label), m_font, r, lbl_br);
        }

        // Value
        if (item.type == TOGGLE) {
            bool* val = TogglePtr(item.data_index);
            if (val) {
                bool on = *val;
                auto val_br = GetBrush(rt, on ? 0x44FF88 : 0xFF4455, is_sel ? 1.0f : 0.7f);
                const wchar_t* txt = on ? L"ON" : L"OFF";
                if (val_br) {
                    D2D1_RECT_F r = {mx + 160, ry, mx + mw - pad, ry + row_h};
                    rt->DrawText(txt, (UINT32)wcslen(txt), m_font, r, val_br);
                }
            }
        } else if (item.type == COLOR) {
            uint32_t* val = ColorPtr(item.data_index);
            if (val) {
                // Color swatch
                auto swatch = GetBrush(rt, *val, 0.9f);
                if (swatch) rt->FillRectangle(
                    {mx + 160, ry + 5, mx + 174, ry + row_h - 5}, swatch);

                // Color name
                const wchar_t* name = PresetName(*val);
                auto name_br = GetBrush(rt, 0xCCCCDD, is_sel ? 0.9f : 0.5f);
                if (name_br) {
                    D2D1_RECT_F r = {mx + 180, ry, mx + mw - pad, ry + row_h};
                    rt->DrawText(name, (UINT32)wcslen(name), m_font, r, name_br);
                }

                // Arrows when selected
                if (is_sel) {
                    auto arr = GetBrush(rt, 0x00EEFF, 0.6f);
                    if (arr) {
                        D2D1_RECT_F rl = {mx + 148, ry, mx + 158, ry + row_h};
                        rt->DrawText(L"\x25C0", 1, m_font, rl, arr);
                        D2D1_RECT_F rr = {mx + mw - 20, ry, mx + mw - 6, ry + row_h};
                        rt->DrawText(L"\x25B6", 1, m_font, rr, arr);
                    }
                }
            }
        } else if (item.type == AIM_TOGGLE) {
            bool* val = AimTogglePtr(item.data_index);
            if (val) {
                bool on = *val;
                auto val_br = GetBrush(rt, on ? 0x44FF88 : 0xFF4455, is_sel ? 1.0f : 0.7f);
                const wchar_t* txt = on ? L"ON" : L"OFF";
                if (val_br) {
                    D2D1_RECT_F r = {mx + 160, ry, mx + mw - pad, ry + row_h};
                    rt->DrawText(txt, (UINT32)wcslen(txt), m_font, r, val_br);
                }
            }
        } else if (item.type == AIM_KEY) {
            Aimbot* ab = GetAimbot();
            if (ab) {
                const wchar_t* kn = KeyName(ab->config.aimKey);
                auto val_br = GetBrush(rt, 0x00EEFF, is_sel ? 1.0f : 0.7f);
                if (val_br) {
                    D2D1_RECT_F r = {mx + 160, ry, mx + mw - pad, ry + row_h};
                    rt->DrawText(kn, (UINT32)wcslen(kn), m_font, r, val_br);
                }
                if (is_sel) {
                    auto arr = GetBrush(rt, 0x00EEFF, 0.6f);
                    if (arr) {
                        D2D1_RECT_F rl = {mx + 148, ry, mx + 158, ry + row_h};
                        rt->DrawText(L"\x25C0", 1, m_font, rl, arr);
                        D2D1_RECT_F rr = {mx + mw - 20, ry, mx + mw - 6, ry + row_h};
                        rt->DrawText(L"\x25B6", 1, m_font, rr, arr);
                    }
                }
            }
        } else if (item.type == AIM_MODE) {
            Aimbot* ab = GetAimbot();
            if (ab) {
                const wchar_t* mode = ab->config.holdMode ? L"Hold" : L"Toggle";
                uint32_t mc = ab->config.holdMode ? 0xFF9944 : 0x44FF88;
                auto val_br = GetBrush(rt, mc, is_sel ? 1.0f : 0.7f);
                if (val_br) {
                    D2D1_RECT_F r = {mx + 160, ry, mx + mw - pad, ry + row_h};
                    rt->DrawText(mode, (UINT32)wcslen(mode), m_font, r, val_br);
                }
            }
        } else if (item.type == AIM_FLOAT) {
            float* val = AimFloatPtr(item.data_index);
            if (val) {
                wchar_t buf[16];
                swprintf_s(buf, L"%.1f", *val);
                auto val_br = GetBrush(rt, 0x00EEFF, is_sel ? 1.0f : 0.7f);
                if (val_br) {
                    D2D1_RECT_F r = {mx + 160, ry, mx + mw - pad, ry + row_h};
                    rt->DrawText(buf, (UINT32)wcslen(buf), m_font, r, val_br);
                }
                if (is_sel) {
                    auto arr = GetBrush(rt, 0x00EEFF, 0.6f);
                    if (arr) {
                        D2D1_RECT_F rl = {mx + 148, ry, mx + 158, ry + row_h};
                        rt->DrawText(L"\x25C0", 1, m_font, rl, arr);
                        D2D1_RECT_F rr = {mx + mw - 20, ry, mx + mw - 6, ry + row_h};
                        rt->DrawText(L"\x25B6", 1, m_font, rr, arr);
                    }
                }
            }
        }
    }

    // Footer hint
    float fy = cy + ITEM_COUNT * row_h + 4;
    auto hint = GetBrush(rt, 0x888899, 0.5f);
    if (hint) {
        D2D1_RECT_F r = {mx + pad, fy, mx + mw - pad, fy + 16};
        rt->DrawText(L"INS:Menu  \x2191\x2193:Nav  \x2190\x2192:Change", 30, m_font, r, hint);
    }
}

// helper - D2D1 doesn't have FillRoundedRectangle as a simple call with just corners
void MenuRenderer::m_rt_FillRoundedRect(ID2D1RenderTarget* rt, float l, float t, float r, float b,
                                         ID2D1SolidColorBrush* br) {
    D2D1_ROUNDED_RECT rr = {{l, t, r, b}, 6.0f, 6.0f};
    rt->FillRoundedRectangle(rr, br);
}
