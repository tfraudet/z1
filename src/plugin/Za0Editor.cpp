// SPDX-License-Identifier: MIT
#include "plugin/Za0Editor.h"

namespace {
constexpr float kMinScale = Za0Processor::kMinEditorScale, kMaxScale = Za0Processor::kMaxEditorScale;
}

Za0Editor::Za0Editor (Za0Processor& p)
    : AudioProcessorEditor (p), processor_ (p)
{
    addAndMakeVisible (panel_);

    panel_.onSwitch = [this] (int code, bool down) { if (code >= 0) processor_.panelSwitch (code, down); };
    panel_.onAdc = [this] (int channel, int value) { processor_.panelAdc (channel, value); };
    panel_.onNote = [this] (int note, int velocity) { processor_.panelKey (note, velocity); };

    auto& master = processor_.masterVolume();
    panel_.setMasterVolume (master.get());
    panel_.onMasterGestureStart = [&master] { master.beginChangeGesture(); };
    panel_.onMasterVolume = [&master] (float v) { master.setValueNotifyingHost (master.convertTo0to1 (v)); };
    panel_.onMasterGestureEnd = [&master] { master.endChangeGesture(); };

    // Joystick and VALUE are host parameters (automatable); the processor sends them to the ADC.
    auto& jx = processor_.joystickX();
    auto& jy = processor_.joystickY();
    auto& value = processor_.valueSlider();
    panel_.onJoystickGestureStart = [&jx, &jy] { jx.beginChangeGesture(); jy.beginChangeGesture(); };
    panel_.onJoystick = [&jx, &jy] (float x, float y)
    {
        jx.setValueNotifyingHost (jx.convertTo0to1 (x));
        jy.setValueNotifyingHost (jy.convertTo0to1 (y));
    };
    panel_.onJoystickGestureEnd = [&jx, &jy] { jx.endChangeGesture(); jy.endChangeGesture(); };
    panel_.onValueGestureStart = [&value] { value.beginChangeGesture(); };
    panel_.onValue = [&value] (float v) { value.setValueNotifyingHost (value.convertTo0to1 (v)); };
    panel_.onValueGestureEnd = [&value] { value.endChangeGesture(); };
    panel_.setValueSlider (value.get());

    panel_.onSystem = [this] { showSystemMenu(); };
    panel_.onCardSlot = [this] { cardSlotClicked(); };
    panel_.setCardName (processor_.hasCard() ? processor_.getCardFile().getFileNameWithoutExtension() : juce::String());

    // Read the saved scale first: configuring the resize limits resizes the window,
    // and resized() records the current scale.
    processor_.editorScaleRestored = false;
    const float scale = processor_.editorScale;
    const float w = float (za0::ui::PanelView::kWidth), h = float (za0::ui::PanelView::kHeight);
    setResizable (true, true);
    setResizeLimits (juce::roundToInt (w * kMinScale), juce::roundToInt (h * kMinScale),
                     juce::roundToInt (w * kMaxScale), juce::roundToInt (h * kMaxScale));
    getConstrainer()->setFixedAspectRatio (double (w) / double (h));
    setScale (scale);
    ready_ = true;

    startTimerHz (30);
    timerCallback();
}

Za0Editor::~Za0Editor()
{
    // Closed before the timer could save the scale.
    if (scaleChosen_) Za0Processor::saveDefaultEditorScale (processor_.editorScale);
}

void Za0Editor::resized()
{
    const float scale = float (getWidth()) / float (za0::ui::PanelView::kWidth);
    panel_.setTransform (juce::AffineTransform::scale (scale));
    panel_.setBounds (0, 0, za0::ui::PanelView::kWidth, za0::ui::PanelView::kHeight);
    // A restored scale not applied yet must not be overwritten by the current one.
    if (! ready_ || processor_.editorScaleRestored) return;
    processor_.editorScale = scale;
    // Dragged by the user, as opposed to a size imposed by the host (e.g. display scaling).
    if (juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown()) scaleChosen_ = true;
}

void Za0Editor::setScale (float scale)
{
    scale = juce::jlimit (kMinScale, kMaxScale, scale);
    setSize (juce::roundToInt (float (za0::ui::PanelView::kWidth) * scale),
             juce::roundToInt (float (za0::ui::PanelView::kHeight) * scale));
}

void Za0Editor::updateScale()
{
    if (processor_.editorScaleRestored.exchange (false))
    {
        scaleChosen_ = false;
        setScale (processor_.editorScale);
    }
    // Written once the mouse is released, not at each step of a drag.
    if (scaleChosen_ && ! juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown())
    {
        scaleChosen_ = false;
        Za0Processor::saveDefaultEditorScale (processor_.editorScale);
    }
}

void Za0Editor::timerCallback()
{
    updateScale();

    if (! panel_.isDraggingMaster()) panel_.setMasterVolume (processor_.masterVolume().get());
    panel_.setJoystick (processor_.joystickX().get(), processor_.joystickY().get());
    panel_.setValueSlider (processor_.valueSlider().get());

    const bool loaded = processor_.isFirmwareLoaded();
    if (! loaded)
    {
        if (lastFirmwareLoaded_ || displaySequence_ == 0)
            panel_.lcd().setMessage ("ROMs not found: " + processor_.getRomStatus().substring (0, 24),
                                     "Press SYSTEM to select the ROM folder.");
        lastFirmwareLoaded_ = false;
        displaySequence_ = 1;
        return;
    }
    if (! lastFirmwareLoaded_) { lastFirmwareLoaded_ = true; displaySequence_ = 0; }

    // Automatic first load of the factory data (or a manual reset started elsewhere).
    if (processor_.isLoadingFactoryData())
    {
        if (! busy_ && ! loadingShown_)
            panel_.lcd().setMessage ("Factory reset", "Loading the factory data...");
        loadingShown_ = true;
        return;
    }
    if (loadingShown_) { loadingShown_ = false; displaySequence_ = 0; }

    Za0DisplayState s;
    if (! processor_.readDisplay (s, displaySequence_)) return;
    if (busy_) return;           // keep the "please wait" message during a factory reset
    panel_.lcd().setState (s);
    panel_.setLeds (s.leds);
}

// --- SYSTEM menu ---------------------------------------------------------------------------
void Za0Editor::showSystemMenu()
{
    juce::PopupMenu menu;
    menu.addSectionHeader ("ZA0");
    menu.addItem ("Select ROM folder...", [this] { chooseRomFolder(); });
    menu.addItem ("Factory reset (load ALL DATA SysEx)...", ! busy_ && processor_.isFirmwareLoaded(), false,
                  [this] { chooseFactoryData(); });
    menu.addSeparator();
    if (processor_.hasCard())
        menu.addItem ("Eject card (" + processor_.getCardFile().getFileName() + (processor_.isCardReadOnly() ? ", ROM)" : ")"),
                      [this] { cardSlotClicked(); });
    else
        addCardItems (menu);
    menu.addSeparator();

    juce::PopupMenu size;
    for (const int percent : { 60, 75, 90, 100, 125, 150 })
    {
        const float s = float (percent) / 100.0f;
        size.addItem (juce::String (percent) + " %", true, std::abs (processor_.editorScale - s) < 0.01f,
                      [this, s] { setScale (s); scaleChosen_ = true; });
    }
    menu.addSubMenu ("Window size", size);
    menu.addSeparator();
    menu.addItem ("About ZA0...", [this] { showAbout(); });

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
}

void Za0Editor::chooseRomFolder()
{
    chooser_ = std::make_unique<juce::FileChooser> ("Select the ROM folder", processor_.getRomDirectory());
    chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                           [this] (const juce::FileChooser& fc)
                           {
                               if (auto dir = fc.getResult(); dir.isDirectory())
                               {
                                   processor_.setRomDirectory (dir);
                                   if (! processor_.isFirmwareLoaded())
                                       showError ("ROMs not loaded", processor_.getRomStatus());
                                   displaySequence_ = 0;
                               }
                           });
}

void Za0Editor::chooseFactoryData()
{
    chooser_ = std::make_unique<juce::FileChooser> ("Select the factory data (ALL DATA SysEx, e.g. M1preld.syx)",
                                                    processor_.getRomDirectory(), "*.syx");
    chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                           [this] (const juce::FileChooser& fc)
                           {
                               const auto file = fc.getResult();
                               if (! file.existsAsFile()) return;
                               busy_ = true;
                               panel_.lcd().setMessage ("Factory reset", "Loading " + file.getFileName() + "...");
                               juce::Component::SafePointer<Za0Editor> safe (this);
                               processor_.factoryReset (file, [safe] (juce::String error)
                               {
                                   if (! safe) return;
                                   safe->busy_ = false;
                                   safe->displaySequence_ = 0;
                                   if (error.isNotEmpty()) safe->showError ("Factory reset failed", error);
                               });
                           });
}

// --- card slot ------------------------------------------------------------------------------
void Za0Editor::cardSlotClicked()
{
    if (processor_.hasCard())
    {
        processor_.ejectCard();
        panel_.setCardName ({});
        return;
    }
    if (! processor_.isFirmwareLoaded()) return;
    juce::PopupMenu menu;
    addCardItems (menu);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
}

void Za0Editor::addCardItems (juce::PopupMenu& menu)
{
    const bool ready = processor_.isFirmwareLoaded();
    menu.addItem ("Insert RAM card...", ready, false, [this] { insertCard (false); });
    menu.addItem ("Insert ROM card (read-only)...", ready, false, [this] { insertCard (true); });
}

void Za0Editor::insertCard (bool readOnly)
{
    // RAM card: pick an existing image, or type a new name to get a blank card (the firmware
    // formats it). ROM card: an existing image only, never written.
    const auto title = readOnly ? juce::String ("Insert a PROG/SEQ DATA ROM card (32 KB image, read-only)")
                                : juce::String ("Insert a PROG/SEQ DATA RAM card (32 KB image; a new name creates a blank card)");
    chooser_ = std::make_unique<juce::FileChooser> (title, juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.bin;*.crd");
    const int flags = juce::FileBrowserComponent::canSelectFiles
                    | (readOnly ? juce::FileBrowserComponent::openMode : juce::FileBrowserComponent::saveMode);
    chooser_->launchAsync (flags, [this, readOnly] (const juce::FileChooser& fc)
                           {
                               const auto file = fc.getResult();
                               if (file == juce::File()) return;
                               juce::String error;
                               if (processor_.insertCard (file, readOnly, error))
                                   panel_.setCardName (file.getFileNameWithoutExtension());
                               else
                                   showError ("Card not inserted", error);
                           });
}

void Za0Editor::showAbout()
{
    // Drawn over the panel, in its coordinates, so that it follows the window scale.
    za0::ui::AboutBox::Info info;
    info.version = JucePlugin_VersionString;
    info.format = juce::AudioProcessor::getWrapperTypeDescription (processor_.wrapperType);
    info.firmware = processor_.isFirmwareLoaded() ? processor_.getRomStatus()
                                                  : juce::String ("Firmware not loaded (SYSTEM > Select ROM folder...)");
    info.romFolder = processor_.getRomDirectory().getFullPathName();
    about_ = std::make_unique<za0::ui::AboutBox> (info);
    about_->onClose = [safe = juce::Component::SafePointer<Za0Editor> (this)] { if (safe) safe->about_.reset(); };
    panel_.addAndMakeVisible (*about_);
    about_->setBounds (panel_.getLocalBounds());
    about_->grabKeyboardFocus();
}

void Za0Editor::showError (const juce::String& title, const juce::String& message)
{
    juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::WarningIcon)
                                      .withTitle (title).withMessage (message).withButton ("OK", 1).withAssociatedComponent (this),
                                  nullptr);
}
