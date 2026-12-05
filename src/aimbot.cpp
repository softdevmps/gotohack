#include "aimbot.h"
#include "log.h"
#include <cmath>

static float NormAngle(float v) {
    return fmodf(v + 180.0f + 360.0f, 360.0f) - 180.0f;
}

static float AngleDist(Rot3 cam, Vec3 camPos, Vec3 target) {
    Vec3 d = target - camPos;
    float planar = sqrtf(d.x * d.x + d.y * d.y);
    if (planar < 0.001f) return 999.0f;
    float tp = atan2f(d.z, planar) * (180.0f / 3.14159265f);
    float ty = atan2f(d.y, d.x) * (180.0f / 3.14159265f);
    float dp = NormAngle(tp - cam.pitch);
    float dy = NormAngle(ty - cam.yaw);
    return sqrtf(dp * dp + dy * dy);
}

void Aimbot::ResetLock() {
    m_lockedPawn = 0;
    m_hasLastAng = false;
    m_hasTarget = false;
    m_targetHead = {};
}

bool Aimbot::SelectTarget(GameReader& game) {
    if (!game.camera_ok) return false;

    bool keyDown = (GetAsyncKeyState(config.aimKey) & 0x8000) != 0;
    bool aimActive;
    if (config.holdMode) {
        aimActive = keyDown;
    } else {
        if (keyDown && !m_prevKeyDown)
            m_toggled = !m_toggled;
        m_prevKeyDown = keyDown;
        aimActive = m_toggled;
    }

    if (!aimActive) {
        if (m_lockedPawn) ResetLock();
        return false;
    }

    float bestAngle = config.fov;
    Vec3 bestHead = {};
    uintptr_t bestPawn = 0;

    for (auto& p : game.players) {
        if (p.is_local || p.is_dead || p.is_extracted) continue;
        if (p.team == game.local_team && game.local_team >= 0) continue;
        if (p.hp_cur <= 0) continue;

        uintptr_t usePawn = p.pawn ? p.pawn : p.stale_pawn;
        if (!usePawn) continue;

        Vec3 head = {};
        auto bit = p.bones.find(HEAD_BONE);
        if (bit != p.bones.end()) {
            Vec3 bh = bit->second;
            if (std::isfinite(bh.x) && std::isfinite(bh.y) && std::isfinite(bh.z)) {
                float bd = (bh - p.position).Length();
                if (bd > 10.0f && bd < 350.0f)
                    head = bh;
            }
        }
        if (head.x == 0 && head.y == 0 && head.z == 0)
            head = {p.position.x, p.position.y, p.position.z + 72.5f};

        float dist = (head - game.cam_pos).Length();
        if (dist < 10.0f || dist > config.maxDistance) continue;

        if (m_lockedPawn == usePawn) {
            bestHead = head;
            bestPawn = usePawn;
            bestAngle = AngleDist(game.cam_rot, game.cam_pos, head);
            if (bestAngle > config.fov * 1.75f) {
                ResetLock();
                return false;
            }
            break;
        }

        float angle = AngleDist(game.cam_rot, game.cam_pos, head);
        if (angle < bestAngle) {
            bestAngle = angle;
            bestHead = head;
            bestPawn = usePawn;
        }
    }

    if (!bestPawn) {
        m_hasTarget = false;
        return false;
    }

    if (bestPawn != m_lockedPawn) {
        m_lockedPawn = bestPawn;
        m_hasLastAng = false;
    }

    m_hasTarget = true;
    m_targetHead = bestHead;
    return true;
}

void Aimbot::ApplyAim(GameReader& game) {
    if (!m_hasTarget) return;
    if (!IsValid(game.local_pc)) return;

    uintptr_t rotAddr = game.local_pc + off::PC_ROTATION;

    Vec3 d = m_targetHead - game.cam_pos;
    float planar = sqrtf(d.x * d.x + d.y * d.y);
    if (planar < 0.001f) return;

    float targetPitch = atan2f(d.z, planar) * (180.0f / 3.14159265f);
    float targetYaw   = atan2f(d.y, d.x) * (180.0f / 3.14159265f);
    if (targetPitch < -89.0f || targetPitch > 89.0f) return;

    if (!m_hasLastAng) {
        m_lastPitch = game.cam_rot.pitch;
        m_lastYaw   = game.cam_rot.yaw;
        m_hasLastAng = true;
    }

    float newP, newY;

    if (config.smooth <= 1.0f) {
        newP = targetPitch;
        newY = targetYaw;
    } else {
        float rate = 1.0f / config.smooth;
        float errP = NormAngle(targetPitch - m_lastPitch);
        float errY = NormAngle(targetYaw   - m_lastYaw);

        if (sqrtf(errP * errP + errY * errY) < 0.05f) {
            newP = targetPitch;
            newY = targetYaw;
        } else {
            newP = m_lastPitch + errP * rate;
            newY = m_lastYaw   + errY * rate;
        }
    }

    newP = fmaxf(-89.0f, fminf(89.0f, newP));
    newY = NormAngle(newY);

    m_lastPitch = newP;
    m_lastYaw   = newY;

    __try {
        volatile float* rot = (volatile float*)rotAddr;
        rot[0] = newP;
        rot[1] = newY;
        rot[2] = 0.0f;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void Aimbot::Update(GameReader& game) {
    if (!config.enabled) {
        if (m_lockedPawn) ResetLock();
        m_toggled = false;
        m_prevKeyDown = false;
        m_hasLastAng = false;
        return;
    }
    if (SelectTarget(game))
        ApplyAim(game);
}
