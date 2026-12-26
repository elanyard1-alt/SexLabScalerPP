#include "Config.h"

namespace SexLabScalerPP {
    std::string Config::Trim(std::string_view sv) {
        std::size_t start = 0;
        while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
            ++start;
        }
        std::size_t end = sv.size();
        while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
            --end;
        }
        return std::string(sv.substr(start, end - start));
    }

    std::string Config::ToLower(std::string_view sv) {
        std::string out(sv);
        std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return out;
    }

    std::vector<std::string> Config::SplitTagsCsv(std::string_view csv) {
        std::vector<std::string> out;
        std::size_t pos = 0;
        while (pos <= csv.size()) {
            const auto comma = csv.find(',', pos);
            const auto tok = (comma == std::string_view::npos) ? csv.substr(pos) : csv.substr(pos, comma - pos);
            auto cleaned = ToLower(Trim(tok));
            if (!cleaned.empty()) {
                if (std::find(out.begin(), out.end(), cleaned) == out.end()) {
                    out.push_back(std::move(cleaned));
                }
            }
            if (comma == std::string_view::npos) {
                break;
            }
            pos = comma + 1;
        }
        return out;
    }

    std::string Config::JoinTagsCsv(const std::vector<std::string>& tags) {
        std::string out;
        for (std::size_t i = 0; i < tags.size(); ++i) {
            if (i > 0) {
                out += ", ";
            }
            out += tags[i];
        }
        return out;
    }

    std::filesystem::path Config::GetConfigPath() {
        return std::filesystem::path("Data") / "SKSE" / "Plugins" / "SexLabScalerPP" / "config.json";
    }

    std::vector<ScaleRule> Config::MakeDefaultRules() {
        return {
            ScaleRule{
                .enabled = true,
                .name = "Shota",
                .tags = { "shota" },
                .targetMode = static_cast<int>(ScaleTargetMode::AutoWord),
                .ratio = 0.80f
            },
            ScaleRule{
                .enabled = true,
                .name = "Petite",
                .tags = { "petite" },
                .targetMode = static_cast<int>(ScaleTargetMode::AutoWord),
                .ratio = 0.80f
            },
            ScaleRule{
                .enabled = true,
                .name = "BigGuy",
                .tags = { "bigguy" },
                .targetMode = static_cast<int>(ScaleTargetMode::Male),
                .ratio = 1.15f
            }
        };
    }

    Settings Config::MakeDefaultSettings() {
        Settings s{};
        s.language = "en";
        s.scaler.enabled = true;
        s.scaler.rules = MakeDefaultRules();
        return s;
    }

    void Config::Sanitize(Settings& s) {
        if (s.language.empty()) {
            s.language = "en";
        }
        for (auto& r : s.scaler.rules) {
            r.name = Trim(r.name);
            if (r.name.empty()) {
                r.name = "Rule";
            }
            std::vector<std::string> cleanTags;
            for (const auto& t : r.tags) {
                auto ct = ToLower(Trim(t));
                if (!ct.empty() && std::find(cleanTags.begin(), cleanTags.end(), ct) == cleanTags.end()) {
                    cleanTags.push_back(std::move(ct));
                }
            }
            r.tags = std::move(cleanTags);
            r.targetMode = std::clamp(r.targetMode, 0, 4);
            r.ratio = std::clamp(r.ratio, 0.50f, 1.50f);
        }
    }

    void Config::Load() {
        const auto path = GetConfigPath();
        std::scoped_lock lock(s_mutex);
        s_settings = MakeDefaultSettings();

        if (!std::filesystem::exists(path)) {
            spdlog::info("Config '{}' not found; creating defaults.", path.string());
            std::filesystem::create_directories(path.parent_path());
            // Release lock before Save()? Just write inline.
            nlohmann::json j;
            j["language"] = s_settings.language;
            j["scaler"]["enabled"] = s_settings.scaler.enabled;
            j["scaler"]["rules"] = nlohmann::json::array();
            for (const auto& r : s_settings.scaler.rules) {
                j["scaler"]["rules"].push_back({
                    { "enabled", r.enabled },
                    { "name", r.name },
                    { "tags", r.tags },
                    { "targetMode", r.targetMode },
                    { "ratio", r.ratio }
                });
            }
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            if (out.is_open()) {
                out << j.dump(2) << '\n';
            }
            return;
        }

        try {
            std::ifstream in(path, std::ios::binary);
            std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (content.size() >= 3 &&
                static_cast<unsigned char>(content[0]) == 0xEF &&
                static_cast<unsigned char>(content[1]) == 0xBB &&
                static_cast<unsigned char>(content[2]) == 0xBF) {
                content.erase(0, 3);
            }
            const auto j = nlohmann::json::parse(content);
            if (j.contains("language") && j["language"].is_string()) {
                s_settings.language = j["language"].get<std::string>();
            }
            if (j.contains("scaler") && j["scaler"].is_object()) {
                const auto& sc = j["scaler"];
                if (sc.contains("enabled") && sc["enabled"].is_boolean()) {
                    s_settings.scaler.enabled = sc["enabled"].get<bool>();
                }
                if (sc.contains("rules") && sc["rules"].is_array()) {
                    s_settings.scaler.rules.clear();
                    for (const auto& item : sc["rules"]) {
                        if (!item.is_object()) {
                            continue;
                        }
                        ScaleRule r{};
                        if (item.contains("enabled") && item["enabled"].is_boolean()) r.enabled = item["enabled"].get<bool>();
                        if (item.contains("name") && item["name"].is_string()) r.name = item["name"].get<std::string>();
                        if (item.contains("tags") && item["tags"].is_array()) {
                            for (const auto& t : item["tags"]) {
                                if (t.is_string()) r.tags.push_back(t.get<std::string>());
                            }
                        } else if (item.contains("tags") && item["tags"].is_string()) {
                            r.tags = SplitTagsCsv(item["tags"].get<std::string>());
                        }
                        if (item.contains("targetMode") && item["targetMode"].is_number_integer()) {
                            r.targetMode = item["targetMode"].get<int>();
                        }
                        if (item.contains("ratio") && item["ratio"].is_number()) {
                            r.ratio = item["ratio"].get<float>();
                        }
                        s_settings.scaler.rules.push_back(std::move(r));
                    }
                }
            }
            Sanitize(s_settings);
            spdlog::info("Loaded config from '{}' (rules={}, lang='{}').",
                path.string(), s_settings.scaler.rules.size(), s_settings.language);
        } catch (const std::exception& e) {
            spdlog::error("Failed to parse config '{}': {}. Using defaults.", path.string(), e.what());
            s_settings = MakeDefaultSettings();
        }
    }

    bool Config::Save() {
        const auto path = GetConfigPath();
        Settings copy;
        {
            std::scoped_lock lock(s_mutex);
            Sanitize(s_settings);
            copy = s_settings;
        }
        try {
            std::filesystem::create_directories(path.parent_path());
            nlohmann::json j;
            j["language"] = copy.language;
            j["scaler"]["enabled"] = copy.scaler.enabled;
            j["scaler"]["rules"] = nlohmann::json::array();
            for (const auto& r : copy.scaler.rules) {
                j["scaler"]["rules"].push_back({
                    { "enabled", r.enabled },
                    { "name", r.name },
                    { "tags", r.tags },
                    { "targetMode", r.targetMode },
                    { "ratio", r.ratio }
                });
            }

            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) {
                spdlog::error("Failed to open config '{}' for writing.", path.string());
                return false;
            }
            out << j.dump(2) << '\n';
            return true;
        } catch (const std::exception& e) {
            spdlog::error("Failed to save config '{}': {}", path.string(), e.what());
            return false;
        }
    }

    Settings Config::Get() {
        std::scoped_lock lock(s_mutex);
        return s_settings;
    }

    void Config::Set(const Settings& next) {
        std::scoped_lock lock(s_mutex);
        s_settings = next;
        Sanitize(s_settings);
    }

    void Config::ResetToDefaults(bool preserveLanguage) {
        {
            std::scoped_lock lock(s_mutex);
            const std::string lang = s_settings.language;
            s_settings = MakeDefaultSettings();
            if (preserveLanguage) {
                s_settings.language = lang;
            }
        }
        Save();
    }
}
