#pragma once

#include "PCH.h"

namespace SexLabScalerPP {
    struct ActiveSceneInfo {
        std::uint32_t threadIndex = 0;
        std::string sceneId;
        std::string stageId;
        std::vector<RE::FormID> actorIDs;
        std::vector<std::string> actorNames;
        std::vector<int> actorSexes;  // 0=Male, 1=Female, 2=Creature (from SexLabRegistry or ActorBase)
        std::vector<std::string> tags;  // merged scene tags + stage tags (lowercased)
    };

    class SexLabBridge {
    public:
        static inline constexpr std::string_view kSexLabPlugin = "SexLab.esm";
        static inline constexpr RE::FormID kSexLabQuestFormID = 0x00000D62;

        static RE::TESQuest* GetSexLabQuest();
        static bool IsSexLabAvailable();

        // Must be called on the main game thread.
        static std::vector<ActiveSceneInfo> QueryActiveScenes();

        // Cross-version safe actor ref-scale update via engine ObjectReference.SetScale dispatch.
        // Must be called on the main game thread.
        static void SetActorScaleNative(RE::Actor* actor, float newScale);
    };
}
