#pragma once
#include "game.h"
#include "aimbot.h"
#include <d2d1.h>
#include <dwrite.h>
#include <unordered_map>

class ESPRenderer {
public:
    ESPRenderer();
    ~ESPRenderer();
    void Render(const GameReader& game, const Aimbot& aim);

private:
    ID2D1RenderTarget* m_rt = nullptr;
    std::unordered_map<uint64_t, ID2D1SolidColorBrush*> m_brushes;
    IDWriteTextFormat* m_fontNormal = nullptr;
    IDWriteTextFormat* m_fontSmall  = nullptr;

    void BindRT(ID2D1RenderTarget* rt);
    void ReleaseBrushes();
    ID2D1SolidColorBrush* GetBrush(uint32_t hex, float a = 1.0f);

    void DrawCornerBox(float l, float t, float r, float b, uint32_t color);
    void DrawSkeleton(const PlayerData& p, const GameReader& game, uint32_t color, float* out_bounds);
    void DrawInfo(const PlayerData& p, const GameReader& game, float l, float t, float r, float b, uint32_t color);
    void DrawHPBar(const PlayerData& p, float l, float t, float r, float b);
    void DrawRadar(const GameReader& game);
    void DrawTextLine(const wchar_t* text, float l, float t, float r, float b,
                      ID2D1SolidColorBrush* brush, bool small_font = false);

    uint32_t TierColor(int tier);
    uint32_t PlayerColor(const PlayerData& p, int local_team);
};
