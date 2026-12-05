#include "esp.h"
#include "menu.h"
#include "hook.h"
#include <cstdio>
#include <cmath>
#include <algorithm>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

// ── Neon color palette ──

constexpr uint32_t COL_CYAN     = 0x00EEFF;
constexpr uint32_t COL_MAGENTA  = 0xFF44FF;
constexpr uint32_t COL_NGREEN   = 0x44FF88;
constexpr uint32_t COL_ORANGE   = 0xFF9944;
constexpr uint32_t COL_RED      = 0xFF4455;
constexpr uint32_t COL_WHITE    = 0xEEEEFF;
constexpr uint32_t COL_BG       = 0x010101;
constexpr uint32_t COL_PANEL    = 0x0A0A1E;

constexpr float RADAR_SIZE   = 200.0f;
constexpr float RADAR_MARGIN = 20.0f;
constexpr float RADAR_RANGE  = 100000.0f;

// ── Resource management ──

ESPRenderer::ESPRenderer() {}

ESPRenderer::~ESPRenderer() {
    ReleaseBrushes();
    if (m_fontNormal) { m_fontNormal->Release(); m_fontNormal = nullptr; }
    if (m_fontSmall)  { m_fontSmall->Release();  m_fontSmall = nullptr; }
}

void ESPRenderer::ReleaseBrushes() {
    for (auto& kv : m_brushes)
        if (kv.second) kv.second->Release();
    m_brushes.clear();
}

void ESPRenderer::BindRT(ID2D1RenderTarget* rt) {
    if (m_rt == rt) return;
    ReleaseBrushes();
    m_rt = rt;
}

ID2D1SolidColorBrush* ESPRenderer::GetBrush(uint32_t hex, float a) {
    uint64_t key = ((uint64_t)hex << 8) | (uint64_t)(uint8_t)(a * 255.0f);
    auto it = m_brushes.find(key);
    if (it != m_brushes.end()) return it->second;

    float r = ((hex >> 16) & 0xFF) / 255.0f;
    float g = ((hex >> 8) & 0xFF)  / 255.0f;
    float b = (hex & 0xFF)         / 255.0f;
    ID2D1SolidColorBrush* br = nullptr;
    m_rt->CreateSolidColorBrush(D2D1::ColorF(r, g, b, a), &br);
    if (br) m_brushes[key] = br;
    return br;
}

uint32_t ESPRenderer::TierColor(int tier) {
    switch (tier) {
    case 1: return 0x8888AA;
    case 2: return 0x33EE55;
    case 3: return 0x00DDEE;
    case 4: return 0xBB55FF;
    case 5: return 0xFFD700;
    case 6: return 0xFF3344;
    default: return 0x8888AA;
    }
}

uint32_t ESPRenderer::PlayerColor(const PlayerData& p, int local_team) {
    if (p.is_local) return COL_NGREEN;
    if (local_team >= 0 && p.team == local_team) return COL_NGREEN;
    return COL_CYAN;
}

// ── Text (cached format) ──

void ESPRenderer::DrawTextLine(const wchar_t* text, float l, float t, float r, float b,
                               ID2D1SolidColorBrush* brush, bool small_font) {
    if (!brush) return;

    IDWriteFactory* dw = GetDWriteFactory();
    if (!dw) return;

    if (!m_fontNormal) {
        dw->CreateTextFormat(L"Consolas", NULL,
            DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 13.0f, L"en-us", &m_fontNormal);
        if (m_fontNormal) {
            m_fontNormal->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            m_fontNormal->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }
    if (!m_fontSmall) {
        dw->CreateTextFormat(L"Consolas", NULL,
            DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 10.0f, L"en-us", &m_fontSmall);
        if (m_fontSmall) {
            m_fontSmall->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            m_fontSmall->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }

    IDWriteTextFormat* fmt = small_font ? m_fontSmall : m_fontNormal;
    if (!fmt) return;
    D2D1_RECT_F rect = {l, t, r, b};
    m_rt->DrawText(text, (UINT32)wcslen(text), fmt, rect, brush);
}

// ── Corner box (neon glow) ──

void ESPRenderer::DrawCornerBox(float l, float t, float r, float b, uint32_t color) {
    float w = r - l, h = b - t;
    float cw = w * 0.25f;
    float ch = h * 0.15f;

    float scale = (std::min)(w, h) / 60.0f;
    scale = (std::max)(scale, 0.15f);
    scale = (std::min)(scale, 1.0f);

    auto main = GetBrush(color, 0.9f);
    if (!main) return;

    struct Corner { float hx1,hy1,hx2,hy2,vx1,vy1,vx2,vy2; };
    Corner corners[] = {
        {l, t, l+cw, t, l, t, l, t+ch},
        {r-cw, t, r, t, r, t, r, t+ch},
        {l, b, l+cw, b, l, b-ch, l, b},
        {r-cw, b, r, b, r, b-ch, r, b},
    };

    if (g_config.show_glow) {
        auto glow = GetBrush(color, 0.12f);
        auto mid  = GetBrush(color, 0.4f);
        float gw = 7.0f * scale;
        float mw = 3.0f * scale;
        if (glow) for (auto& c : corners) {
            m_rt->DrawLine({c.hx1,c.hy1},{c.hx2,c.hy2}, glow, gw);
            m_rt->DrawLine({c.vx1,c.vy1},{c.vx2,c.vy2}, glow, gw);
        }
        if (mid) for (auto& c : corners) {
            m_rt->DrawLine({c.hx1,c.hy1},{c.hx2,c.hy2}, mid, mw);
            m_rt->DrawLine({c.vx1,c.vy1},{c.vx2,c.vy2}, mid, mw);
        }
    }
    float lw = (std::max)(1.2f * scale, 0.5f);
    for (auto& c : corners) {
        m_rt->DrawLine({c.hx1,c.hy1},{c.hx2,c.hy2}, main, lw);
        m_rt->DrawLine({c.vx1,c.vy1},{c.vx2,c.vy2}, main, lw);
    }
}

// ── Skeleton (neon glow) ──

void ESPRenderer::DrawSkeleton(const PlayerData& p, const GameReader& game,
                                uint32_t color, float* bounds) {
    bounds[0] = bounds[1] = 1e9f;
    bounds[2] = bounds[3] = -1e9f;

    if (p.bones.size() < 4) { bounds[0] = 0; return; }

    ViewVectors vv = MakeViewVectors(game.cam_rot.pitch, game.cam_rot.yaw, game.cam_rot.roll);
    float sw = GetScreenW(), sh = GetScreenH();

    struct SB { float x, y; bool ok; };
    SB screen[off::MAX_BONES] = {};

    int valid = 0;
    for (auto& [idx, wp] : p.bones) {
        if (idx < 0 || idx >= off::MAX_BONES) continue;
        Vec3 delta = wp - p.position;
        if (delta.Length() > 300.0f) continue;
        Vec2 sp;
        if (WorldToScreen(wp, game.cam_pos, vv, game.fov, sw, sh, sp)) {
            screen[idx] = {sp.x, sp.y, true};
            bounds[0] = (std::min)(bounds[0], sp.x);
            bounds[1] = (std::min)(bounds[1], sp.y);
            bounds[2] = (std::max)(bounds[2], sp.x);
            bounds[3] = (std::max)(bounds[3], sp.y);
            valid++;
        }
    }
    if (valid < 3) { bounds[0] = 0; return; }

    auto main = GetBrush(color, 0.8f);
    if (!main) return;

    float skel_h = bounds[3] - bounds[1];
    float sk_scale = (std::min)(skel_h / 60.0f, 1.0f);
    sk_scale = (std::max)(sk_scale, 0.2f);

    if (g_config.show_glow) {
        auto glow = GetBrush(color, 0.1f);
        auto mid  = GetBrush(color, 0.35f);
        float gw = 5.0f * sk_scale;
        float mw = 2.5f * sk_scale;
        if (glow) for (int i = 0; i < SKELETON_COUNT; i++) {
            int a = SKELETON[i].a, b = SKELETON[i].b;
            if (a >= off::MAX_BONES || b >= off::MAX_BONES) continue;
            if (!screen[a].ok || !screen[b].ok) continue;
            m_rt->DrawLine({screen[a].x, screen[a].y}, {screen[b].x, screen[b].y}, glow, gw);
        }
        if (mid) for (int i = 0; i < SKELETON_COUNT; i++) {
            int a = SKELETON[i].a, b = SKELETON[i].b;
            if (a >= off::MAX_BONES || b >= off::MAX_BONES) continue;
            if (!screen[a].ok || !screen[b].ok) continue;
            m_rt->DrawLine({screen[a].x, screen[a].y}, {screen[b].x, screen[b].y}, mid, mw);
        }
    }
    float slw = (std::max)(1.0f * sk_scale, 0.4f);
    for (int i = 0; i < SKELETON_COUNT; i++) {
        int a = SKELETON[i].a, b = SKELETON[i].b;
        if (a >= off::MAX_BONES || b >= off::MAX_BONES) continue;
        if (!screen[a].ok || !screen[b].ok) continue;
        m_rt->DrawLine({screen[a].x, screen[a].y}, {screen[b].x, screen[b].y}, main, slw);
    }

    // Head dot
    if (g_config.show_head_dot && screen[HEAD_BONE].ok) {
        float hx = screen[HEAD_BONE].x, hy = screen[HEAD_BONE].y;
        float dr = (std::max)(3.0f * sk_scale, 1.0f);
        auto hdot = GetBrush(COL_RED, 0.9f);
        if (hdot) m_rt->FillEllipse({{hx, hy}, dr, dr}, hdot);
    }
}

// ── Info panel (name + distance + equipment + weapon) ──

void ESPRenderer::DrawInfo(const PlayerData& p, const GameReader& game,
                            float l, float t, float r, float b, uint32_t color) {
    Vec3 delta = p.position - game.cam_pos;
    float dist = delta.Length() / 100.0f;
    float cx = (l + r) * 0.5f;
    float text_h = 12.0f, gap = 2.0f;

    // ── Row 1: Name + operator + distance ──
    wchar_t op_buf[32] = {};
    if (!p.operator_name.empty()) {
        size_t ol = p.operator_name.size();
        for (size_t i = 0; i < ol && i < 30; i++) op_buf[i] = (wchar_t)p.operator_name[i];
        op_buf[ol < 30 ? ol : 30] = 0;
    }
    wchar_t line[256];
    if (op_buf[0])
        swprintf_s(line, L"%s [%s]  %.0fm", p.name.c_str(), op_buf, dist);
    else
        swprintf_s(line, L"%s  %.0fm", p.name.c_str(), dist);
    float tw = wcslen(line) * 5.8f;
    float ny = t - text_h - gap - 2;

    auto nb = GetBrush(COL_WHITE, 0.95f);
    if (nb) {
        float pl = cx - tw/2 - 6, pr = cx + tw/2 + 6;
        DrawTextLine(line, pl, ny - 2, pr, ny + text_h + 2, nb, true);
    }

    // ── Row 2: Equipment badges + weapon ──
    struct Badge { wchar_t text[12]; uint32_t col; };
    Badge badges[5];
    int bc = 0;

    if (g_config.show_equipment) {
        if (p.helmet_tier)   { swprintf_s(badges[bc].text, L"H%d", p.helmet_tier);   badges[bc].col = TierColor(p.helmet_tier);   bc++; }
        if (p.vest_tier)     { swprintf_s(badges[bc].text, L"V%d", p.vest_tier);     badges[bc].col = TierColor(p.vest_tier);     bc++; }
        if (p.backpack_tier) { swprintf_s(badges[bc].text, L"B%d", p.backpack_tier); badges[bc].col = TierColor(p.backpack_tier); bc++; }
    }

    if (g_config.show_weapon && !p.weapon_type.empty()) {
        wchar_t wbuf[16];
        size_t len = p.weapon_type.size();
        for (size_t i = 0; i < len && i < 15; i++) wbuf[i] = (wchar_t)p.weapon_type[i];
        wbuf[len < 15 ? len : 15] = 0;
        wcscpy_s(badges[bc].text, wbuf);
        badges[bc].col = COL_MAGENTA;
        bc++;
    }

    if (bc == 0) return;

    float by = ny - text_h - gap - 4;
    float badge_gap = 3.0f;
    float total_w = 0;
    float bws[5];
    for (int i = 0; i < bc; i++) {
        bws[i] = wcslen(badges[i].text) * 5.5f + 10;
        total_w += bws[i];
        if (i > 0) total_w += badge_gap;
    }

    float sx = cx - total_w * 0.5f;

    float cur = sx;
    for (int i = 0; i < bc; i++) {
        auto tb = GetBrush(badges[i].col, 0.95f);
        if (tb) DrawTextLine(badges[i].text, cur, by - 1, cur + bws[i], by + text_h + 1, tb, true);
        cur += bws[i] + badge_gap;
    }
}

// ── HP bar (vertical, left side) ──

void ESPRenderer::DrawHPBar(const PlayerData& p, float l, float t, float r, float b) {
    if (p.hp_max <= 0) return;
    float frac = p.hp_cur / p.hp_max;
    frac = (std::max)(0.0f, (std::min)(1.0f, frac));

    float box_h = b - t;
    float scale = (std::min)(box_h / 60.0f, 1.0f);
    scale = (std::max)(scale, 0.2f);

    float bar_w = (std::max)(5.0f * scale, 2.0f);
    float gap = (std::max)(4.0f * scale, 2.0f);
    float bx = l - bar_w - gap;
    float fill_h = box_h * frac;

    uint32_t hp_col = (frac > 0.6f) ? COL_NGREEN : (frac > 0.3f) ? COL_ORANGE : COL_RED;

    auto outline = GetBrush(0x444466, 0.5f);
    if (outline) m_rt->DrawRectangle({bx - 1, t - 1, bx + bar_w + 1, b + 1}, outline, (std::max)(1.0f * scale, 0.5f));

    auto hp = GetBrush(hp_col, 0.85f);
    if (hp) m_rt->FillRectangle({bx, b - fill_h, bx + bar_w, b}, hp);

    if (g_config.show_glow) {
        float gp = (std::max)(2.0f * scale, 1.0f);
        auto glow = GetBrush(hp_col, 0.12f);
        if (glow) m_rt->FillRectangle({bx - gp, b - fill_h - gp, bx + bar_w + gp, b + gp}, glow);
    }

    if (frac < 0.99f && scale > 0.4f) {
        wchar_t buf[8];
        swprintf_s(buf, L"%d", (int)(frac * 100));
        auto tb = GetBrush(hp_col, 0.9f);
        if (tb) DrawTextLine(buf, bx - 8, b + 2, bx + bar_w + 8, b + 14, tb, true);
    }
}

// ── Radar (neon style) ──

void ESPRenderer::DrawRadar(const GameReader& game) {
    float sw = GetScreenW(), sh = GetScreenH();
    float rx = sw - RADAR_SIZE - RADAR_MARGIN;
    float ry = RADAR_MARGIN;

    auto border = GetBrush(COL_CYAN, 0.2f);
    auto grid   = GetBrush(COL_CYAN, 0.06f);
    auto local_br = GetBrush(COL_WHITE, 1.0f);

    if (border) m_rt->DrawRectangle({rx, ry, rx + RADAR_SIZE, ry + RADAR_SIZE}, border, 1.0f);

    float cx = rx + RADAR_SIZE * 0.5f;
    float cy = ry + RADAR_SIZE * 0.5f;

    // Grid lines
    if (grid) {
        m_rt->DrawLine({cx, ry}, {cx, ry + RADAR_SIZE}, grid, 1.0f);
        m_rt->DrawLine({rx, cy}, {rx + RADAR_SIZE, cy}, grid, 1.0f);
    }

    // Local player marker
    if (local_br) {
        m_rt->FillEllipse({{cx, cy}, 2.5f, 2.5f}, local_br);
    }

    if (!game.camera_ok) return;
    constexpr float D2R = 3.14159265358979f / 180.0f;
    float yaw = game.cam_rot.yaw * D2R;
    float cos_y = cosf(-yaw), sin_y = sinf(-yaw);

    // FOV cone
    auto fov_br = GetBrush(COL_CYAN, 0.04f);
    if (fov_br) {
        float half_fov = game.fov * D2R * 0.5f;
        float cone_len = RADAR_SIZE * 0.45f;
        float lx = cx + sinf(-half_fov) * cone_len;
        float ly = cy - cosf(-half_fov) * cone_len;
        float rrx = cx + sinf(half_fov) * cone_len;
        float rry = cy - cosf(half_fov) * cone_len;
        m_rt->DrawLine({cx, cy}, {lx, ly}, fov_br, 1.0f);
        m_rt->DrawLine({cx, cy}, {rrx, rry}, fov_br, 1.0f);
    }

    for (auto& p : game.players) {
        if (p.is_local) continue;
        if (game.local_team >= 0 && p.team == game.local_team) continue;
        if (p.position.x == 0 && p.position.y == 0) continue;

        float dx = p.position.x - game.cam_pos.x;
        float dy = p.position.y - game.cam_pos.y;
        float rx2 = dx * cos_y - dy * sin_y;
        float ry2 = dx * sin_y + dy * cos_y;
        float scale = (RADAR_SIZE * 0.5f) / RADAR_RANGE;
        float px = cx + rx2 * scale;
        float py = cy - ry2 * scale;
        px = (std::max)(rx + 4, (std::min)(rx + RADAR_SIZE - 4, px));
        py = (std::max)(ry + 4, (std::min)(ry + RADAR_SIZE - 4, py));

        uint32_t dot_col = COL_CYAN;
        float dot_alpha = 0.9f;
        if (p.is_dead)      { dot_col = 0x666688; dot_alpha = 0.5f; }
        else if (p.is_extracted) { dot_col = COL_ORANGE; dot_alpha = 0.6f; }

        auto glow = GetBrush(dot_col, 0.2f);
        auto dot = GetBrush(dot_col, dot_alpha);
        if (glow) m_rt->FillEllipse({{px, py}, 4.0f, 4.0f}, glow);
        if (dot) m_rt->FillEllipse({{px, py}, 2.0f, 2.0f}, dot);
    }
}

// ── Main render ──

void ESPRenderer::Render(const GameReader& game, const Aimbot& aim) {
    ID2D1RenderTarget* rt = GetRenderTarget();
    if (!rt || !game.camera_ok) return;

    BindRT(rt);
    float sw = GetScreenW(), sh = GetScreenH();
    ViewVectors vv = MakeViewVectors(game.cam_rot.pitch, game.cam_rot.yaw, game.cam_rot.roll);
    constexpr float D2R = 3.14159265358979f / 180.0f;

    if (aim.config.enabled && aim.config.showFovCircle) {
        float radius = tanf(aim.config.fov * D2R) * (sw * 0.5f) / tanf(game.fov * D2R * 0.5f);
        if (radius > 1.0f && radius < sw) {
            auto fovBr = GetBrush(0xFFFFFF, 0.15f);
            if (fovBr) m_rt->DrawEllipse({{sw * 0.5f, sh * 0.5f}, radius, radius}, fovBr, 1.0f);
        }
    }

    if (aim.HasTarget()) {
        Vec2 tp;
        if (WorldToScreen(aim.TargetHead(), game.cam_pos, vv, game.fov, sw, sh, tp)) {
            auto aimDot = GetBrush(0xFF4455, 0.9f);
            if (aimDot) m_rt->FillEllipse({{tp.x, tp.y}, 4.0f, 4.0f}, aimDot);
            auto aimRing = GetBrush(0xFF4455, 0.4f);
            if (aimRing) m_rt->DrawEllipse({{tp.x, tp.y}, 8.0f, 8.0f}, aimRing, 1.5f);
        }
    }

    for (auto& p : game.players) {
        if (p.is_local) continue;
        if (game.local_team >= 0 && p.team == game.local_team) continue;
        if (p.position.x == 0 && p.position.y == 0 && p.position.z == 0) continue;

        // Dead or extracted: just show icon at screen position
        if (g_config.show_dead && (p.is_dead || p.is_extracted)) {
            Vec2 sp;
            if (!WorldToScreen(p.position, game.cam_pos, vv, game.fov, sw, sh, sp))
                continue;
            Vec3 delta = p.position - game.cam_pos;
            float dist = delta.Length() / 100.0f;

            if (p.is_dead) {
                auto tb = GetBrush(0x666688, 0.9f);
                wchar_t buf[64];
                swprintf_s(buf, L"\x2620  %.0fm", dist);
                float tw = wcslen(buf) * 6.0f;
                if (tb) DrawTextLine(buf, sp.x - tw/2 - 6, sp.y - 8, sp.x + tw/2 + 6, sp.y + 10, tb, true);
            } else {
                auto tb = GetBrush(COL_ORANGE, 0.9f);
                wchar_t buf[64];
                swprintf_s(buf, L"\x2192 EXIT  %.0fm", dist);
                float tw = wcslen(buf) * 6.0f;
                if (tb) DrawTextLine(buf, sp.x - tw/2 - 6, sp.y - 8, sp.x + tw/2 + 6, sp.y + 10, tb, true);
            }
            continue;
        }
        if (p.is_dead || p.is_extracted) continue;

        Vec3 delta3 = p.position - game.cam_pos;
        float dist_m = delta3.Length() / 100.0f;
        Vec2 sp_test;
        bool on_screen = WorldToScreen(p.position, game.cam_pos, vv, game.fov, sw, sh, sp_test)
                         && sp_test.x >= -80 && sp_test.x <= sw + 80
                         && sp_test.y >= -80 && sp_test.y <= sh + 80;

        if (on_screen) {
            float skel_bounds[4] = {};
            if (g_config.show_skeleton)
                DrawSkeleton(p, game, g_config.col_skeleton, skel_bounds);

            float bl, bt, bw, bh;
            bool use_skel = skel_bounds[0] < skel_bounds[2];
            if (use_skel) {
                float raw_w = skel_bounds[2] - skel_bounds[0];
                float raw_h = skel_bounds[3] - skel_bounds[1];
                float max_h = (dist_m > 1.0f) ? 25000.0f / dist_m : 500.0f;
                max_h = (std::max)(max_h, 20.0f);
                if (raw_w > 300 || raw_h > max_h || raw_h < 4 ||
                    (raw_w > 2 && raw_h / raw_w > 5.0f))
                    use_skel = false;
            }
            if (use_skel) {
                float pad_x = (skel_bounds[2] - skel_bounds[0]) * 0.15f;
                float pad_y = (skel_bounds[3] - skel_bounds[1]) * 0.05f;
                bl = skel_bounds[0] - pad_x;
                bt = skel_bounds[1] - pad_y;
                bw = (std::max)(skel_bounds[2] - skel_bounds[0] + 2 * pad_x, 8.0f);
                bh = (std::max)(skel_bounds[3] - skel_bounds[1] + 2 * pad_y, 12.0f);
            } else {
                constexpr float D2R_fb = 3.14159265358979f / 180.0f;
                float focal = (sw * 0.5f) / tanf(game.fov * D2R_fb * 0.5f);
                float dist_u = dist_m * 100.0f;
                if (dist_u < 100.0f) dist_u = 100.0f;
                bh = 180.0f / dist_u * focal;
                bh = (std::max)(bh, 12.0f);
                bh = (std::min)(bh, 120.0f);
                bw = bh * 0.5f;
                bl = sp_test.x - bw * 0.5f;
                bt = sp_test.y - bh;
            }

            if (g_config.show_box)
                DrawCornerBox(bl, bt, bl + bw, bt + bh, g_config.col_box);
            if (g_config.show_info)
                DrawInfo(p, game, bl, bt, bl + bw, bt + bh, g_config.col_name);
            if (g_config.show_hp)
                DrawHPBar(p, bl, bt, bl + bw, bt + bh);

            if (g_config.show_snapline) {
                float foot_x = (bl + bl + bw) * 0.5f;
                float foot_y = bt + bh;
                auto snap = GetBrush(g_config.col_snapline, 0.4f);
                if (snap) m_rt->DrawLine({sw * 0.5f, sh}, {foot_x, foot_y}, snap, 1.0f);
            }
        } else {
            constexpr float D2R = 3.14159265358979f / 180.0f;
            float depth = delta3.Dot(vv.fwd);
            float horiz = delta3.Dot(vv.right);
            float vert  = delta3.Dot(vv.up);
            float sx, sy;
            if (depth > 1.0f) {
                float focal = (sw * 0.5f) / tanf(game.fov * D2R * 0.5f);
                sx = horiz / depth * focal;
                sy = -vert / depth * focal;
            } else {
                sx = horiz;
                sy = -vert;
                if (fabsf(sx) < 0.01f && fabsf(sy) < 0.01f) sx = 1.0f;
            }
            float angle = atan2f(sy, sx);
            float margin = 50.0f;
            float half_w = sw * 0.5f - margin;
            float half_h = sh * 0.5f - margin;
            float ca = cosf(angle), sa = sinf(angle);
            float tx = (fabsf(ca) > 0.001f) ? fabsf(half_w / ca) : 1e9f;
            float ty = (fabsf(sa) > 0.001f) ? fabsf(half_h / sa) : 1e9f;
            float t = (std::min)(tx, ty);
            float ex = sw * 0.5f + ca * t;
            float ey = sh * 0.5f + sa * t;

            float as = 14.0f;
            float ax = ca * as, ay = sa * as;
            float px = -sa * as * 0.5f, py = ca * as * 0.5f;
            D2D1_POINT_2F tri[3] = {
                {ex + ax * 0.3f, ey + ay * 0.3f},
                {ex - ax + px, ey - ay + py},
                {ex - ax - px, ey - ay - py}
            };
            auto glow = GetBrush(COL_CYAN, 0.15f);
            auto edge = GetBrush(COL_CYAN, 0.9f);
            if (glow) {
                m_rt->DrawLine(tri[0], tri[1], glow, 6.0f);
                m_rt->DrawLine(tri[0], tri[2], glow, 6.0f);
                m_rt->DrawLine(tri[1], tri[2], glow, 6.0f);
            }
            if (edge) {
                m_rt->DrawLine(tri[0], tri[1], edge, 2.0f);
                m_rt->DrawLine(tri[0], tri[2], edge, 2.0f);
                m_rt->DrawLine(tri[1], tri[2], edge, 1.5f);
            }
            wchar_t buf[32];
            swprintf_s(buf, L"%.0fm", dist_m);
            float lx = ex - ca * 28.0f;
            float ly = ey - sa * 28.0f;
            auto tb = GetBrush(COL_WHITE, 0.85f);
            if (tb) DrawTextLine(buf, lx - 22, ly - 8, lx + 22, ly + 8, tb, true);
        }
    }

    if (g_config.show_radar)
        DrawRadar(game);

    // Player counter
    int alive = 0, dead = 0, total = 0;
    for (auto& p : game.players) {
        if (p.is_local) continue;
        if (game.local_team >= 0 && p.team == game.local_team) continue;
        total++;
        if (p.is_dead || p.is_extracted) dead++;
        else alive++;
    }
    {
        float cx = sw * 0.5f;
        float cy = 18.0f;
        wchar_t buf[64];
        swprintf_s(buf, L"%d", alive);
        auto gb = GetBrush(COL_NGREEN, 0.95f);
        if (gb) DrawTextLine(buf, cx - 60, cy - 8, cx - 30, cy + 8, gb, false);
        swprintf_s(buf, L"%d", dead);
        auto rb = GetBrush(COL_RED, 0.95f);
        if (rb) DrawTextLine(buf, cx - 10, cy - 8, cx + 20, cy + 8, rb, false);
        swprintf_s(buf, L"/ %d", total);
        auto wb = GetBrush(COL_WHITE, 0.8f);
        if (wb) DrawTextLine(buf, cx + 25, cy - 8, cx + 70, cy + 8, wb, false);
    }
}
