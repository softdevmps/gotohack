#pragma once
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <d3d11.h>
#include <dxgi.h>

bool  HookInit();
void  HookRemove();
bool  HookReady();

ID2D1RenderTarget* GetRenderTarget();
IDWriteFactory*    GetDWriteFactory();
float GetScreenW();
float GetScreenH();
