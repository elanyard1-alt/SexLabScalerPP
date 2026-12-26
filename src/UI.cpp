#include "UI.h"

#include "Config.h"
#include "EffectManager.h"
#include "Localization.h"

#include <SKSEMenuFramework.h>

namespace SexLabScalerPP::UI {
    namespace {
        struct RuleEditBuffers {
            std::array<char, 64> name{};
            std::array<char, 256> tags{};
        };

        std::vector<RuleEditBuffers> g_ruleBufs;
        bool g_bufsInitialized = false;

        void SyncRuleBuffers(const Settings& cfg) {
            g_ruleBufs.resize(cfg.scaler.rules.size());
            for (std::size_t i = 0; i < cfg.scaler.rules.size(); ++i) {
                const auto& r = cfg.scaler.rules[i];
                std::fill(g_ruleBufs[i].name.begin(), g_ruleBufs[i].name.end(), '\0');
                std::copy_n(r.name.c_str(), std::min(r.name.size(), g_ruleBufs[i].name.size() - 1), g_ruleBufs[i].name.data());

                const std::string csv = Config::JoinTagsCsv(r.tags);
                std::fill(g_ruleBufs[i].tags.begin(), g_ruleBufs[i].tags.end(), '\0');
                std::copy_n(csv.c_str(), std::min(csv.size(), g_ruleBufs[i].tags.size() - 1), g_ruleBufs[i].tags.data());
            }
            g_bufsInitialized = true;
        }

        void CommitConfig(const Settings& cfg) {
            Config::Set(cfg);
            Config::Save();
            EffectManager::RequestImmediateRefresh();
        }

        const char* SexLabel(int sex) {
            switch (sex) {
                case 0: return TR("sex.male");
                case 1: return TR("sex.female");
                default: return TR("sex.creature");
            }
        }

        const char* TargetModeLabel(int mode) {
            switch (mode) {
                case 0: return TR("scaler.mode_autoword");
                case 1: return TR("scaler.mode_male");
                case 2: return TR("scaler.mode_female");
                case 3: return TR("scaler.mode_tallest");
                case 4: return TR("scaler.mode_shortest");
                default: return TR("scaler.mode_autoword");
            }
        }

        void RenderActiveSceneSection(const SceneSnapshot& snap) {
            ImGuiMCP::SeparatorText(TR("status.header"));

            if (!snap.sexlabAvailable) {
                ImGuiMCP::TextColored(ImGuiMCP::ImVec4{ 0.98f, 0.72f, 0.28f, 1.0f }, "%s", TR("status.no_sexlab"));
                return;
            }

            if (snap.activeThreadCount == 0) {
                ImGuiMCP::TextDisabled("%s", TR("status.idle"));
            } else {
                const auto summary = Localization::Format("status.active_count", snap.activeThreadCount, snap.sceneId);
                ImGuiMCP::TextColored(ImGuiMCP::ImVec4{ 0.45f, 0.92f, 0.55f, 1.0f }, "%s", summary.c_str());

                if (!snap.matchedRuleName.empty()) {
                    const auto ruleTxt = Localization::Format("status.matched_rule", snap.matchedRuleName, snap.matchedTagWord);
                    ImGuiMCP::TextColored(ImGuiMCP::ImVec4{ 0.55f, 0.85f, 1.0f, 1.0f }, "%s", ruleTxt.c_str());
                } else {
                    ImGuiMCP::TextDisabled("%s", TR("status.normal_scene"));
                }

                if (!snap.tags.empty()) {
                    const std::string tagLine = Localization::Format("status.tags", Config::JoinTagsCsv(snap.tags));
                    ImGuiMCP::TextWrapped("%s", tagLine.c_str());
                }

                for (std::size_t i = 0; i < snap.actors.size(); ++i) {
                    const auto& a = snap.actors[i];
                    const std::string actorLine = Localization::Format(
                        "status.actor_row",
                        a.name,
                        SexLabel(a.sex),
                        a.currentScale,
                        a.originalScale);
                    if (a.isScaled) {
                        ImGuiMCP::TextColored(ImGuiMCP::ImVec4{ 0.55f, 0.85f, 1.0f, 1.0f }, "%s", actorLine.c_str());
                    } else {
                        ImGuiMCP::Text("%s", actorLine.c_str());
                    }
                }
            }

            if (ImGuiMCP::Button(TR("status.restore_all"))) {
                EffectManager::RequestRestoreAll();
            }
            if (ImGuiMCP::IsItemHovered()) {
                ImGuiMCP::SetTooltip("%s", TR("status.restore_all_tip"));
            }
        }

        void RenderScalerSection(Settings& cfg, bool& changed) {
            ImGuiMCP::SeparatorText(TR("scaler.header"));

            if (ImGuiMCP::Checkbox(TR("scaler.enable"), &cfg.scaler.enabled)) {
                changed = true;
            }
            ImGuiMCP::TextDisabled("%s", TR("scaler.anchor_tip"));

            if (!g_bufsInitialized || g_ruleBufs.size() != cfg.scaler.rules.size()) {
                SyncRuleBuffers(cfg);
            }

            ImGuiMCP::BeginDisabled(!cfg.scaler.enabled);
            int removeIdx = -1;
            for (std::size_t i = 0; i < cfg.scaler.rules.size(); ++i) {
                auto& r = cfg.scaler.rules[i];
                auto& buf = g_ruleBufs[i];
                ImGuiMCP::PushID(static_cast<int>(i));

                ImGuiMCP::Spacing();
                if (ImGuiMCP::Checkbox("##rule_en", &r.enabled)) {
                    changed = true;
                }
                ImGuiMCP::SameLine();
                ImGuiMCP::SetNextItemWidth(130.0f);
                if (ImGuiMCP::InputText(TR("scaler.rule_name"), buf.name.data(), buf.name.size())) {
                    r.name = buf.name.data();
                    changed = true;
                }
                ImGuiMCP::SameLine();
                if (ImGuiMCP::SmallButton(TR("scaler.rule_delete"))) {
                    removeIdx = static_cast<int>(i);
                }

                ImGuiMCP::Indent(24.0f);
                ImGuiMCP::SetNextItemWidth(260.0f);
                if (ImGuiMCP::InputText(TR("scaler.rule_tags"), buf.tags.data(), buf.tags.size())) {
                    r.tags = Config::SplitTagsCsv(buf.tags.data());
                    changed = true;
                }
                if (ImGuiMCP::IsItemHovered()) {
                    ImGuiMCP::SetTooltip("%s", TR("scaler.rule_tags_tip"));
                }

                ImGuiMCP::SetNextItemWidth(220.0f);
                if (ImGuiMCP::BeginCombo(TR("scaler.rule_target"), TargetModeLabel(r.targetMode))) {
                    for (int m = 0; m <= 4; ++m) {
                        const bool selected = (r.targetMode == m);
                        if (ImGuiMCP::Selectable(TargetModeLabel(m), selected)) {
                            r.targetMode = m;
                            changed = true;
                        }
                        if (selected) {
                            ImGuiMCP::SetItemDefaultFocus();
                        }
                    }
                    ImGuiMCP::EndCombo();
                }

                ImGuiMCP::SetNextItemWidth(220.0f);
                if (ImGuiMCP::SliderFloat(TR("scaler.rule_ratio"), &r.ratio, 0.50f, 1.50f, "%.2fx")) {
                    changed = true;
                }
                if (ImGuiMCP::IsItemHovered()) {
                    ImGuiMCP::SetTooltip("%s", TR("scaler.rule_ratio_tip"));
                }
                ImGuiMCP::Unindent(24.0f);

                ImGuiMCP::PopID();
            }

            if (removeIdx >= 0 && static_cast<std::size_t>(removeIdx) < cfg.scaler.rules.size()) {
                cfg.scaler.rules.erase(cfg.scaler.rules.begin() + removeIdx);
                SyncRuleBuffers(cfg);
                changed = true;
            }

            ImGuiMCP::Spacing();
            if (ImGuiMCP::Button(TR("scaler.add_rule"))) {
                cfg.scaler.rules.push_back(ScaleRule{
                    .enabled = true,
                    .name = "Custom",
                    .tags = {},
                    .targetMode = static_cast<int>(ScaleTargetMode::AutoWord),
                    .ratio = 0.85f
                });
                SyncRuleBuffers(cfg);
                changed = true;
            }
            ImGuiMCP::SameLine();
            if (ImGuiMCP::Button(TR("scaler.reset_rules"))) {
                cfg.scaler.rules = Config::MakeDefaultRules();
                SyncRuleBuffers(cfg);
                changed = true;
            }
            ImGuiMCP::EndDisabled();
        }

        void RenderLanguageSection(Settings& cfg, bool& changed) {
            ImGuiMCP::SeparatorText(TR("lang.header"));

            const auto langs = Localization::GetAvailableLanguages();
            const std::string curCode = Localization::GetCurrentCode();
            std::string curLabel = curCode;
            for (const auto& info : langs) {
                if (info.code == curCode) {
                    curLabel = fmt::format("{} ({})", info.displayName, info.code);
                    break;
                }
            }

            ImGuiMCP::SetNextItemWidth(260.0f);
            if (ImGuiMCP::BeginCombo(TR("lang.select"), curLabel.c_str())) {
                for (const auto& info : langs) {
                    const bool selected = (info.code == curCode);
                    const std::string label = fmt::format("{} ({})", info.displayName, info.code);
                    if (ImGuiMCP::Selectable(label.c_str(), selected)) {
                        if (Localization::SetLanguage(info.code)) {
                            cfg.language = info.code;
                            changed = true;
                        }
                    }
                    if (selected) {
                        ImGuiMCP::SetItemDefaultFocus();
                    }
                }
                ImGuiMCP::EndCombo();
            }
            ImGuiMCP::SameLine();
            if (ImGuiMCP::Button(TR("lang.reload"))) {
                Localization::ReloadLanguages(cfg.language);
            }
            ImGuiMCP::TextDisabled("%s", TR("lang.note"));

            ImGuiMCP::Spacing();
            if (ImGuiMCP::Button(TR("lang.reset_all"))) {
                Config::ResetToDefaults(true);
                cfg = Config::Get();
                SyncRuleBuffers(cfg);
                EffectManager::RequestImmediateRefresh();
            }
        }

        void __stdcall RenderSettings() {
            Settings cfg = Config::Get();
            const SceneSnapshot snap = EffectManager::GetSnapshot();
            bool changed = false;

            const auto verLine = fmt::format("{} v{}", kPluginName, kPluginVersion);
            ImGuiMCP::TextDisabled("%s", verLine.c_str());

            RenderActiveSceneSection(snap);
            ImGuiMCP::Spacing();
            RenderScalerSection(cfg, changed);
            ImGuiMCP::Spacing();
            RenderLanguageSection(cfg, changed);

            if (changed) {
                CommitConfig(cfg);
            }
        }
    }

    void Initialize() {
        if (!SKSEMenuFramework::IsInstalled()) {
            spdlog::error("SKSE Menu Framework (SKSEMenuFramework.dll) is not installed. UI disabled.");
            return;
        }
        SKSEMenuFramework::SetSection(TR("plugin.section"));
        SKSEMenuFramework::AddSectionItem(TR("plugin.settings_item"), RenderSettings);
        spdlog::info("SexLabScalerPP UI initialized via SKSE Menu Framework.");
    }
}
