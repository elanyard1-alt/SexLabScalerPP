#pragma once

#include "PCH.h"

namespace SexLabScalerPP {
    enum class ScaleTargetMode : int {
        AutoWord = 0,  // Word-level: shota/male/boy -> Male, petite/female/girl -> Female, bigguy/big/tall -> Tallest
        Male = 1,
        Female = 2,
        Tallest = 3,
        Shortest = 4
    };

    struct ScaleRule {
        bool enabled = true;
        std::string name;
        std::vector<std::string> tags;
        int targetMode = static_cast<int>(ScaleTargetMode::AutoWord);
        float ratio = 0.80f;  // < 1.0 shrinks target relative to partner; > 1.0 enlarges target only
    };

    struct ScalerConfig {
        bool enabled = true;
        std::vector<ScaleRule> rules;
    };

    struct Settings {
        std::string language = "en";
        ScalerConfig scaler;
    };

    class Config {
    public:
        static std::filesystem::path GetConfigPath();
        static std::vector<ScaleRule> MakeDefaultRules();
        static Settings MakeDefaultSettings();
        static void Load();
        static bool Save();
        static Settings Get();
        static void Set(const Settings& next);
        static void ResetToDefaults(bool preserveLanguage = true);

        static std::string Trim(std::string_view sv);
        static std::string ToLower(std::string_view sv);
        static std::vector<std::string> SplitTagsCsv(std::string_view csv);
        static std::string JoinTagsCsv(const std::vector<std::string>& tags);

    private:
        static void Sanitize(Settings& s);

        static inline std::mutex s_mutex;
        static inline Settings s_settings = MakeDefaultSettings();
    };
}
