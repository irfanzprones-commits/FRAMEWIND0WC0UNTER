// v0.4.12: reads the HIDDEN STATE of the game (analysis/Ext.hpp): about 115 named values of the player, the layer and the scheduler, and a hash of every 32 bytes of the memory of
// the player object. READ ONLY: nothing here changes the game, nothing compares or decides. Every member is read through a generic lambda with `requires`, so an SDK that does
// not have a member compiles to "not read" (NaN), never to an error.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include <Geode/Geode.hpp>

#include "analysis/Ext.hpp"

namespace gdfwr::game {

// The hidden values of player 1 and the layer at this moment (null when there is no player).
std::shared_ptr<const gdfwr::Ext> readHidden(PlayLayer* pl);

// Should the trace of tick `tick` carry the hidden values? (setting "record-hidden-state", and only the first kExtMaxCalls ticks)
bool hiddenWanted(int tick);

// Reads the setting "record-hidden-state" into State::hiddenOn. Called when a playback (Replay) or an analysis starts, so a change of the setting acts from the next run on.
void hiddenRefresh();

// For every 32-byte chunk of the player object: the names of the members of the SDK's class that lie in it, as text ("" = none known). The first call measures the offsets of the
// members on a live player object (they are the same for every player) and keeps them.
std::vector<std::string> hiddenChunkNames(PlayLayer* pl);

// For the probe's windows of full dumps (Probe.cpp): the actions that run on the player's nodes (class, tag, elapsed / duration) in the director's action manager, the internal
// actions of the player's own action manager, and the nodes below the player that have any. Several lines, each ending in a newline.
std::string actionsText(PlayLayer* pl);

// The memory of the player object as 4-byte words. With `prev` empty (or of another size) every word that is not zero is written; otherwise only the words that changed since the
// last call, with the name of the member they lie in. `prev` is updated.
std::string rawWordsText(PlayerObject* p, std::vector<uint32_t>* prev);

}  // namespace gdfwr::game
