#pragma once
#include "core.h"
#include "game.h"

struct AimConfig {
    bool  enabled       = false;
    float fov           = 8.0f;
    float smooth        = 5.0f;
    float maxDistance    = 500000.0f;
    bool  showFovCircle = true;
    int   aimKey        = 0x02;   // VK_RBUTTON
    bool  holdMode      = true;   // true=hold, false=toggle
};

class Aimbot {
public:
    AimConfig config;

    void Update(GameReader& game);
    bool HasTarget() const { return m_hasTarget; }
    Vec3 TargetHead() const { return m_targetHead; }

private:
    bool  m_hasTarget    = false;
    Vec3  m_targetHead   = {};
    uintptr_t m_lockedPawn = 0;

    float m_lastPitch    = 0;
    float m_lastYaw      = 0;
    bool  m_hasLastAng   = false;

    bool  m_toggled      = false;
    bool  m_prevKeyDown  = false;

    bool SelectTarget(GameReader& game);
    void ApplyAim(GameReader& game);
    void ResetLock();
};
