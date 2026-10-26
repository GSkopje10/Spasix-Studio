#include "Pages.h"
#include "VideoTools.h"

#include "spasix/Arranger.h"
#include "spasix/Music.h"
#include "spasix/SongPolish.h"

using namespace spasix;

namespace
{
    bool isSongTake (const Take& t)
    {
        if (! t.trackFiles.isEmpty()) return false;
        for (auto& st : t.stems) if (st.group == "song" || st.group == "import") return true;
        return false;
    }

    /** The finished song of a take, stereo. */
    juce::AudioBuffer<float> readSong (const Take& t, double& fs)
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        for (auto& st : t.stems)
            if (st.group == "song" || st.group == "import")
                if (std::unique_ptr<juce::AudioFormatReader> r { fm.createReaderFor (st.file) })
                {
                    juce::AudioBuffer<float> b (2, (int) r->lengthInSamples);
                    r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
                    if (r->numChannels == 1) b.copyFrom (1, 0, b, 0, 0, b.getNumSamples());
                    fs = r->sampleRate;
                    return b;
                }
        return {};
    }

    float rmsDb (const float* x, int n)
    {
        double e = 0;
        for (int i = 0; i < n; ++i) e += (double) x[i] * x[i];
        return n > 0 ? (float) (10.0 * std::log10 (e / n + 1e-20)) : -120.0f;
    }
}

SongPage::SongPage (AudioEngine& e) : engine (e)
{
    songList.setModel (this);
    songList.setRowHeight (54);
    songList.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    importButton.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.2f));
    importButton.onClick = [this] { importSong(); };
    playButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    playButton.onClick = [this] { engine.startPlayback(); };
    stopButton.onClick = [this] { engine.stop(); };

    original.onClick = [this] { setListen (Listen::Original); };
    improved.onClick = [this] { setListen (Listen::Improved); };
    mastered.onClick = [this] { setListen (Listen::Mastered); };
    original.setTooltip ("Exactly the file you imported - no effects, no mastering.");
    improved.setTooltip ("With your improvements (presets, reverb, tone) and any AI parts.");
    mastered.setTooltip ("Improved + mastered, as it will sound when exported.");

    for (auto* l : { &listenInfo, &fxInfo, &whyLabel, &status, &masterResult })
    {
        l->setFont (Theme::font (14.0f));
        l->setJustificationType (juce::Justification::topLeft);
        l->setColour (juce::Label::textColourId, Theme::text);
    }
    listenInfo.setFont (Theme::font (14.0f, true));
    whyLabel.setColour (juce::Label::textColourId, Theme::textDim);
    fxInfo.setColour (juce::Label::textColourId, Theme::textDim);
    status.setFont (Theme::font (14.0f, true));

    for (auto& p : songPolishPresets())
    {
        auto* b = presetButtons.add (new juce::TextButton (p.name));
        b->setTooltip (p.description);
        const auto settings = p.settings;
        b->onClick = [this, settings] { applyPolish (settings); whyLabel.setText ({}, juce::dontSendNotification); };
        addAndMakeVisible (b);
    }
    for (auto* k : { &reverb, &room, &warmth, &bright, &presence, &low, &glue })
    {
        k->onChange = [this] (double)
        {
            SongPolish p;
            p.preset = "Custom";
            p.reverb = (float) reverb.slider.getValue() / 100.0f;
            p.roomSize = (float) room.slider.getValue() / 100.0f;
            p.warmth = (float) warmth.slider.getValue() / 100.0f;
            p.brightness = (float) bright.slider.getValue() / 100.0f;
            p.presence = (float) presence.slider.getValue() / 100.0f;
            p.lowEnd = (float) low.slider.getValue() / 100.0f;
            p.glue = (float) glue.slider.getValue() / 100.0f;
            applyPolish (p);
        };
        addAndMakeVisible (k);
    }
    suggestButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    suggestButton.onClick = [this] { aiSuggest(); };
    resetButton.onClick = [this] { applyPolish (SongPolish()); whyLabel.setText ({}, juce::dontSendNotification); };

    vibe.addItem ("Vibe: let the AI choose", 1);
    for (int i = 0; i <= (int) ProductionStyle::Modern; ++i) vibe.addItem ("Vibe: " + juce::String (toString ((ProductionStyle) i)), i + 2);
    vibe.setSelectedId (1, juce::dontSendNotification);
    produceButton.setColour (juce::TextButton::buttonColourId, Theme::magenta.darker (0.35f));
    produceButton.setTooltip ("Listens to your song, then adds backing vocals in your own voice where they fit, a band that follows your timing, "
                              "improves the sound and sets up the master. Everything stays editable.");
    produceButton.onClick = [this] { aiProduce(); };
    bandLink.onClick = [this] { if (onOpenBand) onOpenBand(); };

    for (int i = 0; i < (int) MasterTarget::Custom; ++i)
        target.addItem ("For " + juce::String (toString ((MasterTarget) i)), i + 1);
    target.setSelectedItemIndex (juce::jlimit (0, target.getNumItems() - 1, (int) engine.getMasterSettings().target), juce::dontSendNotification);
    target.onChange = [this]
    {
        auto m = engine.getMasterSettings();
        m.target = (MasterTarget) juce::jmax (0, target.getSelectedItemIndex());
        engine.setMasterSettings (m);
    };
    exportButton.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.2f));
    exportButton.onClick = [this] { exportSong(); };
    openFolder.onClick = [this] { auto f = engine.getSongFolder().getChildFile ("Exports"); f.createDirectory(); f.startAsProcess(); };
    withVideo.setToggleState (true, juce::dontSendNotification);

    for (auto* c : std::initializer_list<juce::Component*> { &timeline, &songList, &importButton, &playButton, &stopButton, &original, &improved, &mastered,
                                                             &listenInfo, &fxInfo, &whyLabel, &status, &masterResult, &suggestButton, &resetButton, &vibe,
                                                             &produceButton, &bandLink, &target, &exportButton, &openFolder })
        addAndMakeVisible (c);
    addChildComponent (withVideo);
    timeline.setSongsOnly (true);
    engine.addChangeListener (this);
    startTimerHz (10);
    syncControls();
}

SongPage::~SongPage() { engine.removeChangeListener (this); }

std::vector<int> SongPage::songTakes() const
{
    std::vector<int> out;
    for (int i = 0; i < engine.getTakes().size(); ++i) if (isSongTake (engine.getTakes()[i])) out.push_back (i);
    return out;
}

int SongPage::songStemIndex() const
{
    const auto stems = engine.getStems();
    for (int i = 0; i < (int) stems.size(); ++i) if (stems[(size_t) i].group == "song" || stems[(size_t) i].group == "import") return i;
    return -1;
}

SongPolish SongPage::currentPolish() const
{
    const int i = songStemIndex();
    return i >= 0 ? engine.getStems()[(size_t) i].polish : SongPolish();
}

void SongPage::applyPolish (const SongPolish& p)
{
    const int i = songStemIndex();
    if (i < 0) { status.setText ("Import or pick a song first.", juce::dontSendNotification); return; }
    auto st = engine.getStems()[(size_t) i];
    st.polish = p;
    engine.setStem (i, st);
    if (listen == Listen::Original && ! p.isOriginal()) setListen (Listen::Improved);   // you want to hear what you just changed
    syncControls();
}

void SongPage::syncControls()
{
    const bool have = songStemIndex() >= 0 && isSongTake (engine.getSelectedTake() >= 0 ? engine.getTakes()[engine.getSelectedTake()] : Take());
    const auto p = currentPolish();
    reverb.setValueSilently (p.reverb * 100.0); room.setValueSilently (p.roomSize * 100.0); warmth.setValueSilently (p.warmth * 100.0);
    bright.setValueSilently (p.brightness * 100.0); presence.setValueSilently (p.presence * 100.0); low.setValueSilently (p.lowEnd * 100.0);
    glue.setValueSilently (p.glue * 100.0);
    for (auto* b : presetButtons)
    {
        const bool on = have && b->getButtonText() == juce::String (p.isOriginal() ? std::string ("Original") : p.preset);
        b->setColour (juce::TextButton::buttonColourId, on ? Theme::goldDeep : Theme::bg1);
        b->setColour (juce::TextButton::textColourOffId, on ? Theme::text : Theme::textDim);
    }
    if (! have) fxInfo.setText ({}, juce::dontSendNotification);
    else if (p.isOriginal()) fxInfo.setText ("No effects on this song - it plays exactly as you imported it.", juce::dontSendNotification);
    else
    {
        juce::StringArray on;
        if (p.reverb > 0) on.add ("Reverb " + juce::String (juce::roundToInt (p.reverb * 100)) + "%");
        if (p.warmth > 0) on.add ("Warmth " + juce::String (juce::roundToInt (p.warmth * 100)) + "%");
        if (std::abs (p.brightness) > 0.001f) on.add ("Brightness " + juce::String (juce::roundToInt (p.brightness * 100)));
        if (std::abs (p.presence) > 0.001f) on.add ("Vocal presence " + juce::String (juce::roundToInt (p.presence * 100)));
        if (std::abs (p.lowEnd) > 0.001f) on.add ("Low end " + juce::String (juce::roundToInt (p.lowEnd * 100)));
        if (p.glue > 0) on.add ("Glue " + juce::String (juce::roundToInt (p.glue * 100)) + "%");
        fxInfo.setText ("On this song (" + juce::String (p.preset) + "): " + on.joinIntoString (",  "), juce::dontSendNotification);
    }
    for (auto* c : std::initializer_list<juce::Component*> { &playButton, &original, &improved, &mastered, &suggestButton, &resetButton, &produceButton,
                                                             &bandLink, &exportButton, &reverb, &room, &warmth, &bright, &presence, &low, &glue })
        c->setEnabled (have && ! busy);
    for (auto* b : presetButtons) b->setEnabled (have && ! busy);
    repaint();
}

void SongPage::setListen (Listen l)
{
    listen = l;
    engine.setFxBypass (l == Listen::Original);
    engine.setMasterPreview (l == Listen::Mastered);
    const std::pair<juce::TextButton*, Listen> btns[] = { { &original, Listen::Original }, { &improved, Listen::Improved }, { &mastered, Listen::Mastered } };
    for (auto& [b, which] : btns)
    {
        const bool on = which == l;
        b->setColour (juce::TextButton::buttonColourId, on ? (which == Listen::Original ? Theme::cyan.darker (0.5f) : which == Listen::Improved ? Theme::violet : Theme::goldDeep) : Theme::bg1);
        b->setColour (juce::TextButton::textColourOffId, on ? Theme::text : Theme::textDim);
    }
    listenInfo.setText (l == Listen::Original ? "You're hearing: the ORIGINAL - exactly as imported, nothing added."
                        : l == Listen::Improved ? "You're hearing: IMPROVED - your sound changes and AI parts, not mastered yet."
                                                : "You're hearing: MASTERED - finished and loud, as it will be exported.",
                        juce::dontSendNotification);
}

void SongPage::changeListenerCallback (juce::ChangeBroadcaster*)
{
    songList.updateContent();
    const auto rows = songTakes();
    const auto it = std::find (rows.begin(), rows.end(), engine.getSelectedTake());
    if (it != rows.end()) songList.selectRow ((int) (it - rows.begin()), true, true);
    else songList.deselectAllRows();
    // the transport's FX switch changes the same state - keep the A/B buttons honest
    if (engine.isFxBypassed() && listen != Listen::Original) setListen (Listen::Original);
    else if (! engine.isFxBypassed() && listen == Listen::Original) setListen (Listen::Improved);
    syncControls();
}

void SongPage::timerCallback()
{
    if (busy) { spin += 0.15f; repaint (status.getBounds().expanded (40, 4)); }
    const int sel = engine.getSelectedTake();
    const bool video = sel >= 0 && sel < engine.getTakes().size() && engine.getTakes()[sel].video.existsAsFile();
    if (withVideo.isVisible() != video) { withVideo.setVisible (video); resized(); }
    playButton.setButtonText (engine.getState() == AudioEngine::State::Playing ? "Playing..." : "Play");
}

void SongPage::visibilityChanged()
{
    if (! isVisible()) return;
    // open on a song: the one already loaded, else the newest import
    const auto rows = songTakes();
    if (! rows.empty() && std::find (rows.begin(), rows.end(), engine.getSelectedTake()) == rows.end()
        && engine.getState() == AudioEngine::State::Stopped)
    {
        engine.selectTake (rows.back());
        // hear what's switched on: the improved song if it has changes, else the original
        setListen (currentPolish().isOriginal() ? Listen::Original : Listen::Improved);
    }
    else setListen (listen);
    syncControls();
}

int SongPage::getNumRows() { return (int) songTakes().size(); }

void SongPage::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    const auto rows = songTakes();
    if (row < 0 || row >= (int) rows.size()) return;
    const auto& t = engine.getTakes().getReference (rows[(size_t) row]);
    auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (4, 3);
    g.setColour (selected ? Theme::gold.withAlpha (0.22f) : Theme::bg1);
    g.fillRoundedRectangle (r, 8.0f);
    if (selected) { g.setColour (Theme::gold); g.drawRoundedRectangle (r, 8.0f, 1.2f); }
    auto inner = r.reduced (12, 6);
    juce::String name = "Song " + juce::String (t.number);
    for (auto& st : t.stems) if (st.group == "song" || st.group == "import") { name = st.name; break; }
    g.setColour (Theme::text);
    g.setFont (Theme::font (14.5f, true));
    g.drawText (name, inner.removeFromTop (22), juce::Justification::centredLeft, true);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (12.0f));
    int parts = 0;
    for (auto& st : t.stems) if (st.group == "vocals" || st.group == "band") ++parts;
    g.drawText (juce::String ((int) t.lengthSec / 60) + ":" + juce::String ((int) t.lengthSec % 60).paddedLeft ('0', 2)
                + (t.video.existsAsFile() ? "   video" : "") + (parts > 0 ? "   + " + juce::String (parts) + " AI parts" : ""),
                inner, juce::Justification::centredLeft);
}

void SongPage::listBoxItemClicked (int row, const juce::MouseEvent&)
{
    const auto rows = songTakes();
    if (row >= 0 && row < (int) rows.size() && engine.getState() == AudioEngine::State::Stopped) engine.selectTake (rows[(size_t) row]);
}

void SongPage::importSong()
{
    if (busy) return;
    chooser = std::make_unique<juce::FileChooser> ("Import a song or video", juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.ogg;*.m4a;*.wma;" + VideoTools::videoWildcard());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (! file.existsAsFile()) return;
        status.setText ("Loading " + file.getFileName() + "...", juce::dontSendNotification);
        juce::MouseCursor::showWaitCursor();
        const auto err = engine.importAudioAsTake ({ file }, { "Full song (stereo)" });
        juce::MouseCursor::hideWaitCursor();
        if (err.isNotEmpty()) { status.setText (err, juce::dontSendNotification); status.setColour (juce::Label::textColourId, Theme::red); return; }
        showSong (file);
    });
}

void SongPage::showSong (const juce::File& file)
{
    setListen (Listen::Original);
    status.setColour (juce::Label::textColourId, Theme::green);
    status.setText (file.getFileNameWithoutExtension() + " is loaded, untouched. Press Play. Then pick a preset, turn the knobs, or press AI produce.",
                    juce::dontSendNotification);
    syncControls();
}

void SongPage::setBusy (const juce::String& what)
{
    busy = what.isNotEmpty();
    status.setText (what, juce::dontSendNotification);
    status.setColour (juce::Label::textColourId, Theme::cyan);
    syncControls();
}

void SongPage::aiSuggest()
{
    const int ti = engine.getSelectedTake();
    if (ti < 0 || busy) return;
    const auto take = engine.getTakes()[ti];
    setBusy ("Listening to your song...");
    juce::Component::SafePointer<SongPage> safe (this);
    juce::Thread::launch ([safe, take]
    {
        double fs = 48000;
        const auto b = readSong (take, fs);
        std::vector<std::string> why;
        const auto p = b.getNumSamples() > 0 ? suggestSongPolish (b.getReadPointer (0), b.getReadPointer (1), b.getNumSamples(), fs, why) : SongPolish();
        juce::MessageManager::callAsync ([safe, p, why]
        {
            if (safe == nullptr) return;
            safe->setBusy ({});
            safe->applyPolish (p);
            juce::StringArray w;
            for (auto& s : why) w.add ("- " + juce::String (s));
            safe->whyLabel.setText ("AI: " + w.joinIntoString ("\n"), juce::dontSendNotification);
            safe->status.setText ("AI suggestion applied - compare with ORIGINAL, then adjust any knob.", juce::dontSendNotification);
            safe->status.setColour (juce::Label::textColourId, Theme::green);
        });
    });
}

void SongPage::aiProduce()
{
    const int ti = engine.getSelectedTake();
    if (ti < 0 || busy) return;
    const auto take = engine.getTakes()[ti];
    const int vibeId = vibe.getSelectedId();

    auto go = [this, ti, take, vibeId]
    {
        setBusy ("AI producer at work: listening, singing backing vocals, playing the band... (about a minute)");
        juce::Component::SafePointer<SongPage> safe (this);
        juce::Thread::launch ([safe, ti, take, vibeId]
        {
            double fs = 48000;
            const auto b = readSong (take, fs);
            const int n = b.getNumSamples();
            if (n == 0) { juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->setBusy ({}); }); return; }

            std::vector<float> mono ((size_t) n);
            for (int i = 0; i < n; ++i) mono[(size_t) i] = 0.5f * (b.getSample (0, i) + b.getSample (1, i));
            const auto song = analyseSong ({ mono.data() }, n, fs);

            // the vibe: slow minor songs feel soulful, slow major ones classic, mid tempo pop, fast modern
            ProductionStyle style = vibeId >= 2 ? (ProductionStyle) (vibeId - 2)
                                  : song.bpm < 90 ? (song.keyMinor ? ProductionStyle::Soul : ProductionStyle::Classic)
                                  : song.bpm < 118 ? ProductionStyle::Pop : ProductionStyle::Modern;

            // backing vocals from your own voice, where the style puts them
            const auto lead = extractCentre (b.getReadPointer (0), b.getReadPointer (1), n, fs);
            const auto plan = suggestBackingVocals (song, style);
            std::vector<StemAudio> vocals;
            for (auto& st : makeBackingVocals (lead.data(), n, fs, song, plan))
                vocals.push_back ({ juce::String (st.name), st.audio, {}, st.gainDb, st.pan, true });

            // the band, sitting about 9 dB under the song
            ArrangeOptions ao; ao.style = style; ao.energy = 0.45f;
            const auto band = arrangeSong (song, fs, n, ao);
            std::vector<float> sum ((size_t) n, 0.0f);
            for (auto& st : band) for (int i = 0; i < n; ++i) sum[(size_t) i] += 0.5f * (st.left[(size_t) i] + st.right[(size_t) i]);
            const float offset = (rmsDb (mono.data(), n) - 9.0f) - rmsDb (sum.data(), n);
            std::vector<StemAudio> inst;
            for (auto& st : band) inst.push_back ({ juce::String (st.name), st.left, st.right, offset, 0.0f, false });

            std::vector<std::string> why;
            auto polish = suggestSongPolish (b.getReadPointer (0), b.getReadPointer (1), n, fs, why);

            juce::String summary;
            summary << "AI produced it as " << toString (style) << " (" << juce::String (song.bpm, 0) << " bpm, " << juce::String (song.keyName()) << "): "
                    << (int) vocals.size() << " backing vocal parts, " << (int) inst.size() << " instruments, sound polished.";
            juce::StringArray w;
            for (size_t i = 0; i < plan.reasons.size(); ++i) w.addIfNotAlreadyThere ("- " + juce::String (plan.reasons[i]));
            for (auto& s : why) w.add ("- " + juce::String (s));

            juce::MessageManager::callAsync ([safe, ti, vocals, inst, polish, summary, w]
            {
                if (safe == nullptr) return;
                auto err = safe->engine.addStems (ti, vocals, "vocals");
                if (err.isEmpty()) err = safe->engine.addStems (ti, inst, "band");
                safe->setBusy ({});
                if (err.isNotEmpty()) { safe->status.setText (err, juce::dontSendNotification); safe->status.setColour (juce::Label::textColourId, Theme::red); return; }
                safe->applyPolish (polish);
                safe->setListen (Listen::Mastered);
                safe->whyLabel.setText (w.joinIntoString ("\n"), juce::dontSendNotification);
                safe->status.setText (summary + " Press Play - switch to ORIGINAL to compare.", juce::dontSendNotification);
                safe->status.setColour (juce::Label::textColourId, Theme::green);
            });
        });
    };

    bool existing = false;
    for (auto& st : take.stems) existing |= st.group == "vocals" || st.group == "band";
    if (existing) Theme::confirm ("Produce again?", "This song already has AI parts. Replace them with a new production?", "Replace", go);
    else go();
}

void SongPage::exportSong()
{
    const int ti = engine.getSelectedTake();
    if (ti < 0 || busy) return;
    if (engine.getState() != AudioEngine::State::Stopped) engine.stop();
    const auto video = withVideo.isVisible() && withVideo.getToggleState() ? engine.getTakes()[ti].video : juce::File();
    setBusy ("Mastering and exporting...");
    juce::Component::SafePointer<SongPage> safe (this);
    auto* eng = &engine;
    juce::Thread::launch ([safe, eng, ti, video]
    {
        auto res = eng->masterAndExport (ti);
        juce::File videoOut;
        juce::String videoErr;
        if (res.ok && video.existsAsFile())
        {
            videoOut = VideoTools::outputFor (video, res.wav.getParentDirectory(), res.wav.getFileNameWithoutExtension() + " (video)");
            videoErr = VideoTools::replaceAudio (video, res.wav, videoOut);
        }
        juce::MessageManager::callAsync ([safe, res, videoOut, videoErr]
        {
            if (safe == nullptr) return;
            safe->setBusy ({});
            if (! res.ok) { safe->masterResult.setText (res.message, juce::dontSendNotification); return; }
            juce::String t;
            t << "MASTER READY\n" << juce::String (res.master.lufsBefore, 1) << " -> " << juce::String (res.master.lufsAfter, 1) << " LUFS,  peak "
              << juce::String (res.master.truePeakAfter, 2) << " dBTP\n\n" << res.wav.getFileName() << "\n" << res.flac.getFileName() << "\n";
            if (videoOut != juce::File()) t << (videoErr.isEmpty() ? "VIDEO: " + videoOut.getFileName() : "Video not written - " + videoErr) << "\n";
            safe->masterResult.setText (t, juce::dontSendNotification);
            safe->status.setText ("Exported - press Open exports to find your files.", juce::dontSendNotification);
            safe->status.setColour (juce::Label::textColourId, Theme::green);
        });
    });
}

void SongPage::paint (juce::Graphics& g)
{
    Theme::drawPanel (g, listPanel.toFloat(), "Your songs", Theme::gold);
    Theme::drawPanel (g, songPanel.toFloat(), "Listen & compare", Theme::cyan);
    Theme::drawPanel (g, improvePanel.toFloat(), "Make it better", Theme::violet);
    Theme::drawPanel (g, masterPanel.toFloat(), "Master & export", Theme::goldDeep);

    // step guide
    const bool have = songStemIndex() >= 0;
    const auto p = currentPolish();
    const bool improvedAny = ! p.isOriginal();
    const char* labels[4] = { "1  Load your song", "2  Listen & compare", "3  Make it better", "4  Master & export" };
    const bool done[4] = { have, have, improvedAny, false };
    auto r = steps.toFloat();
    const float w = r.getWidth() / 4.0f;
    for (int i = 0; i < 4; ++i)
    {
        auto c = r.removeFromLeft (w).reduced (4, 2);
        const bool next = ! done[i] && (i == 0 || done[i - 1]);
        g.setColour (done[i] ? Theme::green.withAlpha (0.18f) : next ? Theme::gold.withAlpha (0.22f) : Theme::bg1);
        g.fillRoundedRectangle (c, 8.0f);
        g.setColour (done[i] ? Theme::green : next ? Theme::gold : Theme::textDim);
        g.setFont (Theme::font (13.0f, true));
        g.drawText (juce::String (labels[i]) + (done[i] ? "   done" : next ? "   <- now" : ""), c, juce::Justification::centred);
    }

    if (! have)
    {
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (15.0f));
        g.drawFittedText ("Import a finished song (or a video) on the left. It stays exactly as it is until you choose to change it.",
                          timeline.getBounds(), juce::Justification::centred, 3);
    }
    if (busy)
    {
        auto c = status.getBounds().toFloat().withWidth (24).translated (-30, 0).withSizeKeepingCentre (18, 18);
        juce::Path arc;
        arc.addCentredArc (c.getCentreX(), c.getCentreY(), 8, 8, spin, 0, juce::MathConstants<float>::pi * 1.4f, true);
        g.setColour (Theme::cyan);
        g.strokePath (arc, juce::PathStrokeType (2.5f));
    }
}

void SongPage::resized()
{
    auto r = getLocalBounds().reduced (16);
    steps = r.removeFromTop (36);
    r.removeFromTop (8);
    status.setBounds (r.removeFromBottom (28).withTrimmedLeft (40));
    r.removeFromBottom (6);

    listPanel = r.removeFromLeft (280).withTrimmedRight (6);
    masterPanel = r.removeFromRight (300).withTrimmedLeft (6);
    songPanel = r.removeFromTop (r.getHeight() * 43 / 100).reduced (6, 0).withTrimmedBottom (6);
    improvePanel = r.reduced (6, 0).withTrimmedTop (6);

    {
        auto p = listPanel.reduced (14, 12).withTrimmedTop (34);
        importButton.setBounds (p.removeFromTop (42));
        p.removeFromTop (10);
        songList.setBounds (p);
    }
    {
        auto p = songPanel.reduced (16, 12).withTrimmedTop (34);
        auto row = p.removeFromBottom (40);
        playButton.setBounds (row.removeFromLeft (110).reduced (0, 2));
        row.removeFromLeft (8);
        stopButton.setBounds (row.removeFromLeft (90).reduced (0, 2));
        row.removeFromLeft (24);
        for (auto* b : { &original, &improved, &mastered }) { b->setBounds (row.removeFromLeft (120).reduced (0, 2)); row.removeFromLeft (4); }
        row.removeFromLeft (12);
        listenInfo.setBounds (row);
        p.removeFromBottom (8);
        timeline.setBounds (p);
    }
    {
        auto p = improvePanel.reduced (16, 12).withTrimmedTop (34);
        auto presetsRow = p.removeFromTop (76);
        const int cols = 4, bw = (presetsRow.getWidth() - (cols - 1) * 8) / cols;
        for (int i = 0; i < presetButtons.size(); ++i)
            presetButtons[i]->setBounds (presetsRow.getX() + (i % cols) * (bw + 8), presetsRow.getY() + (i / cols) * 38, bw, 34);
        p.removeFromTop (6);
        fxInfo.setBounds (p.removeFromTop (20));
        // knobs take what's left after the two button rows
        auto knobs = p.removeFromTop (juce::jlimit (64, 120, p.getHeight() - 2 * 38 - 14 - 30));
        const int kw = knobs.getWidth() / 7;
        for (auto* k : { &reverb, &room, &warmth, &bright, &presence, &low, &glue }) k->setBounds (knobs.removeFromLeft (kw));
        p.removeFromTop (6);
        auto btns = p.removeFromTop (38);
        suggestButton.setBounds (btns.removeFromLeft (140).reduced (0, 2));
        btns.removeFromLeft (8);
        resetButton.setBounds (btns.removeFromLeft (160).reduced (0, 2));
        p.removeFromTop (8);
        btns = p.removeFromTop (38);
        vibe.setBounds (btns.removeFromLeft (220).reduced (0, 4));
        btns.removeFromLeft (8);
        produceButton.setBounds (btns.removeFromLeft (200).reduced (0, 2));
        btns.removeFromLeft (8);
        bandLink.setBounds (btns.removeFromLeft (190).reduced (0, 2));
        p.removeFromTop (6);
        whyLabel.setBounds (p);
    }
    {
        auto p = masterPanel.reduced (14, 12).withTrimmedTop (34);
        target.setBounds (p.removeFromTop (34));
        p.removeFromTop (10);
        exportButton.setBounds (p.removeFromTop (44));
        p.removeFromTop (6);
        if (withVideo.isVisible()) { withVideo.setBounds (p.removeFromTop (28)); p.removeFromTop (4); }
        openFolder.setBounds (p.removeFromTop (34));
        p.removeFromTop (12);
        masterResult.setBounds (p);
    }
}
