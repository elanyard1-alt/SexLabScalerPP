#pragma once

#include "PCH.h"

namespace SexLabScalerPP {
    struct ActorSnapshot {
        RE::FormID formID = 0;
        std::string name;
        int sex = 0;  // 0=Male, 1=Female, 2=Creature
        bool isPlayer = false;
        float originalScale = 1.0f;
        float currentScale = 1.0f;
        bool isScaled = false;
    };

    struct SceneSnapshot {
        bool sexlabAvailable = false;
        std::size_t activeThreadCount = 0;
        std::string sceneId;
        std::string stageId;
        std::vector<std::string> tags;
        std::string matchedRuleName;
        std::string matchedTagWord;
        std::vector<ActorSnapshot> actors;
    };

    class EffectManager {
    public:
        static void Initialize();
        static void Shutdown();
        static void SignalStop();
        static void OnPreLoadGame();
        static void OnGameReady();

        // Thread-safe: called from SMF UI thread to wake main-thread refresh immediately.
        static void RequestImmediateRefresh();
        static void RequestRestoreAll();

        // Thread-safe read-only snapshot for UI display.
        static SceneSnapshot GetSnapshot();
    };
}
