// v0.4.12: HIDDEN STATE of the game, recorded every tick next to the position (Sample::ext). MEASUREMENT ONLY: nothing here is compared by the baseline gate or any analysis.
//
// Why: on "Wave challenge 11" the real playback and the silent replay had equal x, y and yVel for 668 ticks and then the silent replay turned into a wave one step before the real
// game did. The first thing that differed was the rotation of the cube (tick 569, where it left a slope), which turns its hit box and so decides when a portal is touched. A value
// like that is the SYMPTOM; the question is which value of the game's own state differs first. So every tick of both runs now carries
//   - about 115 named values (the slope and rotation state, every timer, the flags, the number of running actions on the player, the layer's counters, the clock of the scheduler), and
//   - a 16-bit hash of every 32 bytes of the memory of the player object, so that a member that has no name here still shows up (the report says which bytes, and which named members
//     of the SDK's class lie there).
// Pure C++ (no Geode): the game side (src/game/Bridge.cpp) fills the numbers, src/core/Trace.cpp compares and reports them.
#pragma once
#include <cstdint>
#include <limits>

namespace gdfwr {

enum class ExtKind : uint8_t {
    Value,   // a number: differs when |a - b| > 1e-3 (relative 1e-6 for large ones)
    Angle,   // degrees: differs when the difference modulo 360 is > 1e-3
    Flag,    // 0 / 1
    Count,   // a whole number
    Time,    // seconds (a double in the game, kept as a float here): differs when |a - b| > 2e-4
};

// X(id, kind, "what it is"). The ORDER is the order of the csv columns and of the lines; the game side fills the values by `E_<id>`.
#define GDFWR_EXT_VARS(X) \
    X(SlopeRotation,    Angle, "PlayerObject::m_slopeRotation") \
    X(SlopeAngle,       Angle, "PlayerObject::m_slopeAngle") \
    X(SlopeAngleRad,    Value, "PlayerObject::m_slopeAngleRadians") \
    X(RotationSpeed,    Value, "PlayerObject::m_rotationSpeed") \
    X(RotateSpeed,      Value, "PlayerObject::m_rotateSpeed") \
    X(LastRotation,     Angle, "PlayerObject::m_lastRotation") \
    X(UnkAngle1,        Angle, "PlayerObject::m_unkAngle1") \
    X(SlideSlopeAngle,  Angle, "PlayerObject::m_slideSlopeAngle") \
    X(MainLayerRot,     Angle, "rotation of PlayerObject::m_mainLayer") \
    X(IconRot,          Angle, "rotation of PlayerObject::m_iconSprite") \
    X(VehicleRot,       Angle, "rotation of PlayerObject::m_vehicleSprite") \
    X(IsRotating,       Flag,  "PlayerObject::m_isRotating") \
    X(BallSpinning,     Flag,  "PlayerObject::m_ballSpinning") \
    X(IsBallRotating,   Flag,  "PlayerObject::m_isBallRotating") \
    X(IsOnSlope,        Flag,  "PlayerObject::m_isOnSlope") \
    X(WasOnSlope,       Flag,  "PlayerObject::m_wasOnSlope") \
    X(CollidingSlope,   Flag,  "PlayerObject::m_isCollidingWithSlope") \
    X(SlopeDownhill,    Flag,  "PlayerObject::m_slopeIsDownhill") \
    X(CurrentSlopeTop,  Flag,  "PlayerObject::m_isCurrentSlopeTop") \
    X(SlopeSlidingRot,  Flag,  "PlayerObject::m_slopeSlidingMaybeRotated") \
    X(SlopeResnapped,   Flag,  "PlayerObject::m_slopeResnapped") \
    X(ForcedSlopeSlide, Flag,  "PlayerObject::m_forcedSlopeSlide") \
    X(IsSliding,        Flag,  "PlayerObject::m_isSliding") \
    X(OnGround,         Flag,  "PlayerObject::m_isOnGround") \
    X(TouchingGround,   Flag,  "PlayerObject::m_touchingGround") \
    X(StateOnGround,    Flag,  "PlayerObject::m_stateOnGround") \
    X(WasTouchingGround, Flag, "PlayerObject::m_wasTouchingGround") \
    X(IsRising,         Flag,  "PlayerObject::m_isRising") \
    X(HasStartedFalling, Flag, "PlayerObject::m_hasStartedFalling") \
    X(LandedSinceFlip,  Flag,  "PlayerObject::m_landedSinceFlip") \
    X(Locked,           Flag,  "PlayerObject::m_isLocked") \
    X(Dashing,          Flag,  "PlayerObject::m_isDashing") \
    X(GoingLeft,        Flag,  "PlayerObject::m_isGoingLeft") \
    X(NoPotentialSlope, Flag,  "PlayerObject::m_noPotentialSlope") \
    X(MaybeIsColliding, Flag,  "PlayerObject::m_maybeIsColliding") \
    X(WasCollTopBottom, Flag,  "PlayerObject::m_wasCollidingTopOrBottom") \
    X(HasCurrentSlope,  Flag,  "PlayerObject::m_currentSlope is not null") \
    X(HasCurrentSlope2, Flag,  "PlayerObject::m_currentSlope2 is not null") \
    X(HasPotentialSlope, Flag, "PlayerObject::m_currentPotentialSlope is not null") \
    X(PotentialSlopes,  Count, "size of PlayerObject::m_potentialSlopeMap") \
    X(SlopeJumpCount,   Count, "PlayerObject::m_slopeJumpCount") \
    X(CollidingSlopeId, Count, "PlayerObject::m_collidingWithSlopeId") \
    X(LastCollBottom,   Count, "PlayerObject::m_lastCollisionBottom") \
    X(LastCollTop,      Count, "PlayerObject::m_lastCollisionTop") \
    X(LastCollLeft,     Count, "PlayerObject::m_lastCollisionLeft") \
    X(LastCollRight,    Count, "PlayerObject::m_lastCollisionRight") \
    X(StateScale,       Count, "PlayerObject::m_stateScale") \
    X(TotalTime,        Time,  "PlayerObject::m_totalTime") \
    X(SlopeStartTime,   Time,  "PlayerObject::m_slopeStartTime") \
    X(SlopeEndTime,     Time,  "PlayerObject::m_slopeEndTime") \
    X(LastLandTime,     Time,  "PlayerObject::m_lastLandTime") \
    X(LastJumpTime,     Time,  "PlayerObject::m_lastJumpTime") \
    X(LastFlipTime,     Time,  "PlayerObject::m_lastFlipTime") \
    X(ModeChangedTime,  Time,  "PlayerObject::m_gameModeChangedTime") \
    X(ChangedDirTime,   Time,  "PlayerObject::m_changedDirectionsTime") \
    X(LastGroundXDeltaTime, Time, "PlayerObject::m_lastGroundXDeltaTime") \
    X(FlashTime,        Time,  "PlayerObject::m_flashTime") \
    X(LastCheckpointTime, Time, "PlayerObject::m_lastCheckpointTime") \
    X(SlopeJumpResetTime, Time, "PlayerObject::m_slopeJumpResetTime") \
    X(PlatformRideTime, Time,  "PlayerObject::m_platformRideTime") \
    X(LastMovedTime,    Time,  "PlayerObject::m_lastMovedTime") \
    X(SlopeCenterOffset, Value, "PlayerObject::m_slopeCenterOffset") \
    X(SlopeVelocity,    Value, "PlayerObject::m_slopeVelocity") \
    X(CurrentSlopeYVel, Value, "PlayerObject::m_currentSlopeYVelocity") \
    X(LastSlopeSnapY,   Value, "PlayerObject::m_lastSlopeSnapY") \
    X(LastSlopeSnapOffset, Value, "PlayerObject::m_lastSlopeSnapOffset") \
    X(SlopeSpeedBonus,  Value, "PlayerObject::m_slopeSpeedBonus") \
    X(YVelBeforeSlope,  Value, "PlayerObject::m_yVelocityBeforeSlope") \
    X(GroundYVelocity,  Value, "PlayerObject::m_groundYVelocity") \
    X(FallSpeed,        Value, "PlayerObject::m_fallSpeed") \
    X(YStart,           Value, "PlayerObject::m_yStart") \
    X(FallStartY,       Value, "PlayerObject::m_fallStartY") \
    X(AccelerationOrSpeed, Value, "PlayerObject::m_accelerationOrSpeed") \
    X(SnapDistance,     Value, "PlayerObject::m_snapDistance") \
    X(DecelerationRamp, Value, "PlayerObject::m_decelerationRamp") \
    X(FollowSampleTimer, Value, "PlayerObject::m_followSampleTimer") \
    X(DiagonalYStep,    Value, "PlayerObject::m_diagonalYStep") \
    X(GravityMod,       Value, "PlayerObject::m_gravityMod") \
    X(SpeedMultiplier,  Value, "PlayerObject::m_speedMultiplier") \
    X(PlayerSpeed,      Value, "PlayerObject::m_playerSpeed") \
    X(VehicleSize,      Value, "PlayerObject::m_vehicleSize") \
    X(ScaleX,           Value, "scale of the player's node") \
    X(ActPlayer,        Count, "actions running in the action manager on the player's node") \
    X(ActMainLayer,     Count, "actions running on m_mainLayer") \
    X(ActIcon,          Count, "actions running on m_iconSprite") \
    X(ActVehicle,       Count, "actions running on m_vehicleSprite") \
    X(ActTrail,         Count, "actions running on the wave trail / regular trail") \
    X(ActSubtree,       Count, "actions running on the player's node and everything below it") \
    X(ActInternal,      Count, "PlayerObject::m_actionManager internal actions") \
    X(ActiveCount,      Count, "layer: m_activeObjectsCount") \
    X(HazardCount,      Count, "layer: m_hazardCollisionObjectsCount") \
    X(SolidCount,       Count, "layer: m_solidCollisionObjectsCount") \
    X(LeftSection,      Count, "layer: m_leftSectionIndex") \
    X(RightSection,     Count, "layer: m_rightSectionIndex") \
    X(CameraX,          Value, "layer: m_cameraUnzoomedX") \
    X(ExtraDelta,       Value, "layer: m_extraDelta") \
    X(TimePlayed,       Time,  "layer: m_timePlayed") \
    X(TickIndex,        Count, "layer: m_tickIndex") \
    X(ResumeTimer,      Count, "layer: m_resumeTimer") \
    X(GsTotalTime,      Time,  "game state: m_totalTime") \
    X(GsLevelTime,      Time,  "game state: m_levelTime") \
    X(GsTimeWarp,       Value, "game state: m_timeWarp") \
    X(GsCommandIndex,   Count, "game state: m_commandIndex") \
    X(GsStepCommandIndex, Count, "game state: m_stepCommandIndex") \
    X(GsPosHistTime,    Count, "game state: m_positionHistoryTime") \
    X(GsPosHistClock,   Count, "game state: m_positionHistoryClock") \
    X(GsPauseCounter,   Count, "game state: m_pauseCounter") \
    X(GsTweens,         Count, "size of game state m_tweenActions") \
    X(GsDynMove,        Count, "size of game state m_dynamicMoveActions") \
    X(GsDynRotate,      Count, "size of game state m_dynamicRotateActions") \
    X(GsPhysicsObjs,    Count, "size of game state m_gameObjectPhysics") \
    X(GsCameraX,        Value, "game state: m_cameraPosition.x") \
    X(GsCameraY,        Value, "game state: m_cameraPosition.y") \
    X(DirDelta,         Value, "CCDirector delta time of the current display frame") \
    X(DirFrames,        Count, "CCDirector total frames")

enum ExtId : int {
#define GDFWR_X(id, kind, text) E_##id,
    GDFWR_EXT_VARS(GDFWR_X)
#undef GDFWR_X
    kExtCount
};

inline constexpr int kChunkBytes = 32;                   // the memory of the player object is hashed in pieces of this size ...
inline constexpr int kChunkMax = 160;                    // ... at most this many (5120 bytes)
inline constexpr size_t kExtMaxCalls = 12000;            // the real trace keeps Ext for the first 12000 calls (50 s of level time); after that only the positions, to bound the memory

struct Ext {
    float v[kExtCount];            // NaN = the game did not give this value (the member does not exist in this SDK, or the object was not there)
    uint16_t chunk[kChunkMax];     // hash of bytes [i * 32, i * 32 + 32) of the player object
    uint16_t chunkCount = 0;       // how many of them were read (0 = none)
    Ext() {
        for (auto& x : v) x = std::numeric_limits<float>::quiet_NaN();
        for (auto& c : chunk) c = 0;
    }
};

}  // namespace gdfwr
