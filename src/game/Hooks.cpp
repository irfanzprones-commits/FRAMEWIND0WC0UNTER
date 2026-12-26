// Game hooks. They only FEED the core (SessionModel) with facts; all decisions live in core/.
#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <cmath>

#include "game/Bridge.hpp"
#include "game/Jobs.hpp"
#include "game/Overlay.hpp"
#include "game/Probe.hpp"
#include "ui/Overlays.hpp"
#include "ui/Panel.hpp"
#include "ui/Skin.hpp"

using namespace geode::prelude;
namespace G = gdfwr::game;

static bool isThePlayLayer(GJBaseGameLayer* l) {
    auto* pl = PlayLayer::get();
    return pl && static_cast<GJBaseGameLayer*>(pl) == l;
}

// ---- input + tick: Part 1, 2.3 / 2.4 --------------------------------------------------------------------------------------
class $modify(GdfwrBaseLayer, GJBaseGameLayer) {
    // The effective button change that the GAME applies to a player (never a device event): Part 1, 2.3.
    void handleButton(bool down, int button, bool isPlayer1) {
        auto& S = G::State::get();
        // v0.4.5: a playback and an analysis belong to the macro alone. Every button change that does NOT come from the mod's own feeding (a finger or a key of the user,
        // another mod) is dropped here, before it reaches the player: clicking as fast as you can no longer disturbs a Replay or a measurement. The macro's own inputs are
        // the calls that the mod makes itself (State::ownButtons, raised by G::OwnButton around them). The game's pause and restart do not come through here (they
        // clear the held state directly); what a pause leaves is put back by G::replayResync when the game is resumed.
        if (G::foreignButtonChange() && isThePlayLayer(this)) {
            if (S.blockedButtons++ == 0) S.blockedFirstTick = G::tickOf(this);
            // v0.3.7 (kept as evidence): what came in during a real playback is noted in the trace. Since 0.4.5 it never reached the player.
            if (S.replay.active && !S.sim.active && button == gdfwr::kJump && S.trace.recording) S.trace.noteForeign(G::tickOf(this), down);
            return;
        }
        if (S.sim.active || button != gdfwr::kJump || !S.session.capturing() || !isThePlayLayer(this)) {
            GJBaseGameLayer::handleButton(down, button, isPlayer1);
            return;
        }
        PlayerObject* p = isPlayer1 ? m_player1 : m_player2;
        bool before = G::holding(p);
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
        bool after = G::holding(p);
        if (before != after) S.session.onButton(isPlayer1 ? 0 : 1, after, G::tickOf(this), "other");  // source: not known at game level
    }

    // One call = one physics tick. The tick counter comes from the game's own level time (never a counter of ours).
    // GD 2.2081: the game passes isHalfTick / isLastTick; the hook just forwards them untouched.
    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        auto& S = G::State::get();
        if (S.sim.active || !isThePlayLayer(this)) {
            if (S.sim.active && isThePlayLayer(this)) {
                S.simCalls.note(dt, isHalfTick, isLastTick);   // v0.3.2: only counted, for the report on the silent replay (Phase 2)
                G::simPre(PlayLayer::get(), G::tickOf(this));  // v0.4.4: the tick of this step; and the inputs of a probe run that the game's own loop applies (State::feed)
            }
            GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
            if (S.sim.active && isThePlayLayer(this)) G::simPost(PlayLayer::get());   // v0.4.9: the end of this step (only a silent display frame records it)
            return;
        }
        int tick = G::tickOf(this);
        double now = m_gameState.m_levelTime;
        // v0.3.2 (Phase 2, measurement only): replayPre takes the trace entry of a real playback FIRST, before the inputs of this tick are applied
        // (the same moment as RealEngineSimulator::runTrial takes its samples), and then feeds the inputs exactly as before. It does not change what is
        // fed or how the game is called.
        int traceIdx = S.replay.active ? G::replayPre(PlayLayer::get(), tick, dt, isHalfTick, isLastTick) : -1;
        if ((S.session.capturing() || S.replay.active) && !S.justReset) {
            // the counter must go up by exactly 1 per call, and one tick must last 1/240 s (Part 1, 2.4)
            if (S.session.capturing() && S.lastTick >= 0 && tick != S.lastTick + 1) S.session.flagSegment(gdfwr::SegFlag::UnreliableTick);
            // TPS watch. v0.3.7: this mod works at 240 TPS and nothing else, so the watch runs while RECORDING and while REPLAYING, and what it sees
            // stops both (G::onTpsViolation, below). The step length is the level clock's move between two whole calls: the call-to-call
            // difference, NOT "the tick went up by one" (a game at 480 TPS moves the tick counter every second call only, and the old test, which
            // needed that, never saw it). Only whole ticks are compared (a half tick has half the length, and a half tick in between makes the
            // difference not comparable), time warp is allowed for, and one odd step (a lag spike, a pause, a checkpoint) is not enough: the step
            // must be wrong kTpsConfirmSteps times in a row.
            if (S.tpsWatch.onCall(now, isHalfTick, double(m_gameState.m_timeWarp), G::kTpsConfirmSteps)) {
                double delta = S.tpsWatch.lastDelta;
                log::warn("GDFWR: the step length looked wrong {} times in a row (delta {} s = about {} TPS, time warp {}, dt {}): not 240 TPS", G::kTpsConfirmSteps, delta,
                          1.0 / delta, m_gameState.m_timeWarp, dt);
                if (S.session.capturing()) S.session.onTpsChange(tick, 240.f, float(1.0 / std::max(1e-6, delta)));
                char b[160];
                std::snprintf(b, sizeof b, "the level clock moved %.6f s per step, about %.0f TPS, instead of 1/240 s", delta, 1.0 / delta);
                S.tpsTripText = b;
                S.tpsTripped = true;
            }
        }
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
        if (traceIdx >= 0) G::replayEnd(PlayLayer::get(), traceIdx);   // v0.3.2: did the game's own call move the level clock?
        S.lastTick = tick;
        S.lastLevelTime = now;
        S.justReset = false;
        if (S.session.capturing()) S.session.checkHold(G::holdState(this, S.session.impliedHold()));
        if (S.tpsTripped) { S.tpsTripped = false; G::onTpsViolation(PlayLayer::get()); }   // v0.3.7: not 240 TPS: stop the recording / replay, say why
    }
};

// ---- level flow: Part 1, 2.2 / 2.5 -----------------------------------------------------------------------------------------
class $modify(GdfwrPlayLayer, PlayLayer) {
    void setupHasCompleted() {
        PlayLayer::setupHasCompleted();
        G::dropReplayHud();   // v0.4.8: a level that is set up has no playback: no ring display of an earlier one may be in this scene
        if (m_uiLayer) m_uiLayer->addChild(gdfwr::ui::RecHud::create(), 100);
    }

    // Called after a death, a restart and a checkpoint load. The segment tree is built here (Part 1, 2.2).
    void resetLevel() {
        auto& S = G::State::get();
        if (S.sim.active) { PlayLayer::resetLevel(); return; }
        int before = G::tickOf(this);
        if (S.replay.active) {
            G::stopReplay(("Replay stopped at tick " + std::to_string(before) + ": the player died or the level was restarted. The macro does not pass here.").c_str(),
                          gdfwr::TraceEnd::Died);
        }
        else G::dropReplayHud();   // v0.4.7: no playback is running, so no ring of an earlier one may be on screen in the new attempt (end screen "Replay", death, restart)
        if (S.session.unfinished()) S.session.noteFps(S.fpsAvg, S.fpsMin);
        PlayLayer::resetLevel();
        int after = G::tickOf(this);
        S.fpsMin = 1000.f;
        S.justReset = true;
        S.lastTick = -1;
        S.lastLevelTime = -1;
        S.tpsWatch.lastTime = -1;   // v0.3.7: a restart / checkpoint load is not a step: nothing to compare with
        S.tpsWatch.halfSeen = false;
        S.tpsWatch.offSteps = 0;
        if (S.pendingStart) {  // the restart that Record triggered: segment 0 starts here
            S.pendingStart = false;
            G::beginSession(this);
            return;
        }
        if (S.session.unfinished()) {
            size_t n = m_checkpointArray ? m_checkpointArray->count() : 0;
            S.session.onReset(before, after, true, G::holdState(this, {0, 0}), n);
        }
    }

    // The game reaches the end of the level HERE (checkForEnd / end trigger): it starts the end animation, and only some REAL
    // time later does it call levelComplete(). Our simulation runs far faster than real time, so it would never see that call
    // and every verification would end with "did not reach the end of the level". In our own run the START of the end
    // animation is the end of the level: remember it and skip the animation (no end screen, no timed action left behind,
    // nothing written to the save data).
    void playEndAnimationToPos(CCPoint position) {
        auto& S = G::State::get();
        if (S.sim.active) { S.sim.done = true; return; }
        PlayLayer::playEndAnimationToPos(position);
    }

    void levelComplete() {
        auto& S = G::State::get();
        if (S.sim.active) { S.sim.done = true; return; }  // verification: no end screen, nothing written to the save data
        if (S.replay.active) G::stopReplay("Replay finished.", gdfwr::TraceEnd::Completed);
        else G::dropReplayHud();
        if (S.session.unfinished()) {
            S.session.complete(G::tickOf(this));
            PlayLayer::levelComplete();
            G::finishRecording(this, gdfwr::EndReason::Completion);
            return;
        }
        PlayLayer::levelComplete();
    }

    void destroyPlayer(PlayerObject* player, GameObject* obj) {
        auto& S = G::State::get();
        if (S.sim.active) {  // our own run: remember who died and what killed it, skip the death animation (the anti-cheat spike is ignored)
            G::simDestroyPlayer(this, player, obj);
            return;
        }
        // v0.4.3 (measurement only): a death during a real playback says what killed the player, so the comparison with the silent replay can name it.
        // v0.4.4: the game's own anti-cheat spike is not a death (the silent replay ignores it too), the object is noted as numbers as well, and the state of the
        // game's collision machinery at this moment goes into the probe's recorder.
        if (S.replay.active && !G::isAnticheatSpike(this, obj)) {
            if (S.trace.recording) {
                S.trace.noteKillObject(obj != nullptr, obj ? int(obj->m_objectID) : 0, obj ? obj->getPositionX() : 0.f, obj ? obj->getPositionY() : 0.f);   // BEFORE noteKill: that one closes the door
                S.trace.noteKill(G::tickOf(this), G::describeKill(player, obj));
            }
            G::probeRealDeath(this, player, obj);
        }
        PlayLayer::destroyPlayer(player, obj);
        if (S.session.capturing() && player && player->m_isDead) S.session.onDeath(G::tickOf(this));
    }

    // Practice-mode checkpoints are the bookmarks of the recording (Part 1, 2.2).
    void storeCheckpoint(CheckpointObject* cp) {
        PlayLayer::storeCheckpoint(cp);
        auto& S = G::State::get();
        if (S.sim.active || !S.session.unfinished()) return;
        S.session.onCheckpointCreated(reinterpret_cast<uint64_t>(cp), G::tickOf(this), G::holdState(this, S.session.impliedHold()),
                                      m_player1->getPositionX(), m_player1->getPositionY());
    }
    void removeCheckpoint(bool first) {
        PlayLayer::removeCheckpoint(first);
        auto& S = G::State::get();
        if (!S.sim.active && S.session.unfinished()) S.session.onCheckpointRemoved(first);
    }
    void removeAllCheckpoints() {
        PlayLayer::removeAllCheckpoints();
        auto& S = G::State::get();
        if (!S.sim.active && S.session.unfinished()) S.session.onAllCheckpointsRemoved();
    }

    void pauseGame(bool b) {
        auto& S = G::State::get();
        if (!S.sim.active && S.session.capturing()) S.session.onGamePause(G::tickOf(this));
        PlayLayer::pauseGame(b);
    }
    void resume() {
        PlayLayer::resume();
        auto& S = G::State::get();
        if (S.replay.active && !S.sim.active) G::replayResync(this);   // v0.4.5: the pause released every button; the macro's hold is put back (see Jobs.cpp)
        else if (!S.replay.active && !S.sim.active) G::dropReplayHud();   // v0.4.8: no playback is running: a ring display that is still on screen belongs to one that is over
        if (S.sim.active || !S.session.capturing()) return;
        S.session.onGameResume(G::tickOf(this), G::holdState(this, S.session.impliedHold()));  // pause fix (Part 1, 2.5)
        S.justReset = true;
    }

    // Leaving the level ends the session: it becomes a PARTIAL recording and is saved (Part 1, 4.1).
    void onQuit() {
        auto& S = G::State::get();
        G::overlayClear();   // v0.4.12: the trails of an analysis never outlive the level
        if (!S.sim.active) {
            G::stopReplay(nullptr, gdfwr::TraceEnd::Left);
            G::finishRecording(this, gdfwr::EndReason::Exit);
            S.resumable.reset();   // v0.3.6: the level is left: a stopped recording of it cannot be continued any more
        }
        PlayLayer::onQuit();
    }
};

class $modify(GdfwrPause, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        G::overlayClear();   // v0.4.12: the pause screen takes the trails away, so that the level can always be left (they are also in _trails.svg)
        // A round button on the LEFT side of the pause screen: v0.4.4 the "frame" button of the texture set; "FW" on the game's own green circle
        // when that picture cannot be loaded.
        CCNode* sprite = nullptr;
        if (gdfwr::ui::skin::available("btn_frame")) {
            sprite = gdfwr::ui::skin::iconButton("frame", gdfwr::ui::skin::Look::Normal, 36.f);
        } else {
            auto label = CCLabelBMFont::create("FW", "bigFont.fnt");
            label->setScale(.8f);
            sprite = CircleButtonSprite::create(label, CircleBaseColor::Green, CircleBaseSize::Medium);
        }
        auto btn = CCMenuItemSpriteExtra::create(sprite, this, menu_selector(GdfwrPause::onGdfwr));
        btn->setID("gdfwr-button"_spr);
        if (auto* menu = this->getChildByID("left-button-menu")) {   // the game's own left column: the layout places it
            menu->addChild(btn);
            menu->updateLayout();
        } else {                                                     // no such menu in this build: our own, at the left edge
            auto win = CCDirector::get()->getWinSize();
            auto m = CCMenu::create();
            m->setID("gdfwr-menu"_spr);
            m->setPosition({38.f, win.height * 0.5f});
            m->addChild(btn);
            this->addChild(m);
        }
    }
    void onGdfwr(CCObject*) { gdfwr::ui::openPanel(); }

    // Part 1, 4.1: leaving while a recording is unfinished asks first and the level stays loaded until the user decides.
    void onQuit(CCObject* sender) {
        auto& S = G::State::get();
        if (!S.sim.active && S.session.unfinished()) {
            createQuickPopup("Recording not finished", "The recording wasn't finished.\nStop recording or continue back?", "Continue back",
                             "Stop recording", [this, sender](FLAlertLayer*, bool stop) {
                                 if (!stop) { this->onResume(nullptr); return; }
                                 G::finishRecording(PlayLayer::get(), gdfwr::EndReason::Exit);
                                 PauseLayer::onQuit(sender);
                             });
            return;
        }
        PauseLayer::onQuit(sender);
    }
};
