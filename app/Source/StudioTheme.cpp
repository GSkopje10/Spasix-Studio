#include "StudioTheme.h"

#include <BinaryData.h>

namespace Theme
{
    juce::Font font (float size, bool bold)
    {
        return juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain));
    }

    juce::Font display (float size)
    {
        return juce::Font (juce::FontOptions (size, juce::Font::bold).withKerningFactor (0.06f));
    }

    void drawGlow (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c, float radius, float alpha)
    {
        for (int i = 4; i >= 1; --i)
        {
            const float grow = radius * (float) i / 4.0f;
            g.setColour (c.withAlpha (alpha * 0.18f / (float) i));
            g.fillRoundedRectangle (r.expanded (grow), 10.0f + grow);
        }
    }

    void drawPanel (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& title, juce::Colour accent)
    {
        juce::ColourGradient grad (panelHi.withAlpha (0.92f), r.getX(), r.getY(), panel.withAlpha (0.92f), r.getX(), r.getBottom(), false);
        g.setGradientFill (grad);
        g.fillRoundedRectangle (r, 14.0f);

        // top sheen
        g.setColour (juce::Colours::white.withAlpha (0.035f));
        g.fillRoundedRectangle (r.withHeight (juce::jmin (r.getHeight(), 40.0f)), 14.0f);

        g.setColour (line);
        g.drawRoundedRectangle (r.reduced (0.5f), 14.0f, 1.0f);

        if (title.isNotEmpty())
        {
            auto t = r.reduced (18.0f, 12.0f).removeFromTop (22.0f);
            g.setColour (accent);
            g.fillRoundedRectangle (t.removeFromLeft (4.0f).reduced (0, 3.0f), 2.0f);
            t.removeFromLeft (10.0f);
            g.setColour (text);
            g.setFont (display (14.0f));
            g.drawText (title.toUpperCase(), t, juce::Justification::centredLeft);
        }
    }

    static juce::PropertiesFile* appSettings = nullptr;
    juce::PropertiesFile* settings()                { return appSettings; }
    void setSettings (juce::PropertiesFile* p)      { appSettings = p; }

    void confirm (const juce::String& title, const juce::String& message, const juce::String& yesText, std::function<void()> onYes)
    {
        auto opts = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon)
                                             .withTitle (title).withMessage (message)
                                             .withButton (yesText).withButton ("Cancel");
        juce::AlertWindow::showAsync (opts, [onYes] (int result) { if (result == 1 && onYes) onYes(); });
    }

    juce::Image logo()
    {
        return juce::ImageCache::getFromMemory (BinaryData::logo_header_png, BinaryData::logo_header_pngSize);
    }

    Icon iconFor (spasix::RecordingMode m)
    {
        switch (m)
        {
            case spasix::RecordingMode::SplitRig:    return Icon::MicAndGuitar;
            case spasix::RecordingMode::OneMic:      return Icon::OneMic;
            case spasix::RecordingMode::QuickSketch: return Icon::Phone;
            case spasix::RecordingMode::VocalOnly:   return Icon::Mic;
            case spasix::RecordingMode::GuitarOnly:  return Icon::Guitar;
            case spasix::RecordingMode::Band:        return Icon::MicAndGuitar;
            case spasix::RecordingMode::GuitarFirst: return Icon::Guitar;
        }
        return Icon::Mic;
    }

    juce::Colour accentFor (spasix::RecordingMode m)
    {
        switch (m)
        {
            case spasix::RecordingMode::SplitRig:    return violet;
            case spasix::RecordingMode::OneMic:      return gold;
            case spasix::RecordingMode::QuickSketch: return cyan;
            case spasix::RecordingMode::VocalOnly:   return magenta;
            case spasix::RecordingMode::GuitarOnly:  return green;
            case spasix::RecordingMode::Band:        return gold;
            case spasix::RecordingMode::GuitarFirst: return green;
        }
        return violet;
    }

    static void drawMic (juce::Graphics& g, juce::Rectangle<float> a, juce::Colour c)
    {
        auto capsule = a.removeFromTop (a.getHeight() * 0.62f).withSizeKeepingCentre (a.getWidth() * 0.38f, a.getHeight() * 0.62f);
        g.setColour (c);
        g.fillRoundedRectangle (capsule, capsule.getWidth() * 0.5f);
        g.setColour (bg0.withAlpha (0.5f));
        for (int i = 1; i < 4; ++i)
            g.drawHorizontalLine ((int) (capsule.getY() + capsule.getHeight() * (float) i / 4.0f), capsule.getX() + 3.0f, capsule.getRight() - 3.0f);
        g.setColour (c);
        juce::Path yoke;
        yoke.addCentredArc (capsule.getCentreX(), capsule.getCentreY(), capsule.getWidth() * 0.75f, capsule.getHeight() * 0.55f, 0,
                            juce::MathConstants<float>::pi * 0.5f, juce::MathConstants<float>::pi * 1.5f, true);
        g.strokePath (yoke, juce::PathStrokeType (2.5f));
        g.drawLine (a.getCentreX(), a.getY(), a.getCentreX(), a.getBottom() - 2.0f, 2.5f);
        g.drawLine (a.getCentreX() - a.getWidth() * 0.22f, a.getBottom() - 2.0f, a.getCentreX() + a.getWidth() * 0.22f, a.getBottom() - 2.0f, 2.5f);
    }

    static void drawGuitar (juce::Graphics& g, juce::Rectangle<float> a, juce::Colour c)
    {
        juce::Path p;
        const float cx = a.getCentreX(), w = juce::jmin (a.getWidth(), a.getHeight() * 0.75f);
        p.addEllipse (cx - w * 0.30f, a.getBottom() - w * 0.62f, w * 0.60f, w * 0.60f);
        p.addEllipse (cx - w * 0.22f, a.getBottom() - w * 0.95f, w * 0.44f, w * 0.44f);
        g.setColour (c);
        g.fillPath (p);
        g.fillRect (cx - 2.5f, a.getY(), 5.0f, a.getHeight() * 0.62f);
        g.fillRoundedRectangle (cx - 5.0f, a.getY(), 10.0f, a.getHeight() * 0.12f, 2.0f);
        g.setColour (bg0);
        g.fillEllipse (cx - w * 0.08f, a.getBottom() - w * 0.45f, w * 0.16f, w * 0.16f);
    }

    static void drawNote (juce::Graphics& g, juce::Rectangle<float> a, juce::Colour c)
    {
        g.setColour (c);
        const float r = a.getWidth() * 0.22f;
        g.fillEllipse (a.getX(), a.getBottom() - r * 1.6f, r * 2.0f, r * 1.6f);
        g.fillEllipse (a.getRight() - r * 2.0f, a.getBottom() - r * 2.1f, r * 2.0f, r * 1.6f);
        g.fillRect (a.getX() + r * 1.7f, a.getY() + 4.0f, 3.0f, a.getHeight() - r - 4.0f);
        g.fillRect (a.getRight() - r * 0.35f, a.getY(), 3.0f, a.getHeight() - r * 1.5f);
        juce::Path beam;
        beam.addQuadrilateral (a.getX() + r * 1.7f, a.getY() + 4.0f, a.getRight() - r * 0.35f + 3.0f, a.getY(),
                               a.getRight() - r * 0.35f + 3.0f, a.getY() + 9.0f, a.getX() + r * 1.7f, a.getY() + 13.0f);
        g.fillPath (beam);
    }

    void drawIcon (juce::Graphics& g, Icon icon, juce::Rectangle<float> r, juce::Colour c)
    {
        switch (icon)
        {
            case Icon::Mic:    drawMic (g, r.withSizeKeepingCentre (r.getWidth() * 0.6f, r.getHeight()).reduced (4.0f), c); break;
            case Icon::Guitar: drawGuitar (g, r.withSizeKeepingCentre (r.getWidth() * 0.6f, r.getHeight()).reduced (4.0f), c); break;
            case Icon::MicAndGuitar:
                drawMic (g, r.removeFromLeft (r.getWidth() * 0.5f).reduced (6.0f), c);
                drawGuitar (g, r.reduced (6.0f), c);
                break;
            case Icon::OneMic:
            {
                auto mic = r.withSizeKeepingCentre (r.getWidth() * 0.45f, r.getHeight()).reduced (4.0f);
                drawMic (g, mic, c);
                g.setColour (c.withAlpha (0.8f));
                const auto cc = juce::Point<float> (mic.getCentreX(), mic.getY() + mic.getHeight() * 0.3f);
                for (int i = 1; i <= 2; ++i)
                {
                    const float rad = mic.getWidth() * 0.35f + 9.0f * (float) i;
                    juce::Path left, right;
                    left.addCentredArc (cc.x, cc.y, rad, rad, 0, -2.4f, -0.8f, true);
                    right.addCentredArc (cc.x, cc.y, rad, rad, 0, 0.8f, 2.4f, true);
                    g.strokePath (left, juce::PathStrokeType (2.2f));
                    g.strokePath (right, juce::PathStrokeType (2.2f));
                }
                break;
            }
            case Icon::Phone:
            {
                auto ph = r.withSizeKeepingCentre (r.getHeight() * 0.52f, r.getHeight()).reduced (2.0f);
                g.setColour (c);
                g.drawRoundedRectangle (ph, 7.0f, 2.5f);
                g.fillEllipse (juce::Rectangle<float> (6, 6).withCentre ({ ph.getCentreX(), ph.getBottom() - 9.0f }));
                break;
            }
            case Icon::Karaoke:
                drawMic (g, r.removeFromLeft (r.getWidth() * 0.5f).reduced (6.0f), c);
                drawNote (g, r.reduced (10.0f, 14.0f), c);
                break;
            case Icon::Headphones:
            {
                auto h = r.withSizeKeepingCentre (r.getHeight() * 0.9f, r.getHeight()).reduced (4.0f);
                juce::Path band;
                band.addCentredArc (h.getCentreX(), h.getCentreY(), h.getWidth() * 0.42f, h.getHeight() * 0.42f, 0,
                                    -juce::MathConstants<float>::pi * 0.5f, juce::MathConstants<float>::pi * 0.5f, true);
                g.setColour (c);
                g.strokePath (band, juce::PathStrokeType (4.0f));
                g.fillRoundedRectangle (h.getX(), h.getCentreY(), h.getWidth() * 0.2f, h.getHeight() * 0.4f, 5.0f);
                g.fillRoundedRectangle (h.getRight() - h.getWidth() * 0.2f, h.getCentreY(), h.getWidth() * 0.2f, h.getHeight() * 0.4f, 5.0f);
                break;
            }
        }
    }

    juce::Colour severityColour (int s)
    {
        switch (s)
        {
            case 0:  return cyan;
            case 1:  return amber;
            case 2:  return juce::Colour (0xffff7a45);
            default: return red;
        }
    }
}

// ================================================================= look and feel

namespace Theme
{
    static int themeIndex = 0;

    juce::StringArray themeNames() { return { "Midnight Gold", "Studio Light", "Royal Velvet", "Ocean Teal", "Emerald Lounge",
                                              "Lavender Pearl", "Rose Gold", "Champagne Blush", "Graphite Sunflower", "Dove & Honey", "Sunset Terracotta", "Lilac Night Gold",
                                              "Obsidian Platinum", "Noir Rouge", "Sapphire Night", "Carbon Neon", "Mocha Brass", "Amethyst Luxe",
                                              "Ivory Studio", "Arctic White" }; }
    bool isLight() { return bg0.getPerceivedBrightness() > 0.5f; }
    bool isLightTheme (int index)
    {
        static const int light[] = { 1, 5, 6, 7, 9, 18, 19 };   // Studio Light, Lavender Pearl, Rose Gold, Champagne Blush, Dove & Honey, Ivory Studio, Arctic White
        for (int l : light) if (l == index) return true;
        return false;
    }
    int currentTheme() { return themeIndex; }

    juce::Colour textOn (juce::Colour bgc)
    {
        return bgc.getPerceivedBrightness() > 0.62f ? juce::Colour (0xff1b1626) : juce::Colour (0xfff7f4ff);
    }

    void applyTheme (int index)
    {
        themeIndex = juce::jlimit (0, themeNames().size() - 1, index);
        struct P { juce::uint32 bg0, bg1, panel, panelHi, line, text, textDim, gold, goldDeep, violet, magenta, cyan, green, amber, red; };
        static const P palettes[] = {
            // Midnight Gold - deep midnight, gold + violet
            { 0xff07060b, 0xff0e0c16, 0xff151220, 0xff1e1a2e, 0xff2b2541, 0xffefeafd, 0xff9a93b6, 0xfff2c46d, 0xffc8913a, 0xff8b5cf6, 0xffec4899, 0xff22d3ee, 0xff34d399, 0xfffbbf24, 0xffff3b5c },
            // Studio Light - bright, airy, ivory and lavender with deep accents
            { 0xffeef0f6, 0xfff8f8fc, 0xffffffff, 0xfff1eef9, 0xffd6d0e6, 0xff1c1830, 0xff5f5878, 0xffb07a1c, 0xff8f5f12, 0xff6a3ee0, 0xffc22a76, 0xff0b8aa6, 0xff13936a, 0xffb87800, 0xffd2213f },
            // Royal Velvet - black cherry, champagne and wine
            { 0xff0b0507, 0xff150a0e, 0xff1e0e15, 0xff2a141d, 0xff422030, 0xfff8eee6, 0xffbc9fa6, 0xffeac58d, 0xffc49a5b, 0xffb3426f, 0xffe56a87, 0xff74d4c8, 0xff5fcf9f, 0xfff2b450, 0xffff4d5e },
            // Ocean Teal - deep navy, teal and coral
            { 0xff04101a, 0xff08192a, 0xff0d2236, 0xff142e46, 0xff1f3d5a, 0xffeaf6ff, 0xff8ba8c1, 0xffffc77d, 0xffe0994a, 0xff2bb3c8, 0xffff7a8a, 0xff4fe0d2, 0xff4fd18f, 0xffffc04d, 0xffff5a6e },
            // Emerald Lounge - black-green, emerald and antique gold
            { 0xff040a07, 0xff08130d, 0xff0e1c14, 0xff15281d, 0xff21392b, 0xffeef8f1, 0xff93ab9c, 0xffe9c46a, 0xffc99b3c, 0xff2fbf71, 0xffe76f51, 0xff2ec4b6, 0xff80ed99, 0xfff4a261, 0xffef476f },
            // Lavender Pearl - soft lavender and pearl white, violet with a touch of gold
            { 0xfff3f0fa, 0xfffbfaff, 0xffffffff, 0xfff0eafb, 0xffdcd2ef, 0xff211a33, 0xff6b6285, 0xffb8862b, 0xff8f6516, 0xff7c4ddb, 0xffc9408a, 0xff1c8fa8, 0xff179468, 0xffb87a00, 0xffd2334f },
            // Rose Gold - blush pink, ivory and warm gold
            { 0xfff8efef, 0xfffdf8f7, 0xffffffff, 0xfff8eaea, 0xffecd4d4, 0xff2b1b20, 0xff7d6168, 0xffb98a3e, 0xff8e6524, 0xffb4577a, 0xffd9567f, 0xff2b97a0, 0xff2c946b, 0xffc0832a, 0xffd23a4f },
            // Champagne Blush - warm cream, champagne gold and dusty rose
            { 0xfff7f1e8, 0xfffcf8f2, 0xfffffdf9, 0xfff5ece0, 0xffe5d7c2, 0xff2a2118, 0xff7a6a58, 0xffc28f2c, 0xff98691a, 0xffa25f8c, 0xffd0607e, 0xff3a9a9a, 0xff4c9a5e, 0xffc98a1e, 0xffcc4848 },
            // Graphite Sunflower - charcoal grey with sunflower yellow
            { 0xff15161a, 0xff1c1d22, 0xff24262c, 0xff2e3038, 0xff3d404a, 0xfff2f2f0, 0xffa3a6ad, 0xfff5c518, 0xffd29e0a, 0xffffb703, 0xffff7a59, 0xff7dd3fc, 0xff6ee7a8, 0xffffd166, 0xffff5c5c },
            // Dove & Honey - light dove grey with honey yellow
            { 0xffeef0f2, 0xfff7f8f9, 0xffffffff, 0xffeceef1, 0xffd4d8de, 0xff1f2328, 0xff646b75, 0xffc99a06, 0xffa07a00, 0xffb8860b, 0xffe0708a, 0xff2a8fbd, 0xff3a9b6b, 0xffd99a00, 0xffd64545 },
            // Sunset Terracotta - warm dark clay, coral and apricot
            { 0xff1a100c, 0xff231611, 0xff2d1c16, 0xff3a241c, 0xff52332a, 0xfffbf1ea, 0xffc2a596, 0xfff2b45a, 0xffcf8a35, 0xffe07a5f, 0xfff28482, 0xff84c5be, 0xff9cc69b, 0xfff6bd60, 0xffef5d60 },
            // Lilac Night Gold - deep plum night, lilac and gold
            { 0xff120d1c, 0xff1a1328, 0xff231a35, 0xff2e2345, 0xff3f3260, 0xfff5f0ff, 0xffb0a5cc, 0xfff0c674, 0xffcc9a45, 0xffb48cff, 0xffff8fc8, 0xff7ee0ea, 0xff7ee2b0, 0xffffd27a, 0xffff6b8a },
            // Obsidian Platinum - black glass, platinum silver and ice blue
            { 0xff0b0c0f, 0xff111317, 0xff171a20, 0xff20242c, 0xff2e333d, 0xfff2f4f7, 0xffa2a9b6, 0xffd9dde4, 0xffa9b0bc, 0xff7aa2ff, 0xffe879a6, 0xff5ee1f0, 0xff4ade80, 0xfff5c451, 0xffff5470 },
            // Noir Rouge - black, crimson and gold (a classic studio at night)
            { 0xff0a0708, 0xff120c0d, 0xff1a1214, 0xff24181b, 0xff3a2328, 0xfff6eeee, 0xffb7a1a4, 0xffe6c27a, 0xffb8913f, 0xffd1344f, 0xfff0628a, 0xff7fd1c8, 0xff6fcf97, 0xfff2b84b, 0xffff4d4d },
            // Sapphire Night - deep sapphire, silver and gold
            { 0xff060a17, 0xff0a1022, 0xff0f172e, 0xff16203d, 0xff24315a, 0xffeef2ff, 0xff9aa6c8, 0xffe3c178, 0xffb8934a, 0xff4f7cff, 0xffff7eb6, 0xff52d6ff, 0xff4fd1a1, 0xffffc35a, 0xffff5a6e },
            // Carbon Neon - carbon black with electric mint and violet (modern, very easy to spot)
            { 0xff0a0b0d, 0xff101214, 0xff16191c, 0xff1e2226, 0xff2c3238, 0xffeef6f4, 0xff98a5a8, 0xff39f5c3, 0xff1fc79b, 0xffa855f7, 0xffff4fd8, 0xff22d3ee, 0xff4ade80, 0xfffacc15, 0xffff4d6d },
            // Mocha Brass - dark mocha leather, brushed brass and cream (warm and easy on the eyes)
            { 0xff120c09, 0xff1a120e, 0xff231914, 0xff2e221b, 0xff45342a, 0xfff7efe6, 0xffbfa996, 0xffd9a35b, 0xffb07f3a, 0xffc08b6b, 0xffe57f7f, 0xff86c5b8, 0xff9ccc7e, 0xfff0b860, 0xfff2605b },
            // Amethyst Luxe - black amethyst, violet and rose gold
            { 0xff0e0914, 0xff150e1e, 0xff1d1429, 0xff281c37, 0xff3d2b52, 0xfff6effd, 0xffb4a3c8, 0xfff0b99a, 0xffc98b6c, 0xffa66bff, 0xffff7ac6, 0xff7fe3f0, 0xff7ce3a8, 0xffffc978, 0xffff5f7f },
            // Ivory Studio - warm ivory paper, black ink and gold (light, calm, premium)
            { 0xfff5f1e8, 0xfffaf7f1, 0xffffffff, 0xfff3eee3, 0xffdcd3c2, 0xff1a1713, 0xff5f574b, 0xff946812, 0xff74520c, 0xff3b4cca, 0xffb8326b, 0xff0f7f99, 0xff1d7f55, 0xffa86c00, 0xffc42b3b },
            // Arctic White - cool white, slate and electric blue (light, crisp, high contrast)
            { 0xffeef2f7, 0xfff7f9fc, 0xffffffff, 0xffedf2f8, 0xffd0d9e4, 0xff0f1724, 0xff4f5d70, 0xff1f6feb, 0xff1553b6, 0xff6d4aff, 0xffd6336c, 0xff0b8fb3, 0xff168a5a, 0xffb26b00, 0xffd0293f } };
        const auto& p = palettes[themeIndex];
        bg0 = juce::Colour (p.bg0); bg1 = juce::Colour (p.bg1); panel = juce::Colour (p.panel); panelHi = juce::Colour (p.panelHi);
        line = juce::Colour (p.line); text = juce::Colour (p.text); textDim = juce::Colour (p.textDim);
        gold = juce::Colour (p.gold); goldDeep = juce::Colour (p.goldDeep); violet = juce::Colour (p.violet); magenta = juce::Colour (p.magenta);
        cyan = juce::Colour (p.cyan); green = juce::Colour (p.green); amber = juce::Colour (p.amber); red = juce::Colour (p.red);
    }
}

StudioLookAndFeel::StudioLookAndFeel()
{
    using namespace Theme;
    setColour (juce::ResizableWindow::backgroundColourId, bg0);
    setColour (juce::DocumentWindow::backgroundColourId, bg0);
    setColour (juce::Label::textColourId, text);
    setColour (juce::TextEditor::backgroundColourId, bg1);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::outlineColourId, line);
    setColour (juce::TextEditor::focusedOutlineColourId, violet);
    setColour (juce::TextEditor::highlightColourId, violet.withAlpha (0.4f));
    setColour (juce::CaretComponent::caretColourId, gold);
    setColour (juce::ComboBox::backgroundColourId, bg1);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::outlineColourId, line);
    setColour (juce::ComboBox::arrowColourId, gold);
    setColour (juce::PopupMenu::backgroundColourId, panelHi);
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, violet.withAlpha (0.5f));
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::ListBox::textColourId, text);
    setColour (juce::ScrollBar::thumbColourId, violet.withAlpha (0.5f));
    setColour (juce::Slider::textBoxTextColourId, textDim);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::TextButton::buttonColourId, panelHi);
    setColour (juce::TextButton::buttonOnColourId, violet);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    setColour (juce::ToggleButton::textColourId, text);
    setColour (juce::ToggleButton::tickColourId, gold);
    setColour (juce::ToggleButton::tickDisabledColourId, textDim);
    setColour (juce::AlertWindow::backgroundColourId, panelHi);
    setColour (juce::AlertWindow::textColourId, text);
    setColour (juce::GroupComponent::textColourId, text);
    setColour (juce::GroupComponent::outlineColourId, line);
    setColour (juce::TreeView::backgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::ProgressBar::backgroundColourId, bg1);
    setColour (juce::ProgressBar::foregroundColourId, violet);

    auto scheme = getCurrentColourScheme();
    scheme.setUIColour (ColourScheme::windowBackground, bg0);
    scheme.setUIColour (ColourScheme::widgetBackground, panelHi);
    scheme.setUIColour (ColourScheme::menuBackground, panelHi);
    scheme.setUIColour (ColourScheme::outline, line);
    scheme.setUIColour (ColourScheme::defaultText, text);
    scheme.setUIColour (ColourScheme::defaultFill, violet);
    scheme.setUIColour (ColourScheme::highlightedText, juce::Colours::white);
    scheme.setUIColour (ColourScheme::highlightedFill, violet);
    scheme.setUIColour (ColourScheme::menuText, text);
    setColourScheme (scheme);
}

void StudioLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider& s)
{
    using namespace Theme;
    auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (4.0f);
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto c = bounds.getCentre();
    const float angle = start + pos * (end - start);
    const float track = juce::jmax (3.0f, radius * 0.13f);
    const bool hot = s.isMouseOverOrDragging();

    // knob body
    auto body = juce::Rectangle<float> (radius * 1.45f, radius * 1.45f).withCentre (c);
    if (hot) drawGlow (g, body, violet, 8.0f, 0.8f);
    juce::ColourGradient bodyGrad (juce::Colour (0xff2c2742), c.x, body.getY(), juce::Colour (0xff120f1c), c.x, body.getBottom(), false);
    g.setGradientFill (bodyGrad);
    g.fillEllipse (body);
    g.setColour (juce::Colours::white.withAlpha (0.08f));
    g.drawEllipse (body.reduced (1.0f), 1.0f);

    // background arc
    juce::Path bg;
    bg.addCentredArc (c.x, c.y, radius - track * 0.5f, radius - track * 0.5f, 0, start, end, true);
    g.setColour (line);
    g.strokePath (bg, juce::PathStrokeType (track, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // value arc: bipolar knobs fill from the centre
    const bool bipolar = s.getMinimum() < 0 && s.getMaximum() > 0;
    const float zeroPos = bipolar ? (float) s.valueToProportionOfLength (0.0) : 0.0f;
    const float from = start + zeroPos * (end - start);
    juce::Path arc;
    arc.addCentredArc (c.x, c.y, radius - track * 0.5f, radius - track * 0.5f, 0, juce::jmin (from, angle), juce::jmax (from, angle), true);
    juce::ColourGradient arcGrad (violet, c.x - radius, c.y, gold, c.x + radius, c.y, false);
    g.setGradientFill (arcGrad);
    g.strokePath (arc, juce::PathStrokeType (track, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // pointer
    const float pr = body.getWidth() * 0.5f - 5.0f;
    const juce::Point<float> tip (c.x + pr * std::sin (angle), c.y - pr * std::cos (angle));
    const juce::Point<float> base (c.x + pr * 0.35f * std::sin (angle), c.y - pr * 0.35f * std::cos (angle));
    g.setColour (gold);
    g.drawLine ({ base, tip }, 2.5f);
    g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre (tip));
}

void StudioLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float,
                                          juce::Slider::SliderStyle style, juce::Slider& s)
{
    using namespace Theme;
    const bool horiz = style == juce::Slider::LinearHorizontal || style == juce::Slider::LinearBar;
    auto r = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h);
    auto trackR = horiz ? r.withSizeKeepingCentre (r.getWidth(), 6.0f) : r.withSizeKeepingCentre (6.0f, r.getHeight());
    g.setColour (line);
    g.fillRoundedRectangle (trackR, 3.0f);

    auto filled = horiz ? trackR.withRight (pos) : trackR.withTop (pos);
    juce::ColourGradient grad (violet, trackR.getX(), trackR.getBottom(), gold, trackR.getRight(), trackR.getY(), false);
    g.setGradientFill (grad);
    g.fillRoundedRectangle (filled, 3.0f);

    const auto thumbC = horiz ? juce::Point<float> (pos, r.getCentreY()) : juce::Point<float> (r.getCentreX(), pos);
    auto thumb = juce::Rectangle<float> (16.0f, 16.0f).withCentre (thumbC);
    if (s.isMouseOverOrDragging()) drawGlow (g, thumb, gold, 6.0f, 0.9f);
    g.setColour (gold);
    g.fillEllipse (thumb);
    g.setColour (bg0);
    g.fillEllipse (thumb.reduced (5.0f));
}

void StudioLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base, bool over, bool down)
{
    using namespace Theme;
    auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    const float corner = r.getHeight() * 0.5f;
    const bool on = b.getToggleState();
    auto fill = on ? b.findColour (juce::TextButton::buttonOnColourId) : base;
    if (! b.isEnabled()) fill = fill.withAlpha (0.4f);

    if (on || over) drawGlow (g, r, on ? fill : violet, on ? 7.0f : 4.0f, on ? 0.9f : 0.5f);

    juce::ColourGradient grad (fill.brighter (down ? 0.0f : 0.15f), r.getX(), r.getY(), fill.darker (0.25f), r.getX(), r.getBottom(), false);
    g.setGradientFill (grad);
    g.fillRoundedRectangle (r, corner);
    g.setColour (on ? fill.brighter (0.4f) : (over ? violet.withAlpha (0.8f) : line));
    g.drawRoundedRectangle (r, corner, 1.0f);
}

void StudioLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    g.setFont (getTextButtonFont (b, b.getHeight()));
    // always readable: dark text on light buttons, light text on dark ones (whatever the theme)
    const auto bgc = b.findColour (b.getToggleState() ? juce::TextButton::buttonOnColourId : juce::TextButton::buttonColourId);
    g.setColour (Theme::textOn (bgc).withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f));
    g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (10, 2), juce::Justification::centred, 1);
}

void StudioLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool)
{
    using namespace Theme;
    auto r = b.getLocalBounds().toFloat();
    auto sw = r.removeFromLeft (40.0f).withSizeKeepingCentre (36.0f, 20.0f);
    const bool on = b.getToggleState();

    g.setColour (on ? violet : line);
    g.fillRoundedRectangle (sw, 10.0f);
    if (on) drawGlow (g, sw, violet, 4.0f, 0.7f);
    auto knob = juce::Rectangle<float> (16.0f, 16.0f).withCentre ({ on ? sw.getRight() - 10.0f : sw.getX() + 10.0f, sw.getCentreY() });
    g.setColour (on ? gold : (over ? text : textDim));
    g.fillEllipse (knob);

    g.setColour (b.isEnabled() ? text : textDim);
    g.setFont (font (14.0f));
    g.drawText (b.getButtonText(), r.withTrimmedLeft (6.0f), juce::Justification::centredLeft);
}

void StudioLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    using namespace Theme;
    auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f);
    g.setColour (bg1);
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (box.isMouseOver (true) ? violet : line);
    g.drawRoundedRectangle (r, 8.0f, 1.0f);

    juce::Path arrow;
    const float ax = (float) w - 18.0f, ay = (float) h * 0.5f;
    arrow.addTriangle (ax - 5.0f, ay - 2.5f, ax + 5.0f, ay - 2.5f, ax, ay + 3.5f);
    g.setColour (gold);
    g.fillPath (arrow);
}

void StudioLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int w, int h)
{
    g.fillAll (Theme::panelHi);
    g.setColour (Theme::line);
    g.drawRect (0, 0, w, h);
}

juce::Label* StudioLookAndFeel::createSliderTextBox (juce::Slider& s)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (s);
    l->setFont (Theme::font (12.0f));
    l->setColour (juce::Label::textColourId, Theme::textDim);
    l->setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
    l->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    return l;
}

// ================================================================= level meter

LevelMeter::LevelMeter (std::function<float()> s, bool v) : source (std::move (s)), vertical (v) { startTimerHz (40); }

void LevelMeter::timerCallback()
{
    const float target = source ? source() : 0.0f;
    level = target > level ? target : level * 0.86f + target * 0.14f;
    if (level >= hold) { hold = level; holdFrames = 40; }
    else if (--holdFrames < 0) hold *= 0.95f;
    repaint();
}

void LevelMeter::paint (juce::Graphics& g)
{
    using namespace Theme;
    auto r = getLocalBounds().toFloat();
    g.setColour (bg0);
    g.fillRoundedRectangle (r, 3.0f);

    auto toProp = [] (float lin)
    {
        const float db = juce::Decibels::gainToDecibels (lin, -60.0f);
        return juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 63.0f);
    };
    const float p = toProp (level), hp = toProp (hold);

    juce::ColourGradient grad = vertical
        ? juce::ColourGradient (green, r.getX(), r.getBottom(), red, r.getX(), r.getY(), false)
        : juce::ColourGradient (green, r.getX(), r.getY(), red, r.getRight(), r.getY(), false);
    grad.addColour (0.72, cyan);
    grad.addColour (0.86, amber);
    g.setGradientFill (grad);

    if (vertical)
    {
        g.fillRoundedRectangle (r.withTop (r.getBottom() - r.getHeight() * p), 3.0f);
        g.setColour (hold > 0.99f ? red : text);
        g.fillRect (r.withTop (r.getBottom() - r.getHeight() * hp).withHeight (2.0f));
    }
    else
    {
        g.fillRoundedRectangle (r.withWidth (r.getWidth() * p), 3.0f);
        g.setColour (hold > 0.99f ? red : text);
        g.fillRect (r.withX (r.getX() + r.getWidth() * hp - 2.0f).withWidth (2.0f));
    }
}

// ================================================================= knob

Knob::Knob (const juce::String& c, double min, double max, double def, const juce::String& suffix, double step) : caption (c)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 16);
    slider.setRange (min, max, step);
    slider.setValue (def, juce::dontSendNotification);
    slider.setDoubleClickReturnValue (true, def);
    slider.setTextValueSuffix (suffix);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    slider.onValueChange = [this] { if (onChange) onChange (slider.getValue()); };
    addAndMakeVisible (slider);
}

void Knob::resized()
{
    auto r = getLocalBounds();
    r.removeFromBottom (18);
    slider.setBounds (r);
}

void Knob::paint (juce::Graphics& g)
{
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (12.0f, true));
    g.drawText (caption.toUpperCase(), getLocalBounds().removeFromBottom (18), juce::Justification::centred);
}

// ================================================================= badge

void Badge::paint (juce::Graphics& g)
{
    if (text.isEmpty()) return;
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    g.setColour (colour.withAlpha (0.18f));
    g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    g.setColour (colour);
    g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 1.2f);
    g.setFont (Theme::font (13.0f, true));
    g.drawText (text, r, juce::Justification::centred);
}

// ================================================================= waveform

void drawWaveform (juce::Graphics& g, juce::Rectangle<float> area, const juce::AudioBuffer<float>& b, juce::Colour colour, double playhead)
{
    const int n = b.getNumSamples();
    if (n == 0 || area.getWidth() < 2) return;
    const float* d = b.getReadPointer (0);
    const int cols = (int) area.getWidth();
    const float mid = area.getCentreY(), half = area.getHeight() * 0.5f;

    juce::Path p;
    std::vector<float> mx ((size_t) cols, 0.0f);
    for (int c = 0; c < cols; ++c)
    {
        const int s0 = (int) ((long long) c * n / cols), s1 = (int) ((long long) (c + 1) * n / cols);
        float m = 0;
        const int stride = juce::jmax (1, (s1 - s0) / 256);   // sparse scan keeps long takes fast
        for (int i = s0; i < s1; i += stride) m = juce::jmax (m, std::abs (d[i]));
        mx[(size_t) c] = juce::jmin (1.0f, std::sqrt (m));   // sqrt: easier to see quiet parts
    }
    p.startNewSubPath (area.getX(), mid);
    for (int c = 0; c < cols; ++c) p.lineTo (area.getX() + (float) c, mid - mx[(size_t) c] * half);
    for (int c = cols - 1; c >= 0; --c) p.lineTo (area.getX() + (float) c, mid + mx[(size_t) c] * half);
    p.closeSubPath();

    juce::ColourGradient grad (colour.withAlpha (0.95f), area.getX(), area.getY(), colour.withAlpha (0.35f), area.getX(), mid, true);
    g.setGradientFill (grad);
    g.fillPath (p);

    if (playhead >= 0.0 && playhead <= 1.0)
    {
        const float x = area.getX() + (float) playhead * area.getWidth();
        g.setColour (Theme::gold);
        g.fillRect (x - 1.0f, area.getY(), 2.0f, area.getHeight());
        Theme::drawGlow (g, { x - 1.0f, area.getY(), 2.0f, area.getHeight() }, Theme::gold, 4.0f, 0.6f);
    }
}
