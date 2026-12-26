#include "PCH.h"

#include "Config.h"
#include "EffectManager.h"
#include "Localization.h"
#include "UI.h"

#include <cstdlib>

namespace {
    void SetupLogging() {
        auto logDir = SKSE::log::log_directory();
        if (!logDir) {
            return;
        }
        const auto logPath = *logDir / "SexLabScalerPP.log";
        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(logPath.string(), true);
        auto logger = std::make_shared<spdlog::logger>("global log", std::move(sink));
        logger->set_level(spdlog::level::info);
        logger->flush_on(spdlog::level::info);
        spdlog::set_default_logger(std::move(logger));
        spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
    }

    void OnMessage(SKSE::MessagingInterface::Message* msg) {
        if (!msg) {
            return;
        }
        switch (msg->type) {
            case SKSE::MessagingInterface::kDataLoaded: {
                SexLabScalerPP::Config::Load();
                const auto cfg = SexLabScalerPP::Config::Get();
                SexLabScalerPP::Localization::ReloadLanguages(cfg.language);
                SexLabScalerPP::EffectManager::Initialize();
                SexLabScalerPP::UI::Initialize();
                break;
            }
            case SKSE::MessagingInterface::kPreLoadGame:
                SexLabScalerPP::EffectManager::OnPreLoadGame();
                break;
            case SKSE::MessagingInterface::kNewGame:
            case SKSE::MessagingInterface::kPostLoadGame:
                SexLabScalerPP::EffectManager::OnGameReady();
                break;
            default:
                break;
        }
    }
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse) {
    SKSE::Init(a_skse);
    SetupLogging();

    spdlog::info("{} v{} loading...", SexLabScalerPP::kPluginName, SexLabScalerPP::kPluginVersion);

    std::atexit([]() {
        SexLabScalerPP::EffectManager::SignalStop();
    });

    if (const auto* messaging = SKSE::GetMessagingInterface()) {
        messaging->RegisterListener(OnMessage);
    } else {
        spdlog::error("Failed to acquire SKSE messaging interface.");
        return false;
    }

    return true;
}
