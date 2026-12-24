// SPDX-License-Identifier: MIT
//
// za0-snapshot: renders the ZA0 panel off-screen to PNG files, with the LCD and
// LEDs of a headless machine run. Used to check the UI at 100 % and 200 %.
//
//   za0-snapshot --roms DIR [--ram FILE] [--seconds S] [--press NAME@T]... [--about] OUT_PREFIX
//   za0-snapshot --self-test      clicks every control and checks the commands sent
//   za0-snapshot --icon FILE.png  writes the application icon (1024 x 1024)
#include <juce_gui_basics/juce_gui_basics.h>

#include "machine/M1Machine.h"
#include "machine/Panel.h"
#include "rom/RomSet.h"
#include "ui/AboutBox.h"
#include "ui/PanelView.h"

#include <cstdio>
#include <map>
#include <set>

namespace {

/// Sends a synthetic press/drag/release to `c` at local positions (panel coordinates are unscaled).
void click (juce::Component& c, juce::Point<float> down, juce::Point<float> drag, bool release = true)
{
    auto source = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    auto ev = [&] (juce::Point<float> p, juce::ModifierKeys mods)
    {
        return juce::MouseEvent (source, p, mods, juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f,
                                 &c, &c, now, down, now, 1, false);
    };
    const auto left = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    c.mouseDown (ev (down, left));
    if (drag != down) c.mouseDrag (ev (drag, left));
    if (release) c.mouseUp (ev (drag, {}));
}

/// Clicks every control of the panel and checks the resulting machine commands.
int selfTest()
{
    za0::ui::PanelView panel;
    std::vector<std::pair<int, bool>> switches;
    std::vector<std::pair<int, int>> notes, adc;
    std::vector<float> master, values;
    std::vector<std::pair<float, float>> joystick;
    int gestures = 0;
    panel.onSwitch = [&] (int code, bool d) { switches.push_back ({ code, d }); };
    panel.onNote = [&] (int n, int v) { notes.push_back ({ n, v }); };
    panel.onAdc = [&] (int ch, int v) { adc.push_back ({ ch, v }); };
    panel.onMasterVolume = [&] (float v) { master.push_back (v); };
    panel.onJoystick = [&] (float x, float y) { joystick.push_back ({ x, y }); };
    panel.onJoystickGestureStart = [&] { ++gestures; };
    panel.onValue = [&] (float v) { values.push_back (v); };

    int failures = 0;
    auto check = [&] (bool ok, const char* what) { std::printf ("%s %s\n", ok ? "  ok  " : "  FAIL", what); failures += ok ? 0 : 1; };

    // Every switch of the machine is reachable by a press/release.
    std::set<int> pressed;
    for (auto* child : panel.getChildren())
        if (dynamic_cast<za0::ui::RoundKey*> (child) || dynamic_cast<za0::ui::FlatKey*> (child))
        {
            switches.clear();
            const auto centre = child->getLocalBounds().toFloat().getCentre().translated (float (child->getWidth()) * 0.2f, 0.0f);
            click (*child, centre, centre);
            if (switches.size() == 2 && switches[0].second && ! switches[1].second && switches[0].first == switches[1].first)
                pressed.insert (switches[0].first);
        }
    bool all = true;
    for (const auto& sw : za0::machine::kPanelSwitches) all = all && pressed.count (sw.code) == 1;
    check (all && pressed.size() == std::size (za0::machine::kPanelSwitches), "34 panel switches send press + release");

    // Keyboard: back of a key is soft, front is loud; release sends note off; glissando.
    za0::ui::KeyboardView* kb = nullptr;
    za0::ui::Joystick* joy = nullptr;
    std::vector<za0::ui::Fader*> faders;
    for (auto* child : panel.getChildren())
    {
        if (auto* k = dynamic_cast<za0::ui::KeyboardView*> (child)) kb = k;
        if (auto* j = dynamic_cast<za0::ui::Joystick*> (child)) joy = j;
        if (auto* f = dynamic_cast<za0::ui::Fader*> (child)) faders.push_back (f);
    }
    const float whiteW = float (kb->getWidth()) / 22.0f, h = float (kb->getHeight());
    notes.clear();
    click (*kb, { whiteW * 0.5f, h * 0.95f }, { whiteW * 0.5f, h * 0.95f });
    click (*kb, { whiteW * 0.5f, h * 0.70f }, { whiteW * 0.5f, h * 0.70f });
    check (notes.size() == 4 && notes[0].first == 48 && notes[1] == std::make_pair (48, 0) && notes[0].second > notes[2].second,
           "keyboard: C3, velocity from the hit position, note off");
    notes.clear();
    click (*kb, { whiteW * 0.5f, h * 0.9f }, { whiteW * 1.5f, h * 0.9f });
    check (notes.size() == 4 && notes[2].first == 50 && notes[3] == std::make_pair (50, 0), "keyboard: glissando C3 -> D3");
    adc.clear();
    click (*kb, { whiteW * 0.5f, h * 0.6f }, { whiteW * 0.5f, h * 0.9f });
    check (! adc.empty() && adc.front().first == 2 && adc.front().second > 0 && adc.back() == std::make_pair (2, 0),
           "keyboard: dragging down on a held key sends aftertouch, reset on release");

    // Joystick (host parameters): right = pitch up (+1), up = +1; automation is ignored while held.
    const auto jc = joy->getLocalBounds().toFloat().getCentre();
    click (*joy, jc, jc.translated (200.0f, -200.0f), false);
    check (gestures == 1 && ! joystick.empty() && joystick.back() == std::make_pair (1.0f, 1.0f),
           "joystick: one gesture, right/up reach +1/+1");
    panel.setJoystick (0.0f, 0.0f);
    check (joy->isActive(), "joystick: held stick is not moved by automation");

    // Faders: MASTER VOLUME and VALUE (host parameters).
    std::sort (faders.begin(), faders.end(), [] (auto* a, auto* b) { return a->getX() < b->getX(); });
    click (*faders[1], { 13.0f, 0.0f }, { 13.0f, 0.0f });
    check (! values.empty() && values.back() > 0.99f, "VALUE fader at the top = 1");
    panel.setValueSlider (0.25f);
    check (std::abs (faders[1]->getValue() - 0.25f) < 1e-6f, "VALUE fader follows automation");
    panel.setMasterVolume (0.8f);
    click (*faders[0], { 15.0f, 200.0f }, { 15.0f, 200.0f });
    check (! master.empty() && master.back() < 0.01f, "MASTER VOLUME fader at the bottom = 0");

    // LEDs follow the machine.
    panel.setLeds (std::uint16_t (1u << za0::machine::LedProg));
    int lit = 0;
    for (auto* child : panel.getChildren())
        if (auto* k = dynamic_cast<za0::ui::RoundKey*> (child); k && k->isLedOn()) ++lit;
    check (lit == 1, "LED bit 2 lights one key (PROG)");

    std::printf ("%s\n", failures == 0 ? "self-test passed" : "self-test FAILED");
    return failures == 0 ? 0 : 1;
}

/// Application icon (1024 x 1024, transparent margin as in the macOS icon grid), flat design:
/// the panel's light grey "ZA0" lettering and its strip on a plain chassis-grey tile.
int writeIcon (const std::string& path)
{
    constexpr int size = 1024;
    juce::Image img (juce::Image::ARGB, size, size, true);
    juce::Graphics g (img);

    const auto tile = juce::Rectangle<float> (100.0f, 100.0f, 824.0f, 824.0f);
    const float radius = 185.0f;
    // Flat tile in the panel's chassis grey: no gradient, shadow or outline.
    g.setColour (za0::ui::colours::chassisTop);
    g.fillRoundedRectangle (tile, radius);

    // Lettering, scaled to 64 % of the tile width; the block (with its strip) is centred.
    auto lettering = za0::ui::PanelView::logoLettering();
    // Exact extent of the curves (Path::getBounds includes the control points).
    juce::Rectangle<float> b;
    for (juce::PathFlatteningIterator it (lettering, {}, 0.01f); it.next();)
        b = b.isEmpty() ? juce::Rectangle<float> (it.x2, it.y2, 0.001f, 0.001f) : b.getUnion ({ it.x2, it.y2, 0.001f, 0.001f });
    const float scale = tile.getWidth() * 0.64f / b.getWidth();
    const float w = b.getWidth() * scale, h = b.getHeight() * scale;
    const float stripH = h * 17.0f / za0::ui::PanelView::kLetteringHeight, sq = stripH * 22.0f / 17.0f, gap = h * 0.3f;
    const float x = tile.getCentreX() - w * 0.5f, y = tile.getCentreY() - (h + gap + stripH) * 0.5f;
    lettering.applyTransform (juce::AffineTransform::translation (-b.getX(), -b.getY()).scaled (scale).translated (x, y));
    g.setColour (juce::Colour (0xffb2b6bd));
    g.fillPath (lettering);

    // Strip under the lettering: grey band, blue square, white square (same proportions).
    const juce::Rectangle<float> strip (x, y + h + gap, w, stripH);
    g.setColour (juce::Colour (0xffb2b6bd));
    g.fillRect (strip.withWidth (w - 2.0f * sq));
    g.setColour (juce::Colour (0xff5a96e0));
    g.fillRect (strip.withLeft (strip.getRight() - 2.0f * sq).withWidth (sq));
    g.setColour (juce::Colour (0xffdfe6ee));
    g.fillRect (strip.withLeft (strip.getRight() - sq));

    const juce::File file (juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (path)));
    file.deleteFile();
    juce::FileOutputStream stream (file);
    juce::PNGImageFormat png;
    if (! stream.openedOk() || ! png.writeImageToStream (img, stream)) { std::fprintf (stderr, "error: cannot write %s\n", path.c_str()); return 1; }
    std::printf ("%s (%dx%d)\n", file.getFullPathName().toRawUTF8(), size, size);
    return 0;
}

} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc == 2 && std::string (argv[1]) == "--self-test") return selfTest();
    if (argc == 3 && std::string (argv[1]) == "--icon") return writeIcon (argv[2]);

    std::string romDir, ramFile, out;
    double seconds = 4.0;
    bool about = false;
    std::multimap<double, std::string> presses;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        auto next = [&] { return i + 1 < argc ? std::string (argv[++i]) : std::string(); };
        if (a == "--roms") romDir = next();
        else if (a == "--ram") ramFile = next();
        else if (a == "--seconds") seconds = std::atof (next().c_str());
        else if (a == "--about") about = true;
        else if (a == "--press")
        {
            const auto v = next();
            const auto at = v.find ('@');
            presses.emplace (at == std::string::npos ? 3.0 : std::atof (v.c_str() + at + 1), v.substr (0, at));
        }
        else out = a;
    }
    if (romDir.empty() || out.empty())
    {
        std::puts ("usage: za0-snapshot --roms DIR [--ram FILE] [--seconds S] [--press NAME@T]... [--about] OUT_PREFIX");
        return 2;
    }

    std::string error;
    auto fw = za0::FirmwareImage::load (romDir, za0::kFirmwareRev19, error);
    if (! fw.isValid()) { std::fprintf (stderr, "error: %s\n", error.c_str()); return 1; }
    fw.applyBranding();

    za0::machine::M1Machine m (fw);
    if (! ramFile.empty())
    {
        std::vector<std::uint8_t> ram;
        if (! za0::readFile (ramFile, ram) || ram.size() != m.ram().size()) { std::fprintf (stderr, "error: bad RAM file\n"); return 1; }
        std::copy (ram.begin(), ram.end(), m.ram().begin());
        m.reset();
    }

    const auto clocksAt = [] (double t) { return std::uint64_t (t * double (za0::machine::M1Machine::kCpuClock)); };
    for (const auto& [t, name] : presses)
    {
        const int code = za0::machine::switchCode (name);
        if (code < 0) { std::fprintf (stderr, "error: unknown switch %s\n", name.c_str()); return 2; }
        if (clocksAt (t) > m.clock()) m.run (std::int64_t (clocksAt (t) - m.clock()));
        m.setSwitch (code, true);
        m.run (std::int64_t (clocksAt (0.06)));
        m.setSwitch (code, false);
    }
    if (clocksAt (seconds) > m.clock()) m.run (std::int64_t (clocksAt (seconds) - m.clock()));

    Za0DisplayState s;
    const auto& lcd = m.lcd();
    for (int r = 0; r < 2; ++r)
        for (int c = 0; c < 40; ++c) s.chars[size_t (r * 40 + c)] = lcd.charAt (r, c);
    s.cgram = lcd.cgram();
    s.leds = m.leds();
    s.displayOn = lcd.displayOn();
    s.cursorOn = lcd.cursorOn();
    s.blinkOn = lcd.blinkOn();
    int row = -1, col = -1;
    if (lcd.cursorPosition (row, col)) { s.cursorRow = std::int8_t (row); s.cursorColumn = std::int8_t (col); }

    za0::ui::PanelView panel;
    panel.lcd().setState (s);
    panel.setLeds (s.leds);
    panel.setMasterVolume (1.0f);

    // The About box over the panel, as the SYSTEM menu shows it.
    std::unique_ptr<za0::ui::AboutBox> aboutBox;
    if (about)
    {
        za0::ui::AboutBox::Info info;
        info.version = ZA0_VERSION;
        info.format = "Standalone";
        info.firmware = juce::String (za0::kFirmwareRev19.name) + " OK";
        info.romFolder = juce::File (juce::String (romDir)).getFullPathName();
        aboutBox = std::make_unique<za0::ui::AboutBox> (info);
        panel.addAndMakeVisible (*aboutBox);
        aboutBox->setBounds (panel.getLocalBounds());
    }

    for (const float scale : { 1.0f, 2.0f })
    {
        const auto img = panel.createComponentSnapshot (panel.getLocalBounds(), true, scale);
        const juce::File file (juce::File::getCurrentWorkingDirectory().getChildFile (out + (scale > 1.5f ? "@2x.png" : ".png")));
        file.deleteFile();
        juce::FileOutputStream stream (file);
        juce::PNGImageFormat png;
        if (! stream.openedOk() || ! png.writeImageToStream (img, stream)) { std::fprintf (stderr, "error: cannot write %s\n", file.getFullPathName().toRawUTF8()); return 1; }
        std::printf ("%s (%dx%d)\n", file.getFullPathName().toRawUTF8(), img.getWidth(), img.getHeight());
    }
    return 0;
}
