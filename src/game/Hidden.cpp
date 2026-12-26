// v0.4.12: the hidden state of the game, read at every tick (see Hidden.hpp and analysis/Ext.hpp). Read only.
#include "Hidden.hpp"

#include <Geode/Geode.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <typeinfo>

#include "State.hpp"

using namespace geode::prelude;

namespace gdfwr::game {
namespace {

constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
constexpr int kSubtreeCap = 300;   // nodes looked at below the player (the player's node has a few dozen)

// A value of the game is read only where the SDK has it and it converts to a number; everything else stays NaN ("not read").
#define GDFWR_NUM(ID, EXPR) do { if constexpr (requires { static_cast<float>(EXPR); }) e.v[E_##ID] = static_cast<float>(EXPR); } while (0)
#define GDFWR_PTR(ID, EXPR) do { if constexpr (requires { static_cast<bool>(EXPR); }) e.v[E_##ID] = static_cast<bool>(EXPR) ? 1.f : 0.f; } while (0)
#define GDFWR_SIZE(ID, EXPR) do { if constexpr (requires { (EXPR).size(); }) e.v[E_##ID] = static_cast<float>((EXPR).size()); } while (0)
#define GDFWR_ROT(ID, NODE) do { if constexpr (requires { p->NODE->getRotation(); }) { if (p->NODE) e.v[E_##ID] = static_cast<float>(p->NODE->getRotation()); } } while (0)

// The action API of a node (cocos2d-x: CCNode::numberOfRunningActions, getChildren). Written as templates over the node type, so that an SDK without them compiles to "not read".
template <class N> inline constexpr bool kHasActionApi = requires(N* x) { x->numberOfRunningActions(); x->getChildren(); };
template <class N> inline constexpr bool kHasRunningApi = requires(N* x) { x->numberOfRunningActions(); };
template <class N> unsigned runningOf(N* x) {
    if constexpr (requires { x->numberOfRunningActions(); }) return static_cast<unsigned>(x->numberOfRunningActions());
    else return 0u;
}
template <class N> cocos2d::CCArray* childrenOf(N* x) {
    if constexpr (requires { x->getChildren(); }) return x->getChildren();
    else return nullptr;
}

// The number of actions that run on a node in the action manager the node uses (NaN: no node, or the SDK has no such function).
float actionsOn(cocos2d::CCNode* n) {
    if (!n) return kNaN;
    if constexpr (kHasRunningApi<cocos2d::CCNode>) return static_cast<float>(runningOf(n));
    else return kNaN;
}

// ... on a node and every node below it (at most kSubtreeCap nodes).
float actionsInSubtree(cocos2d::CCNode* root) {
    if (!root) return kNaN;
    if constexpr (kHasActionApi<cocos2d::CCNode>) {
        unsigned total = 0;
        int visited = 0;
        std::vector<cocos2d::CCNode*> stack;
        stack.reserve(64);
        stack.push_back(root);
        while (!stack.empty() && visited < kSubtreeCap) {
            cocos2d::CCNode* n = stack.back();
            stack.pop_back();
            visited++;
            total += runningOf(n);
            if (auto* ch = childrenOf(n)) for (auto* c : CCArrayExt<cocos2d::CCNode*>(ch)) if (c) stack.push_back(c);
        }
        return static_cast<float>(total);
    } else {
        return kNaN;
    }
}

void readPlayer(gdfwr::Ext& e, PlayerObject* pp) {
    [&](auto* p) {
        (void)p;
        GDFWR_NUM(SlopeRotation, p->m_slopeRotation);
        GDFWR_NUM(SlopeAngle, p->m_slopeAngle);
        GDFWR_NUM(SlopeAngleRad, p->m_slopeAngleRadians);
        GDFWR_NUM(RotationSpeed, p->m_rotationSpeed);
        GDFWR_NUM(RotateSpeed, p->m_rotateSpeed);
        GDFWR_NUM(LastRotation, p->m_lastRotation);
        GDFWR_NUM(UnkAngle1, p->m_unkAngle1);
        GDFWR_NUM(SlideSlopeAngle, p->m_slideSlopeAngle);
        GDFWR_ROT(MainLayerRot, m_mainLayer);
        GDFWR_ROT(IconRot, m_iconSprite);
        GDFWR_ROT(VehicleRot, m_vehicleSprite);
        GDFWR_NUM(IsRotating, p->m_isRotating);
        GDFWR_NUM(BallSpinning, p->m_ballSpinning);
        GDFWR_NUM(IsBallRotating, p->m_isBallRotating);
        GDFWR_NUM(IsOnSlope, p->m_isOnSlope);
        GDFWR_NUM(WasOnSlope, p->m_wasOnSlope);
        GDFWR_NUM(CollidingSlope, p->m_isCollidingWithSlope);
        GDFWR_NUM(SlopeDownhill, p->m_slopeIsDownhill);
        GDFWR_NUM(CurrentSlopeTop, p->m_isCurrentSlopeTop);
        GDFWR_NUM(SlopeSlidingRot, p->m_slopeSlidingMaybeRotated);
        GDFWR_NUM(SlopeResnapped, p->m_slopeResnapped);
        GDFWR_NUM(ForcedSlopeSlide, p->m_forcedSlopeSlide);
        GDFWR_NUM(IsSliding, p->m_isSliding);
        GDFWR_NUM(OnGround, p->m_isOnGround);
        GDFWR_NUM(TouchingGround, p->m_touchingGround);
        GDFWR_NUM(StateOnGround, p->m_stateOnGround);
        GDFWR_NUM(WasTouchingGround, p->m_wasTouchingGround);
        GDFWR_NUM(IsRising, p->m_isRising);
        GDFWR_NUM(HasStartedFalling, p->m_hasStartedFalling);
        GDFWR_NUM(LandedSinceFlip, p->m_landedSinceFlip);
        GDFWR_NUM(Locked, p->m_isLocked);
        GDFWR_NUM(Dashing, p->m_isDashing);
        GDFWR_NUM(GoingLeft, p->m_isGoingLeft);
        GDFWR_NUM(NoPotentialSlope, p->m_noPotentialSlope);
        GDFWR_NUM(MaybeIsColliding, p->m_maybeIsColliding);
        GDFWR_NUM(WasCollTopBottom, p->m_wasCollidingTopOrBottom);
        GDFWR_PTR(HasCurrentSlope, p->m_currentSlope);
        GDFWR_PTR(HasCurrentSlope2, p->m_currentSlope2);
        GDFWR_PTR(HasPotentialSlope, p->m_currentPotentialSlope);
        GDFWR_SIZE(PotentialSlopes, p->m_potentialSlopeMap);
        GDFWR_NUM(SlopeJumpCount, p->m_slopeJumpCount);
        GDFWR_NUM(CollidingSlopeId, p->m_collidingWithSlopeId);
        GDFWR_NUM(LastCollBottom, p->m_lastCollisionBottom);
        GDFWR_NUM(LastCollTop, p->m_lastCollisionTop);
        GDFWR_NUM(LastCollLeft, p->m_lastCollisionLeft);
        GDFWR_NUM(LastCollRight, p->m_lastCollisionRight);
        GDFWR_NUM(StateScale, p->m_stateScale);
        GDFWR_NUM(TotalTime, p->m_totalTime);
        GDFWR_NUM(SlopeStartTime, p->m_slopeStartTime);
        GDFWR_NUM(SlopeEndTime, p->m_slopeEndTime);
        GDFWR_NUM(LastLandTime, p->m_lastLandTime);
        GDFWR_NUM(LastJumpTime, p->m_lastJumpTime);
        GDFWR_NUM(LastFlipTime, p->m_lastFlipTime);
        GDFWR_NUM(ModeChangedTime, p->m_gameModeChangedTime);
        GDFWR_NUM(ChangedDirTime, p->m_changedDirectionsTime);
        GDFWR_NUM(LastGroundXDeltaTime, p->m_lastGroundXDeltaTime);
        GDFWR_NUM(FlashTime, p->m_flashTime);
        GDFWR_NUM(LastCheckpointTime, p->m_lastCheckpointTime);
        GDFWR_NUM(SlopeJumpResetTime, p->m_slopeJumpResetTime);
        GDFWR_NUM(PlatformRideTime, p->m_platformRideTime);
        GDFWR_NUM(LastMovedTime, p->m_lastMovedTime);
        GDFWR_NUM(SlopeCenterOffset, p->m_slopeCenterOffset);
        GDFWR_NUM(SlopeVelocity, p->m_slopeVelocity);
        GDFWR_NUM(CurrentSlopeYVel, p->m_currentSlopeYVelocity);
        GDFWR_NUM(LastSlopeSnapY, p->m_lastSlopeSnapY);
        GDFWR_NUM(LastSlopeSnapOffset, p->m_lastSlopeSnapOffset);
        GDFWR_NUM(SlopeSpeedBonus, p->m_slopeSpeedBonus);
        GDFWR_NUM(YVelBeforeSlope, p->m_yVelocityBeforeSlope);
        GDFWR_NUM(GroundYVelocity, p->m_groundYVelocity);
        GDFWR_NUM(FallSpeed, p->m_fallSpeed);
        GDFWR_NUM(YStart, p->m_yStart);
        GDFWR_NUM(FallStartY, p->m_fallStartY);
        GDFWR_NUM(AccelerationOrSpeed, p->m_accelerationOrSpeed);
        GDFWR_NUM(SnapDistance, p->m_snapDistance);
        GDFWR_NUM(DecelerationRamp, p->m_decelerationRamp);
        GDFWR_NUM(FollowSampleTimer, p->m_followSampleTimer);
        GDFWR_NUM(DiagonalYStep, p->m_diagonalYStep);
        GDFWR_NUM(GravityMod, p->m_gravityMod);
        GDFWR_NUM(SpeedMultiplier, p->m_speedMultiplier);
        GDFWR_NUM(PlayerSpeed, p->m_playerSpeed);
        GDFWR_NUM(VehicleSize, p->m_vehicleSize);
        // the nodes of the player and the actions that run on them
        e.v[E_ScaleX] = p->getScaleX();
        if constexpr (requires { p->m_mainLayer; }) e.v[E_ActMainLayer] = actionsOn(p->m_mainLayer);
        if constexpr (requires { p->m_iconSprite; }) e.v[E_ActIcon] = actionsOn(p->m_iconSprite);
        if constexpr (requires { p->m_vehicleSprite; }) e.v[E_ActVehicle] = actionsOn(p->m_vehicleSprite);
        e.v[E_ActPlayer] = actionsOn(p);
        e.v[E_ActSubtree] = actionsInSubtree(p);
        {
            float t = 0;
            bool any = false;
            if constexpr (requires { p->m_waveTrail->numberOfRunningActions(); }) { if (p->m_waveTrail) { t += static_cast<float>(p->m_waveTrail->numberOfRunningActions()); any = true; } }
            if constexpr (requires { p->m_regularTrail->numberOfRunningActions(); }) { if (p->m_regularTrail) { t += static_cast<float>(p->m_regularTrail->numberOfRunningActions()); any = true; } }
            if (any) e.v[E_ActTrail] = t;
        }
        // the player's own action manager (2.2: GJActionManager, stepped by the game's own code, not by the scheduler)
        if constexpr (requires { p->m_actionManager->m_internalActions->count(); }) {
            if (p->m_actionManager && p->m_actionManager->m_internalActions) e.v[E_ActInternal] = static_cast<float>(p->m_actionManager->m_internalActions->count());
        }
    }(pp);
}

void readLayer(gdfwr::Ext& e, PlayLayer* pl) {
    [&](auto* l) {
        (void)l;
        GDFWR_NUM(ActiveCount, l->m_activeObjectsCount);
        GDFWR_NUM(HazardCount, l->m_hazardCollisionObjectsCount);
        GDFWR_NUM(SolidCount, l->m_solidCollisionObjectsCount);
        GDFWR_NUM(LeftSection, l->m_leftSectionIndex);
        GDFWR_NUM(RightSection, l->m_rightSectionIndex);
        GDFWR_NUM(CameraX, l->m_cameraUnzoomedX);
        GDFWR_NUM(ExtraDelta, l->m_extraDelta);
        GDFWR_NUM(TimePlayed, l->m_timePlayed);
        GDFWR_NUM(TickIndex, l->m_tickIndex);
        GDFWR_NUM(ResumeTimer, l->m_resumeTimer);
        GDFWR_NUM(GsTotalTime, l->m_gameState.m_totalTime);
        GDFWR_NUM(GsLevelTime, l->m_gameState.m_levelTime);
        GDFWR_NUM(GsTimeWarp, l->m_gameState.m_timeWarp);
        GDFWR_NUM(GsCommandIndex, l->m_gameState.m_commandIndex);
        GDFWR_NUM(GsStepCommandIndex, l->m_gameState.m_stepCommandIndex);
        GDFWR_NUM(GsPosHistTime, l->m_gameState.m_positionHistoryTime);
        GDFWR_NUM(GsPosHistClock, l->m_gameState.m_positionHistoryClock);
        GDFWR_NUM(GsPauseCounter, l->m_gameState.m_pauseCounter);
        GDFWR_SIZE(GsTweens, l->m_gameState.m_tweenActions);
        GDFWR_SIZE(GsDynMove, l->m_gameState.m_dynamicMoveActions);
        GDFWR_SIZE(GsDynRotate, l->m_gameState.m_dynamicRotateActions);
        GDFWR_SIZE(GsPhysicsObjs, l->m_gameState.m_gameObjectPhysics);
        GDFWR_NUM(GsCameraX, l->m_gameState.m_cameraPosition.x);
        GDFWR_NUM(GsCameraY, l->m_gameState.m_cameraPosition.y);
    }(pl);
}

void readDirector(gdfwr::Ext& e) {
    auto* d = CCDirector::get();
    if (!d) return;
    [&](auto* dir) {
        if constexpr (requires { static_cast<float>(dir->getDeltaTime()); }) e.v[E_DirDelta] = static_cast<float>(dir->getDeltaTime());
        if constexpr (requires { static_cast<float>(dir->getTotalFrames()); }) e.v[E_DirFrames] = static_cast<float>(dir->getTotalFrames());
    }(d);
}

// A 16-bit hash of every 32 bytes of the player object (FNV-1a, folded). The object is read in place; nothing is written.
void hashChunks(gdfwr::Ext& e, PlayerObject* p) {
    const size_t n = std::min(sizeof(PlayerObject), static_cast<size_t>(gdfwr::kChunkMax) * static_cast<size_t>(gdfwr::kChunkBytes));
    auto const* b = reinterpret_cast<unsigned char const*>(p);
    const size_t chunks = (n + gdfwr::kChunkBytes - 1) / gdfwr::kChunkBytes;
    for (size_t c = 0; c < chunks; c++) {
        uint32_t h = 2166136261u;
        const size_t lo = c * gdfwr::kChunkBytes, hi = std::min(n, lo + gdfwr::kChunkBytes);
        for (size_t i = lo; i < hi; i++) { h ^= b[i]; h *= 16777619u; }
        e.chunk[c] = static_cast<uint16_t>((h >> 16) ^ (h & 0xffffu));
    }
    e.chunkCount = static_cast<uint16_t>(chunks);
}

// ---- where the members of the SDK's player class lie (measured on a live object) ------------------------------------------------------------------------------------------
struct Member { char const* name; uint32_t off, size; };

#define GDFWR_PM(NAME) do { if constexpr (requires { std::addressof(p->NAME); sizeof(p->NAME); }) { \
        auto const* a = reinterpret_cast<unsigned char const*>(std::addressof(p->NAME)); \
        r.push_back({#NAME, static_cast<uint32_t>(a - base), static_cast<uint32_t>(sizeof(p->NAME))}); } } while (0)

std::vector<Member> const& memberMap(PlayerObject* pp) {
    static std::vector<Member> s_map;
    static bool s_done = false;
    if (s_done || !pp) return s_map;
    s_done = true;
    std::vector<Member> r;
    [&](auto* p) {
        auto const* base = reinterpret_cast<unsigned char const*>(p);
    GDFWR_PM(m_mainLayer);
    GDFWR_PM(m_wasTeleported);
    GDFWR_PM(m_fixGravityBug);
    GDFWR_PM(m_reverseSync);
    GDFWR_PM(m_yVelocityBeforeSlope);
    GDFWR_PM(m_dashX);
    GDFWR_PM(m_dashY);
    GDFWR_PM(m_dashAngle);
    GDFWR_PM(m_dashStartTime);
    GDFWR_PM(m_dashRing);
    GDFWR_PM(m_slopeStartTime);
    GDFWR_PM(m_justPlacedStreak);
    GDFWR_PM(m_maybeLastGroundObject);
    GDFWR_PM(m_collisionLogTop);
    GDFWR_PM(m_collisionLogBottom);
    GDFWR_PM(m_collisionLogLeft);
    GDFWR_PM(m_collisionLogRight);
    GDFWR_PM(m_lastCollisionBottom);
    GDFWR_PM(m_lastCollisionTop);
    GDFWR_PM(m_lastCollisionLeft);
    GDFWR_PM(m_lastCollisionRight);
    GDFWR_PM(m_prevCollisionBottom);
    GDFWR_PM(m_prevCollisionTop);
    GDFWR_PM(m_currentSlope2);
    GDFWR_PM(m_preLastGroundObject);
    GDFWR_PM(m_slopeAngle);
    GDFWR_PM(m_slopeSlidingMaybeRotated);
    GDFWR_PM(m_quickCheckpointMode);
    GDFWR_PM(m_collidedObject);
    GDFWR_PM(m_lastGroundObject);
    GDFWR_PM(m_collidingWithLeft);
    GDFWR_PM(m_collidingWithRight);
    GDFWR_PM(m_maybeSavedPlayerFrame);
    GDFWR_PM(m_scaleXRelated2);
    GDFWR_PM(m_groundYVelocity);
    GDFWR_PM(m_yVelocityRelated);
    GDFWR_PM(m_scaleXRelated3);
    GDFWR_PM(m_collidingBetweenSteps);
    GDFWR_PM(m_scaleXRelated4);
    GDFWR_PM(m_scaleXRelated5);
    GDFWR_PM(m_isCollidingWithSlope);
    GDFWR_PM(m_dashFireSprite);
    GDFWR_PM(m_isBallRotating);
    GDFWR_PM(m_noPotentialSlope);
    GDFWR_PM(m_currentPotentialSlope);
    GDFWR_PM(m_currentSlope);
    GDFWR_PM(m_slopeCenterOffset);
    GDFWR_PM(m_collidingWithSlopeId);
    GDFWR_PM(m_slopeIsDownhill);
    GDFWR_PM(m_particleSystems);
    GDFWR_PM(m_slopeAngleRadians);
    GDFWR_PM(m_rotateObjectsRelated);
    GDFWR_PM(m_potentialSlopeMap);
    GDFWR_PM(m_rotationSpeed);
    GDFWR_PM(m_rotateSpeed);
    GDFWR_PM(m_isRotating);
    GDFWR_PM(m_ballSpinning);
    GDFWR_PM(m_hasGlow);
    GDFWR_PM(m_isHidden);
    GDFWR_PM(m_ghostType);
    GDFWR_PM(m_ghostTrail);
    GDFWR_PM(m_iconSprite);
    GDFWR_PM(m_iconSpriteSecondary);
    GDFWR_PM(m_iconSpriteWhitener);
    GDFWR_PM(m_iconGlow);
    GDFWR_PM(m_vehicleSprite);
    GDFWR_PM(m_vehicleSpriteSecondary);
    GDFWR_PM(m_birdVehicle);
    GDFWR_PM(m_vehicleSpriteWhitener);
    GDFWR_PM(m_vehicleGlow);
    GDFWR_PM(m_swingFireMiddle);
    GDFWR_PM(m_swingFireBottom);
    GDFWR_PM(m_swingFireTop);
    GDFWR_PM(m_dashSpritesContainer);
    GDFWR_PM(m_regularTrail);
    GDFWR_PM(m_shipStreak);
    GDFWR_PM(m_waveTrail);
    GDFWR_PM(m_speedMultiplier);
    GDFWR_PM(m_yStart);
    GDFWR_PM(m_gravity);
    GDFWR_PM(m_trailingParticleLife);
    GDFWR_PM(m_unk648);
    GDFWR_PM(m_gameModeChangedTime);
    GDFWR_PM(m_ringJumpedSincePress);
    GDFWR_PM(m_maybeReducedEffects);
    GDFWR_PM(m_hasStartedFalling);
    GDFWR_PM(m_shouldTryPlacingCheckpoint);
    GDFWR_PM(m_playEffects);
    GDFWR_PM(m_maybeCanRunIntoBlocks);
    GDFWR_PM(m_hasGroundParticles);
    GDFWR_PM(m_hasShipParticles);
    GDFWR_PM(m_landedSinceFlip);
    GDFWR_PM(m_checkpointTimeout);
    GDFWR_PM(m_lastCheckpointTime);
    GDFWR_PM(m_lastJumpTime);
    GDFWR_PM(m_lastFlipTime);
    GDFWR_PM(m_flashTime);
    GDFWR_PM(m_flashDuration);
    GDFWR_PM(m_flashDelay);
    GDFWR_PM(m_flashMainColor);
    GDFWR_PM(m_flashSecondColor);
    GDFWR_PM(m_lastSpiderFlipTime);
    GDFWR_PM(m_unkBool5);
    GDFWR_PM(m_maybeIsVehicleGlowing);
    GDFWR_PM(m_switchWaveTrailColor);
    GDFWR_PM(m_practiceDeathEffect);
    GDFWR_PM(m_accelerationOrSpeed);
    GDFWR_PM(m_snapDistance);
    GDFWR_PM(m_usedRingThisStep);
    GDFWR_PM(m_usedRings);
    GDFWR_PM(m_objectSnappedTo);
    GDFWR_PM(m_pendingCheckpoint);
    GDFWR_PM(m_onFlyCheckpointTries);
    GDFWR_PM(m_robotSprite);
    GDFWR_PM(m_spiderSprite);
    GDFWR_PM(m_specialGroundHit);
    GDFWR_PM(m_playerGroundParticles);
    GDFWR_PM(m_trailingParticles);
    GDFWR_PM(m_shipClickParticles);
    GDFWR_PM(m_vehicleGroundParticles);
    GDFWR_PM(m_ufoClickParticles);
    GDFWR_PM(m_robotBurstParticles);
    GDFWR_PM(m_dashParticles);
    GDFWR_PM(m_swingBurstParticles1);
    GDFWR_PM(m_swingBurstParticles2);
    GDFWR_PM(m_useLandParticles0);
    GDFWR_PM(m_landParticles0);
    GDFWR_PM(m_landParticles1);
    GDFWR_PM(m_landParticlesAngle);
    GDFWR_PM(m_landParticlesGravityY);
    GDFWR_PM(m_playerStreak);
    GDFWR_PM(m_streakStrokeWidth);
    GDFWR_PM(m_disableStreakTint);
    GDFWR_PM(m_alwaysShowStreak);
    GDFWR_PM(m_shipStreakType);
    GDFWR_PM(m_slopeRotation);
    GDFWR_PM(m_currentSlopeYVelocity);
    GDFWR_PM(m_lastSlopeSnapY);
    GDFWR_PM(m_lastSlopeSnapOffset);
    GDFWR_PM(m_lastSlopeSnapAtFarEdge);
    GDFWR_PM(m_lastSlopeSnapAtNearEdge);
    GDFWR_PM(m_isAccelerating);
    GDFWR_PM(m_isCurrentSlopeTop);
    GDFWR_PM(m_collidedTopMinY);
    GDFWR_PM(m_collidedBottomMaxY);
    GDFWR_PM(m_collidedLeftMaxX);
    GDFWR_PM(m_collidedRightMinX);
    GDFWR_PM(m_fadeOutStreak);
    GDFWR_PM(m_canPlaceCheckpoint);
    GDFWR_PM(m_originalMainColor);
    GDFWR_PM(m_originalSecondColor);
    GDFWR_PM(m_hasCustomGlowColor);
    GDFWR_PM(m_glowColor);
    GDFWR_PM(m_maybeIsColliding);
    GDFWR_PM(m_jumpBuffered);
    GDFWR_PM(m_stateRingJump);
    GDFWR_PM(m_wasJumpBuffered);
    GDFWR_PM(m_wasRobotJump);
    GDFWR_PM(m_stateJumpBuffered);
    GDFWR_PM(m_statePreJump);
    GDFWR_PM(m_touchedRing);
    GDFWR_PM(m_touchedCustomRing);
    GDFWR_PM(m_touchedGravityPortal);
    GDFWR_PM(m_brokeBlockSincePress);
    GDFWR_PM(m_jumpRelatedAC2);
    GDFWR_PM(m_touchedPad);
    GDFWR_PM(m_yVelocity);
    GDFWR_PM(m_fallSpeed);
    GDFWR_PM(m_isOnSlope);
    GDFWR_PM(m_wasOnSlope);
    GDFWR_PM(m_slopeVelocity);
    GDFWR_PM(m_slopeResnapped);
    GDFWR_PM(m_isShip);
    GDFWR_PM(m_isBird);
    GDFWR_PM(m_isBall);
    GDFWR_PM(m_isDart);
    GDFWR_PM(m_isRobot);
    GDFWR_PM(m_isSpider);
    GDFWR_PM(m_isUpsideDown);
    GDFWR_PM(m_isDead);
    GDFWR_PM(m_isOnGround);
    GDFWR_PM(m_isGoingLeft);
    GDFWR_PM(m_isSideways);
    GDFWR_PM(m_isSwing);
    GDFWR_PM(m_reverseCooldown);
    GDFWR_PM(m_maybeReverseSpeed);
    GDFWR_PM(m_reverseSyncStep);
    GDFWR_PM(m_ballRollSpeed);
    GDFWR_PM(m_isDashing);
    GDFWR_PM(m_dashFireFrame);
    GDFWR_PM(m_groundObjectMaterial);
    GDFWR_PM(m_vehicleSize);
    GDFWR_PM(m_playerSpeed);
    GDFWR_PM(m_lastPlayerPos);
    GDFWR_PM(m_lastPortalPos);
    GDFWR_PM(m_lastRotation);
    GDFWR_PM(m_touchingGround);
    GDFWR_PM(m_lastLandTime);
    GDFWR_PM(m_decelerationRamp);
    GDFWR_PM(m_isRising);
    GDFWR_PM(m_lastGroundXDeltaTime);
    GDFWR_PM(m_decreaseBoostSlide);
    GDFWR_PM(m_unkA29);
    GDFWR_PM(m_isLocked);
    GDFWR_PM(m_controlsDisabled);
    GDFWR_PM(m_lastGroundedPos);
    GDFWR_PM(m_touchingRings);
    GDFWR_PM(m_touchedRings);
    GDFWR_PM(m_lastActivatedPortal);
    GDFWR_PM(m_hasEverJumped);
    GDFWR_PM(m_hasEverHitRing);
    GDFWR_PM(m_playerColor1);
    GDFWR_PM(m_playerColor2);
    GDFWR_PM(m_position);
    GDFWR_PM(m_isSecondPlayer);
    GDFWR_PM(m_unkA99);
    GDFWR_PM(m_totalTime);
    GDFWR_PM(m_isBeingSpawnedByDualPortal);
    GDFWR_PM(m_audioScale);
    GDFWR_PM(m_unkAngle1);
    GDFWR_PM(m_diagonalYStep);
    GDFWR_PM(m_defaultMiniIcon);
    GDFWR_PM(m_swapColors);
    GDFWR_PM(m_switchDashFireColor);
    GDFWR_PM(m_followRelated);
    GDFWR_PM(m_playerFollowFloats);
    GDFWR_PM(m_followSampleTimer);
    GDFWR_PM(m_stateOnGround);
    GDFWR_PM(m_unusedFloatA80);
    GDFWR_PM(m_stateBoostY);
    GDFWR_PM(m_stateBoostX);
    GDFWR_PM(m_stateNoWallPush);
    GDFWR_PM(m_stateScale);
    GDFWR_PM(m_platformerXVelocity);
    GDFWR_PM(m_holdingRight);
    GDFWR_PM(m_holdingLeft);
    GDFWR_PM(m_leftPressedFirst);
    GDFWR_PM(m_platformXMove);
    GDFWR_PM(m_hasPlatformMomentum);
    GDFWR_PM(m_platformMomentum);
    GDFWR_PM(m_forcedSlopeSlide);
    GDFWR_PM(m_isSliding);
    GDFWR_PM(m_slopeSpeedBonus);
    GDFWR_PM(m_isOnIce);
    GDFWR_PM(m_platformRideTime);
    GDFWR_PM(m_wasTouchingGround);
    GDFWR_PM(m_wasCollidingTopOrBottom);
    GDFWR_PM(m_slopeJumpCount);
    GDFWR_PM(m_slopeJumpResetTime);
    GDFWR_PM(m_changedDirectionsTime);
    GDFWR_PM(m_slopeEndTime);
    GDFWR_PM(m_isMoving);
    GDFWR_PM(m_forcedSlideLeft);
    GDFWR_PM(m_forcedSlideRight);
    GDFWR_PM(m_lastSlideLeft);
    GDFWR_PM(m_slideSlopeAngle);
    GDFWR_PM(m_unkUnused2);
    GDFWR_PM(m_isPlatformer);
    GDFWR_PM(m_stateNoAutoJump);
    GDFWR_PM(m_stateDartSlide);
    GDFWR_PM(m_stateHitHead);
    GDFWR_PM(m_stateFlipGravity);
    GDFWR_PM(m_gravityMod);
    GDFWR_PM(m_stateForce);
    GDFWR_PM(m_stateForceVector);
    GDFWR_PM(m_affectedByForces);
    GDFWR_PM(m_touchedForceIds);
    GDFWR_PM(m_lastMovedTime);
    GDFWR_PM(m_playerSpeedAC);
    GDFWR_PM(m_fixRobotJump);
    GDFWR_PM(m_holdingButtons);
    GDFWR_PM(m_inputsLocked);
    GDFWR_PM(m_currentRobotAnimation);
    GDFWR_PM(m_gv0123);
    GDFWR_PM(m_iconRequestID);
    GDFWR_PM(m_robotBatchNode);
    GDFWR_PM(m_spiderBatchNode);
    GDFWR_PM(m_unk958);
    GDFWR_PM(m_robotFire);
    GDFWR_PM(m_unkUnused);
    GDFWR_PM(m_gameLayer);
    GDFWR_PM(m_parentLayer);
    GDFWR_PM(m_actionManager);
    GDFWR_PM(m_isOutOfBounds);
    GDFWR_PM(m_fallStartY);
    GDFWR_PM(m_disablePlayerSqueeze);
    GDFWR_PM(m_robotAnimation1Enabled);
    GDFWR_PM(m_robotAnimation2Enabled);
    GDFWR_PM(m_spiderAnimationEnabled);
    GDFWR_PM(m_ignoreDamage);
    GDFWR_PM(m_enable22Changes);
    GDFWR_PM(m_enableImpulseFix);
    }(pp);
    std::sort(r.begin(), r.end(), [](Member const& a, Member const& b) { return a.off < b.off; });
    s_map = std::move(r);
    return s_map;
}
#undef GDFWR_PM

std::string hex8(uint32_t w) { char b[16]; std::snprintf(b, sizeof b, "0x%08x", unsigned(w)); return b; }

// "m_slopeRotation" or "m_slopeRotation+4" for a byte offset inside the player object ("?" when no member of the SDK's class covers it)
std::string memberAt(std::vector<Member> const& map, uint32_t off) {
    for (auto const& m : map) {
        if (off >= m.off && off < m.off + std::max<uint32_t>(m.size, 1)) {
            char b[96];
            if (off == m.off) std::snprintf(b, sizeof b, "%s", m.name);
            else std::snprintf(b, sizeof b, "%s+%u", m.name, unsigned(off - m.off));
            return b;
        }
    }
    return "?";
}

// ---- the actions that run on a node, listed from the action manager's table ---------------------------------------------------------------------------------------------------
// The scheduler's action manager keeps its running actions in a hash table (protected member m_pTargets, one element per target). A derived class may take the address of a protected
// member; where the SDK's class has another layout the requires-expression is false and the listing says so.
struct ActionPeek : cocos2d::CCActionManager {
    // f(action) for every action that runs on `target`; returns false when the table cannot be read in this SDK
    template <class F>
    static bool each(cocos2d::CCActionManager* am, cocos2d::CCObject* target, F&& f) {
        return [&](auto* self) -> bool {
            (void)self;
            using Self = std::remove_pointer_t<decltype(self)>;
            if constexpr (requires { &Self::m_pTargets; }) {
                auto pm = &Self::m_pTargets;
                auto* el = am->*pm;
                int guard = 0;
                while (el && guard++ < 100000) {
                    if constexpr (requires { el->target; el->actions->num; el->actions->arr[0]; el->hh.next; }) {
                        if (el->target == target && el->actions) {
                            for (unsigned i = 0; i < static_cast<unsigned>(el->actions->num); i++) f(static_cast<cocos2d::CCAction*>(el->actions->arr[i]));
                        }
                        el = static_cast<decltype(el)>(el->hh.next);
                    } else {
                        return false;
                    }
                }
                return true;
            } else {
                return false;
            }
        }(static_cast<ActionPeek*>(nullptr));
    }
};

std::string actionText(cocos2d::CCAction* a) {
    if (!a) return "(null)";
    std::string s = typeid(*a).name();
    char b[160];
    [&](auto* x) {
        if constexpr (requires { x->getTag(); }) { std::snprintf(b, sizeof b, " tag %d", int(x->getTag())); s += b; }
        if constexpr (requires { x->isDone(); }) s += x->isDone() ? " done" : "";
    }(a);
    if (auto* iv = dynamic_cast<cocos2d::CCActionInterval*>(a)) {
        [&](auto* x) {
            if constexpr (requires { x->getElapsed(); x->getDuration(); }) { std::snprintf(b, sizeof b, " elapsed %.5f of %.5f", double(x->getElapsed()), double(x->getDuration())); s += b; }
        }(iv);
    }
    return s;
}

// One line for a node: its class, the number of actions that run on it and what they are.
void nodeActionsLine(std::string& out, char const* label, cocos2d::CCNode* n, bool& listable) {
    if (!n) { out += std::string("  ") + label + ": (no node)\n"; return; }
    char b[160];
    const float cnt = actionsOn(n);
    std::snprintf(b, sizeof b, "  %s (%s): %s action(s)", label, typeid(*n).name(), std::isnan(cnt) ? "?" : std::to_string(int(cnt)).c_str());
    out += b;
    auto* dir = CCDirector::get();
    auto* am = dir ? dir->getActionManager() : nullptr;
    if (am && !std::isnan(cnt) && cnt > 0) {
        std::string list;
        const bool ok = ActionPeek::each(am, n, [&](cocos2d::CCAction* a) { list += (list.empty() ? "" : "; ") + actionText(a); });
        if (!ok) listable = false;
        else if (!list.empty()) out += ": " + list;
    }
    out += "\n";
}
}  // namespace

// ---- the public functions -------------------------------------------------------------------------------------------------------------------------------------------------

bool hiddenWanted(int tick) {
    auto& S = State::get();
    return S.hiddenOn && tick >= 0 && static_cast<size_t>(tick) < gdfwr::kExtMaxCalls;
}

void hiddenRefresh() {
    State::get().hiddenOn = Mod::get()->getSettingValue<bool>("record-hidden-state");
}

std::shared_ptr<const gdfwr::Ext> readHidden(PlayLayer* pl) {
    if (!pl || !pl->m_player1) return nullptr;
    auto e = std::make_shared<gdfwr::Ext>();
    readPlayer(*e, pl->m_player1);
    readLayer(*e, pl);
    readDirector(*e);
    hashChunks(*e, pl->m_player1);
    return e;
}

std::vector<std::string> hiddenChunkNames(PlayLayer* pl) {
    static std::vector<std::string> s_names;
    static bool s_done = false;
    if (s_done) return s_names;
    if (!pl || !pl->m_player1) return {};
    s_done = true;
    auto const& map = memberMap(pl->m_player1);
    const size_t n = std::min(sizeof(PlayerObject), static_cast<size_t>(gdfwr::kChunkMax) * static_cast<size_t>(gdfwr::kChunkBytes));
    const size_t chunks = (n + gdfwr::kChunkBytes - 1) / gdfwr::kChunkBytes;
    s_names.assign(chunks, std::string());
    std::vector<int> counts(chunks, 0);
    const uint32_t firstOwn = map.empty() ? 0u : map.front().off;
    for (auto const& m : map) {
        const size_t c0 = m.off / gdfwr::kChunkBytes, c1 = (m.off + std::max<uint32_t>(m.size, 1) - 1) / gdfwr::kChunkBytes;
        for (size_t c = c0; c <= c1 && c < chunks; c++) {
            if (counts[c]++ < 8) s_names[c] += (s_names[c].empty() ? "" : ", ") + std::string(m.name);
            else if (counts[c] == 9) s_names[c] += ", ...";
        }
    }
    // the bytes before the first member of the player class belong to the classes it is built on (the node, the game object: its hit box, flags, section indices ...)
    for (size_t c = 0; c < chunks; c++) {
        if ((c + 1) * gdfwr::kChunkBytes <= firstOwn) s_names[c] = "base classes (CCNode / GameObject)";
        else if (c * gdfwr::kChunkBytes < firstOwn) s_names[c] = "base classes (CCNode / GameObject)" + std::string(s_names[c].empty() ? "" : ", ") + s_names[c];
    }
    return s_names;
}

std::string actionsText(PlayLayer* pl) {
    std::string out;
    if (!pl || !pl->m_player1) return out;
    auto* p = pl->m_player1;
    bool listable = true;
    out += "actions running in the scheduler's action manager (class, tag, elapsed of duration):\n";
    nodeActionsLine(out, "player node", p, listable);
    [&](auto* q) {
        if constexpr (requires { q->m_mainLayer; }) nodeActionsLine(out, "m_mainLayer", q->m_mainLayer, listable);
        if constexpr (requires { q->m_iconSprite; }) nodeActionsLine(out, "m_iconSprite", q->m_iconSprite, listable);
        if constexpr (requires { q->m_vehicleSprite; }) nodeActionsLine(out, "m_vehicleSprite", q->m_vehicleSprite, listable);
        if constexpr (requires { q->m_waveTrail; }) { if (q->m_waveTrail) nodeActionsLine(out, "m_waveTrail", q->m_waveTrail, listable); }
        if constexpr (requires { q->m_regularTrail; }) { if (q->m_regularTrail) nodeActionsLine(out, "m_regularTrail", q->m_regularTrail, listable); }
    }(p);
    // every other node below the player that has an action
    if constexpr (kHasActionApi<cocos2d::CCNode>) {
        std::vector<std::pair<cocos2d::CCNode*, int>> stack;
        stack.push_back({p, 0});
        int visited = 0, shown = 0;
        while (!stack.empty() && visited < kSubtreeCap) {
            auto [n, depth] = stack.back();
            stack.pop_back();
            visited++;
            if (n != p && runningOf(n) > 0 && shown < 40) {
                shown++;
                char label[64];
                std::snprintf(label, sizeof label, "below the player, depth %d", depth);
                nodeActionsLine(out, label, n, listable);
            }
            if (auto* ch = childrenOf(n)) for (auto* c : CCArrayExt<cocos2d::CCNode*>(ch)) if (c) stack.push_back({c, depth + 1});
        }
        char b[96];
        std::snprintf(b, sizeof b, "  (%d nodes below the player looked at, %d with actions listed)\n", visited - 1, shown);
        out += b;
    }
    if (!listable) out += "  (the table of the scheduler's action manager cannot be read in this SDK: only the counts are known)\n";
    // the internal actions of the player's own action manager
    [&](auto* q) {
        if constexpr (requires { q->m_actionManager->m_internalActions->allKeys(); q->m_actionManager->m_internalActions->objectForKey(0); }) {
            if (q->m_actionManager && q->m_actionManager->m_internalActions) {
                auto* dict = q->m_actionManager->m_internalActions;
                char b[96];
                std::snprintf(b, sizeof b, "internal actions of the player's own action manager: %u\n", unsigned(dict->count()));
                out += b;
                if (auto* keys = dict->allKeys()) {
                    for (auto* k : CCArrayExt<cocos2d::CCObject*>(keys)) {
                        if (!k) continue;
                        int key = 0;
                        if (auto* ci = dynamic_cast<cocos2d::CCInteger*>(k)) key = ci->getValue();
                        auto* a = dynamic_cast<cocos2d::CCAction*>(dict->objectForKey(key));
                        std::snprintf(b, sizeof b, "  key %d: ", key);
                        out += b + actionText(a) + "\n";
                    }
                }
            }
        }
    }(p);
    return out;
}

std::string rawWordsText(PlayerObject* p, std::vector<uint32_t>* prev) {
    std::string out;
    if (!p) return out;
    const size_t bytes = std::min(sizeof(PlayerObject), static_cast<size_t>(gdfwr::kChunkMax) * static_cast<size_t>(gdfwr::kChunkBytes));
    const size_t n = bytes / 4;
    std::vector<uint32_t> cur(n);
    std::memcpy(cur.data(), reinterpret_cast<unsigned char const*>(p), n * 4);
    auto const& map = memberMap(p);
    char b[160];
    if (!prev || prev->size() != n) {
        out += "raw words of the player object (every word that is not zero; offset = member):\n";
        int shown = 0;
        for (size_t i = 0; i < n; i++) {
            if (cur[i] == 0) continue;
            std::snprintf(b, sizeof b, "  +0x%03x %s = %s\n", unsigned(i * 4), memberAt(map, static_cast<uint32_t>(i * 4)).c_str(), hex8(cur[i]).c_str());
            out += b;
            shown++;
        }
        std::snprintf(b, sizeof b, "  (%d of %zu words are not zero)\n", shown, n);
        out += b;
    } else {
        int changed = 0;
        for (size_t i = 0; i < n; i++) {
            if (cur[i] == (*prev)[i]) continue;
            std::snprintf(b, sizeof b, "  +0x%03x %s: %s -> %s\n", unsigned(i * 4), memberAt(map, static_cast<uint32_t>(i * 4)).c_str(), hex8((*prev)[i]).c_str(), hex8(cur[i]).c_str());
            out += b;
            changed++;
        }
        std::snprintf(b, sizeof b, "  (%d word(s) of the player object changed since the last dump)\n", changed);
        out += b;
    }
    if (prev) *prev = std::move(cur);
    return out;
}

#undef GDFWR_NUM
#undef GDFWR_PTR
#undef GDFWR_SIZE
#undef GDFWR_ROT

}  // namespace gdfwr::game
