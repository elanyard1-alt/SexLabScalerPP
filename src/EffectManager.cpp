#include "EffectManager.h"

#include "Config.h"
#include "SexLabBridge.h"

namespace SexLabScalerPP {
    namespace {
        struct ScaleState {
            float originalScale = 1.0f;
            float baseHeight = 1.0f;
            float appliedScale = 1.0f;
            bool captured = false;
            bool modified = false;
        };

        // Main-thread-only runtime state
        std::unordered_map<RE::FormID, ScaleState> g_scales;
        std::unordered_set<RE::FormID> g_lastSceneActors;

        // Cross-thread coordination
        std::mutex g_stateMutex;
        SceneSnapshot g_snapshot{};

        struct WorkerControl {
            std::atomic_bool running{ false };
            std::atomic_bool dirty{ false };
            std::mutex wakeMutex;
            std::condition_variable wakeCv;
        };

        // Heap-allocated control block intentionally never destroyed so detached worker
        // and atexit SignalStop() can never hit static destruction UAF or std::terminate.
        WorkerControl& GetWorkerControl() {
            static auto* ctrl = new WorkerControl();
            return *ctrl;
        }

        std::atomic_bool g_gameLoaded{ false };
        std::atomic_bool g_sceneActiveHint{ false };
        std::atomic_bool g_tickInFlight{ false };
        std::atomic_bool g_pendingRestoreAll{ false };
        std::string g_lastLogSig;

        class ModEventSink final : public RE::BSTEventSink<SKSE::ModCallbackEvent> {
        public:
            RE::BSEventNotifyControl ProcessEvent(
                const SKSE::ModCallbackEvent* a_event,
                RE::BSTEventSource<SKSE::ModCallbackEvent>*) override {
                if (!a_event) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                const std::string_view name = a_event->eventName;
                if (name == "HookAnimationStarting" ||
                    name == "HookAnimationStart" ||
                    name == "HookStageStart" ||
                    name == "HookAnimationEnding" ||
                    name == "HookAnimationEnd" ||
                    name == "AnimationStart" ||
                    name == "StageStart" ||
                    name == "AnimationEnd") {
                    EffectManager::RequestImmediateRefresh();
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };

        ModEventSink g_modEventSink;
        bool g_sinkRegistered = false;

        RE::Actor* LookupActor(RE::FormID id) {
            auto* form = RE::TESForm::LookupByID(id);
            auto* actor = form ? form->As<RE::Actor>() : nullptr;
            if (!actor || actor->IsDeleted() || actor->IsDisabled()) {
                return nullptr;
            }
            return actor;
        }

        float SafeGetRefScale(RE::Actor* actor) {
            if (!actor) {
                return 1.0f;
            }
            const auto raw = actor->GetReferenceRuntimeData().refScale;
            return (raw > 0) ? (static_cast<float>(raw) / 100.0f) : 1.0f;
        }

        float SafeGetRaceHeight(RE::Actor* actor) {
            if (!actor) {
                return 1.0f;
            }
            if (const auto* npc = actor->GetActorBase()) {
                const float h = npc->GetHeight();
                if (h > 0.05f) {
                    return h;
                }
            }
            return 1.0f;
        }

        void RestoreActorScale(RE::FormID id) {
            auto it = g_scales.find(id);
            if (it == g_scales.end()) {
                return;
            }
            if (auto* actor = LookupActor(id)) {
                const float liveRefScale = SafeGetRefScale(actor);
                if (it->second.modified ||
                    std::abs(liveRefScale - it->second.originalScale) > 0.005f ||
                    std::abs(it->second.appliedScale - it->second.originalScale) > 0.005f) {
                    spdlog::info("Restore scale actor 0x{:08X} -> refScale={:.2f} (live={:.2f}, applied={:.2f})",
                        id, it->second.originalScale, liveRefScale, it->second.appliedScale);
                    SexLabBridge::SetActorScaleNative(actor, it->second.originalScale);
                }
            }
            g_scales.erase(it);
        }

        struct RuleMatch {
            const ScaleRule* rule = nullptr;
            std::string matchedWord;
        };

        RuleMatch MatchScaleRule(const ScalerConfig& cfg, const std::vector<std::string>& sceneTags) {
            if (!cfg.enabled || sceneTags.empty()) {
                return {};
            }
            for (const auto& rule : cfg.rules) {
                if (!rule.enabled || rule.tags.empty()) {
                    continue;
                }
                for (const auto& ruleTag : rule.tags) {
                    const auto lowerRuleTag = Config::ToLower(ruleTag);
                    for (const auto& sTag : sceneTags) {
                        if (sTag == lowerRuleTag) {
                            return { &rule, lowerRuleTag };
                        }
                    }
                }
            }
            return {};
        }

        std::vector<std::size_t> SelectTargetIndices(
            const ScaleRule& rule,
            std::string_view matchedWord,
            const ActiveSceneInfo& scene,
            const std::vector<float>& origHeights) {
            std::vector<std::size_t> indices;
            const std::size_t n = scene.actorIDs.size();
            if (n == 0) {
                return indices;
            }

            int mode = rule.targetMode;
            if (mode == static_cast<int>(ScaleTargetMode::AutoWord)) {
                const auto w = Config::ToLower(matchedWord);
                if (w.find("shota") != std::string::npos ||
                    w.find("male") != std::string::npos ||
                    w.find("boy") != std::string::npos) {
                    mode = static_cast<int>(ScaleTargetMode::Male);
                } else if (w.find("petite") != std::string::npos ||
                           w.find("female") != std::string::npos ||
                           w.find("girl") != std::string::npos) {
                    mode = static_cast<int>(ScaleTargetMode::Female);
                } else if (w.find("bigguy") != std::string::npos ||
                           w.find("big") != std::string::npos ||
                           w.find("tall") != std::string::npos) {
                    mode = static_cast<int>(ScaleTargetMode::Male);
                } else {
                    mode = static_cast<int>(ScaleTargetMode::Female);
                }
            }

            if (mode == static_cast<int>(ScaleTargetMode::Male)) {
                for (std::size_t i = 0; i < n; ++i) {
                    if (scene.actorSexes[i] == 0) indices.push_back(i);
                }
                if (indices.empty() && rule.ratio > 1.0f) {
                    std::size_t best = 0;
                    for (std::size_t i = 1; i < n; ++i) {
                        if (origHeights[i] > origHeights[best]) best = i;
                    }
                    indices.push_back(best);
                }
            } else if (mode == static_cast<int>(ScaleTargetMode::Female)) {
                for (std::size_t i = 0; i < n; ++i) {
                    if (scene.actorSexes[i] == 1) indices.push_back(i);
                }
                if (indices.empty() && rule.ratio < 1.0f) {
                    std::size_t best = 0;
                    for (std::size_t i = 1; i < n; ++i) {
                        if (origHeights[i] < origHeights[best]) best = i;
                    }
                    indices.push_back(best);
                }
            } else if (mode == static_cast<int>(ScaleTargetMode::Tallest)) {
                std::size_t best = 0;
                for (std::size_t i = 1; i < n; ++i) {
                    if (origHeights[i] > origHeights[best]) best = i;
                }
                indices.push_back(best);
            } else if (mode == static_cast<int>(ScaleTargetMode::Shortest)) {
                std::size_t best = 0;
                for (std::size_t i = 1; i < n; ++i) {
                    if (origHeights[i] < origHeights[best]) best = i;
                }
                indices.push_back(best);
            }

            // If everyone matched (e.g. same-sex scene with Male/Female mode), fallback to Tallest/Shortest
            // so we never scale both partners identically when ratio != 1.0.
            if (indices.size() >= n && n >= 2) {
                indices.clear();
                std::size_t best = 0;
                if (rule.ratio > 1.0f) {
                    for (std::size_t i = 1; i < n; ++i) {
                        if (origHeights[i] > origHeights[best]) best = i;
                    }
                } else {
                    for (std::size_t i = 1; i < n; ++i) {
                        if (origHeights[i] < origHeights[best]) best = i;
                    }
                }
                indices.push_back(best);
            }

            return indices;
        }

        void RestoreAllInternal() {
            std::vector<RE::FormID> scaleIDs;
            for (const auto& [id, _] : g_scales) scaleIDs.push_back(id);
            for (const auto id : scaleIDs) RestoreActorScale(id);

            g_lastSceneActors.clear();
        }

        void TickMainThread() {
            if (!g_gameLoaded.load() || !GetWorkerControl().running.load()) {
                return;
            }
            auto* main = RE::Main::GetSingleton();
            if (!main || main->quitGame) {
                g_gameLoaded.store(false);
                return;
            }

            if (g_pendingRestoreAll.exchange(false)) {
                RestoreAllInternal();
            }

            const Settings cfg = Config::Get();
            const bool sexlabOk = SexLabBridge::IsSexLabAvailable();
            const auto scenes = sexlabOk ? SexLabBridge::QueryActiveScenes() : std::vector<ActiveSceneInfo>{};
            auto* player = RE::PlayerCharacter::GetSingleton();
            const RE::FormID playerID = player ? player->GetFormID() : 0;

            if (scenes.empty()) {
                g_sceneActiveHint.store(false);
            } else {
                g_sceneActiveHint.store(true);
            }

            std::unordered_set<RE::FormID> currentActors;
            for (const auto& s : scenes) {
                for (const auto id : s.actorIDs) {
                    currentActors.insert(id);
                }
            }

            // Cleanup actors who left any active SexLab scene
            for (const auto oldId : g_lastSceneActors) {
                if (!currentActors.contains(oldId)) {
                    RestoreActorScale(oldId);
                }
            }
            if (currentActors.empty() && !g_lastSceneActors.empty()) {
                RestoreAllInternal();
            }
            g_lastSceneActors = currentActors;

            SceneSnapshot snap{};
            snap.sexlabAvailable = sexlabOk;
            snap.activeThreadCount = scenes.size();

            // Apply tag-based scaling per active scene
            for (std::size_t si = 0; si < scenes.size(); ++si) {
                const auto& scene = scenes[si];
                const std::size_t n = scene.actorIDs.size();
                std::vector<RE::Actor*> actors(n, nullptr);
                std::vector<float> origHeights(n, 1.0f);

                for (std::size_t i = 0; i < n; ++i) {
                    auto* a = LookupActor(scene.actorIDs[i]);
                    actors[i] = a;
                    if (!a) continue;
                    auto& st = g_scales[scene.actorIDs[i]];
                    if (!st.captured) {
                        st.originalScale = SafeGetRefScale(a);
                        st.baseHeight = SafeGetRaceHeight(a);
                        st.appliedScale = st.originalScale;
                        st.captured = true;
                    }
                    origHeights[i] = st.originalScale * st.baseHeight;
                }

                // 1) Tag-based scaling (normal animations untouched -> OStim Anchor Align handles them!)
                const auto match = MatchScaleRule(cfg.scaler, scene.tags);
                std::unordered_set<std::size_t> targetSet;
                if (match.rule && std::abs(match.rule->ratio - 1.0f) > 0.001f) {
                    const auto targets = SelectTargetIndices(*match.rule, match.matchedWord, scene, origHeights);
                    for (const auto idx : targets) {
                        targetSet.insert(idx);
                    }
                }

                for (std::size_t i = 0; i < n; ++i) {
                    auto* a = actors[i];
                    if (!a) continue;
                    const auto id = scene.actorIDs[i];
                    auto& st = g_scales[id];

                    float desired = st.originalScale;
                    bool shouldScale = false;
                    if (match.rule && targetSet.contains(i)) {
                        shouldScale = true;
                        if (match.rule->ratio > 1.0f) {
                            // Strictly enlarge target only; never shrink anyone.
                            desired = std::clamp(st.originalScale * match.rule->ratio, 0.45f, 1.60f);
                        } else {
                            float refHeight = 0.0f;
                            for (std::size_t j = 0; j < n; ++j) {
                                if (!targetSet.contains(j) && actors[j]) {
                                    refHeight = std::max(refHeight, origHeights[j]);
                                }
                            }
                            if (refHeight > 0.05f && st.baseHeight > 0.05f) {
                                desired = std::clamp((refHeight * match.rule->ratio) / st.baseHeight, 0.45f, 1.50f);
                            } else {
                                desired = std::clamp(st.originalScale * match.rule->ratio, 0.45f, 1.50f);
                            }
                        }
                    }

                    if (std::abs(desired - st.appliedScale) > 0.005f ||
                        (!shouldScale && std::abs(SafeGetRefScale(a) - st.originalScale) > 0.005f)) {
                        spdlog::info("Scale update actor 0x{:08X} ({}): {:.2f} -> {:.2f} (origRef={:.2f}, raceH={:.2f}, rule='{}', tag='{}')",
                            id, scene.actorNames[i], st.appliedScale, desired, st.originalScale, st.baseHeight,
                            match.rule ? match.rule->name : "none", match.matchedWord);
                        SexLabBridge::SetActorScaleNative(a, desired);
                        st.appliedScale = desired;
                        st.modified = shouldScale;
                    }
                }

                // Change-only diagnostic log per scene/stage/rule
                if (si == 0) {
                    std::string sexesStr;
                    for (std::size_t i = 0; i < n; ++i) {
                        if (i > 0) sexesStr += ",";
                        sexesStr += std::to_string(scene.actorSexes[i]);
                    }
                    const std::string sig = fmt::format("{}|{}|{}|{}|{}",
                        scene.sceneId, scene.stageId, sexesStr,
                        match.rule ? match.rule->name : "", match.matchedWord);
                    if (sig != g_lastLogSig) {
                        g_lastLogSig = sig;
                        spdlog::info("Scene active: id='{}' stage='{}' sexes=[{}] tags=[{}] matched='{}' ('{}')",
                            scene.sceneId, scene.stageId, sexesStr, Config::JoinTagsCsv(scene.tags),
                            match.rule ? match.rule->name : "none", match.matchedWord);
                    }
                }

                // 2) Populate UI snapshot from the first active scene
                for (std::size_t i = 0; i < n; ++i) {
                    auto* a = actors[i];
                    if (!a) continue;
                    const auto id = scene.actorIDs[i];
                    const bool isPlayer = (id == playerID);
                    if (si == 0) {
                        const auto& st = g_scales[id];
                        snap.actors.push_back(ActorSnapshot{
                            .formID = id,
                            .name = scene.actorNames[i],
                            .sex = scene.actorSexes[i],
                            .isPlayer = isPlayer,
                            .originalScale = st.originalScale,
                            .currentScale = st.appliedScale,
                            .isScaled = st.modified
                        });
                    }
                }

                if (si == 0) {
                    snap.sceneId = scene.sceneId;
                    snap.stageId = scene.stageId;
                    snap.tags = scene.tags;
                    if (match.rule) {
                        snap.matchedRuleName = match.rule->name;
                        snap.matchedTagWord = match.matchedWord;
                    }
                }
            }

            {
                std::scoped_lock lock(g_stateMutex);
                g_snapshot = std::move(snap);
            }
        }

        void ScheduleTick() {
            if (!g_gameLoaded.load() || !GetWorkerControl().running.load()) {
                return;
            }
            auto* main = RE::Main::GetSingleton();
            if (!main || main->quitGame) {
                g_gameLoaded.store(false);
                return;
            }
            bool expected = false;
            if (!g_tickInFlight.compare_exchange_strong(expected, true)) {
                return;
            }
            if (auto* task = SKSE::GetTaskInterface()) {
                task->AddTask([]() {
                    TickMainThread();
                    g_tickInFlight.store(false);
                });
            } else {
                g_tickInFlight.store(false);
            }
        }

        void WorkerLoop() {
            auto& ctrl = GetWorkerControl();
            while (ctrl.running.load()) {
                bool wasDirty = false;
                {
                    std::unique_lock lock(ctrl.wakeMutex);
                    ctrl.wakeCv.wait_for(lock, std::chrono::milliseconds(250), [&ctrl]() {
                        return !ctrl.running.load() || ctrl.dirty.load();
                    });
                    wasDirty = ctrl.dirty.exchange(false);
                }
                if (!ctrl.running.load()) {
                    break;
                }
                auto* main = RE::Main::GetSingleton();
                if (!main || main->quitGame) {
                    g_gameLoaded.store(false);
                    break;
                }
                if (g_gameLoaded.load() && (g_sceneActiveHint.load() || wasDirty)) {
                    ScheduleTick();
                }
            }
        }
    }

    void EffectManager::Initialize() {
        g_gameLoaded.store(true);

        if (!g_sinkRegistered) {
            if (auto* src = SKSE::GetModCallbackEventSource()) {
                src->AddEventSink(&g_modEventSink);
                g_sinkRegistered = true;
            }
        }

        auto& ctrl = GetWorkerControl();
        if (!ctrl.running.exchange(true)) {
            std::thread(WorkerLoop).detach();
        }

        spdlog::info("EffectManager initialized.");
        RequestImmediateRefresh();
    }

    void EffectManager::Shutdown() {
        auto& ctrl = GetWorkerControl();
        ctrl.running.store(false);
        g_gameLoaded.store(false);
        ctrl.wakeCv.notify_all();
    }

    void EffectManager::SignalStop() {
        auto& ctrl = GetWorkerControl();
        ctrl.running.store(false);
        g_gameLoaded.store(false);
        ctrl.wakeCv.notify_all();
    }

    void EffectManager::OnPreLoadGame() {
        // Close the tick gate FIRST so no queued/incoming tick touches mid-load forms.
        g_gameLoaded.store(false);
        g_scales.clear();
        g_lastSceneActors.clear();
        g_lastLogSig.clear();
        g_sceneActiveHint.store(false);
        g_pendingRestoreAll.store(false);
        g_tickInFlight.store(false);
        {
            std::scoped_lock lock(g_stateMutex);
            g_snapshot = SceneSnapshot{};
        }
    }

    void EffectManager::OnGameReady() {
        g_scales.clear();
        g_lastSceneActors.clear();
        g_lastLogSig.clear();
        g_sceneActiveHint.store(false);
        g_pendingRestoreAll.store(false);
        g_tickInFlight.store(false);
        {
            std::scoped_lock lock(g_stateMutex);
            g_snapshot = SceneSnapshot{};
        }
        g_gameLoaded.store(true);
        RequestImmediateRefresh();
    }

    void EffectManager::RequestImmediateRefresh() {
        auto& ctrl = GetWorkerControl();
        g_sceneActiveHint.store(true);
        ctrl.dirty.store(true);
        ctrl.wakeCv.notify_all();
    }

    void EffectManager::RequestRestoreAll() {
        g_pendingRestoreAll.store(true);
        RequestImmediateRefresh();
    }

    SceneSnapshot EffectManager::GetSnapshot() {
        std::scoped_lock lock(g_stateMutex);
        return g_snapshot;
    }
}
