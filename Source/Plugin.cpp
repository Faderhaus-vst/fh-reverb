#include "PbPlugin.h"
#include "ReverbDsp.h"

using namespace juce;

namespace
{
    /** Anzeige mit einer Aufgabe: wie der Hall abklingt (Pre-Delay-Lücke, Abfall bis −60 dB, Höhen gedämpft). */
    class DecayDisplay : public pb::Display, private Timer
    {
    public:
        explicit DecayDisplay (pb::Processor& p) : processor (p) { startTimerHz (20); }

        void paintBackground (Graphics& g, Rectangle<float> area, const ds::AluTheme& t, Colour) override
        {
            const auto plot = plotArea (area);
            g.setFont (ds::alu::scaleFont());
            g.setColour (t.scale);
            g.drawText ("0 dB", Rectangle<float> (plot.getX(), area.getY() + 6.0f, 60.0f, 14.0f), Justification::centredLeft);

            // Raster alle 15 dB, 0 dB als Hauptlinie
            g.setColour (t.grid);
            for (int db = -15; db >= -45; db -= 15)
                g.fillRect (Rectangle<float> (plot.getX(), std::round (yFor (plot, (float) db)), plot.getWidth(), 1.0f));
            g.setColour (t.gridStrong);
            g.fillRect (Rectangle<float> (plot.getX(), std::round (yFor (plot, 0.0f)), plot.getWidth(), 1.0f));
        }

        void paintContent (Graphics& g, Rectangle<float> area, const ds::AluTheme& t, Colour pc) override
        {
            const float decaySec = processor.param ("decay"), preMs = processor.param ("predelay");
            const float damping = processor.param ("damping"), size = processor.param ("size");
            const auto plot = plotArea (area);

            // Zeitachse 0-3 s, bei langem Hall so weit, dass das Abklingen ganz sichtbar ist
            const float start = preMs / 1000.0f, attack = 0.01f + 0.05f * size;
            const float total = jmax (3.0f, std::ceil (start + attack + decaySec * 1.1f));
            const float step = total <= 6.0f ? 1.0f : total <= 12.0f ? 2.0f : 5.0f;
            auto xFor = [&] (float sec) { return plot.getX() + plot.getWidth() * sec / total; };
            auto y = [&] (float db) { return yFor (plot, db); };

            g.setFont (ds::alu::scaleFont());
            for (float sec = 0.0f; sec <= total + 0.001f; sec += step)
            {
                const float x = xFor (sec);
                if (sec > 0.0f && sec < total - 0.001f)
                {
                    g.setColour (t.grid);
                    g.fillRect (Rectangle<float> (std::round (x), plot.getY(), 1.0f, plot.getHeight()));
                }
                g.setColour (t.scale);
                const String text = String (roundToInt (sec)) + (sec < total - 0.001f ? " s" : "");
                const bool last = sec >= total - 0.001f;
                g.drawText (text, Rectangle<float> (last ? x - 40.0f : x + (sec == 0.0f ? 0.0f : 4.0f), plot.getBottom() + 4.0f, 40.0f, 14.0f),
                            last ? Justification::centredRight : Justification::centredLeft);
            }

            // Status oben rechts in pc
            g.setFont (ds::alu::font (11.0f, ds::Weight::semiBold, true));
            g.setColour (pc);
            g.drawText ("RT60 " + String (decaySec, decaySec < 10.0f ? 2 : 1) + " s" + String::fromUTF8 (" \xc2\xb7 ")
                            + "PRE " + String (roundToInt (preMs)) + " ms",
                        area.reduced (12.0f, 6.0f).removeFromTop (14.0f), Justification::centredRight);

            // Hüllkurve (gerade in dB) mit Pre-Delay-Lücke; die Größe macht den Einschwung länger
            const float end = start + attack + decaySec;
            Path body;
            body.startNewSubPath (xFor (start), y (-60.0f));
            body.lineTo (xFor (start + attack), y (0.0f));
            body.lineTo (xFor (end), y (-60.0f));
            body.closeSubPath();
            g.setColour (pc.withAlpha (0.2f));
            g.fillPath (body);

            Path edge;
            edge.startNewSubPath (plot.getX(), y (-60.0f));
            edge.lineTo (xFor (start), y (-60.0f));
            edge.lineTo (xFor (start + attack), y (0.0f));
            edge.lineTo (xFor (end), y (-60.0f));
            edge.lineTo (plot.getRight(), y (-60.0f));
            ds::alu::strokeGlow (g, edge, pc, 2.0f, 2.2f);

            // Höhen: klingen mit der Dämpfung schneller ab (gestrichelt, weiß 40 %)
            if (damping > 0.01f)
            {
                const float highDecay = decaySec * (1.0f - 0.75f * damping);
                Path high;
                high.startNewSubPath (xFor (start + attack), y (0.0f));
                high.lineTo (xFor (start + attack + highDecay), y (-60.0f));
                high.lineTo (xFor (end), y (-60.0f));
                Path dashed;
                const float dashes[] = { 5.0f, 4.0f };
                PathStrokeType (1.5f).createDashedStroke (dashed, high, dashes, 2);
                g.setColour (t.readout.withAlpha (0.4f));
                g.fillPath (dashed);
                g.setFont (ds::alu::scaleFont());
                g.setColour (t.readout.withAlpha (0.6f));
                g.drawText (ds::alu::upper (pb::tr ("label.highs")),
                            Rectangle<float> (xFor (start + attack + highDecay * 0.5f) - 10.0f, y (-24.0f) - 16.0f, 80.0f, 14.0f),
                            Justification::centredLeft);
            }
        }

    private:
        /** Zeichenfläche in der Mulde: oben Platz für "0 dB" und Status, unten für die Zeitskala. */
        static Rectangle<float> plotArea (Rectangle<float> area)
        {
            return { area.getX() + 18.0f, area.getY() + 24.0f, area.getWidth() - 30.0f, area.getHeight() - 24.0f - 24.0f };
        }

        static float yFor (Rectangle<float> plot, float db) { return plot.getY() + plot.getHeight() * (-db / 60.0f); }

        void timerCallback() override
        {
            const String key = String (processor.param ("decay")) + "|" + String (processor.param ("predelay")) + "|"
                             + String (processor.param ("damping")) + "|" + String (processor.param ("size"));
            if (key != lastKey)
            {
                lastKey = key;
                repaint();
            }
        }

        pb::Processor& processor;
        String lastKey;
    };
}

/** FH Reverb: schlichter Raumhall mit Größe, Decay, Pre-Delay, Dämpfung und Mix. */
class ReverbProcessor : public pb::Processor
{
public:
    ReverbProcessor() : pb::Processor (createLayout()) {}

    static pb::Layout createLayout()
    {
        pb::Layout layout;
        layout.add (pb::percentParam ("size", "param.size", 0.5f));
        layout.add (pb::floatParam ("decay", "param.decay", 0.2f, 20.0f, 2.0f, "s", 2.0f, 2));
        layout.add (pb::floatParam ("predelay", "param.predelay", 0.0f, ReverbDsp::maxPreDelayMs, 20.0f, "ms", 40.0f, 0));
        layout.add (pb::percentParam ("damping", "param.damping", 0.4f));
        layout.add (pb::percentParam ("mix", "param.mix", 0.3f));
        // ab 1.1.0 hinten angehängt; Standardwerte = Verhalten von 1.0.0
        layout.add (pb::floatParam ("width", "param.width", 0.0f, 200.0f, 100.0f, "%", 0.0f, 0));
        layout.add (pb::percentParam ("early", "param.early", 0.0f));
        return layout;
    }

    StringArray getEditorParameters() const override { return { "size", "decay", "predelay", "damping", "early", "width", "mix" }; }
    Point<int> getEditorSize() const override { return { 780, 360 }; }

    std::vector<pb::Preset> getFactoryPresets() const override
    {
        return {
            { "Raum", "Hauch von Raum",           { { "size", 20 },  { "decay", 0.4f }, { "predelay", 0 },  { "damping", 50 }, { "early", 60 }, { "mix", 15 } } },
            { "Raum", "Kleiner Raum",             { { "size", 30 },  { "decay", 0.7f }, { "predelay", 5 },  { "damping", 40 }, { "early", 50 }, { "mix", 20 } } },
            { "Raum", "Raum dunkel",              { { "size", 40 },  { "decay", 1.0f }, { "predelay", 10 }, { "damping", 75 }, { "early", 40 }, { "mix", 22 } } },

            { "Drums", "Drum-Raum",               { { "size", 45 },  { "decay", 0.9f }, { "predelay", 8 },  { "damping", 45 }, { "early", 60 }, { "mix", 20 } } },
            { "Drums", "Snare-Platte",            { { "size", 55 },  { "decay", 1.6f }, { "predelay", 15 }, { "damping", 30 }, { "early", 20 }, { "mix", 25 } } },
            { "Drums", "Dröhnende Kick",      { { "size", 70 },  { "decay", 1.2f }, { "predelay", 0 },  { "damping", 80 }, { "width", 60 }, { "mix", 15 } } },

            { "Gesang", "Gesang Platte",          { { "size", 50 },  { "decay", 1.8f }, { "predelay", 30 }, { "damping", 35 }, { "mix", 20 } } },
            { "Gesang", "Gesang Halle",           { { "size", 70 },  { "decay", 2.8f }, { "predelay", 40 }, { "damping", 45 }, { "early", 20 }, { "mix", 22 } } },
            { "Gesang", "Ballade",                { { "size", 85 },  { "decay", 4.5f }, { "predelay", 60 }, { "damping", 50 }, { "width", 130 }, { "mix", 28 } } },

            { "Lang", "Lang und dunkel",          { { "size", 90 },  { "decay", 6.0f }, { "predelay", 30 }, { "damping", 85 }, { "mix", 30 } } },
            { "Lang", "Kathedrale",               { { "size", 100 }, { "decay", 8.0f }, { "predelay", 50 }, { "damping", 40 }, { "width", 140 }, { "mix", 35 } } },

            { "Kreativ", "Hallwand",              { { "size", 100 }, { "decay", 12.0f }, { "predelay", 120 }, { "damping", 20 }, { "width", 180 }, { "mix", 50 } } },
            { "Kreativ", "Nur Hall",              { { "size", 70 },  { "decay", 3.0f }, { "predelay", 20 }, { "damping", 40 }, { "mix", 100 } } },
            { "Kreativ", "Unendlich",             { { "size", 100 }, { "decay", 20.0f }, { "predelay", 0 }, { "damping", 30 }, { "width", 200 }, { "mix", 50 } } },
        };
    }
    Colour getPluginColour() const override { return Colour (0xFF8F7BFF); }
    std::unique_ptr<Component> createDisplay() override { return std::make_unique<DecayDisplay> (*this); }

    double getTailLengthSeconds() const override
    {
        return param ("predelay") / 1000.0 + param ("decay") * 1.2;
    }

    void prepareDsp (double newSampleRate, int maxBlockSize, int numChannels) override
    {
        dsp.prepare (newSampleRate, maxBlockSize, numChannels);
    }

    void resetDsp() override { dsp.reset(); }

    void processDsp (AudioBuffer<float>& buffer) override
    {
        ReverbDsp::Settings s;
        s.size = param ("size");
        s.decaySec = param ("decay");
        s.preDelayMs = param ("predelay");
        s.damping = param ("damping");
        s.mix = param ("mix");
        s.width = param ("width") / 100.0f;
        s.early = param ("early");
        dsp.process (buffer, s);
    }

private:
    ReverbDsp dsp;
};

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ReverbProcessor(); }
