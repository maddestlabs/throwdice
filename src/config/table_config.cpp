#include "tabletop/config/table_config.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

#if !defined(__EMSCRIPTEN__)
#include <filesystem>
#endif

namespace tabletop::config {

namespace {

std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(start, end - start);
}

std::string toLowerAscii(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

bool parseUnsignedInt(const std::string& s, unsigned int& out) {
    if (s.empty()) return false;
    unsigned int val = 0;
    for (char ch : s) {
        if (ch < '0' || ch > '9') return false;
        const unsigned int digit = static_cast<unsigned int>(ch - '0');
        if (val > 100000u) return false;
        val = val * 10u + digit;
    }
    out = val;
    return true;
}

bool parseBoolToken(const std::string& s, bool& out) {
    const std::string lower = toLowerAscii(trim(s));
    if (lower == "1" || lower == "true" || lower == "on" || lower == "yes") {
        out = true;
        return true;
    }
    if (lower == "0" || lower == "false" || lower == "off" || lower == "no") {
        out = false;
        return true;
    }
    return false;
}

int hexDigitValue(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
    if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
    return -1;
}

std::string urlDecode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '+') {
            out.push_back(' ');
        } else if (s[i] == '%' && i + 2 < s.size()) {
            const int hi = hexDigitValue(s[i + 1]);
            const int lo = hexDigitValue(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
            } else {
                out.push_back(s[i]);
            }
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

std::string urlEncodeComponent(const std::string& s) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        const bool safe = (c >= 'a' && c <= 'z') ||
                          (c >= 'A' && c <= 'Z') ||
                          (c >= '0' && c <= '9') ||
                          c == '-' || c == '_' || c == '.' || c == '~' || c == ',';
        if (safe) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0xF]);
            out.push_back(kHex[c & 0xF]);
        }
    }
    return out;
}

void applyKeyValue(TableConfig& cfg, const std::string& rawKey, const std::string& rawVal) {
    const std::string key = toLowerAscii(trim(rawKey));
    const std::string val = trim(rawVal);
    if (key.empty()) return;

    if (key == "table" || key == "theme" || key == "surface" || key == "t") {
        if (!val.empty()) {
            cfg.hasTable = true;
            cfg.table = val;
        }
    } else if (key == "variant" || key == "option" || key == "finish" || key == "v") {
        cfg.hasVariant = true;
        cfg.variant = val;
    } else if (key == "dice" || key == "pool" || key == "d") {
        std::vector<tabletop::physics::DieType> parsed;
        if (parseDiceSpec(val, parsed) && !parsed.empty()) {
            cfg.hasDice = true;
            cfg.dice = std::move(parsed);
        }
    } else if (key == "active_die" || key == "active" || key == "die") {
        tabletop::physics::DieType dt{};
        if (parseDieTypeToken(val, dt)) {
            cfg.hasActiveDie = true;
            cfg.activeDie = dt;
        }
    } else if (key == "motion" || key == "m") {
        bool b = true;
        if (parseBoolToken(val, b)) {
            cfg.hasMotion = true;
            cfg.motionEnabled = b;
        }
    }
}

} // namespace

TableConfig defaultTableConfig() {
    TableConfig cfg;
    cfg.hasTable = true;
    cfg.table = "timber_grain";
    cfg.hasVariant = true;
    cfg.variant = "amber_oak";
    cfg.hasDice = true;
    cfg.dice = {
        tabletop::physics::DieType::D6,
        tabletop::physics::DieType::D6,
        tabletop::physics::DieType::D20
    };
    cfg.hasActiveDie = true;
    cfg.activeDie = tabletop::physics::DieType::D6;
    cfg.hasMotion = true;
    cfg.motionEnabled = true;
    return cfg;
}

void mergeTableConfig(TableConfig& base, const TableConfig& overlay) {
    if (overlay.hasTable) {
        base.hasTable = true;
        base.table = overlay.table;
        // If overlay changed the table without specifying a variant, clear stale variant
        if (!overlay.hasVariant) {
            base.hasVariant = false;
            base.variant.clear();
        }
    }
    if (overlay.hasVariant) {
        base.hasVariant = true;
        base.variant = overlay.variant;
    }
    if (overlay.hasDice && !overlay.dice.empty()) {
        base.hasDice = true;
        base.dice = overlay.dice;
    }
    if (overlay.hasActiveDie) {
        base.hasActiveDie = true;
        base.activeDie = overlay.activeDie;
    }
    if (overlay.hasMotion) {
        base.hasMotion = true;
        base.motionEnabled = overlay.motionEnabled;
    }
}

bool parseDieTypeToken(const std::string& token, tabletop::physics::DieType& outType) {
    std::string t = toLowerAscii(trim(token));
    if (t.empty()) return false;
    if (t[0] == 'd') t.erase(t.begin());
    unsigned int sides = 0;
    if (!parseUnsignedInt(t, sides)) return false;
    switch (sides) {
        case 4:  outType = tabletop::physics::DieType::D4;  return true;
        case 6:  outType = tabletop::physics::DieType::D6;  return true;
        case 8:  outType = tabletop::physics::DieType::D8;  return true;
        case 10: outType = tabletop::physics::DieType::D10; return true;
        case 12: outType = tabletop::physics::DieType::D12; return true;
        case 20: outType = tabletop::physics::DieType::D20; return true;
        default: return false;
    }
}

bool parseDiceSpec(const std::string& spec, std::vector<tabletop::physics::DieType>& outDice) {
    outDice.clear();
    const std::string lower = toLowerAscii(spec);

    size_t i = 0;
    while (i < lower.size() && outDice.size() < kMaxConfigDice) {
        while (i < lower.size() &&
               (lower[i] == ',' || lower[i] == '+' || lower[i] == ';' ||
                lower[i] == '-' || std::isspace(static_cast<unsigned char>(lower[i])))) {
            ++i;
        }
        if (i >= lower.size()) break;

        size_t j = i;
        while (j < lower.size() &&
               lower[j] != ',' && lower[j] != '+' && lower[j] != ';' &&
               lower[j] != '-' && !std::isspace(static_cast<unsigned char>(lower[j]))) {
            ++j;
        }

        const std::string tok = lower.substr(i, j - i);
        i = j;

        const size_t dPos = tok.find('d');
        if (dPos == std::string::npos) continue;

        unsigned int count = 1;
        if (dPos > 0) {
            if (!parseUnsignedInt(tok.substr(0, dPos), count)) continue;
        }
        if (count == 0) continue;

        tabletop::physics::DieType dt{};
        if (!parseDieTypeToken(tok.substr(dPos), dt)) continue;

        const size_t remaining = kMaxConfigDice - outDice.size();
        const size_t toAdd = std::min<size_t>(count, remaining);
        for (size_t k = 0; k < toAdd; ++k) {
            outDice.push_back(dt);
        }
    }

    return !outDice.empty();
}

std::string formatDiceSpec(const std::vector<tabletop::physics::DieType>& dice, char separator) {
    if (dice.empty()) return "2d6,1d20";
    std::string out;
    size_t i = 0;
    while (i < dice.size()) {
        const auto dt = dice[i];
        size_t run = 1;
        while (i + run < dice.size() && dice[i + run] == dt) {
            ++run;
        }
        if (!out.empty()) out.push_back(separator);
        out += std::to_string(run);
        out += tabletop::physics::dieTypeLabel(dt);
        i += run;
    }
    return out;
}

std::string serializeIniConfig(const TableConfig& cfg) {
    std::ostringstream oss;
    oss << "# ThrowDice table & dice configuration\n";
    if (cfg.hasTable && !cfg.table.empty()) {
        oss << "table=" << cfg.table << "\n";
    }
    if (cfg.hasVariant && !cfg.variant.empty()) {
        oss << "variant=" << cfg.variant << "\n";
    }
    if (cfg.hasDice && !cfg.dice.empty()) {
        oss << "dice=" << formatDiceSpec(cfg.dice, ',') << "\n";
    }
    if (cfg.hasActiveDie) {
        oss << "active_die=" << tabletop::physics::dieTypeLabel(cfg.activeDie) << "\n";
    }
    if (cfg.hasMotion) {
        oss << "motion=" << (cfg.motionEnabled ? "1" : "0") << "\n";
    }
    return oss.str();
}

TableConfig parseIniConfig(const std::string& iniText) {
    TableConfig cfg;
    std::istringstream iss(iniText);
    std::string line;
    while (std::getline(iss, line)) {
        const std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';') continue;
        const size_t eq = trimmed.find('=');
        if (eq == std::string::npos) continue;
        applyKeyValue(cfg, trimmed.substr(0, eq), trimmed.substr(eq + 1));
    }
    return cfg;
}

std::string serializeQueryConfig(const TableConfig& cfg) {
    std::string out;
    auto appendParam = [&](const char* k, const std::string& v) {
        if (v.empty()) return;
        if (!out.empty()) out.push_back('&');
        out += k;
        out.push_back('=');
        out += urlEncodeComponent(v);
    };

    if (cfg.hasTable && !cfg.table.empty()) {
        appendParam("table", cfg.table);
    }
    if (cfg.hasVariant && !cfg.variant.empty()) {
        appendParam("variant", cfg.variant);
    }
    if (cfg.hasDice && !cfg.dice.empty()) {
        appendParam("dice", formatDiceSpec(cfg.dice, ','));
    }
    return out;
}

TableConfig parseQueryConfig(const std::string& queryString) {
    TableConfig cfg;
    std::string qs = trim(queryString);
    if (!qs.empty() && (qs[0] == '?' || qs[0] == '#')) {
        qs.erase(qs.begin());
    }

    size_t pos = 0;
    while (pos < qs.size()) {
        size_t amp = qs.find('&', pos);
        if (amp == std::string::npos) amp = qs.size();
        const std::string pair = qs.substr(pos, amp - pos);
        pos = amp + 1;

        if (pair.empty()) continue;
        const size_t eq = pair.find('=');
        if (eq == std::string::npos) continue;

        const std::string key = urlDecode(pair.substr(0, eq));
        const std::string val = urlDecode(pair.substr(eq + 1));
        applyKeyValue(cfg, key, val);
    }
    return cfg;
}

#if !defined(__EMSCRIPTEN__)

std::string resolveNativeConfigPath(const std::string& overridePath) {
    if (!overridePath.empty()) {
        return overridePath;
    }

    // Portable override: if throwdice.ini exists in the current working directory, use it
    std::error_code ec;
    const std::filesystem::path portablePath("throwdice.ini");
    if (std::filesystem::exists(portablePath, ec) && !ec) {
        return portablePath.string();
    }

#if defined(_WIN32)
    if (const char* appData = std::getenv("APPDATA"); appData && appData[0] != '\0') {
        return (std::filesystem::path(appData) / "ThrowDice" / "settings.ini").string();
    }
    if (const char* userProfile = std::getenv("USERPROFILE"); userProfile && userProfile[0] != '\0') {
        return (std::filesystem::path(userProfile) / ".throwdice" / "settings.ini").string();
    }
#elif defined(__APPLE__)
    if (const char* home = std::getenv("HOME"); home && home[0] != '\0') {
        return (std::filesystem::path(home) / "Library" / "Application Support" / "ThrowDice" / "settings.ini").string();
    }
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && xdg[0] != '\0') {
        return (std::filesystem::path(xdg) / "throwdice" / "settings.ini").string();
    }
    if (const char* home = std::getenv("HOME"); home && home[0] != '\0') {
        return (std::filesystem::path(home) / ".config" / "throwdice" / "settings.ini").string();
    }
#endif

    return "throwdice.ini";
}

bool loadNativeConfigFile(const std::string& filePath, TableConfig& outCfg) {
    if (filePath.empty()) return false;
    std::ifstream in(filePath, std::ios::in | std::ios::binary);
    if (!in.is_open()) return false;
    std::ostringstream oss;
    oss << in.rdbuf();
    outCfg = parseIniConfig(oss.str());
    return true;
}

bool saveNativeConfigFile(const std::string& filePath, const TableConfig& cfg) {
    if (filePath.empty()) return false;
    std::error_code ec;
    const std::filesystem::path p(filePath);
    if (p.has_parent_path()) {
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    std::ofstream out(filePath, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    const std::string content = serializeIniConfig(cfg);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return out.good();
}

#endif // !defined(__EMSCRIPTEN__)

} // namespace tabletop::config
