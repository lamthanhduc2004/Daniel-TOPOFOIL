#include <thread>
#include "switch.h"
#include "mtp_server.hpp"
#include "util/app_update.hpp"
#include "util/debug.h"
#include "util/error.hpp"
#include "ui/MainApplication.hpp"
#include "util/util.hpp"
#include "util/config.hpp"
#include "util/offline_db_update.hpp"

using namespace pu::ui::render;
#ifdef DEV_REMOTE
#include "util/dev_remote.hpp"
#endif

int main(int argc, char* argv[])
{
    bool appInitialized = false;
    try {
        debugLogReset();
        inst::util::initApp();
        appInitialized = true;
        #ifdef DEV_REMOTE
            inst::dev::Start(argc, argv);
        #endif
        auto renderer = Renderer::New(SDL_INIT_TIMER | SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC | SDL_INIT_GAMECONTROLLER,
            RendererInitOptions::RendererNoSound, RendererHardwareFlags);
        auto main = inst::ui::MainApplication::New(renderer);
        std::thread updateThread;
        std::thread offlineDbUpdateCheckThread;
        if (inst::config::autoUpdate && inst::util::getIPAddress() != "1.0.0.127") updateThread = std::thread([] { inst::update::Check(); });
        inst::offline::dbupdate::ResetStartupCheckState();
        if (inst::config::offlineDbAutoCheckOnStartup && inst::util::getIPAddress() != "1.0.0.127") {
            offlineDbUpdateCheckThread = std::thread([]() {
                const auto result = inst::offline::dbupdate::CheckForUpdate(inst::config::offlineDbManifestUrl);
                inst::offline::dbupdate::SetStartupCheckResult(result);
            });
        }
        main->Prepare();
        #ifdef DEV_REMOTE
            inst::dev::AttachToUi();
        #endif
        main->ShowWithFadeIn();
        main->ftppage->stopBackgroundWork();
        // Its thread must not outlive the app: the launcher keeps the process.
        inst::mtp::StopInstallServer();
        inst::ui::instPage::stopDimming();
        inst::update::Cancel();
        if (updateThread.joinable()) {
            updateThread.join();
        }
        if (offlineDbUpdateCheckThread.joinable()) {
            offlineDbUpdateCheckThread.join();
        }
    } catch (std::exception& e) {
        LOG_DEBUG("An error occurred:\n%s", e.what());
    } catch (...) {
        LOG_DEBUG("An unknown error occurred during startup.");
    }
    #ifdef DEV_REMOTE
        inst::dev::Stop();
    #endif
    if (appInitialized) {
        inst::util::deinitApp();
    }
    return 0;
}
