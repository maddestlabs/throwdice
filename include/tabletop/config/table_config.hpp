#pragma once

#include "tabletop/physics/dice_physics.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace tabletop::config {

constexpr size_t kMaxConfigDice = 12;

struct TableConfig {
    bool hasTable{false};
    std::string table;

    bool hasVariant{false};
    std::string variant;

    bool hasDice{false};
    std::vector<tabletop::physics::DieType> dice;

    bool hasActiveDie{false};
    tabletop::physics::DieType activeDie{tabletop::physics::DieType::D6};

    bool hasMotion{false};
    bool motionEnabled{true};
};

/// Returns the default starter configuration (Timber Grain + 2d6,1d20).
TableConfig defaultTableConfig();

/// Applies any fields marked `has*` in `overlay` on top of `base`.
void mergeTableConfig(TableConfig& base, const TableConfig& overlay);

/// Parses a dice pool specification like "2d6+1d20", "4d6,1d8", "d20", "2d6 1d4".
/// Returns false if no valid die tokens were found.
bool parseDiceSpec(const std::string& spec, std::vector<tabletop::physics::DieType>& outDice);

/// Formats a dice pool into compact run-length RPG notation (e.g. "2d6,1d20").
std::string formatDiceSpec(const std::vector<tabletop::physics::DieType>& dice, char separator = ',');

/// Parses a single die type token ("d4", "d6", "d8", "d10", "d12", "d20", or "4".."20").
bool parseDieTypeToken(const std::string& token, tabletop::physics::DieType& outType);

/// Serializes config to a human-readable key=value INI string.
std::string serializeIniConfig(const TableConfig& cfg);

/// Parses a key=value INI string into a TableConfig (only setting `has*` for keys present).
TableConfig parseIniConfig(const std::string& iniText);

/// Serializes table + variant + dice into a clean URL query string (without leading '?').
std::string serializeQueryConfig(const TableConfig& cfg);

/// Parses a URL query string (with or without leading '?' or '#') into a TableConfig.
/// Accepts keys: table/t, variant/option/v, dice/d, active/active_die, motion/m.
TableConfig parseQueryConfig(const std::string& queryString);

#if !defined(__EMSCRIPTEN__)
/// Resolves the default native settings file path for the current OS, or returns `overridePath` if non-empty.
std::string resolveNativeConfigPath(const std::string& overridePath = "");

/// Loads a TableConfig from disk. Returns true if the file existed and was read.
bool loadNativeConfigFile(const std::string& filePath, TableConfig& outCfg);

/// Saves a TableConfig to disk (creating parent directories if needed).
bool saveNativeConfigFile(const std::string& filePath, const TableConfig& cfg);
#endif

} // namespace tabletop::config
