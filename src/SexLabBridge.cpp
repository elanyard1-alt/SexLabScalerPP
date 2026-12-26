#include "SexLabBridge.h"

#include "Config.h"

namespace SexLabScalerPP {
    namespace {
        RE::BSScript::NF_util::NativeFunctionBase* FindNativeMemberFunc(
            RE::BSScript::Internal::VirtualMachine* vm,
            std::string_view className,
            std::string_view funcName) {
            if (!vm) {
                return nullptr;
            }
            RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> typeInfo;
            if (!vm->GetScriptObjectTypeNoLoad1(RE::BSFixedString(className), typeInfo) || !typeInfo) {
                return nullptr;
            }
            // Walk inheritance chain just in case
            RE::BSScript::ObjectTypeInfo* cur = typeInfo.get();
            while (cur) {
                const auto count = cur->GetNumMemberFuncs();
                const auto* iter = cur->GetMemberFuncIter();
                for (std::uint32_t i = 0; i < count; ++i) {
                    const auto& fn = iter[i].func;
                    if (fn && fn->GetIsNative() && fn->GetName() == funcName) {
                        return static_cast<RE::BSScript::NF_util::NativeFunctionBase*>(fn.get());
                    }
                }
                cur = cur->GetParent();
            }
            return nullptr;
        }

        RE::BSScript::NF_util::NativeFunctionBase* FindNativeStaticFunc(
            RE::BSScript::Internal::VirtualMachine* vm,
            std::string_view className,
            std::string_view funcName) {
            if (!vm) {
                return nullptr;
            }
            RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> typeInfo;
            if (!vm->GetScriptObjectTypeNoLoad1(RE::BSFixedString(className), typeInfo) || !typeInfo) {
                return nullptr;
            }
            const auto count = typeInfo->GetNumGlobalFuncs();
            const auto* iter = typeInfo->GetGlobalFuncIter();
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto& fn = iter[i].func;
                if (fn && fn->GetIsNative() && fn->GetName() == funcName) {
                    return static_cast<RE::BSScript::NF_util::NativeFunctionBase*>(fn.get());
                }
            }
            return nullptr;
        }

        #pragma pack(push, 1)
        struct SyntheticPage {
            std::uint32_t pageSize = sizeof(buf);
            std::byte buf[0x200]{};
        };
        #pragma pack(pop)
        static_assert(offsetof(SyntheticPage, buf) == 0x04);

        bool InvokeNativeSync(
            RE::BSScript::Internal::VirtualMachine* vm,
            RE::BSScript::NF_util::NativeFunctionBase* nativeFn,
            RE::BSScript::Variable& baseValue,
            const std::vector<RE::BSScript::Variable>& args,
            RE::BSScript::Variable& outResult) {
            if (!vm || !nativeFn) {
                return false;
            }
            const std::size_t frameBytes = sizeof(RE::BSScript::StackFrame) + args.size() * sizeof(RE::BSScript::Variable);
            if (frameBytes > sizeof(SyntheticPage::buf)) {
                return false;
            }

            SyntheticPage page{};
            alignas(RE::BSScript::Stack) std::byte stackBuf[sizeof(RE::BSScript::Stack)]{};
            auto* stack = reinterpret_cast<RE::BSScript::Stack*>(stackBuf);
            // Placement-new only the BSTSmallArray so allocator bitfields are 100% compiler-exact.
            using PagesArray = RE::BSTSmallArray<RE::BSScript::Stack::MemoryPageData, 3>;
            new (&stack->pages) PagesArray();
            stack->pages.resize(1);
            auto* memPage = reinterpret_cast<RE::BSScript::MemoryPage*>(&page);
            // Assign raw pointer without ownership transfer, and clear before destroying PagesArray.
            std::memcpy(&stack->pages[0].page, &memPage, sizeof(memPage));
            stack->pages[0].availableMemoryInBytes = 0;
            stack->frames = 1;
            stack->stackID = 0;
            stack->state = RE::BSScript::Stack::State::kRunning;

            auto* frame = reinterpret_cast<RE::BSScript::StackFrame*>(page.buf);
            frame->parent = stack;
            frame->previousFrame = nullptr;
            frame->instructionPointer = 0;
            frame->size = static_cast<std::uint32_t>(args.size());
            frame->instructionsValid = false;
            frame->self = baseValue;
            stack->top = frame;

            auto* argSlots = reinterpret_cast<RE::BSScript::Variable*>(frame + 1);
            for (std::size_t i = 0; i < args.size(); ++i) {
                new (&argSlots[i]) RE::BSScript::Variable(args[i]);
            }

            outResult.SetNone();
            const bool ok = nativeFn->MarshallAndDispatch(baseValue, *vm, 0, outResult, *frame);

            // Destroy placed argument Variables and frame.self so BSFixedString / Array refcounts don't leak.
            for (std::size_t i = 0; i < args.size(); ++i) {
                argSlots[i].~Variable();
            }
            frame->self.~Variable();

            // Crucial: clear SyntheticPage pointer WITHOUT freeing stack memory!
            std::memset(&stack->pages[0].page, 0, sizeof(stack->pages[0].page));
            stack->pages.~PagesArray();
            return ok;
        }

        void AppendLowerUnique(std::vector<std::string>& out, std::string_view tag) {
            auto cleaned = Config::ToLower(Config::Trim(tag));
            if (cleaned.empty()) {
                return;
            }
            if (std::find(out.begin(), out.end(), cleaned) == out.end()) {
                out.push_back(std::move(cleaned));
            }
        }

        bool CallGetString(
            RE::BSScript::Internal::VirtualMachine* vm,
            RE::BSScript::NF_util::NativeFunctionBase* fn,
            const RE::BSTSmartPointer<RE::BSScript::Object>& obj,
            std::string& outStr) {
            RE::BSScript::Variable base;
            base.SetObject(obj);
            RE::BSScript::Variable result;
            if (!InvokeNativeSync(vm, fn, base, {}, result) || !result.IsString()) {
                return false;
            }
            outStr = std::string(result.GetString());
            return true;
        }

        bool CallGetActors(
            RE::BSScript::Internal::VirtualMachine* vm,
            RE::BSScript::NF_util::NativeFunctionBase* fn,
            const RE::BSTSmartPointer<RE::BSScript::Object>& obj,
            std::vector<RE::Actor*>& outActors) {
            outActors.clear();
            RE::BSScript::Variable base;
            base.SetObject(obj);
            RE::BSScript::Variable result;
            if (!InvokeNativeSync(vm, fn, base, {}, result) || !result.IsObjectArray()) {
                return false;
            }
            const auto arr = result.GetArray();
            if (!arr) {
                return false;
            }
            auto* policy = vm->GetObjectHandlePolicy();
            if (!policy) {
                return false;
            }
            outActors.reserve(arr->size());
            for (const auto& elem : *arr) {
                if (!elem.IsObject()) {
                    continue;
                }
                const auto actorObj = elem.GetObject();
                if (!actorObj) {
                    continue;
                }
                auto* actor = static_cast<RE::Actor*>(actorObj->Resolve(static_cast<RE::VMTypeID>(RE::Actor::FORMTYPE)));
                if (!actor && actorObj->GetHandle() != policy->EmptyHandle()) {
                    actor = static_cast<RE::Actor*>(policy->GetObjectForHandle(static_cast<RE::VMTypeID>(RE::Actor::FORMTYPE), actorObj->GetHandle()));
                }
                if (actor) {
                    outActors.push_back(actor);
                }
            }
            return !outActors.empty();
        }

        void CallAppendStringTags(
            RE::BSScript::Internal::VirtualMachine* vm,
            RE::BSScript::NF_util::NativeFunctionBase* fn,
            const std::vector<RE::BSScript::Variable>& args,
            std::vector<std::string>& outTags) {
            if (!fn) {
                return;
            }
            RE::BSScript::Variable base;
            base.SetNone();
            RE::BSScript::Variable result;
            if (!InvokeNativeSync(vm, fn, base, args, result) || !result.IsArray()) {
                return;
            }
            const auto arr = result.GetArray();
            if (!arr) {
                return;
            }
            for (const auto& elem : *arr) {
                if (elem.IsString()) {
                    AppendLowerUnique(outTags, elem.GetString());
                }
            }
        }

        int DecodePapyrusSexMask(std::int32_t mask, RE::Actor* fallbackActor) {
            // SexLab P+ PapyrusSex bitmask: Male=1, Female=2, Futa=4, CrtMale=8, CrtFemale=16
            if ((mask & 24) != 0) {
                return 2;  // Creature
            }
            const bool hasMaleLike = ((mask & 1) != 0) || ((mask & 4) != 0);
            const bool hasFemale = (mask & 2) != 0;
            if (hasMaleLike && !hasFemale) {
                return 0;  // Animation male/active slot (including futa in male role)
            }
            if (hasFemale && !hasMaleLike) {
                return 1;  // Animation female/passive slot
            }
            if (fallbackActor) {
                if (auto* base = fallbackActor->GetActorBase()) {
                    return base->IsFemale() ? 1 : 0;
                }
            }
            return 0;
        }

        int CallGetPositionSex(
            RE::BSScript::Internal::VirtualMachine* vm,
            RE::BSScript::NF_util::NativeFunctionBase* fn,
            std::string_view sceneId,
            std::int32_t posIndex,
            RE::Actor* fallbackActor) {
            if (fn && !sceneId.empty()) {
                RE::BSScript::Variable base;
                base.SetNone();
                RE::BSScript::Variable vScene;
                vScene.SetString(sceneId);
                RE::BSScript::Variable vIdx;
                vIdx.SetSInt(posIndex);
                RE::BSScript::Variable result;
                if (InvokeNativeSync(vm, fn, base, { vScene, vIdx }, result) && result.IsInt()) {
                    return DecodePapyrusSexMask(result.GetSInt(), fallbackActor);
                }
            }
            return DecodePapyrusSexMask(0, fallbackActor);
        }
    }

    RE::TESQuest* SexLabBridge::GetSexLabQuest() {
        auto* handler = RE::TESDataHandler::GetSingleton();
        if (!handler) {
            return nullptr;
        }
        return handler->LookupForm<RE::TESQuest>(kSexLabQuestFormID, kSexLabPlugin);
    }

    bool SexLabBridge::IsSexLabAvailable() {
        return GetSexLabQuest() != nullptr;
    }

    std::vector<ActiveSceneInfo> SexLabBridge::QueryActiveScenes() {
        std::vector<ActiveSceneInfo> out;

        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        auto* quest = GetSexLabQuest();
        if (!vm || !quest) {
            return out;
        }
        auto* policy = vm->GetObjectHandlePolicy();
        if (!policy) {
            return out;
        }
        const auto handle = policy->GetHandleForObject(quest->GetFormType(), quest);
        if (handle == policy->EmptyHandle()) {
            return out;
        }

        RE::BSTSmartPointer<RE::BSScript::Object> slotsObj;
        if (!vm->FindBoundObject(handle, "sslThreadSlots", slotsObj) || !slotsObj) {
            return out;
        }

        auto* threadsVar = slotsObj->GetProperty("Threads");
        if (!threadsVar) {
            threadsVar = slotsObj->GetVariable("::Threads_var");
        }
        if (!threadsVar || !threadsVar->IsObjectArray()) {
            return out;
        }
        const auto threadsArr = threadsVar->GetArray();
        if (!threadsArr) {
            return out;
        }

        auto* fnGetActiveScene = FindNativeMemberFunc(vm, "sslThreadModel", "GetActiveScene");
        auto* fnGetActiveStage = FindNativeMemberFunc(vm, "sslThreadModel", "GetActiveStage");
        auto* fnGetPositions = FindNativeMemberFunc(vm, "sslThreadModel", "GetPositions");
        auto* fnGetSceneTags = FindNativeStaticFunc(vm, "SexLabRegistry", "GetSceneTags");
        auto* fnGetStageTags = FindNativeStaticFunc(vm, "SexLabRegistry", "GetStageTags");
        auto* fnGetPosTags = FindNativeStaticFunc(vm, "SexLabRegistry", "GetPositionTags");
        auto* fnGetPosSex = FindNativeStaticFunc(vm, "SexLabRegistry", "GetPositionSex");

        if (!fnGetActiveScene || !fnGetPositions) {
            static bool s_warned = false;
            if (!s_warned) {
                s_warned = true;
                spdlog::warn("SexLab P+ native functions missing (GetActiveScene={}, GetPositions={}).",
                    fnGetActiveScene != nullptr, fnGetPositions != nullptr);
            }
            return out;
        }

        for (std::uint32_t ti = 0; ti < threadsArr->size(); ++ti) {
            const auto& elem = (*threadsArr)[ti];
            if (!elem.IsObject()) {
                continue;
            }
            const auto threadObj = elem.GetObject();
            if (!threadObj) {
                continue;
            }

            std::string sceneId;
            if (!CallGetString(vm, fnGetActiveScene, threadObj, sceneId) || sceneId.empty()) {
                continue;
            }

            std::vector<RE::Actor*> actors;
            if (!CallGetActors(vm, fnGetPositions, threadObj, actors)) {
                continue;
            }

            ActiveSceneInfo info{};
            info.threadIndex = ti;
            info.sceneId = sceneId;

            if (fnGetActiveStage) {
                CallGetString(vm, fnGetActiveStage, threadObj, info.stageId);
            }

            if (fnGetSceneTags) {
                RE::BSScript::Variable vScene;
                vScene.SetString(info.sceneId);
                CallAppendStringTags(vm, fnGetSceneTags, { vScene }, info.tags);
            }
            if (fnGetStageTags && !info.stageId.empty()) {
                RE::BSScript::Variable vScene;
                vScene.SetString(info.sceneId);
                RE::BSScript::Variable vStage;
                vStage.SetString(info.stageId);
                CallAppendStringTags(vm, fnGetStageTags, { vScene, vStage }, info.tags);
            }

            info.actorIDs.reserve(actors.size());
            info.actorNames.reserve(actors.size());
            info.actorSexes.reserve(actors.size());
            for (std::size_t ai = 0; ai < actors.size(); ++ai) {
                if (fnGetPosTags && !info.stageId.empty()) {
                    RE::BSScript::Variable vScene;
                    vScene.SetString(info.sceneId);
                    RE::BSScript::Variable vStage;
                    vStage.SetString(info.stageId);
                    RE::BSScript::Variable vIdx;
                    vIdx.SetSInt(static_cast<std::int32_t>(ai));
                    CallAppendStringTags(vm, fnGetPosTags, { vScene, vStage, vIdx }, info.tags);
                }
                auto* a = actors[ai];
                info.actorIDs.push_back(a->GetFormID());
                const char* dn = a->GetDisplayFullName();
                info.actorNames.emplace_back((dn && dn[0] != '\0') ? dn : "Actor");
                info.actorSexes.push_back(CallGetPositionSex(vm, fnGetPosSex, info.sceneId, static_cast<std::int32_t>(ai), a));
            }

            out.push_back(std::move(info));
        }

        return out;
    }

    void SexLabBridge::SetActorScaleNative(RE::Actor* actor, float newScale) {
        if (!actor) {
            return;
        }
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm) {
            return;
        }
        auto* policy = vm->GetObjectHandlePolicy();
        if (!policy) {
            return;
        }
        const auto handle = policy->GetHandleForObject(actor->GetFormType(), actor);
        if (handle == policy->EmptyHandle()) {
            return;
        }
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> nullCb{};
        auto* args = RE::MakeFunctionArguments(std::move(newScale));
        if (!vm->DispatchMethodCall2(handle, "ObjectReference", "SetScale", args, nullCb)) {
            spdlog::warn("DispatchMethodCall2(SetScale) failed for actor 0x{:08X}.", actor->GetFormID());
        }
    }
}
