// SPDX-License-Identifier: MIT
//
// Standalone application (replaces JUCE's default one, enabled with
// JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP) so that the settings file lives in
// ~/Library/Application Support/Zazart/ZA0/ZA0.settings instead of directly in
// ~/Library/Application Support.
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

#include "SupportFolder.h"

namespace {

class Za0StandaloneApp final : public juce::JUCEApplication
{
public:
    Za0StandaloneApp()
    {
        juce::PropertiesFile::Options options;
        options.applicationName = JucePlugin_Name;
        options.filenameSuffix = ".settings";
       #if JUCE_MAC
        options.osxLibrarySubFolder = "Application Support";
        options.folderName = juce::String (JucePlugin_Manufacturer) + "/" + JucePlugin_Name;
       #elif JUCE_LINUX || JUCE_BSD
        options.folderName = "~/.config/" + juce::String (JucePlugin_Manufacturer) + "/" + JucePlugin_Name;
       #else
        options.folderName = juce::String (JucePlugin_Manufacturer) + "\\" + JucePlugin_Name;
       #endif
        properties_.setStorageParameters (options);
    }

    const juce::String getApplicationName() override    { return JucePlugin_Name; }
    const juce::String getApplicationVersion() override { return JucePlugin_VersionString; }
    bool moreThanOneInstanceAllowed() override          { return true; }
    void anotherInstanceStarted (const juce::String&) override {}

    void initialise (const juce::String&) override
    {
        za0::support::migrateLegacyFolder();     // before the settings are read
        auto holder = std::make_unique<juce::StandalonePluginHolder> (properties_.getUserSettings(), false);
        window_ = std::make_unique<juce::StandaloneFilterWindow> (
            getApplicationName(),
            juce::LookAndFeel::getDefaultLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId),
            std::move (holder));
        window_->setVisible (true);
    }

    void shutdown() override
    {
        window_ = nullptr;
        properties_.saveIfNeeded();
    }

    void systemRequestedQuit() override
    {
        if (window_ != nullptr) window_->pluginHolder->savePluginState();

        if (juce::ModalComponentManager::getInstance()->cancelAllModalComponents())
        {
            juce::Timer::callAfterDelay (100, []
            {
                if (auto* app = juce::JUCEApplicationBase::getInstance()) app->systemRequestedQuit();
            });
        }
        else
        {
            quit();
        }
    }

private:
    juce::ApplicationProperties properties_;
    std::unique_ptr<juce::StandaloneFilterWindow> window_;
};

} // namespace

juce::JUCEApplicationBase* juce_CreateApplication();
juce::JUCEApplicationBase* juce_CreateApplication() { return new Za0StandaloneApp(); }
