#include "KaraokePage.h"

namespace
{
    const spasix::Preset* presetNamed (const char* name)
    {
        for (const auto& p : spasix::presetLibrary()) if (juce::String (p.name) == name) return &p;
        return nullptr;
    }

    void styleKnob (juce::Slider& s, double lo, double hi, double v, const juce::String& suffix)
    {
        s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 22);
        s.setRange (lo, hi, 1.0);
        s.setValue (v, juce::dontSendNotification);
        s.setTextValueSuffix (suffix);
    }
}

/** Brave, if it's installed (it blocks the ads itself); otherwise the default browser. */
static juce::File braveExe()
{
   #if JUCE_WINDOWS
    for (auto base : { juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory),                       // C:\Program Files
                       juce::File::getSpecialLocation (juce::File::globalApplicationsDirectoryX86),                    // C:\Program Files (x86)
                       juce::File::getSpecialLocation (juce::File::windowsLocalAppData) })                            // per-user install
    {
        const auto f = base.getChildFile ("BraveSoftware").getChildFile ("Brave-Browser").getChildFile ("Application").getChildFile ("brave.exe");
        if (f.existsAsFile()) return f;
    }
   #elif JUCE_MAC
    const juce::File f ("/Applications/Brave Browser.app");
    if (f.exists()) return f;
   #endif
    return {};
}

void KaraokePage::openInBrowser (const juce::URL& url)
{
    const auto brave = braveExe();
    const bool useBrave = brave.exists() && (Theme::settings() == nullptr || Theme::settings()->getBoolValue ("karaokeBrave", true));
    if (useBrave)
    {
       #if JUCE_MAC
        juce::ChildProcess p; if (p.start (juce::StringArray { "open", "-a", brave.getFullPathName(), url.toString (true) })) return;
       #else
        if (brave.startAsProcess ("\"" + url.toString (true) + "\"")) return;
       #endif
    }
    url.launchInDefaultBrowser();
}

const char* KaraokePage::lookName (int i)
{
    static const char* names[numLooks] = { "My studio sound", "Concert hall", "Stage echo", "Pop shine", "Natural" };
    return names[juce::jlimit (0, numLooks - 1, i)];
}

spasix::ChannelSettings KaraokePage::voiceFor (int lookIndex, float reverb01, float echo01, float volumeDb)
{
    using spasix::ModuleType;
    // every look starts from your own tuned vocal chain; the look changes the space around it
    const char* base = lookIndex == 3 ? "VIP Vocal - Clear Pop" : lookIndex == 4 ? "VIP Vocal - Natural Depth" : "VIP Vocal - Studio Mic Soul Depth";
    const auto* p = presetNamed (base);
    if (p == nullptr) p = presetNamed ("VIP Vocal - Studio Mic Soul Depth");
    auto s = p != nullptr ? spasix::toRack (p->settings) : spasix::ChannelSettings();

    bool hasEcho = false;
    for (auto& m : s.inserts)
    {
        if (m.type == ModuleType::Reverb)
        {
            if (lookIndex == 1) { m.reverb.roomSize = 0.92f; m.reverb.preDelayMs = 60.0f; m.mix = m.label == "Vocal plate" ? 0.08f : 0.36f; }   // a big hall
            if (lookIndex == 2) { m.mix *= 0.75f; }                                                                                       // drier: the echo leads
            m.mix = juce::jlimit (0.0f, 0.6f, m.mix * (reverb01 * 2.0f));     // 50 % = the look as designed
            m.outputDb = -20.0f * std::log10 (1.0f - m.mix);
        }
        if (m.type == ModuleType::Delay)
        {
            hasEcho = true;
            if (lookIndex == 1) m.mix = 0.04f;
            if (lookIndex == 2) { m.mix = 0.18f; m.feedback = 0.38f; m.pingPong = true; m.duckDb = 6.0f; m.lowCutHz = 500; m.highCutHz = 4000; }
            m.mix = juce::jlimit (0.0f, 0.45f, m.mix * (echo01 * 2.0f));
            m.outputDb = -20.0f * std::log10 (1.0f - m.mix);
        }
    }
    if (! hasEcho && echo01 > 0.02f)
    {
        // looks without an echo get a soft one when you turn ECHO up
        spasix::ModuleSettings d;
        d.type = ModuleType::Delay; d.label = "Karaoke echo";
        d.delayMs = 420.0f; d.feedback = 0.3f; d.lowCutHz = 600; d.highCutHz = 3500; d.pingPong = true; d.duckDb = 8.0f;
        d.mix = juce::jlimit (0.0f, 0.3f, 0.12f * (echo01 * 2.0f));
        d.outputDb = -20.0f * std::log10 (1.0f - d.mix);
        s.inserts.push_back (d);
    }
    s.faderDb = volumeDb;
    s.mute = false;
    s.pan = 0.0f;
    return s;
}

KaraokePage::KaraokePage (AudioEngine& e) : engine (e)
{
    search.setTextToShowWhenEmpty ("Song name or artist...", Theme::textDim);
    search.setFont (Theme::font (18.0f));
    search.onReturnKey = [this] { searchYouTube(); };
    addAndMakeVisible (search);

    youtubeButton.setColour (juce::TextButton::buttonColourId, Theme::red.darker (0.15f));
    youtubeButton.setTooltip ("Opens the song (karaoke version) on YouTube - in Brave when you have it (no ads), otherwise your browser.");
    youtubeButton.onClick = [this] { searchYouTube(); };
    addAndMakeVisible (youtubeButton);
    fileButton.setTooltip ("A karaoke / instrumental file (MP3, WAV, video): it plays inside SpasiX with your voice.");
    fileButton.onClick = [this] { openKaraokeFile(); };
    addAndMakeVisible (fileButton);
    stopSongButton.onClick = [this] { engine.stop(); };
    addAndMakeVisible (stopSongButton);

    songList.setRowHeight (54);
    songList.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    songList.setOutlineThickness (0);
    addAndMakeVisible (songList);

    inputBox.setTooltip ("The input your mic is plugged into (a wireless receiver too)");
    inputBox.onChange = [this]
    {
        if (auto* p = Theme::settings()) { p->setValue ("karaokeInput", inputBox.getSelectedItemIndex()); p->saveIfNeeded(); }
        enterStage();
    };
    addAndMakeVisible (inputBox);

    for (int i = 0; i < numLooks; ++i)
    {
        auto* b = lookButtons.add (new juce::TextButton (lookName (i)));
        b->setClickingTogglesState (false);
        b->onClick = [this, i] { look = i; if (auto* p = Theme::settings()) p->setValue ("karaokeLook", i); applyVoice(); repaint(); resized(); };
        addAndMakeVisible (b);
    }
    styleKnob (reverb, 0, 100, 50, " %");
    styleKnob (echo, 0, 100, 50, " %");
    styleKnob (volume, -12, 12, 0, " dB");
    for (auto* s : { &reverb, &echo, &volume })
    {
        s->setColour (juce::Slider::rotarySliderFillColourId, Theme::gold);
        s->onValueChange = [this] { applyVoice(); };
        addAndMakeVisible (s);
    }
    for (auto* l : { &reverbLabel, &echoLabel, &volumeLabel })
    {
        l->setFont (Theme::font (13.0f, true));
        l->setColour (juce::Label::textColourId, Theme::textDim);
        l->setJustificationType (juce::Justification::centred);
        addAndMakeVisible (l);
    }

    hearToggle.setToggleState (true, juce::dontSendNotification);
    hearToggle.onClick = [this] { engine.setMonitoring (hearToggle.getToggleState()); };
    addAndMakeVisible (hearToggle);
    captureToggle.setTooltip ("Records what the computer plays (the YouTube song) next to your voice, so you keep the whole performance.");
    captureToggle.onClick = [this] { engine.setCaptureComputer (captureToggle.getToggleState()); };
    addAndMakeVisible (captureToggle);

    recordButton.setColour (juce::TextButton::buttonColourId, Theme::red);
    recordButton.onClick = [this] { toggleRecord(); };
    addAndMakeVisible (recordButton);

    hint.setFont (Theme::font (13.0f));
    hint.setColour (juce::Label::textColourId, Theme::textDim);
    hint.setJustificationType (juce::Justification::centred);
    hint.setText (juce::String (braveExe().exists() ? "Songs open in Brave (it blocks the ads).   " : "Tip: install the Brave browser - songs then open there, without ads.   ")
                  + "YouTube plays through your Scarlett when Windows' sound output is the Focusrite.   Headphones on: no feedback from the speakers.",
                  juce::dontSendNotification);
    addAndMakeVisible (hint);

    if (auto* p = Theme::settings())
    {
        look = juce::jlimit (0, numLooks - 1, p->getIntValue ("karaokeLook", 0));
        reverb.setValue (p->getDoubleValue ("karaokeReverb", 50.0), juce::dontSendNotification);
        echo.setValue (p->getDoubleValue ("karaokeEcho", 50.0), juce::dontSendNotification);
        volume.setValue (p->getDoubleValue ("karaokeVolume", 0.0), juce::dontSendNotification);
    }
    loadSongs();
}

KaraokePage::~KaraokePage() { songList.setModel (nullptr); }

void KaraokePage::visibilityChanged()
{
    if (isVisible()) { refreshInputs(); enterStage(); startTimerHz (30); }
    else stopTimer();
}

void KaraokePage::refreshInputs()
{
    inputBox.clear (juce::dontSendNotification);
    const auto names = engine.getInputChannelNames();
    for (int i = 0; i < names.size(); ++i) inputBox.addItem ("Input " + juce::String (i + 1) + ":  " + names[i], i + 1);
    const int saved = Theme::settings() != nullptr ? Theme::settings()->getIntValue ("karaokeInput", Theme::vocalInput()) : 0;
    if (names.size() > 0) inputBox.setSelectedItemIndex (juce::jlimit (0, names.size() - 1, saved), juce::dontSendNotification);
}

void KaraokePage::enterStage()
{
    if (engine.getState() == AudioEngine::State::Recording) return;
    auto s = spasix::SessionSetup::defaultsFor (spasix::RecordingMode::VocalOnly, spasix::SourceType::AcousticGuitarDI, Theme::vocalInput());
    if (! s.tracks.empty())
    {
        s.tracks[0].name = "Karaoke Vocal";
        s.tracks[0].inputChannel = juce::jmax (0, inputBox.getSelectedItemIndex());
    }
    s.bpm = engine.getSession().bpm;
    engine.setSession (s, true);
    engine.setMonitorFx (true);
    engine.setMonitoring (hearToggle.getToggleState());
    applyVoice();
}

void KaraokePage::applyVoice()
{
    const auto v = voiceFor (look, (float) reverb.getValue() / 100.0f, (float) echo.getValue() / 100.0f, (float) volume.getValue());
    engine.setMonitorSettings (0, v);
    if (auto* p = Theme::settings())
    {
        p->setValue ("karaokeReverb", reverb.getValue());
        p->setValue ("karaokeEcho", echo.getValue());
        p->setValue ("karaokeVolume", volume.getValue());
        p->saveIfNeeded();
    }
    for (int i = 0; i < lookButtons.size(); ++i)
        lookButtons[i]->setColour (juce::TextButton::buttonColourId, i == look ? Theme::violet : Theme::panelHi);
}

void KaraokePage::searchYouTube()
{
    const auto q = search.getText().trim();
    if (q.isEmpty()) { search.grabKeyboardFocus(); return; }
    rememberSong (q, {});
    openInBrowser (juce::URL ("https://www.youtube.com/results").withParameter ("search_query", q + " karaoke"));
}

void KaraokePage::openKaraokeFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a karaoke / instrumental track", juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.ogg;*.m4a;*.mp4;*.mov;*.mkv;*.webm");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
    {
        const auto f = fc.getResult();
        if (! f.existsAsFile()) return;
        rememberSong (f.getFileNameWithoutExtension(), f.getFullPathName());
        singSong (0);
    });
}

void KaraokePage::singSong (int row)
{
    if (row < 0 || row >= (int) songs.size()) return;
    auto s = songs[(size_t) row];
    s.sung++; s.last = juce::Time::currentTimeMillis();
    songs.erase (songs.begin() + row);
    songs.insert (songs.begin(), s);
    saveSongs();
    songList.updateContent();
    songList.selectRow (0);
    if (s.file.isNotEmpty() && juce::File (s.file).existsAsFile())
    {
        const auto err = engine.loadBackingTrack (juce::File (s.file));
        if (err.isNotEmpty()) { juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Karaoke", err); return; }
        engine.setPositionSec (0.0);
        engine.startPlayback();
    }
    else
    {
        search.setText (s.title, juce::dontSendNotification);
        openInBrowser (juce::URL ("https://www.youtube.com/results").withParameter ("search_query", s.title + " karaoke"));
    }
}

void KaraokePage::rememberSong (const juce::String& title, const juce::String& file)
{
    for (size_t i = 0; i < songs.size(); ++i)
        if (songs[i].title.equalsIgnoreCase (title) && songs[i].file == file) { songs.erase (songs.begin() + (long) i); break; }
    Song s; s.title = title; s.file = file; s.last = juce::Time::currentTimeMillis();
    songs.insert (songs.begin(), s);
    if (songs.size() > 200) songs.resize (200);
    saveSongs();
    songList.updateContent();
    repaint();
}

void KaraokePage::loadSongs()
{
    songs.clear();
    if (auto* p = Theme::settings())
        if (auto* arr = juce::JSON::parse (p->getValue ("karaokeSongs", "[]")).getArray())
            for (auto& v : *arr)
            {
                Song s;
                s.title = v.getProperty ("title", "").toString();
                s.file = v.getProperty ("file", "").toString();
                s.sung = (int) v.getProperty ("sung", 0);
                s.last = (juce::int64) v.getProperty ("last", 0);
                if (s.title.isNotEmpty()) songs.push_back (s);
            }
    songList.updateContent();
}

void KaraokePage::saveSongs()
{
    juce::Array<juce::var> arr;
    for (auto& s : songs)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("title", s.title); o->setProperty ("file", s.file); o->setProperty ("sung", s.sung); o->setProperty ("last", s.last);
        arr.add (juce::var (o));
    }
    if (auto* p = Theme::settings()) { p->setValue ("karaokeSongs", juce::JSON::toString (juce::var (arr), true)); p->saveIfNeeded(); }
}

void KaraokePage::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    // the small x on the right removes a song from the list
    if (e.x > songList.getWidth() - 44 && row >= 0 && row < (int) songs.size())
    {
        songs.erase (songs.begin() + row);
        saveSongs();
        songList.updateContent();
        songList.repaint();
    }
}

void KaraokePage::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || row >= (int) songs.size()) return;
    const auto& s = songs[(size_t) row];
    auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (2, 3);
    g.setColour (selected ? Theme::panelHi.brighter (0.06f) : Theme::panelHi);
    g.fillRoundedRectangle (r, 10.0f);
    if (selected) { g.setColour (Theme::gold); g.drawRoundedRectangle (r, 10.0f, 1.5f); }
    auto icon = r.removeFromLeft (h - 6.0f).reduced (9);
    g.setColour ((s.file.isNotEmpty() ? Theme::cyan : Theme::red).withAlpha (0.85f));
    juce::Path play; play.addTriangle (icon.getX() + 4, icon.getY() + 2, icon.getX() + 4, icon.getBottom() - 2, icon.getRight() - 2, icon.getCentreY());
    g.fillPath (play);
    auto x = r.removeFromRight (40);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (16.0f, true));
    g.drawText ("x", x, juce::Justification::centred);
    g.setColour (Theme::text);
    g.setFont (Theme::font (16.0f, true));
    g.drawText (s.title, r.removeFromTop (r.getHeight() * 0.56f).toNearestInt(), juce::Justification::bottomLeft, true);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (12.5f));
    const auto when = s.last > 0 ? juce::Time (s.last).toString (true, false) : juce::String();
    g.drawText ((s.file.isNotEmpty() ? "Your file" : "YouTube") + juce::String ("   -   sung ") + juce::String (s.sung) + (s.sung == 1 ? " time" : " times")
                + (when.isNotEmpty() ? "   -   " + when : juce::String()), r.toNearestInt(), juce::Justification::topLeft, true);
}

void KaraokePage::toggleRecord()
{
    if (engine.getState() == AudioEngine::State::Recording || engine.getState() == AudioEngine::State::CountIn)
    {
        engine.stop();
        recordButton.setButtonText ("RECORD MY SINGING");
        return;
    }
    enterStage();
    engine.setCaptureComputer (captureToggle.getToggleState());
    if (engine.startRecording()) recordButton.setButtonText ("STOP RECORDING");
}

void KaraokePage::timerCallback()
{
    phase += 1.0f / 30.0f;
    level = engine.getInputPeak (0);
    shownLevel = juce::jmax (level, shownLevel * 0.9f);
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (level > juce::Decibels::decibelsToGain (-50.0f)) lastHeardMs = now;
    const bool nowConnected = now - lastHeardMs < 3000.0 && lastHeardMs > 0;
    if (nowConnected && ! connected) connectGlow = 1.0f;   // it just came alive: a sweep of light
    connected = nowConnected;
    connectGlow *= 0.97f;
    const bool rec = engine.getState() == AudioEngine::State::Recording || engine.getState() == AudioEngine::State::CountIn;
    recordButton.setButtonText (rec ? "STOP RECORDING" : "RECORD MY SINGING");
    repaint (micCard.getSmallestIntegerContainer().expanded (30));
    if (songs.empty()) repaint (songList.getBounds());
}

void KaraokePage::paint (juce::Graphics& g)
{
    // the stage: a dark room with two soft spotlights in the look's colours
    g.fillAll (Theme::bg0);
    const auto b = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (Theme::violet.withAlpha (0.20f), b.getCentreX() - b.getWidth() * 0.25f, 0,
                                             Theme::bg0.withAlpha (0.0f), b.getCentreX() - b.getWidth() * 0.25f, b.getHeight() * 0.85f, true));
    g.fillRect (b);
    g.setGradientFill (juce::ColourGradient (Theme::gold.withAlpha (0.16f), b.getCentreX() + b.getWidth() * 0.25f, 0,
                                             Theme::bg0.withAlpha (0.0f), b.getCentreX() + b.getWidth() * 0.25f, b.getHeight() * 0.85f, true));
    g.fillRect (b);

    auto card = [&] (juce::Rectangle<float> r, const juce::String& title, juce::Colour accent)
    {
        g.setColour (Theme::panel.withAlpha (0.92f));
        g.fillRoundedRectangle (r, 20.0f);
        g.setColour (accent.withAlpha (0.55f));
        g.drawRoundedRectangle (r, 20.0f, 1.4f);
        g.setColour (accent);
        g.setFont (Theme::display (17.0f));
        g.drawText (title, r.reduced (24, 16).removeFromTop (26), juce::Justification::topLeft);
    };
    card (leftCard, "FIND A SONG", Theme::red);
    card (micCard, "YOUR MIC", connected ? Theme::green : Theme::textDim);
    card (voiceCard, "YOUR VOICE", Theme::gold);

    // ---- the mic: rings that breathe with your voice; when it connects, a sweep of light
    auto stage = micCard.reduced (24).withTrimmedTop (40).withTrimmedBottom (150);
    const float d = juce::jmin (stage.getWidth(), stage.getHeight()) * 0.78f;
    const auto c = stage.getCentre();
    const float lvl = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (shownLevel, -60.0f) + 60.0f) / 60.0f);
    const auto ringCol = connected ? Theme::green : Theme::textDim.withAlpha (0.6f);
    for (int k = 3; k >= 1; --k)
    {
        const float wave = std::fmod (phase * 0.6f + (float) k * 0.33f, 1.0f);
        const float rr = d * 0.5f * (0.55f + 0.45f * (connected ? wave : (float) k / 3.0f));
        g.setColour (ringCol.withAlpha ((connected ? (1.0f - wave) * (0.25f + 0.6f * lvl) : 0.12f)));
        g.drawEllipse (juce::Rectangle<float> (rr * 2, rr * 2).withCentre (c), 2.0f + 3.0f * lvl);
    }
    if (connectGlow > 0.02f) Theme::drawGlow (g, juce::Rectangle<float> (d, d).withCentre (c), Theme::green, 30.0f, connectGlow);
    // the level arc
    juce::Path arc;
    arc.addCentredArc (c.x, c.y, d * 0.34f, d * 0.34f, 0, -2.4f, -2.4f + 4.8f * lvl, true);
    g.setColour (lvl > 0.92f ? Theme::red : Theme::gold);
    g.strokePath (arc, juce::PathStrokeType (7.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    // the microphone in the middle
    Theme::drawIcon (g, Theme::Icon::OneMic, juce::Rectangle<float> (d * 0.42f, d * 0.42f).withCentre (c), connected ? Theme::text : Theme::textDim);

    auto status = micCard.reduced (24).removeFromBottom (150).removeFromTop (58);
    g.setFont (Theme::display (connected ? 22.0f : 18.0f));
    g.setColour (connected ? Theme::green : Theme::textDim);
    g.drawText (connected ? "CONNECTED  -  LIVE" : "Switch your mic on and say something", status.removeFromTop (30), juce::Justification::centred);
    g.setFont (Theme::font (13.5f));
    g.setColour (Theme::textDim);
    g.drawText (connected ? (lvl > 0.92f ? "Too loud - turn the gain on the Scarlett down a little" : "Wired or wireless, it's hearing you")
                          : "Wireless: receiver into the Scarlett, 48V off, gain about halfway", status, juce::Justification::centred);

    // ON AIR: lit while you record
    {
        const bool rec = engine.getState() == AudioEngine::State::Recording || engine.getState() == AudioEngine::State::CountIn;
        auto sign = juce::Rectangle<float> (132, 34).withCentre ({ micCard.getRight() - 96, micCard.getY() + 30 });
        if (rec) Theme::drawGlow (g, sign, Theme::red, 16.0f, 0.65f + 0.3f * std::sin (phase * 5.0f));
        g.setColour (rec ? Theme::red : Theme::panelHi);
        g.fillRoundedRectangle (sign, 8.0f);
        g.setColour (rec ? juce::Colours::white : Theme::textDim.withAlpha (0.6f));
        g.setFont (Theme::display (16.0f));
        g.drawText ("ON AIR", sign, juce::Justification::centred);
    }
    // an empty song list says what goes there
    if (songs.empty())
    {
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (14.5f));
        g.drawFittedText ("Your karaoke songs appear here.\nType a song and press 'Find it on YouTube',\nor open a karaoke file - one click sings it again.",
                          songList.getBounds(), juce::Justification::centred, 4);
    }

    // the look under the buttons
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (13.0f, true));
    g.drawText ("SOUND OF YOUR VOICE", voiceCard.reduced (24).withTrimmedTop (40).removeFromTop (20), juce::Justification::topLeft);
}

void KaraokePage::resized()
{
    auto r = getLocalBounds().toFloat().reduced (24, 18);
    hint.setBounds (r.removeFromBottom (26).toNearestInt());
    r.removeFromBottom (10);
    const float gap = 18.0f, w = (r.getWidth() - 2 * gap) / 3.0f;
    leftCard = r.removeFromLeft (w); r.removeFromLeft (gap);
    micCard = r.removeFromLeft (w); r.removeFromLeft (gap);
    voiceCard = r;

    // ---- find a song
    auto L = leftCard.reduced (24).withTrimmedTop (42).toNearestInt();
    search.setBounds (L.removeFromTop (44));
    L.removeFromTop (10);
    {
        auto row = L.removeFromTop (44);
        youtubeButton.setBounds (row.removeFromLeft (row.getWidth() / 2 - 5));
        row.removeFromLeft (10);
        fileButton.setBounds (row);
    }
    L.removeFromTop (8);
    stopSongButton.setBounds (L.removeFromTop (32));
    L.removeFromTop (12);
    songList.setBounds (L);

    // ---- the mic
    auto M = micCard.reduced (24).toNearestInt();
    auto mBottom = M.removeFromBottom (92);
    inputBox.setBounds (mBottom.removeFromTop (34));
    mBottom.removeFromTop (8);
    hearToggle.setBounds (mBottom.removeFromTop (26));

    // ---- your voice
    auto V = voiceCard.reduced (24).withTrimmedTop (66).toNearestInt();
    {
        const int bh = 40, cols = 2;
        for (int i = 0; i < lookButtons.size(); ++i)
        {
            const int rowI = i / cols, colI = i % cols;
            const int bw = (V.getWidth() - 10) / cols;
            lookButtons[i]->setBounds (V.getX() + colI * (bw + 10), V.getY() + rowI * (bh + 8), i == lookButtons.size() - 1 && (i % cols) == 0 ? V.getWidth() : bw, bh);
        }
        V.removeFromTop (((lookButtons.size() + cols - 1) / cols) * (bh + 8) + 10);
    }
    {
        auto knobs = V.removeFromTop (juce::jmin (170, V.getHeight() / 2));
        const int kw = knobs.getWidth() / 3;
        juce::Slider* ks[3] = { &reverb, &echo, &volume };
        juce::Label* ls[3] = { &reverbLabel, &echoLabel, &volumeLabel };
        for (int i = 0; i < 3; ++i)
        {
            auto k = knobs.removeFromLeft (kw);
            ls[i]->setBounds (k.removeFromTop (20));
            ks[i]->setBounds (k.reduced (6, 0));
        }
    }
    V.removeFromTop (10);
    captureToggle.setBounds (V.removeFromTop (26));
    V.removeFromTop (10);
    recordButton.setBounds (V.removeFromTop (juce::jmin (64, V.getHeight())));
}
